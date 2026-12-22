// FDAM DSP tests. Most cases are the "implementation verification checklist"
// of docs/DFAM-REFERENCE.md; the rest cover the oscillator's band-limiting,
// the FDAM sequencer, and a CPU benchmark.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Build: g++ -std=c++17 -O2 -Idsp/include tests/test_dsp.cpp -o build/test_dsp.exe -static
#include <fdam/sequencer.hpp>
#include <fdam/voice.hpp>

#include <chrono>
#include <cstring>
#include <filesystem>
#include <string>
#include <cmath>
#include <cstdio>
#include <functional>
#include <vector>

using namespace fdam;

static int failures = 0, checks = 0;
static void check(bool ok, const char* what, double a = NAN, double b = NAN) {
	checks++;
	if (!ok) failures++;
	if (std::isnan(a))
		std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
	else
		std::printf("%s  %s  (%.6g, %.6g)\n", ok ? "ok  " : "FAIL", what, a, b);
}

constexpr float SR = 48000.f;

// Renders `n` samples; `trigAt` lists the samples that carry a trigger.
static std::vector<VoiceOut> render(const VoiceParams& P, VoiceIn base, int n, std::vector<int> trigAt = {0},
                                    std::function<void(int, VoiceIn&)> per = nullptr) {
	Voice v;
	v.sampleRate = SR;
	std::vector<VoiceOut> out;
	out.reserve(n);
	size_t t = 0;
	for (int i = 0; i < n; i++) {
		VoiceIn in = base;
		in.trigger = t < trigAt.size() && trigAt[t] == i;
		if (in.trigger) t++;
		if (per) per(i, in);
		out.push_back(v.process(P, in));
	}
	return out;
}

static double maxDiff(const std::vector<VoiceOut>& a, const std::vector<VoiceOut>& b, float VoiceOut::*f) {
	double m = 0;
	for (size_t i = 0; i < a.size(); i++) m = std::fmax(m, std::fabs(a[i].*f - b[i].*f));
	return m;
}
static double rms(const std::vector<VoiceOut>& a, float VoiceOut::*f, size_t from = 0) {
	double s = 0;
	for (size_t i = from; i < a.size(); i++) s += double(a[i].*f) * (a[i].*f);
	return std::sqrt(s / double(a.size() - from));
}
// Frequency from upward zero crossings, interpolated.
static double freqOf(const std::vector<VoiceOut>& a, float VoiceOut::*f, size_t from) {
	double first = -1, last = -1;
	int n = 0;
	for (size_t i = from + 1; i < a.size(); i++) {
		float x0 = a[i - 1].*f, x1 = a[i].*f;
		if (x0 < 0 && x1 >= 0) {
			double t = double(i - 1) + x0 / (x0 - x1);
			if (first < 0) first = t;
			last = t;
			n++;
		}
	}
	return n > 1 ? (n - 1) * SR / (last - first) : 0;
}

static VoiceParams quiet() {
	VoiceParams P;
	P.vco1Level = 0.f;
	P.vco2Level = 0.f;
	P.noiseLevel = 0.f;
	return P;
}

static void checklist() {
	std::printf("-- DFAM reference checklist\n");
	const int N = 9600;

	{  // VCO1 inaudible, FM up: VCO2 must still change.
		VoiceParams P = quiet();
		auto a = render(P, {}, N);
		P.fmAmt = 0.5f;
		auto b = render(P, {}, N);
		check(maxDiff(a, b, &VoiceOut::vco2) > 0.5, "VCO1 level 0 + FM: VCO2 still modulated", maxDiff(a, b, &VoiceOut::vco2), 0.5);
	}
	{  // VCO1 silent, sync on: VCO2 locks to VCO1's period.
		VoiceParams P = quiet();
		P.vco1Freq = std::log2(480.f / kC4);  // 100-sample period
		P.vco2Freq = std::log2(1130.f / kC4);
		P.sync = true;
		auto a = render(P, {}, N);
		double err = 0;
		for (int i = 4800; i < 4800 + 2000; i++) err = std::fmax(err, std::fabs(a[i].vco2 - a[i + 100].vco2));
		check(err < 0.05, "hard sync: VCO2 repeats with VCO1's period", err, 0.05);
		P.sync = false;
		auto b = render(P, {}, N);
		double err2 = 0;
		for (int i = 4800; i < 4800 + 2000; i++) err2 = std::fmax(err2, std::fabs(b[i].vco2 - b[i + 100].vco2));
		check(err2 > 1.0, "without sync it does not", err2, 1.0);
	}
	{  // EG amounts centred: VCO decay changes nothing in the pitch path.
		VoiceParams P;
		P.vcoDecay = 0.1f;
		auto a = render(P, {}, N);
		P.vcoDecay = 0.9f;
		auto b = render(P, {}, N);
		check(maxDiff(a, b, &VoiceOut::vco1) < 1e-6 && maxDiff(a, b, &VoiceOut::vco2) < 1e-6,
		      "VCO EG amounts centred: VCO DECAY inaudible on the VCOs");
	}
	{  // VCF EG amount centred: VCF decay does not move the cutoff.
		VoiceParams P;
		P.vcfDecay = 0.1f;
		auto a = render(P, {}, N);
		P.vcfDecay = 0.9f;
		auto b = render(P, {}, N);
		check(maxDiff(a, b, &VoiceOut::vca) < 1e-6, "VCF EG amount centred: VCF DECAY inaudible");
	}
	{  // Seq pitch OFF: the VCOs ignore the step pitch.
		VoiceParams P;
		P.seqPitchMod = 1;
		VoiceIn in;
		in.stepPitch = 0.f;
		auto a = render(P, in, N);
		in.stepPitch = 2.f;
		auto b = render(P, in, N);
		check(maxDiff(a, b, &VoiceOut::vco1) < 1e-6 && maxDiff(a, b, &VoiceOut::vco2) < 1e-6, "SEQ PITCH MOD off: VCOs ignore step pitch");
		P.seqPitchMod = 2;
		auto c = render(P, in, N);
		in.stepPitch = 0.f;
		auto d = render(P, in, N);
		check(maxDiff(c, d, &VoiceOut::vco1) < 1e-6 && maxDiff(c, d, &VoiceOut::vco2) > 0.5, "SEQ PITCH MOD VCO 2: only VCO2 follows");
	}
	{  // Velocity 0: all three EGs stay at zero.
		VoiceParams P;
		VoiceIn in;
		in.velocity = 0.f;
		auto a = render(P, in, N);
		double m = 0;
		for (auto& o : a) m = std::fmax(m, std::fmax(o.vcaEg, std::fmax(o.vcfEg, o.vcoEg)));
		check(m == 0.0, "velocity 0 V: all EGs suppressed", m, 0);
		in.velocity = 5.f;
		auto b = render(P, in, N);
		double pk = 0;
		for (auto& o : b) pk = std::fmax(pk, o.vcaEg);
		check(std::fabs(pk - 8.0) < 0.01, "velocity 5 V: EG peak 8 V", pk, 8);
	}
	{  // EXT AUDIO replaces noise in the mixer (silent ext -> silent noise path).
		VoiceParams P = quiet();
		P.noiseLevel = 1.f;
		P.cutoff = 1.f;
		VoiceIn in;
		in.vcaCv = 8.f;
		auto a = render(P, in, N);
		in.extAudioPatched = true;
		in.extAudio = 0.f;
		auto b = render(P, in, N);
		check(rms(a, &VoiceOut::vca, 100) > 0.1 && rms(b, &VoiceOut::vca, 100) < 0.01, "EXT AUDIO patched (0 V): noise leaves the mix",
		      rms(a, &VoiceOut::vca, 100), rms(b, &VoiceOut::vca, 100));
	}
	{  // VCA CV adds to the EG, it does not replace it.
		VoiceParams P;
		VoiceIn in;
		in.vcaCv = 4.f;
		auto a = render(P, in, N, {});
		check(rms(a, &VoiceOut::vca, 100) > 0.1, "VCA CV opens the VCA without a trigger", rms(a, &VoiceOut::vca, 100), 0.1);
		auto b = render(P, in, N, {0});
		check(rms(b, &VoiceOut::vca, 100) > rms(a, &VoiceOut::vca, 100), "VCA CV + EG sum");
	}
	{  // 1 V/oct.
		VoiceParams P;
		P.vco1Freq = 0.f;
		auto a = render(P, {}, N, {});
		VoiceIn in;
		in.vco1Cv = 1.f;
		auto b = render(P, in, N, {});
		double fa = freqOf(a, &VoiceOut::vco1, 480), fb = freqOf(b, &VoiceOut::vco1, 480);
		check(std::fabs(fb / fa - 2.0) < 0.002, "VCO 1 CV +1 V doubles the frequency", fb / fa, 2.0);
		check(std::fabs(fa - kC4) < 0.5, "0 V = C4", fa, kC4);
	}
	{  // VCA attack fast vs slow.
		VoiceParams P;
		P.vcaDecay = 1.f;
		auto t90 = [&](bool slow) {
			P.vcaSlowAttack = slow;
			auto a = render(P, {}, N);
			for (int i = 0; i < N; i++)
				if (a[i].vcaEg >= 0.9f * 8.f) return i / SR;
			return 1.f;
		};
		float fast = t90(false), slow = t90(true);
		check(fast < 0.0015f && slow > 0.08f && slow < 0.11f, "VCA EG FAST ~1 ms, SLOW ~100 ms", fast, slow);
	}
	{  // Self-oscillation: LP, resonance max, mixer silent, VCA open.
		VoiceParams P = quiet();
		P.resonance = 1.f;
		P.cutoff = 0.5f;
		VoiceIn in;
		in.vcaCv = 8.f;
		auto a = render(P, in, 48000, {});
		check(rms(a, &VoiceOut::vca, 24000) > 0.3, "resonance max: the ladder self-oscillates", rms(a, &VoiceOut::vca, 24000), 0.3);
	}
}

static void oscillator() {
	std::printf("-- oscillator\n");
	// Band-limiting: a 4.7 kHz square at 48 kHz. Compare the energy that folds
	// back between harmonics (aliases) with a naive square.
	auto aliasRatio = [](bool blep, float shape) {
		const int n = 48000;
		const float f = 4700.f;
		std::vector<float> x(n);
		Osc o;
		o.shape = shape;
		float ph = 0;
		for (int i = 0; i < n; i++) {
			if (blep)
				x[i] = o.process(f / SR);
			else {
				x[i] = shape >= 3.f ? (ph < 0.5f ? 1.f : -1.f) : 1.f - 2.f * ph;
				ph += f / SR;
				if (ph >= 1) ph -= 1;
			}
		}
		auto mag = [&](double fr) {
			double re = 0, im = 0;
			for (int i = 0; i < n; i++) {
				double w = 0.5 - 0.5 * std::cos(2 * 3.141592653589793 * i / n);
				re += w * x[i] * std::cos(2 * 3.141592653589793 * fr * i / SR);
				im += w * x[i] * std::sin(2 * 3.141592653589793 * fr * i / SR);
			}
			return std::sqrt(re * re + im * im);
		};
		double fund = mag(f);
		double worst = 0;
		// Images of the harmonics fold to |k f mod SR|; probe those that are not harmonics.
		for (int k = 3; k <= 21; k++) {
			double a = std::fmod(k * f, SR);
			if (a > SR / 2) a = SR - a;
			bool harmonic = std::fabs(std::remainder(a, f)) < 1;
			if (!harmonic) worst = std::fmax(worst, mag(a));
		}
		return 20 * std::log10(worst / fund);
	};
	double naive = aliasRatio(false, 3.f), blep = aliasRatio(true, 3.f);
	check(blep < naive - 15, "polyBLEP square: aliases >15 dB below a naive square (dB rel. fundamental)", blep, naive);
	// The two-sample kernel gains less on the saw (its strongest aliases sit
	// near Nyquist, where a short kernel is weakest): 11 dB measured. More
	// needs oversampling or a longer kernel.
	naive = aliasRatio(false, 2.f);
	blep = aliasRatio(true, 2.f);
	check(blep < naive - 10, "polyBLEP saw: aliases >10 dB below a naive saw (dB rel. fundamental)", blep, naive);

	// Every shape, and the blends between them: bounded, no DC (the narrow
	// pulse included), finite.
	for (float sh : {0.f, 0.5f, 1.f, 1.5f, 2.f, 2.5f, 3.f, 3.5f, 4.f}) {
		Osc s;
		s.shape = sh;
		double sum = 0, peak = 0;
		bool fin = true;
		const int n = 48000;
		for (int i = 0; i < n; i++) {
			float y = s.process(440.f / SR);
			fin = fin && std::isfinite(y);
			sum += y;
			peak = std::fmax(peak, std::fabs(y));
		}
		char what[96];
		std::snprintf(what, sizeof what, "shape %.1f: finite, |peak| < 2, DC ~0", sh);
		check(fin && peak < 2.0 && std::fabs(sum / n) < 0.01, what, peak, sum / n);
	}
	// Models: bounded, DC-free and finite over their whole SHAPE range, also
	// through zero; phase distortion at 0 is the classic sine.
	for (int model : {int(Osc::PhaseDistortion), int(Osc::Wavefold), int(Osc::Wavetable)}) {
		for (float sh : {0.f, 1.f, 2.f, 3.f, 4.f}) {
			Osc s;
			s.model = model;
			s.shape = sh;
			double sum = 0, peak = 0;
			bool fin = true;
			const int n = 48000;
			for (int i = 0; i < n; i++) {
				float y = s.process(i < n / 2 ? 440.f / SR : -440.f / SR);
				fin = fin && std::isfinite(y);
				sum += y;
				peak = std::fmax(peak, std::fabs(y));
			}
			char what[96];
			std::snprintf(what, sizeof what, "%s shape %.0f: finite, |peak| <= 1, DC ~0",
			              model == Osc::PhaseDistortion ? "phase distortion" : model == Osc::Wavefold ? "wavefold" : "wavetable", sh);
			check(fin && peak <= 1.0001 && std::fabs(sum / n) < 0.01, what, peak, sum / n);
		}
	}
	{
		Osc a, b;
		a.shape = 0.f;  // classic sine
		b.model = Osc::PhaseDistortion;
		b.shape = 0.f;
		double d = 0;
		for (int i = 0; i < 4800; i++) d = std::fmax(d, std::fabs(a.process(0.01f) - b.process(0.01f)));
		check(d < 1e-4, "phase distortion at SHAPE 0 = the classic sine", d, 1e-4);
		Osc w;
		w.model = Osc::Wavetable;
		w.shape = 0.f;
		Osc c;
		c.shape = 0.f;
		double dw = 0;
		for (int i = 0; i < 4800; i++) dw = std::fmax(dw, std::fabs(c.process(0.01f) - w.process(0.01f)));
		check(dw < 1e-3, "wavetable frame 1 (SHAPE 0) = the sine", dw, 1e-3);
	}
	{  // Wavetable sweep 200 Hz -> 12 kHz: the mip blend leaves no level jumps. 40 ms windows
		// hold 8+ whole cycles (shorter ones measure where the cycle is cut, not the level).
		Osc w;
		w.model = Osc::Wavetable;
		w.shape = 4.f * 2.f / 7.f;  // the saw frame
		const int n = 96000, win = 1920;
		double prev = -1, worst = 1;
		for (int b = 0; b < n / win; b++) {
			double e = 0;
			for (int i = 0; i < win; i++) {
				const double t = double(b * win + i) / n;
				const float y = w.process(float(200.0 * std::pow(60.0, t) / SR));
				e += double(y) * y;
			}
			const double r = std::sqrt(e / win);
			if (prev > 0) worst = std::fmax(worst, std::fmax(r / prev, prev / r));
			prev = r;
		}
		check(worst < 1.15, "wavetable sweep: RMS changes < 15 % between 40 ms windows", worst, 1.15);
	}
	{  // Folding adds harmonics: the spectral spread grows with SHAPE.
		auto oddEnergy = [](float sh) {
			Osc s;
			s.model = Osc::Wavefold;
			s.shape = sh;
			double hi = 0, all = 0;
			std::vector<float> x(4800);
			for (auto& v : x) v = s.process(100.f / SR);
			// Energy above the fundamental: total minus the fundamental's projection.
			double re = 0, im = 0;
			for (size_t i = 0; i < x.size(); i++) {
				re += x[i] * std::cos(2 * 3.141592653589793 * 100.0 * i / SR);
				im += x[i] * std::sin(2 * 3.141592653589793 * 100.0 * i / SR);
				all += double(x[i]) * x[i];
			}
			const double fund = 2 * (re * re + im * im) / x.size();
			hi = all - fund;
			return hi / all;
		};
		const double low = oddEnergy(0.5f), high = oddEnergy(4.f);
		check(high > low + 0.3, "wavefold: more SHAPE, more harmonic energy (share above the fundamental)", low, high);
	}
	{  // Sync with a phase-distortion slave: still locked.
		VoiceParams P = quiet();
		P.vco1Freq = std::log2(480.f / kC4);
		P.vco2Freq = std::log2(1130.f / kC4);
		P.vco2Model = Osc::PhaseDistortion;
		P.vco2Shape = 3.f;
		P.sync = true;
		auto a = render(P, {}, 9600);
		double err = 0;
		for (int i = 4800; i < 6800; i++) err = std::fmax(err, std::fabs(a[i].vco2 - a[i + 100].vco2));
		check(err < 0.05, "hard sync with a phase-distortion slave: locked", err, 0.05);
	}
	{  // SHAPE CV: +5 V moves the shape by a full 4 marks.
		VoiceParams P = quiet();
		P.vco1Shape = 0.f;  // sine
		VoiceIn in;
		auto a = render(P, in, 4800, {});
		in.vco1ShapeCv = 3.75f;  // -> shape 3, square
		auto b = render(P, in, 4800, {});
		double pa = 0, pb = 0;
		int nearFull = 0;
		for (int i = 480; i < 4800; i++) {
			pa = std::fmax(pa, std::fabs(a[i].vco1));
			pb = std::fmax(pb, std::fabs(b[i].vco1));
			if (std::fabs(b[i].vco1) > 4.9f) nearFull++;
		}
		check(nearFull > 3000, "SHAPE CV 3.75 V turns the sine into a square (samples at full level)", nearFull, 3000);
	}
	{  // Sine is pure: 2nd and 3rd harmonics far down.
		Osc s;
		s.shape = 0.f;
		const int n = 48000;
		std::vector<float> x(n);
		for (int i = 0; i < n; i++) x[i] = s.process(1000.f / SR);
		auto mag = [&](double fr) {
			double re = 0, im = 0;
			for (int i = 0; i < n; i++) {
				double w = 0.5 - 0.5 * std::cos(2 * 3.141592653589793 * i / n);
				re += w * x[i] * std::cos(2 * 3.141592653589793 * fr * i / SR);
				im += w * x[i] * std::sin(2 * 3.141592653589793 * fr * i / SR);
			}
			return std::sqrt(re * re + im * im);
		};
		double h2 = 20 * std::log10(mag(2000) / mag(1000)), h3 = 20 * std::log10(mag(3000) / mag(1000));
		check(h2 < -80 && h3 < -80, "shape 0 is a pure sine (2nd, 3rd harmonic dB)", h2, h3);
	}
	{  // Sync with a saw: still locked to the master's period.
		VoiceParams P = quiet();
		P.vco1Freq = std::log2(480.f / kC4);
		P.vco2Freq = std::log2(1130.f / kC4);
		P.vco2Shape = 2.f;
		P.sync = true;
		auto a = render(P, {}, 9600);
		double err = 0;
		for (int i = 4800; i < 6800; i++) err = std::fmax(err, std::fabs(a[i].vco2 - a[i + 100].vco2));
		check(err < 0.05, "hard sync with a saw slave: locked", err, 0.05);
	}

	// Through-zero: negative increments run the phase backwards and stay finite.
	Osc o;
	bool finite = true;
	float lo = 0, hi = 0;
	for (int i = 0; i < 48000; i++) {
		float inc = 0.02f * std::sin(i * 0.001f);
		float y = o.process(inc);
		finite = finite && std::isfinite(y);
		lo = std::fmin(lo, y);
		hi = std::fmax(hi, y);
	}
	check(finite && lo > -1.3f && hi < 1.3f, "through-zero triangle: finite and bounded", lo, hi);
}


// Radix-2 FFT magnitude^2 of a real signal (n a power of two), Hann-windowed.
static std::vector<double> powerSpectrum(const std::vector<float>& x) {
	const size_t n = x.size();
	std::vector<double> re(n), im(n, 0.0);
	for (size_t i = 0; i < n; i++) re[i] = x[i] * (0.5 - 0.5 * std::cos(2 * 3.141592653589793 * i / n));
	for (size_t i = 1, j = 0; i < n; i++) {
		size_t bit = n >> 1;
		for (; j & bit; bit >>= 1) j ^= bit;
		j ^= bit;
		if (i < j) {
			std::swap(re[i], re[j]);
			std::swap(im[i], im[j]);
		}
	}
	for (size_t len = 2; len <= n; len <<= 1) {
		const double a = -2 * 3.141592653589793 / len;
		for (size_t i = 0; i < n; i += len)
			for (size_t k = 0; k < len / 2; k++) {
				const double wr = std::cos(a * k), wi = std::sin(a * k);
				const double ur = re[i + k], ui = im[i + k];
				const double vr = re[i + k + len / 2] * wr - im[i + k + len / 2] * wi;
				const double vi = re[i + k + len / 2] * wi + im[i + k + len / 2] * wr;
				re[i + k] = ur + vr;
				im[i + k] = ui + vi;
				re[i + k + len / 2] = ur - vr;
				im[i + k + len / 2] = ui - vi;
			}
	}
	std::vector<double> p(n / 2);
	for (size_t i = 0; i < n / 2; i++) p[i] = re[i] * re[i] + im[i] * im[i];
	return p;
}

// Share of energy (dB) below 16 kHz that is not on a harmonic of `binF` (the fundamental's bin).
// Above 16 kHz the decimators' transition band folds some content back: inaudible, not counted.
static double inharmonicDb(const std::vector<float>& x, int binF) {
	auto p = powerSpectrum(x);
	double harm = 0, other = 0;
	const size_t top = size_t(16000.0 / (48000.0 / (2.0 * p.size())));
	for (size_t b = 1; b < top && b < p.size(); b++) {
		const int r = int(b % binF);
		const bool onHarmonic = r <= 3 || r >= binF - 3;
		(onHarmonic ? harm : other) += p[b];
	}
	return 10 * std::log10(other / (harm + other));
}

// Writes a WAV: float32 or int16, `channels` (the same signal in each), an
// optional Serum clm chunk.
static void writeWav(const std::string& path, const std::vector<float>& x, bool float32, int channels, int clm) {
	std::vector<uint8_t> d;
	auto put = [&](const void* p, size_t n) { d.insert(d.end(), (const uint8_t*)p, (const uint8_t*)p + n); };
	auto u32 = [&](uint32_t v) { put(&v, 4); };
	auto u16 = [&](uint16_t v) { put(&v, 2); };
	const int bps = float32 ? 4 : 2;
	put("RIFF", 4);
	u32(0);
	put("WAVE", 4);
	put("fmt ", 4);
	u32(16);
	u16(float32 ? 3 : 1);
	u16(uint16_t(channels));
	u32(48000);
	u32(48000u * channels * bps);
	u16(uint16_t(channels * bps));
	u16(uint16_t(bps * 8));
	if (clm) {
		std::string s = "<!>" + std::to_string(clm) + " 00000000";
		while (s.size() % 2) s += ' ';
		put("clm ", 4);
		u32(uint32_t(s.size()));
		put(s.data(), s.size());
	}
	put("data", 4);
	u32(uint32_t(x.size() * channels * bps));
	for (float v : x)
		for (int c = 0; c < channels; c++) {
			if (float32) put(&v, 4);
			else u16(uint16_t(int16_t(std::lround(std::fmax(-1.f, std::fmin(1.f, v)) * 32767.f))));
		}
	const uint32_t riff = uint32_t(d.size() - 8);
	std::memcpy(&d[4], &riff, 4);
	std::FILE* f = std::fopen(path.c_str(), "wb");
	std::fwrite(d.data(), 1, d.size(), f);
	std::fclose(f);
}

static void userTables() {
	std::printf("-- user wavetables\n");
	const double pi2 = 2 * 3.141592653589793;
	// A Serum-style table: float32, clm 2048, 4 frames (sine, saw, square, sine x 3).
	std::vector<float> t;
	for (int f = 0; f < 4; f++)
		for (int n = 0; n < 2048; n++) {
			const double ph = double(n) / 2048;
			float v = f == 0 ? float(std::sin(pi2 * ph)) : f == 1 ? float(1 - 2 * ph) : f == 2 ? (ph < 0.5 ? 0.8f : -0.8f) : float(std::sin(3 * pi2 * ph));
			t.push_back(v);
		}
	writeWav("build/t_serum.wav", t, true, 1, 2048);
	std::string err;
	auto b = WavetableBank::fromWav("build/t_serum.wav", &err);
	check(b && b->frames() == 4, "Serum-style float32 table (clm 2048): 4 frames", b ? b->frames() : -1, 4);
	if (b) {
		// Frame 1 is a sine of amplitude 1 against the table's global peak: it
		// should come back as a sine (shape), whatever the gain.
		double maxDev = 0, peak = 0;
		for (int n = 0; n < 2048; n++) peak = std::fmax(peak, std::fabs(b->sample(0, 0, n / 2048.f)));
		for (int n = 0; n < 2048; n++)
			maxDev = std::fmax(maxDev, std::fabs(b->sample(0, 0, n / 2048.f) / peak - std::sin(pi2 * n / 2048.0)));
		check(maxDev < 1e-3, "loaded sine frame is a sine", maxDev, 1e-3);
		// The saw frame, played at 3 kHz without oversampling: band-limited.
		Osc o;
		o.model = Osc::Wavetable;
		o.table = b.get();
		o.shape = 4.f * 1.f / 3.f;  // frame 2 of 4
		std::vector<float> x;
		for (int i = 0; i < 8192 + 1024; i++) {
			const float y = o.process((513.f * 48000.f / 8192.f) / SR);
			if (i >= 1024) x.push_back(y);
		}
		const double alias = inharmonicDb(x, 513);
		check(alias < -60, "loaded saw frame at 3 kHz: alias-free without oversampling", alias, -60);
	}
	// 16-bit PCM stereo, no clm, length a multiple of 2048: 2 frames.
	std::vector<float> t2(t.begin(), t.begin() + 4096);
	writeWav("build/t_pcm16.wav", t2, false, 2, 0);
	auto b2 = WavetableBank::fromWav("build/t_pcm16.wav", &err);
	check(b2 && b2->frames() == 2, "16-bit stereo table without clm: 2 frames", b2 ? b2->frames() : -1, 2);
	// A single cycle of 337 samples (a C2-ish single-cycle file): 1 frame, still a sine.
	std::vector<float> t3(337);
	for (int n = 0; n < 337; n++) t3[n] = float(std::sin(pi2 * n / 337.0));
	writeWav("build/t_single.wav", t3, false, 1, 0);
	auto b3 = WavetableBank::fromWav("build/t_single.wav", &err);
	double dev = 1;
	if (b3) {
		double peak = 0;
		dev = 0;
		for (int n = 0; n < 2048; n++) peak = std::fmax(peak, std::fabs(b3->sample(0, 0, n / 2048.f)));
		for (int n = 0; n < 2048; n++) dev = std::fmax(dev, std::fabs(b3->sample(0, 0, n / 2048.f) / peak - std::sin(pi2 * n / 2048.0)));
	}
	check(b3 && b3->frames() == 1 && dev < 0.01, "337-sample single cycle: 1 frame, resampled to a clean sine", b3 ? b3->frames() : -1, dev);
	// Long tables are thinned to 64 frames; broken files fail cleanly.
	std::vector<float> t4(2048 * 200);
	for (size_t n = 0; n < t4.size(); n++) t4[n] = float(std::sin(pi2 * double(n % 2048) / 2048.0));
	writeWav("build/t_long.wav", t4, true, 1, 2048);
	auto b4 = WavetableBank::fromWav("build/t_long.wav", &err);
	check(b4 && b4->frames() == WavetableBank::kMaxFrames, "200-frame table thinned to 64 frames", b4 ? b4->frames() : -1, 64);
	std::FILE* junk = std::fopen("build/t_junk.wav", "wb");
	std::fputs("not a wav", junk);
	std::fclose(junk);
	err.clear();
	auto b5 = WavetableBank::fromWav("build/t_junk.wav", &err);
	check(!b5 && !err.empty(), "a non-WAV file is refused with a reason");
	{  // A UTF-8 path with non-ASCII characters (Rack hands over UTF-8).
		const std::string utf8 = "build/\xC3\xBCmlaut tabl\xC3\xA9 \xE2\x99\xAB.wav";  // ümlaut tablé ♫
		std::error_code ec;
		std::filesystem::copy_file(std::filesystem::u8path("build/t_serum.wav"), std::filesystem::u8path(utf8),
		                           std::filesystem::copy_options::overwrite_existing, ec);
		auto bu = WavetableBank::fromWav(utf8, &err);
		check(!ec && bu && bu->frames() == 4, "a table at a non-ASCII UTF-8 path loads");
		std::filesystem::remove(std::filesystem::u8path(utf8), ec);
	}
	// The cache hands out one bank per path.
	auto c1 = loadWavetable("build/t_serum.wav"), c2 = loadWavetable("build/t_serum.wav");
	check(c1 && c1 == c2, "same path, same shared bank");
}

static void oversampling() {
	std::printf("-- oversampling\n");
	{  // Decimator: passband flat, stopband deep.
		auto run = [](int factor, double fIn, double srIn) {
			Decimator d;
			d.factor = factor;
			double sumSq = 0; int cnt = 0;
			float buf[4];
			for (int i = 0; i < 48000; i++) {
				for (int k = 0; k < factor; k++) {
					const double t = double(i * factor + k) / srIn;
					buf[k] = float(std::sin(2 * 3.141592653589793 * fIn * t));
				}
				const float y = d.process(buf);
				if (i > 4800) { sumSq += double(y) * y; cnt++; }
			}
			return 20 * std::log10(std::sqrt(2.0 * sumSq / cnt));  // RMS of a unit sine is 1/sqrt 2
		};
		const double pass2 = run(2, 1000, 96000), pass4 = run(4, 1000, 192000);
		check(std::fabs(pass2) < 0.05 && std::fabs(pass4) < 0.05, "decimator passband: 1 kHz within 0.05 dB (2x, 4x)", pass2, pass4);
		const double pass2hi = run(2, 16000, 96000);
		check(std::fabs(pass2hi) < 0.5, "decimator passband: 16 kHz within 0.5 dB (2x)", pass2hi, 0.5);
		// 33 kHz at 96 kHz would fold onto 15 kHz at 48 kHz.
		const double stop2 = run(2, 33000, 96000), stop4 = run(4, 33000, 192000);
		check(stop2 < -70 && stop4 < -70, "decimator stopband: 33 kHz below -70 dB (2x, 4x)", stop2, stop4);
	}
	// The voice: VCO1 alone at 513 bins of an 8192-point FFT (3005.9 Hz): bin-exact, and its
	// period is not a whole number of samples, so aliases land between the harmonics.
	auto vco1Spectrum = [](int model, float shape, int os) {
		VoiceParams P;
		P.vco1Model = model;
		P.vco1Shape = shape;
		P.vco1Freq = std::log2((513.f * 48000.f / 8192.f) / kC4);
		P.oversample = os;
		Voice v;
		v.sampleRate = SR;
		std::vector<float> x;
		for (int i = 0; i < 8192 + 2048; i++) {
			const float y = v.process(P, {}).vco1;
			if (i >= 2048) x.push_back(y);
		}
		return inharmonicDb(x, 513);
	};
	{
		const double f1 = vco1Spectrum(Osc::Wavefold, 4.f, 1), f2 = vco1Spectrum(Osc::Wavefold, 4.f, 2),
		             f4 = vco1Spectrum(Osc::Wavefold, 4.f, 4);
		std::printf("     wavefold max at 3 kHz, energy off the harmonics: 1x %.1f dB, 2x %.1f dB, 4x %.1f dB\n", f1, f2, f4);
		check(f4 < f1 - 20, "4x cuts wavefold aliasing by > 20 dB", f1, f4);
		check(f2 < f1 - 10, "2x cuts wavefold aliasing by > 10 dB", f1, f2);
		const double wt = vco1Spectrum(Osc::Wavetable, 4.f * 2.f / 7.f, 1);
		std::printf("     wavetable saw frame at 3 kHz, no oversampling: %.1f dB\n", wt);
		check(wt < -60, "wavetable saw frame alias-free without oversampling (< -60 dB)", wt, -60);
		const double s1 = vco1Spectrum(Osc::Classic, 2.f, 1), s4 = vco1Spectrum(Osc::Classic, 2.f, 4);
		std::printf("     saw at 3 kHz: 1x %.1f dB, 4x %.1f dB\n", s1, s4);
		check(s4 < s1 - 10, "4x cuts saw aliasing by > 10 dB", s1, s4);
	}
	{  // Oversampling does not change the pitch or the level.
		VoiceParams P;
		P.vco1Freq = 0.f;
		VoiceParams P4 = P;
		P4.oversample = 4;
		auto a = render(P, {}, 9600, {}), b = render(P4, {}, 9600, {});
		const double fa = freqOf(a, &VoiceOut::vco1, 960), fb = freqOf(b, &VoiceOut::vco1, 960);
		double pa = 0, pb = 0;
		for (int i = 960; i < 9600; i++) {
			pa = std::fmax(pa, std::fabs(a[i].vco1));
			pb = std::fmax(pb, std::fabs(b[i].vco1));
		}
		check(std::fabs(fb - fa) < 0.05 && std::fabs(pb / pa - 1.0) < 0.02, "4x: same pitch and level as 1x", fb - fa, pb / pa);
	}
}

static void interactionsAndAbuse() {
	std::printf("-- interactions and ABUSE\n");
	const char* modeNames[] = {"linear FM", "phase mod", "ring mod", "crossfold", "shape mod", "feedback FM"};
	for (int mode = 0; mode < VoiceParams::kInteractions; mode++) {
		VoiceParams P = quiet();
		P.interaction = mode;
		P.vco2Shape = 1.f;
		auto base = render(P, {}, 9600, {});
		P.fmAmt = 0.f;
		auto zero = render(P, {}, 9600, {});
		P.fmAmt = 1.f;
		auto full = render(P, {}, 9600, {});
		double peak = 0;
		bool finite = true;
		for (auto& o : full) {
			finite = finite && std::isfinite(o.vco2);
			peak = std::fmax(peak, std::fabs(o.vco2));
		}
		char w[96];
		std::snprintf(w, sizeof w, "%s: depth 0 = no modulation; full depth changes VCO2, finite, bounded", modeNames[mode]);
		check(maxDiff(base, zero, &VoiceOut::vco2) < 1e-6 && maxDiff(zero, full, &VoiceOut::vco2) > 0.5 && finite && peak < 10.0, w,
		      maxDiff(zero, full, &VoiceOut::vco2), peak);
	}
	{  // Ring mod at full depth is VCO1 x VCO2.
		VoiceParams P = quiet();
		P.interaction = VoiceParams::RingMod;
		auto raw = render(P, {}, 4800, {});
		P.fmAmt = 1.f;
		auto ring = render(P, {}, 4800, {});
		double err = 0;
		for (int i = 0; i < 4800; i++) err = std::fmax(err, std::fabs(ring[i].vco2 / 5.f - (raw[i].vco1 / 5.f) * (raw[i].vco2 / 5.f)));
		check(err < 1e-5, "ring mod, full depth: VCO2 out = VCO1 x VCO2", err, 1e-5);
	}
	const char* algoNames[] = {"fold", "rectify", "decimate", "crush", "comb", "slew"};
	{  // ABUSE off is bit-exact; every algorithm at full stays finite, bounded, DC-free.
		VoiceParams P;
		P.cutoff = 0.8f;
		VoiceIn in;
		in.vcaCv = 6.f;
		auto clean = render(P, in, 9600, {});
		P.abuseAlgo = Abuse::Comb;
		auto off = render(P, in, 9600, {});
		check(maxDiff(clean, off, &VoiceOut::vca) == 0.0, "ABUSE amount 0: bit-exact bypass");
		for (int algo = 0; algo < Abuse::kAlgos; algo++)
			for (bool post : {false, true}) {
				P.abuseAlgo = algo;
				P.abuseAmt = 1.f;
				P.abusePost = post;
				auto a = render(P, in, 48000, {});
				double peak = 0, sum = 0, diff = maxDiff(clean, a, &VoiceOut::vca);
				bool finite = true;
				for (size_t i = 4800; i < a.size(); i++) {
					finite = finite && std::isfinite(a[i].vca);
					peak = std::fmax(peak, std::fabs(a[i].vca));
					sum += a[i].vca;
				}
				const double dc = sum / double(a.size() - 4800);
				char w[96];
				std::snprintf(w, sizeof w, "ABUSE %s %s: changes the sound, finite, |peak| <= 5.5, DC < 0.1 V", algoNames[algo],
				              post ? "post" : "pre");
				check(finite && diff > 0.05 && peak <= 5.51 && std::fabs(dc) < 0.1, w, diff, dc);
			}
	}
	{  // Comb: 5 ms delay (character sqrt(4.7/19.7)) on noise resonates at 200 Hz.
		VoiceParams P = quiet();
		P.noiseLevel = 0.5f;
		P.cutoff = 1.f;
		P.abuseAlgo = Abuse::Comb;
		P.abuseAmt = 1.f;
		P.abuseChar = std::sqrt((5.f - 0.3f) / 19.7f);
		VoiceIn in;
		in.vcaCv = 8.f;
		auto a = render(P, in, 8192 + 4800, {});
		std::vector<float> x;
		for (size_t i = 4800; i < a.size(); i++) x.push_back(a[i].vca);
		auto p = powerSpectrum(x);
		const double binHz = 48000.0 / 8192.0;
		size_t best = 1;
		for (size_t b = size_t(100 / binHz); b < size_t(400 / binHz); b++)
			if (p[b] > p[best] || best < size_t(100 / binHz)) best = b;
		check(std::fabs(best * binHz - 200.0) < 8.0, "comb 5 ms on noise: strongest peak at 200 Hz", best * binHz, 200);
	}
}

static void sampleRates() {
	std::printf("-- sample rates\n");
	for (float sr : {44100.f, 96000.f, 192000.f}) {
		// Pitch: VCO 1 at 0 V is C4 at every rate.
		Voice v;
		v.sampleRate = sr;
		VoiceParams P;
		P.vco1Freq = 0.f;
		P.vco1Shape = 0.f;
		const int n = int(sr * 0.5f);
		double first = -1, last = -1;
		int crossings = 0;
		float prev = 0;
		for (int i = 0; i < n; i++) {
			const float y = v.process(P, {}).vco1;
			if (i > n / 10 && prev < 0 && y >= 0) {
				const double t = (i - 1) + prev / (prev - y);
				if (first < 0) first = t;
				last = t;
				crossings++;
			}
			prev = y;
		}
		const double f = (crossings - 1) * sr / (last - first);
		char w[96];
		std::snprintf(w, sizeof w, "%.1f kHz: 0 V = C4", sr / 1000.f);
		check(std::fabs(f - kC4) < 0.5, w, f, kC4);
		// Everything at once, 4x oversampled: finite, bounded, and what it costs.
		Voice x;
		x.sampleRate = sr;
		VoiceParams Q;
		Q.oversample = 4;
		Q.fmAmt = 0.6f;
		Q.interaction = VoiceParams::PhaseMod;
		Q.vco2Model = Osc::Wavetable;
		Q.vco2Shape = 2.f;
		Q.abuseAmt = 0.7f;
		Q.abuseAlgo = Abuse::Comb;
		Q.resonance = 0.8f;
		Q.noiseLevel = 0.3f;
		double peak = 0;
		bool finite = true;
		const auto t0 = std::chrono::steady_clock::now();
		const int m = int(sr * 2);
		for (int i = 0; i < m; i++) {
			VoiceIn in;
			in.trigger = i % int(sr / 8) == 0;
			const float y = x.process(Q, in).vca;
			finite = finite && std::isfinite(y);
			peak = std::fmax(peak, std::fabs(y));
		}
		const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
		std::snprintf(w, sizeof w, "%.1f kHz, 4x, all features: finite, bounded", sr / 1000.f);
		check(finite && peak <= 5.51, w, peak, 5.5);
		std::printf("     %.1f kHz, 4x, all features: %.2f %% of one core\n", sr / 1000.f, secs / 2.0 * 100.0);
	}
}

static void sequencer() {
	std::printf("-- sequencer\n");
	Sequencer s;
	for (int i = 0; i < kSteps; i++) s.steps[i].pitch = float(i);
	s.reset();
	auto o = s.process(true, false, true, 0);
	check(o.step == 0 && o.trigger, "reset + clock together: step 1 fires");
	o = s.process(true, false, true, 0);
	check(o.step == 1, "next clock: step 2");
	s.length = 4;
	s.reset();
	int seen[8];
	for (int i = 0; i < 8; i++) seen[i] = s.process(true, false, true, 0).step;
	check(seen[0] == 0 && seen[3] == 3 && seen[4] == 0 && seen[7] == 3, "length 4 wraps");
	s.direction = Direction::Pendulum;
	s.reset();
	int pend[8];
	for (int i = 0; i < 8; i++) pend[i] = s.process(true, false, true, 0).step;
	check(pend[3] == 3 && pend[4] == 2 && pend[6] == 0 && pend[7] == 1, "pendulum turns at both ends");
	s.direction = Direction::Forward;
	s.length = 16;
	s.steps[0].gate = false;
	s.reset();
	o = s.process(true, false, true, 0);
	check(!o.trigger && o.step == 0, "gate off: no trigger");
	s.steps[0].gate = true;
	int before = s.counter;
	o = s.process(true, false, false, 0);
	check(s.counter == before && !o.trigger, "stopped: clock ignored");
	o = s.process(false, true, false, 0);
	check(o.trigger && o.step == before, "TRIGGER fires without advancing");
	s.mode = AddressMode::Direct;
	o = s.process(false, false, true, 5.f);
	check(o.step == 8 && o.pitch == 8.f, "direct: 5 V selects step 9 of 16");
	s.mode = AddressMode::Interpolated;
	o = s.process(false, false, true, 10.f * 2.5f / 15.f);
	check(std::fabs(o.pitch - 2.5f) < 1e-4, "interpolated: pitch blends between neighbours", o.pitch, 2.5);
	s.mode = AddressMode::Offset;
	s.reset();
	s.process(true, false, true, 0);  // counter 0
	o = s.process(false, false, true, 10.f * 3.f / 16.f + 0.01f);
	check(o.step == 3, "offset: counter 0 + 3 steps of CV = step 4", o.step, 3);

	// Probability and ratchets, with a clock every 600 samples.
	auto runBars = [](Sequencer& q, int clocks) {
		std::vector<long> hits;
		long t = 0;
		q.reset();
		for (int c = 0; c < clocks; c++)
			for (int i = 0; i < 600; i++, t++)
				if (q.process(i == 0, false, true, 0).trigger) hits.push_back(t);
		return hits;
	};
	{
		Sequencer q;
		q.length = 1;
		q.steps[0].probability = 0.f;
		check(runBars(q, 1000).empty(), "probability 0: never fires");
		q.steps[0].probability = 1.f;
		check(runBars(q, 1000).size() == 1000, "probability 1: always fires");
		q.steps[0].probability = 0.5f;
		const size_t n = runBars(q, 4000).size();
		check(n > 1800 && n < 2200, "probability 0.5: about half (of 4000)", double(n), 2000);
		// The TRIGGER button ignores probability.
		q.steps[0].probability = 0.f;
		check(q.process(false, true, false, 0).trigger, "TRIGGER fires even at probability 0");
	}
	{
		Sequencer q;
		q.length = 1;
		q.steps[0].ratchet = 3;
		auto hits = runBars(q, 4);
		// First clock: no period yet, a single hit. From then on 3 per step, 200 samples apart.
		bool ok = hits.size() == 1 + 3 * 3;
		for (int c = 1; c < 4 && ok; c++)
			for (int k = 0; k < 3; k++) ok = ok && hits[size_t(1 + (c - 1) * 3 + k)] == long(c * 600 + k * 200);
		check(ok, "ratchet 3 at a 600-sample clock: hits at +0, +200, +400", double(hits.size()), 10);
		q.steps[0].ratchet = 4;
		q.steps[0].probability = 0.f;
		check(runBars(q, 8).empty(), "a dropped step drops its ratchets");
	}
	{  // A new step cancels the ratchets left over from the last one.
		Sequencer q;
		q.length = 2;
		q.steps[0].ratchet = 4;
		q.steps[1].gate = false;
		std::vector<long> hits;
		q.reset();
		long t = 0;
		const int periods[] = {800, 800, 100};  // the third step comes early
		for (int p : periods)
			for (int i = 0; i < p; i++, t++)
				if (q.process(i == 0, false, true, 0).trigger) hits.push_back(t);
		// t=0 step 1 (no period yet: 1 hit), t=800 step 2 (gate off), t=1600 step 1 again:
		// 4 hits planned 200 apart, but the run ends 100 samples later: only the first.
		check(hits.size() == 2 && hits[1] == 1600, "ratchets stop when the step ends", double(hits.size()), 2);
	}

	{  // Issue #4, verbatim: RUN stopped while the clock keeps running.
		// length 1, ratchet 4, clock every 4800 samples, running false for
		// n in [9600, 24000), 33600 samples total.
		Sequencer q;
		q.length = 1;
		q.steps[0].ratchet = 4;
		std::vector<long> hits;
		long periodAfterResume = -1;
		q.reset();
		for (long n = 0; n < 33600; n++) {
			if (q.process(n % 4800 == 0, false, n < 9600 || n >= 24000, 0).trigger)
				hits.push_back(n);
			if (n == 24000) periodAfterResume = q.clockPeriod();
		}
		// t=0: no period yet, 1 hit; t=4800: 4 hits 1200 apart.
		// [9600, 24000): stopped, no hits. The first resumed step at t=24000
		// must use the measured 4800 period, not the 19200-sample pause, and
		// the following step recovers: 4 hits 1200 apart each.
		const long expected[] = {0, 4800, 6000, 7200, 8400,
		                         24000, 25200, 26400, 27600,
		                         28800, 30000, 31200, 32400};
		bool ok = hits.size() == sizeof expected / sizeof *expected;
		for (size_t i = 0; i < sizeof expected / sizeof *expected && ok; i++)
			ok = hits[i] == expected[i];
		check(ok, "issue #4: first resumed step fires 4 ratchets at the measured period", double(hits.size()),
		      double(sizeof expected / sizeof *expected));
		check(periodAfterResume == 4800, "issue #4: clockPeriod() after the first resumed edge", double(periodAfterResume),
		      4800.0);
	}
	{  // Stopping cancels outstanding repeats, and the resumed step is spaced
		// by the period measured before the stop (ratchet 4 at a 600 clock).
		Sequencer q;
		q.length = 1;
		q.steps[0].ratchet = 4;
		std::vector<long> hits;
		q.reset();
		// t=0: no period yet, 1 hit. t=600: 4 hits planned 150 apart; stop at
		// t=700, before the second repeat at t=750, so no further hits, and
		// stay stopped through the t=1200 clock. Resume at t=1800: the
		// resumed step must fire 4 hits 150 apart, from the period measured
		// before the stop, not the 1200-sample gap since the last running edge.
		for (long n = 0; n < 2400; n++) {
			if (q.process(n % 600 == 0, false, n < 700 || n >= 1800, 0).trigger)
				hits.push_back(n);
		}
		const long expected[] = {0, 600, 1800, 1950, 2100, 2250};
		bool ok = hits.size() == sizeof expected / sizeof *expected;
		for (size_t i = 0; i < sizeof expected / sizeof *expected && ok; i++)
			ok = hits[i] == expected[i];
		check(ok, "stopping cancels outstanding repeats, resumed step spaced 150", double(hits.size()),
		      double(sizeof expected / sizeof *expected));
	}
	{  // The clock itself stops: a gap longer than twice the period is a pause,
		// not a new tempo. The first edge back keeps the 600-sample period, so
		// its ratchets use 600/4 = 150 spacing; the next edge re-measures 600.
		Sequencer q;
		q.length = 1;
		q.steps[0].ratchet = 4;
		std::vector<long> hits;
		long periodAfterGap = -1, periodNextEdge = -1;
		q.reset();
		// Clock at 0 and 600 (period 600 measured). No edges for 2400 samples;
		// the next edge is at 3000, then again 600 later at 3600.
		for (long n = 0; n < 4200; n++) {
			if (q.process(n == 0 || n == 600 || n == 3000 || n == 3600, false, true, 0).trigger)
				hits.push_back(n);
			if (n == 3000) periodAfterGap = q.clockPeriod();
			if (n == 3600) periodNextEdge = q.clockPeriod();
		}
		// t=0: 1 hit (no period). t=600: 4 hits 150 apart. t=3000: 4 hits 150
		// apart (kept period). t=3600: 4 hits 150 apart.
		const long expected[] = {0, 600, 750, 900, 1050,
		                         3000, 3150, 3300, 3450,
		                         3600, 3750, 3900, 4050};
		bool ok = hits.size() == sizeof expected / sizeof *expected;
		for (size_t i = 0; i < sizeof expected / sizeof *expected && ok; i++)
			ok = hits[i] == expected[i];
		check(ok, "clock pause: resumed step keeps the 600-sample period, 150 apart", double(hits.size()),
		      double(sizeof expected / sizeof *expected));
		check(periodAfterGap == 600, "clock pause: first edge back does not measure across the pause",
		      double(periodAfterGap), 600.0);
		check(periodNextEdge == 600, "clock pause: next edge re-measures the period", double(periodNextEdge), 600.0);
	}
}

static void benchmark() {
	std::printf("-- benchmark\n");
	VoiceParams P;
	P.fmAmt = 0.4f;
	P.sync = true;
	P.noiseLevel = 0.3f;
	P.resonance = 0.6f;
	P.vcfEgAmt = 0.5f;
	P.vco1EgAmt = 0.6f;
	Voice v;
	v.sampleRate = SR;
	Sequencer s;
	const int n = 48000 * 20;
	volatile float sink = 0;
	auto t0 = std::chrono::steady_clock::now();
	for (int i = 0; i < n; i++) {
		VoiceIn in;
		auto so = s.process(i % 6000 == 0, false, true, 0);
		in.trigger = so.trigger;
		in.stepPitch = so.pitch;
		in.velocity = so.velocity;
		sink = sink + v.process(P, in).vca;
	}
	double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
	double nsPerSample = secs / n * 1e9;
	std::printf("     one voice + sequencer: %.1f ns/sample = %.2f %% of one core at 48 kHz\n", nsPerSample,
	            nsPerSample * 48000 / 1e9 * 100);
	check(nsPerSample < 400, "one voice under 2 % of a core at 48 kHz", nsPerSample, 400);
	for (int os : {2, 4}) {
		P.oversample = os;
		Voice w;
		w.sampleRate = SR;
		auto t1 = std::chrono::steady_clock::now();
		for (int i = 0; i < n; i++) {
			VoiceIn in;
			in.trigger = i % 6000 == 0;
			sink = sink + w.process(P, in).vca;
		}
		const double ns = std::chrono::duration<double>(std::chrono::steady_clock::now() - t1).count() / n * 1e9;
		std::printf("     one voice, %dx oversampled: %.1f ns/sample = %.2f %% of one core\n", os, ns, ns * 48000 / 1e9 * 100);
	}
	// The analog character and the filter models, timed alike against Clean.
	auto timed = [&](int type, int lvl) {
		VoiceParams Q = P;
		Q.oversample = 2;
		Q.analog = lvl;
		Q.filterType = type;
		Voice w;
		w.sampleRate = SR;
		auto t1 = std::chrono::steady_clock::now();
		for (int i = 0; i < n / 2; i++) {
			VoiceIn in;
			in.trigger = i % 6000 == 0;
			sink = sink + w.process(Q, in).vca;
		}
		return std::chrono::duration<double>(std::chrono::steady_clock::now() - t1).count() / (n / 2) * 1e9;
	};
	const double clean = timed(Filter::Ladder24, 0);
	const char* typeName[] = {"ladder", "SVF", "diode"};
	double worst = 0;
	for (int type = 0; type < Filter::kTypes; type++) {
		const double ns = timed(type, 2);
		worst = std::fmax(worst, ns);
		std::printf("     2x, worn, %s: %.1f ns/sample (clean ladder %.1f)\n", typeName[type], ns, clean);
	}
	check(worst < 1.4 * clean, "worn character, any filter: under 1.4x the clean ladder's cost (tools/bench_voice: +3 %)", worst / clean, 1.4);
}

// A fingerprint of the voice's output across many settings, computed with the
// 2.0.0 DSP before the analog layer and the new filters existed: the Clean
// character with the ladder must reproduce it bit for bit, so patches made
// before them sound the same.
static uint64_t cleanFingerprint() {
	uint64_t h = 1469598103934665603ull;
	auto mixIn = [&](float x) {
		uint32_t b;
		std::memcpy(&b, &x, 4);
		h = (h ^ b) * 1099511628211ull;
	};
	for (int c = 0; c < 8; c++) {
		VoiceParams P;
		P.vcoDecay = 0.4f;
		P.vco1EgAmt = 0.5f;
		P.vco2Freq = 0.3f;
		P.fmAmt = 0.1f * c;
		P.noiseLevel = 0.3f;
		P.cutoff = 0.3f + 0.08f * c;
		P.resonance = 0.13f * c;
		P.vcfEgAmt = 0.4f;
		P.noiseVcfMod = c == 3 ? 0.3f : 0.f;
		P.parallel = c == 4 ? 0.5f : 0.f;
		P.oversample = c % 3 == 0 ? 1 : (c % 3 == 1 ? 2 : 4);
		P.vco1Model = c % 4;
		P.vco2Shape = 0.5f * c;
		P.interaction = c % VoiceParams::kInteractions;
		P.sync = c == 5;
		P.abuseAmt = c >= 6 ? 0.4f : 0.f;
		P.abuseAlgo = c % Abuse::kAlgos;
		P.abusePost = c == 7;
		if (c == 2 || c == 6) P.filterMode = HighPass;
		VoiceIn in;
		auto a = render(P, in, 6000, {0, 2500, 4000});
		for (const VoiceOut& o : a) {
			mixIn(o.vca);
			mixIn(o.vco1);
			mixIn(o.vco2);
		}
	}
	return h;
}

// Level of frequency f in x (Hann-windowed Goertzel), linear.
static double toneLevel(const std::vector<float>& x, double f) {
	const size_t n = x.size();
	const double w = 2 * 3.141592653589793 * f / SR, c = 2 * std::cos(w);
	double s1 = 0, s2 = 0;
	for (size_t i = 0; i < n; i++) {
		const double h = 0.5 - 0.5 * std::cos(2 * 3.141592653589793 * double(i) / double(n - 1));
		const double s = x[i] * h + c * s1 - s2;
		s2 = s1;
		s1 = s;
	}
	return std::sqrt(s1 * s1 + s2 * s2 - c * s1 * s2);
}
static std::vector<float> take(const std::vector<VoiceOut>& a, float VoiceOut::*f, size_t from, size_t n) {
	std::vector<float> x;
	for (size_t i = from; i < from + n && i < a.size(); i++) x.push_back(a[i].*f);
	return x;
}

static void analogAndFilters() {
	std::printf("-- analog character and filter models\n");
#ifdef __MINGW32__
	check(cleanFingerprint() == 0xa48ae26fcb8fb91bull, "Clean + ladder reproduces the 2.0.0 output bit for bit");
#else
	// The hash was recorded with MinGW's libm; glibc and Apple's round tanh/exp
	// differently in the last bit, so the hash only means something there.
	std::printf("     (Clean fingerprint: recorded with MinGW, skipped here; hash %016llx)\n",
	            (unsigned long long)cleanFingerprint());
#endif

	// Filter models at 96 kHz, small signal, resonance 0: LP / BP / HP shapes.
	const char* typeName[] = {"ladder", "SVF", "diode"};
	for (int type = 0; type < Filter::kTypes; type++) {
		auto gainDb = [&](int mode, float f) {
			Filter flt;
			const float sr = 96000.f, fc = 1000.f;
			const int n = 19200;
			double si = 0, so = 0;
			for (int i = 0; i < n; i++) {
				const float x = 0.05f * std::sin(2.f * kPi * f * float(i) / sr);
				const float y = flt.process(x, fc, 0.f, sr, type, mode, 0.f);
				if (i >= n / 2) {
					si += double(x) * x;
					so += double(y) * y;
				}
			}
			return 10 * std::log10(so / si);
		};
		char what[160];
		const double lpLo = gainDb(LowPass, 125.f), lpHi = gainDb(LowPass, 8000.f);
		std::snprintf(what, sizeof what, "%s LP: passes 1/8 fc, cuts 8 fc by > 30 dB", typeName[type]);
		check(lpLo > -3 && lpHi < -30, what, lpLo, lpHi);
		const double hpLo = gainDb(HighPass, 125.f), hpHi = gainDb(HighPass, 8000.f);
		std::snprintf(what, sizeof what, "%s HP: passes 8 fc, cuts 1/8 fc by > 30 dB", typeName[type]);
		check(hpHi > -3 && hpLo < -30, what, hpHi, hpLo);
		const double bpC = gainDb(BandPass, 1000.f), bpLo = gainDb(BandPass, 125.f), bpHi = gainDb(BandPass, 8000.f);
		std::snprintf(what, sizeof what, "%s BP: fc 12 dB above 1/8 fc and 8 fc", typeName[type]);
		check(bpC > bpLo + 12 && bpC > bpHi + 12, what, bpC - bpLo, bpC - bpHi);
	}
	// SVF and diode self-oscillate at full resonance, held in level.
	for (int type = Filter::Svf12; type <= Filter::Diode12; type++) {
		VoiceParams P = quiet();
		P.filterType = type;
		P.resonance = 1.f;
		P.cutoff = 0.5f;
		VoiceIn in;
		in.vcaCv = 8.f;
		auto a = render(P, in, 48000, {});
		double pk = 0;
		bool fin = true;
		for (auto& o : a) {
			fin = fin && std::isfinite(o.vca);
			pk = std::fmax(pk, std::fabs(o.vca));
		}
		const double r = rms(a, &VoiceOut::vca, 24000);
		check(fin && r > 0.1 && pk < 5.6, type == Filter::Svf12 ? "SVF self-oscillates at full resonance, bounded"
		                                                        : "diode filter self-oscillates at full resonance, bounded",
		      r, pk);
	}

	// Analog: deterministic for a seed; seeds differ in pitch by a few cents.
	{
		VoiceParams P = quiet();
		P.vco1Level = 0.7f;
		P.analog = 1;
		VoiceIn in;
		in.vcaCv = 8.f;
		auto a = render(P, in, 24000, {});
		auto b = render(P, in, 24000, {});
		check(maxDiff(a, b, &VoiceOut::vca) == 0.0, "analog: the same seed renders the same");
		P.seed = 2;
		auto c = render(P, in, 24000, {});
		const double cents = 1200 * std::log2(freqOf(c, &VoiceOut::vco1, 0) / freqOf(a, &VoiceOut::vco1, 0));
		check(std::fabs(cents) > 0.05 && std::fabs(cents) < 15, "analog: another unit (seed) is a few cents off", cents, 15);
	}
	// Drift: the pitch wanders over seconds; Clean does not.
	for (int lvl = 0; lvl <= 1; lvl++) {
		VoiceParams P = quiet();
		P.analog = lvl;
		VoiceIn in;
		auto a = render(P, in, 48000 * 4, {});
		double lo = 1e9, hi = -1e9;
		for (int w = 0; w < 8; w++) {
			std::vector<VoiceOut> seg(a.begin() + w * 24000, a.begin() + (w + 1) * 24000);
			const double c = 1200 * std::log2(freqOf(seg, &VoiceOut::vco1, 0) / kC4);
			lo = std::fmin(lo, c);
			hi = std::fmax(hi, c);
		}
		if (lvl == 0)
			check(hi - lo < 0.01, "clean: pitch steady over 4 s (cents spread)", hi - lo, 0.01);
		else
			check(hi - lo > 0.5 && hi - lo < 20, "analog: pitch drifts over 4 s (cents spread)", hi - lo, 20);
	}
	// Even harmonics: a sine through the mixer, VCA held open.
	{
		double h2[3];
		for (int lvl = 0; lvl <= 2; lvl++) {
			VoiceParams P = quiet();
			P.vco1Level = 0.7f;
			P.vco1Shape = 0.f;
			P.cutoff = 1.f;
			P.analog = lvl;
			VoiceIn in;
			in.vcaCv = 8.f;
			auto a = render(P, in, 48000, {});
			std::vector<VoiceOut> seg(a.begin() + 24000, a.end());
			const double f = freqOf(seg, &VoiceOut::vca, 0);
			auto x = take(a, &VoiceOut::vca, 24000, 24000);
			h2[lvl] = 20 * std::log10(toneLevel(x, 2 * f) / toneLevel(x, f));
		}
		check(h2[0] < -70, "clean: no 2nd harmonic (dB rel. fundamental)", h2[0], -70);
		check(h2[1] > -45 && h2[1] < -22, "analog: 2nd harmonic present (dB)", h2[1], -45);
		check(h2[2] > h2[1], "worn: more 2nd harmonic than analog", h2[2], h2[1]);
	}
	// A closed VCA leaks a little; a trigger thumps; clean does neither.
	{
		double leak[2], thump[2];
		for (int lvl = 0; lvl <= 1; lvl++) {
			VoiceParams P = quiet();
			P.vco1Level = 0.7f;
			P.analog = lvl;
			VoiceIn in;
			auto a = render(P, in, 24000, {});
			leak[lvl] = rms(a, &VoiceOut::vca, 12000);
			VoiceParams Q = quiet();
			Q.analog = lvl;
			auto b = render(Q, in, 4800, {0});
			thump[lvl] = 0;
			for (auto& o : b) thump[lvl] = std::fmax(thump[lvl], std::fabs(o.vca));
		}
		check(leak[0] == 0.0 && leak[1] > 1e-4 && leak[1] < 0.02, "analog: a closed VCA bleeds (clean: silent)", leak[0], leak[1]);
		check(thump[0] < 1e-3 && thump[1] > 0.01, "analog: the VCA thumps as it opens (peak V, clean vs analog)", thump[0],
		      thump[1]);
	}
	// Noise: darker in analog (first-difference energy relative to level).
	{
		double bright[2];
		for (int lvl = 0; lvl <= 1; lvl++) {
			VoiceParams P = quiet();
			P.noiseLevel = 0.5f;
			P.cutoff = 1.f;
			P.analog = lvl;
			VoiceIn in;
			in.vcaCv = 8.f;
			auto a = render(P, in, 24000, {});
			double d = 0, s = 0;
			for (size_t i = 1; i < a.size(); i++) {
				d += double(a[i].vca - a[i - 1].vca) * (a[i].vca - a[i - 1].vca);
				s += double(a[i].vca) * a[i].vca;
			}
			bright[lvl] = std::sqrt(d / s);
		}
		check(bright[1] < 0.85 * bright[0], "analog: noise darker than clean (brightness ratio)", bright[1] / bright[0], 0.85);
	}
	// Everything at once, every filter, mode and character: finite, bounded.
	{
		bool ok = true;
		double worst = 0;
		for (int type = 0; type < Filter::kTypes; type++)
			for (int mode = 0; mode < 3; mode++)
				for (int lvl = 0; lvl <= 2; lvl++)
					for (int os : {1, 4}) {
						VoiceParams P;
						P.filterType = type;
						P.filterMode = mode;
						P.analog = lvl;
						P.oversample = os;
						P.resonance = 1.f;
						P.fmAmt = 0.6f;
						P.noiseLevel = 0.5f;
						P.vcfEgAmt = 1.f;
						P.abuseAmt = 0.5f;
						P.volume = 1.f;
						VoiceIn in;
						auto a = render(P, in, 9600, {0, 3000, 6000});
						for (auto& o : a) {
							ok = ok && std::isfinite(o.vca);
							worst = std::fmax(worst, std::fabs(o.vca));
						}
					}
		check(ok && worst <= 5.5, "all filters x modes x characters, resonance max, ABUSE: finite, within 5.5 V", worst, 5.5);
	}
}

int main() {
	checklist();
	analogAndFilters();
	oscillator();
	oversampling();
	userTables();
	interactionsAndAbuse();
	sampleRates();
	sequencer();
	benchmark();
	std::printf("\n%d/%d checks passed\n", checks - failures, checks);
	return failures ? 1 : 0;
}
