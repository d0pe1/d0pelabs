// RACKTRAVOX stage-1 tests (DESIGN.md §13): filters, frequency layout, followers, HOLD,
// the wideband trigger, analysis independence from SHIFT, band edges and stability.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Build: g++ -std=c++17 -O2 -Wall -Wextra -Idsp/include tests/test_engine.cpp -o build/test_engine
#include <racktravox/engine.hpp>

#include <chrono>
#include <complex>
#include <cstdio>
#include <random>
#include <vector>

using namespace racktravox;

static int failures = 0, checks = 0;
static void check(bool ok, const char* what, double a = NAN, double b = NAN) {
	checks++;
	if (!ok) failures++;
	if (std::isnan(a))
		std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
	else
		std::printf("%s  %s  (%.6g, %.6g)\n", ok ? "ok  " : "FAIL", what, a, b);
}

// Analytic bilinear SVF, the sketch's direct form (racktravox_sketch.py band()).
struct Biquad {
	double b[3], a[3];
	Biquad(double f, double q, double fs, Type t) {
		double g = std::tan(kPi * f / fs);
		a[0] = 1 + g / q + g * g; a[1] = 2 * (g * g - 1); a[2] = 1 - g / q + g * g;
		if (t == Type::LP) { b[0] = g * g; b[1] = 2 * g * g; b[2] = g * g; }
		else if (t == Type::BP) { b[0] = g / q; b[1] = 0; b[2] = -g / q; }
		else { b[0] = 1; b[1] = -2; b[2] = 1; }
	}
	std::complex<double> H(double f, double fs) const {
		std::complex<double> z1 = std::polar(1.0, -2 * kPi * f / fs), z2 = z1 * z1;
		return (b[0] + b[1] * z1 + b[2] * z2) / (a[0] + a[1] * z1 + a[2] * z2);
	}
	std::vector<double> impulse(int n) const {
		std::vector<double> y(n);
		double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
		for (int i = 0; i < n; i++) {
			double x = i == 0;
			double v = (b[0] * x + b[1] * x1 + b[2] * x2 - a[1] * y1 - a[2] * y2) / a[0];
			x2 = x1; x1 = x; y2 = y1; y1 = v; y[i] = v;
		}
		return y;
	}
};

template <typename T>
static std::vector<double> svfImpulse(double f, double q, double fs, Type t, int n) {
	Svf<T> s;
	s.setup(f, q, fs);
	std::vector<double> y(n);
	for (int i = 0; i < n; i++) y[i] = s.process(T(i == 0), t);
	return y;
}

static double dtftMag(const std::vector<double>& h, double f, double fs) {
	std::complex<double> acc = 0, w = std::polar(1.0, -2 * kPi * f / fs), z = 1;
	for (double v : h) { acc += v * z; z *= w; }
	return std::abs(acc);
}

// Frequency of the magnitude peak in [lo, hi], golden-section search in log frequency.
static double peakHz(const std::vector<double>& h, double lo, double hi, double fs) {
	const double r = 0.6180339887;
	double a = std::log(lo), b = std::log(hi);
	double c = b - r * (b - a), d = a + r * (b - a);
	for (int i = 0; i < 60; i++) {
		if (dtftMag(h, std::exp(c), fs) > dtftMag(h, std::exp(d), fs)) b = d; else a = c;
		c = b - r * (b - a); d = a + r * (b - a);
	}
	return std::exp((a + b) / 2);
}

static void testSvfMatchesSketch() {
	// Per-sample trapezoidal update vs the sketch's static direct form: 10 x 4 Q x 3 types.
	double err = 0;
	for (float f : kNominal)
		for (double q : {0.7071, 2.5, 4.0, 18.0})
			for (Type t : {Type::LP, Type::BP, Type::HP}) {
				auto a = svfImpulse<double>(f, q, 48000, t, 4096);
				auto b = Biquad(f, q, 48000, t).impulse(4096);
				for (int i = 0; i < 4096; i++) err = std::max(err, std::fabs(a[i] - b[i]));
			}
	check(err < 1e-10, "SVF (double) equals the sketch's direct form, 120 cases, max abs error", err, 1e-10);
}

static void testBandCentres() {
	// Stage 1: at neutral tune, BP centres within 1% at 44.1, 48 and 96 kHz; unity peak.
	double worstDev = 0, worstGain = 0;
	for (double fs : {44100.0, 48000.0, 96000.0})
		for (int i = 1; i < kBands; i++)  // band 1 is LP; band 10 is BP in BUZZ
			for (double q : {(double)kSynthQbase_BP, 18.0}) {
				auto h = svfImpulse<float>(kNominal[i], q, fs, Type::BP, 1 << 15);
				double pk = peakHz(h, kNominal[i] * 0.7, kNominal[i] * 1.4, fs);
				worstDev = std::max(worstDev, std::fabs(pk / kNominal[i] - 1));
				worstGain = std::max(worstGain, std::fabs(dtftMag(h, kNominal[i], fs) - 1));
			}
	check(worstDev < 0.01, "BP centres within 1% (bands 2-10, Q 2.5 and 18, 3 rates), worst deviation", worstDev, 0.01);
	check(worstGain < 1e-3, "BP gain at centre is unity, worst |gain-1|", worstGain, 1e-3);
}

static void testLpHpTransfer() {
	// LP/HP against the designed transfer, including Q: |H(fc)| = Q for the prewarped bilinear SVF.
	double worstShape = 0, worstQ = 0;
	for (double fs : {44100.0, 48000.0, 96000.0})
		for (auto [f, t] : {std::pair<double, Type>{kNominal[0], Type::LP}, {kNominal[9], Type::HP}})
			for (double q : {(double)kAnalysisQ_LPHP, (double)kSynthQbase_LPHP, 4.0, 18.0}) {
				auto h = svfImpulse<float>(f, q, fs, t, 1 << 15);
				Biquad ref(f, q, fs, t);
				for (double r = 0.125; r <= 8.0; r *= std::sqrt(2.0)) {
					double fr = std::min(f * r, 0.49 * fs);
					double want = std::abs(ref.H(fr, fs));
					worstShape = std::max(worstShape, std::fabs(dtftMag(h, fr, fs) - want) / std::max(want, 1e-3));
				}
				worstQ = std::max(worstQ, std::fabs(dtftMag(h, f, fs) / q - 1));
			}
	check(worstShape < 2e-3, "LP (band 1) / HP (band 10) follow the designed transfer, worst relative error", worstShape, 2e-3);
	check(worstQ < 2e-3, "LP/HP gain at cutoff equals Q, worst relative error", worstQ, 2e-3);
}

static void testLayoutAndShift() {
	check(analysisType(0) == Type::LP && analysisType(9) == Type::HP && analysisType(4) == Type::BP, "analysis bank is LP | 8 BP | HP");
	check(synthesisType(9, false) == Type::BP && synthesisType(9, true) == Type::HP, "band 10 is BP in BUZZ, HP in HISS");
	double worst = 0;
	for (int i = 0; i < kBands; i++)
		worst = std::max(worst, std::fabs(targetHz(kNominal[i], 0.75f) / (kNominal[i] * 1.6817928) - 1));
	check(worst < 1e-5, "shift +9 semitones multiplies every target by 1.68179", worst, 1e-5);
	check(std::fabs(targetHz(1200, 0, 1200, 0.25f) - 1200) < 1e-3 && std::fabs(targetHz(4800, 0, 1200, 0.5f) - 2400) < 1e-2,
	      "spread pivots on 1200 Hz (2 octaves at spread 0.5 -> 1 octave)");
	check(std::fabs(synthesisQ(Type::BP, 0) - 2.5f) < 1e-6 && std::fabs(synthesisQ(Type::BP, 1) - 18) < 1e-4 &&
	          std::fabs(synthesisQ(Type::LP, 0) - 0.85f) < 1e-6,
	      "RESONANCE maps Qbase..18");
	check(synthesisQ(Type::BP, 1, 3) == kQmax && synthesisQ(Type::LP, 0, -3) == kQmin, "per-lane Q offset is clamped to 0.5..18");
}

static void testFollowerAndHold() {
	const float fs = 48000;
	Follower f;
	f.setTimes(0.002f, 0.045f, fs);
	for (int i = 0; i < 96; i++) f.process(-1.f);  // full-wave: a negative step rises too
	float attacked = f.e;
	check(std::fabs(attacked - 0.632f) < 0.003f, "follower reaches 63% after one attack constant (2 ms)", attacked, 0.632);
	for (int i = 0; i < 2160; i++) f.process(0.f);
	check(std::fabs(f.e / attacked - 0.368f) < 0.003f, "follower falls to 37% after one release constant (45 ms)", f.e / attacked, 0.368);

	Analyzer an;
	an.setSampleRate(fs);
	double ph = 0;
	auto tone = [&](float hz, int n, bool hold) {
		for (int i = 0; i < n; i++) { ph += hz / fs; an.process(0.5f * (float)std::sin(2 * kPi * ph), hold); }
	};
	// A 560 Hz tone for 200 ms opens band 3; then HOLD; then the tone moves to 3200 Hz.
	tone(560, 9600, false);
	check(an.env[2] > 0.5f && an.env[2] > 3 * an.env[7], "a 560 Hz tone opens band 3 more than band 8", an.env[2], an.env[7]);
	tone(560, 1, true);
	float held[kBands];
	for (int i = 0; i < kBands; i++) held[i] = an.env[i];
	tone(3200, 9600, true);
	bool frozen = true;
	for (int i = 0; i < kBands; i++) frozen &= an.env[i] == held[i];
	check(frozen, "HOLD freezes all ten ENV values while the program changes");
	check(an.live[7] > 0.5f && an.live[2] < 0.2f, "detectors keep running under HOLD (live band 8 open, band 3 closing)", an.live[7], an.live[2]);
	check(an.wide > 0.2f, "PROG ENV F keeps following under HOLD", an.wide);
	tone(3200, 1, false);
	check(an.env[7] == an.live[7], "releasing HOLD returns ENV to live");
}

static void testWidebandTrigger() {
	const float fs = 48000;
	Analyzer an;
	an.setSampleRate(fs);
	int trig = 0;
	double ph = 0;
	// Three 80 ms bursts at 0.5 amplitude, each followed by 220 ms of a quiet bed.
	for (int b = 0; b < 3; b++)
		for (int i = 0; i < 14400; i++) {
			ph += 150.0 / fs;
			float x = (i < 3840 ? 0.5f : 0.02f) * (float)std::sin(2 * kPi * ph);
			an.process(x, false);
			trig += an.trigger;
		}
	check(trig == 3, "wideband comparator fires once per burst, never on a quiet bed", trig, 3);
}

static void testAnalysisIgnoresShift() {
	// The fixed analysis bank must not move when SHIFT, its CV or the LFO move the synthesis bank.
	const float fs = 48000;
	std::mt19937 rng(8149);
	std::normal_distribution<float> n(0.f, 0.3f);
	std::vector<float> prog(48000);
	for (auto& v : prog) v = n(rng);
	auto run = [&](float shift, float lfoAmt, bool cv, std::vector<float>& envOut) {
		Engine e;
		EngineParams p;
		p.shift = shift; p.lfoAmount = lfoAmt; p.lfoRate = 37;
		e.setParams(p);
		e.setSampleRate(fs);
		double ph = 0;
		for (int i = 0; i < 48000; i++) {
			ph += 110.0 / fs;
			EngineIn in;
			in.program = prog[i];
			in.carrier = (float)(2 * (ph - std::floor(ph)) - 1);
			in.shiftVolts = cv ? 5.f * (float)std::sin(i * 0.001) : 0.f;
			e.process(in);
			for (int b = 0; b < kBands; b++) envOut.push_back(e.analyzer.env[b]);
		}
	};
	std::vector<float> a, b;
	run(0, 0, false, a);
	run(1.5f, 2.f, true, b);
	check(a == b, "analysis envelopes are bit-identical while SHIFT, SHIFT CV and LFO move the synthesis bank");
}

static void testModes() {
	const float fs = 48000;
	auto run = [&](bool vocoder) {
		Engine e;
		EngineParams p;
		p.vocoder = vocoder;
		e.setParams(p);
		e.setSampleRate(fs);
		double ph = 0, rms = 0;
		for (int i = 0; i < 48000; i++) {
			ph += 110.0 / fs;
			EngineIn in;
			in.carrier = (float)(2 * (ph - std::floor(ph)) - 1);
			float y = e.process(in);
			if (i >= 24000) rms += y * y;
		}
		return std::sqrt(rms / 24000);
	};
	double fb = run(false), voc = run(true);
	check(fb > 0.05, "FILTER BANK passes the carrier with no PROGRAM", fb);
	check(voc < 1e-6, "VOCODER with silent PROGRAM settles to zero", voc);
}

static void testEdges() {
	// +2 octaves at 44.1 kHz pushes band 10 (BP, 21.6 kHz) past 0.45 Fs: it must fade out, not pile up.
	float fs = 44100;
	EdgeMix m = edgeMix(Type::BP, targetHz(5400, 2), fs);
	check(m.wet == 0 && m.dry == 0, "BP target beyond 0.45 Fs is faded out");
	EdgeMix l = edgeMix(Type::LP, 0.46f * fs, fs);
	check(l.wet == 0 && l.dry == 1, "LP target beyond 0.45 Fs becomes dry");
	EdgeMix mid = edgeMix(Type::BP, 0.425f * fs, fs);
	check(std::fabs(mid.wet - 0.5f) < 1e-4, "fade is linear from 0.40 to 0.45 Fs", mid.wet, 0.5);
	EdgeMix h = edgeMix(Type::HP, 5.f, fs), lp = edgeMix(Type::LP, 5.f, fs);
	check(h.dry == 1 && h.wet == 0 && lp.wet == 0 && lp.dry == 0, "below 10 Hz: HP passes dry, LP fades away");
	check(clampHz(30000, fs) == 0.45f * fs && clampHz(1, fs) == 10, "coefficient frequency is clamped to 10 Hz..0.45 Fs");
}

static void testStabilityAndCpu() {
	// Stage-6 preview: maximum resonance, the LFO at 500 Hz over 2 octaves, SHIFT CV swinging,
	// 10 s per rate. Finite and bounded; then silence must decay.
	for (float fs : {44100.f, 48000.f, 96000.f}) {
		Engine e;
		EngineParams p;
		p.vocoder = false; p.resonance = 1; p.lfoRate = 500; p.lfoAmount = 2; p.shift = 2;
		e.setParams(p);
		e.setSampleRate(fs);
		std::mt19937 rng(1);
		std::uniform_real_distribution<float> u(-1, 1);
		double peak = 0;
		bool finite = true;
		int n = (int)(10 * fs);
		auto t0 = std::chrono::steady_clock::now();
		for (int i = 0; i < n; i++) {
			EngineIn in;
			in.carrier = u(rng);
			in.shiftVolts = 5.f * (float)std::sin(i * 2 * kPi * 3 / fs);
			float y = e.process(in);
			finite &= std::isfinite(y);
			peak = std::max(peak, (double)std::fabs(y));
		}
		double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
		double tail = 0;
		for (int i = 0; i < (int)fs; i++) {
			float y = e.process(EngineIn{});
			if (i > fs / 2) tail = std::max(tail, (double)std::fabs(y));
		}
		char what[160];
		std::snprintf(what, sizeof what, "%g kHz, Q 18, audio-rate shift: finite, bounded, decays to silence (peak, tail)", fs / 1000);
		check(finite && peak < 100 && tail < 1e-6, what, peak, tail);
		std::printf("      cpu: %.2f%% of one core, worst case (all coefficients every sample)\n", 100 * secs / 10);
	}
}

int main() {
	testSvfMatchesSketch();
	testBandCentres();
	testLpHpTransfer();
	testLayoutAndShift();
	testFollowerAndHold();
	testWidebandTrigger();
	testAnalysisIgnoresShift();
	testModes();
	testEdges();
	testStabilityAndCpu();
	std::printf("\n%d/%d checks passed\n", checks - failures, checks);
	return failures ? 1 : 0;
}
