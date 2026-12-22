// RACKTRAVOX stage-2 (routing and normals) and stage-3 (reference instrument) tests, DESIGN.md §13.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Build: g++ -std=c++17 -O2 -Wall -Wextra -Idsp/include tests/test_instrument.cpp -o build/test_instrument
#include <racktravox/instrument.hpp>

#include <cstdio>
#include <random>
#include <set>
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

constexpr float FS = 48000.f;

// A 145 BPM test loop in volts: kick on every beat, closed hat on every off-sixteenth.
static std::vector<float> drumLoop(int n) {
	std::vector<float> y(n, 0.f);
	const int step = (int)std::lround(FS * 60 / 145 / 4);
	std::mt19937 rng(7);
	std::uniform_real_distribution<float> u(-1, 1);
	float hp = 0, prev = 0;
	for (int i = 0; i < n; i++) {
		int s = i / step, t = i % step;
		float x = 0;
		if (s % 4 == 0) { float tt = t / FS; x += 4.f * std::sin(2 * (float)kPi * (50 * tt + 2.f * (1 - std::exp(-tt / 0.02f)))) * std::exp(-tt / 0.12f); }
		float w = u(rng);
		hp = 0.7f * (hp + w - prev); prev = w;  // crude high-pass for a hat
		if (s % 2 == 1) x += 3.f * hp * std::exp(-(t / FS) / 0.015f);
		y[i] = x;
	}
	return y;
}

static Instrument make(const InstrumentParams& p) {
	Instrument m;
	m.setParams(p);
	m.setSampleRate(FS);
	return m;
}

// ---------- stage 2 ----------

static void testRouteAlgebra() {
	const int N = 10;
	bool idOk = true, mirOk = true, rotOk = true, rot3 = true;
	Route id = Route::identity(N), mir = Route::mirror(N);
	for (int k = 0; k < N; k++) {
		float e[kMaxLanes] = {}, y[kMaxLanes], z[kMaxLanes];
		e[k] = 1;
		id.apply(e, y);
		for (int j = 0; j < N; j++) idOk &= y[j] == e[j];
		mir.apply(e, y); mir.apply(y, z);
		for (int j = 0; j < N; j++) mirOk &= z[j] == e[j];
		float r[kMaxLanes];
		for (int j = 0; j < N; j++) r[j] = e[j];
		for (int s = 0; s < N; s++) { Route::rotate(N, 1).apply(r, y); for (int j = 0; j < N; j++) r[j] = y[j]; }
		for (int j = 0; j < N; j++) rotOk &= r[j] == e[j];
		Route::rotate(N, 3).apply(e, y);
		rot3 &= y[(k + 3) % N] == 1.f;
	}
	check(idOk, "identity returns every basis vector");
	check(mirOk, "mirror applied twice returns every basis vector");
	check(rotOk, "rotate by 1, N times, returns every basis vector");
	check(rot3, "rotate +3: source i opens destination i+3 (bottom envelope -> band 4, top three wrap)");

	Route r = Route::identity(N);
	r.m[4][4] = 0.5f;
	r.m[6][6] = 1.f; r.m[6][2] = 1.f;  // row sum 2
	r.clearRow(7);
	r.normalize();
	check(r.m[4][4] == 0.5f, "normalize keeps intentional row attenuation");
	check(r.m[6][6] == 0.5f && r.m[6][2] == 0.5f, "normalize divides a row summing to 2 by 2");
	float sum7 = 0; for (int i = 0; i < N; i++) sum7 += r.m[7][i];
	check(sum7 == 0.f, "an empty row stays empty (never reverts to a normal)");
	Route neg = Route::identity(N); neg.m[1][1] = -1; neg.m[2][2] = NAN; neg.normalize();
	check(neg.m[1][1] == 0 && neg.m[2][2] == 0, "negative and non-finite weights are cleaned");

	Route half = Route::rotateFrac(N, 0.5f);
	check(half.m[0][0] == 0.5f && half.m[1][0] == 0.5f && half.m[0][N - 1] == 0.5f, "fractional rotation 0.5 interpolates adjacent permutations");

	std::mt19937 rng(3);
	std::uniform_real_distribution<float> u(0, 1);
	float src[kMaxLanes], fast[kMaxLanes], dense[kMaxLanes];
	for (int i = 0; i < N; i++) src[i] = u(rng);
	RoutePair rp; rp.a = Route::rotate(N, 7); rp.b = Route::mirror(N); rp.prepare();
	rp.apply(src, 0.3f, fast);
	float ya[kMaxLanes], yb[kMaxLanes];
	rp.a.apply(src, ya); rp.b.apply(src, yb);
	double err = 0;
	for (int j = 0; j < N; j++) { dense[j] = ya[j] + 0.3f * (yb[j] - ya[j]); err = std::max(err, (double)std::fabs(dense[j] - fast[j])); }
	check(err < 1e-7, "permutation fast path equals the dense matrix product, morph 0.3", err);
}

static void testInstrumentRouting() {
	auto loop = drumLoop(48000);
	InstrumentParams p; p.vocoder = true;
	Instrument m = make(p);
	m.routes.a = Route::rotate(10, 3);
	m.routes.a.clearRow(5);
	m.routes.prepare();
	double g3 = 0, g5 = 0, env0 = 0;
	for (int i = 0; i < 48000; i++) {
		InstrumentIn in; in.program = loop[i];
		m.process(in);
		g3 = std::max(g3, (double)m.gain[3]); g5 = std::max(g5, (double)m.gain[5]); env0 = std::max(env0, (double)m.analyzer.env[0]);
	}
	check(env0 > 0.9 && g3 > 0.6, "rotate +3 in the instrument: the kick's band-1 envelope opens band 4", env0, g3);
	check(g5 == 0, "a cleared row keeps its destination closed while the program plays", g5);

	InstrumentParams fb; fb.vocoder = false;
	Instrument f = make(fb);
	InstrumentIn in; in.bandCvConnected[2] = true; in.bandCv[2] = 0.f;
	f.process(in);
	bool others = true;
	for (int j = 0; j < kBands; j++) if (j != 2) others &= f.gain[j] == 0.7f;
	check(f.gain[2] == 0.f && others, "one 0 V cable mutes only its own destination");

	InstrumentParams cp; cp.carrierMix = 0;
	Instrument c = make(cp);
	double vcoRms = 0, mainPk = 0;
	for (int i = 0; i < 48000; i++) {
		InstrumentIn ci; ci.aConnected = true; ci.a = 0.f;
		auto o = c.process(ci);
		vcoRms += o.vco * o.vco; mainPk = std::max(mainPk, (double)std::fabs(o.main));
	}
	vcoRms = std::sqrt(vcoRms / 48000);
	check(vcoRms > 2.5, "a connected carrier cannot silence VCO OUT", vcoRms);
	check(mainPk == 0, "patched silence at A is silence at the output", mainPk);
}

// ---------- stage 3 ----------

static void testDiagnosticPatch() {
	// §1.1: FILTER BANK, BUZZ, ON, drum loop into PROGRAM, saw into CARRIER (A).
	const int n = 48000;
	auto loop = drumLoop(n);
	std::vector<float> saw(n);
	for (int i = 0; i < n; i++) saw[i] = 5.f * (2.f * std::fmod(i * 110.f / FS, 1.f) - 1.f);

	InstrumentParams p; p.vocoder = false; p.wave = Wave::OFF;
	Instrument noCarrier = make(p);
	double envPk = 0;
	for (int i = 0; i < n; i++) { InstrumentIn in; in.program = loop[i]; envPk = std::max(envPk, (double)noCarrier.process(in).env[0]); }
	check(envPk > 6, "the loop appears as CV at ENV 1 with no carrier at all (volts)", envPk);

	Instrument withLoop = make(p), silentProg = make(p);
	bool same = true;
	for (int i = 0; i < n; i++) {
		InstrumentIn a; a.aConnected = true; a.a = saw[i]; a.program = loop[i];
		InstrumentIn b = a; b.program = 0;
		same &= withLoop.process(a).main == silentProg.process(b).main;
	}
	check(same, "with no band CV patched the loop leaves the saw alone (bit-identical output)");

	Instrument patched = make(p);
	float lastEnv1 = 0;
	double g7min = 1, g7max = 0;
	bool othersFixed = true;
	for (int i = 0; i < n; i++) {
		InstrumentIn in; in.aConnected = true; in.a = saw[i]; in.program = loop[i];
		in.bandCvConnected[6] = true; in.bandCv[6] = lastEnv1;  // ENV F 1 -> 7 VCA CV (one-sample cable)
		auto o = patched.process(in);
		lastEnv1 = o.env[0];
		g7min = std::min(g7min, (double)patched.gain[6]); g7max = std::max(g7max, (double)patched.gain[6]);
		for (int j = 0; j < kBands; j++) if (j != 6) othersFixed &= patched.gain[j] == 0.7f;
	}
	check(g7max - g7min > 0.5 && othersFixed, "ENV 1 -> CV 7: only the seventh band follows the bottom of the loop", g7min, g7max);
}

static void testHiss() {
	const int n = 96000;
	auto loop = drumLoop(n);
	InstrumentParams p; p.vocoder = true; p.synth.hiss = true; p.wave = Wave::OFF; p.carrierMix = 0;
	Instrument m = make(p);
	int between = 0;
	std::set<float> env9;
	double stemLow = 0, stemHigh = 0;
	bool anyOpen = false;
	for (int i = 0; i < n; i++) {
		InstrumentIn in; in.program = loop[i];
		auto o = m.process(in);
		for (int j = 8; j < 10; j++) if (m.gain[j] > 0 && m.gain[j] < 0.7f) between++;
		anyOpen |= m.gateOpen[8] || m.gateOpen[9];
		env9.insert(o.env[8]);
		for (int j = 0; j < 8; j++) stemLow = std::max(stemLow, (double)std::fabs(m.stem[j]));
		stemHigh = std::max(stemHigh, (double)std::fabs(m.stem[8]) + std::fabs(m.stem[9]));
	}
	check(anyOpen && between < n / 50, "HISS in VOCODER: bands 9-10 switch on/off (only 0.5 ms ramps in between)", between, n / 50);
	check(env9.size() > 1000, "ENV 9 stays continuous ahead of the HISS gate (distinct values)", (double)env9.size());
	check(stemLow == 0 && stemHigh > 0.01, "with no carrier, HISS still sounds bands 9-10 from noise; 1-8 stay silent", stemLow, stemHigh);

	// Moog's self-patch: ENV 9 back into its own VCA input regains continuous control, keeps the noise.
	Instrument s = make(p);
	float last9 = 0;
	double err = 0;
	for (int i = 0; i < n; i++) {
		InstrumentIn in; in.program = loop[i];
		in.bandCvConnected[8] = true; in.bandCv[8] = last9;
		auto o = s.process(in);
		err = std::max(err, (double)std::fabs(s.gain[8] - 0.7f * std::min(last9 / 8.f, 1.f)));
		last9 = o.env[8];
	}
	check(err < 1e-6, "ENV 9 -> CV 9 self-patch: band 9 gain follows the continuous envelope", err);

	InstrumentParams fbp = p; fbp.vocoder = false;
	Instrument fb = make(fbp);
	InstrumentIn quiet;
	fb.process(quiet);
	check(fb.gain[8] == 0.7f && fb.gain[9] == 0.7f, "FILTER BANK wins over the HISS gate: 9-10 open at their levels");
}

static void testHoldGateAndShift() {
	const int n = 48000;
	auto loop = drumLoop(n);
	InstrumentParams p;
	Instrument m = make(p);
	float frozen[kBands];
	bool held = true, follows = false, hyster = true, released = false;
	float progAtHold = -1;
	for (int i = 0; i < n; i++) {
		InstrumentIn in; in.program = loop[i];
		in.holdGate = i < 12000 ? 0.f : i < 30000 ? 3.f : i < 40000 ? 2.2f : 1.5f;
		if (i == 20000) { InstrumentParams q = p; q.synth.shift = 1.f; m.setParams(q); }
		auto o = m.process(in);
		if (i == 12000) { for (int j = 0; j < kBands; j++) frozen[j] = o.env[j]; progAtHold = o.progEnv; }
		if (i > 12000 && i < 30000) { for (int j = 0; j < kBands; j++) held &= o.env[j] == frozen[j]; follows |= o.progEnv != progAtHold; }
		if (i >= 30000 && i < 40000) for (int j = 0; j < kBands; j++) hyster &= o.env[j] == frozen[j];
		if (i > 40010) released |= o.env[0] != frozen[0];
	}
	check(held && follows, "HOLD gate at 3 V freezes all ten ENV outputs while PROG ENV follows");
	check(hyster, "HOLD stays latched at 2.2 V (releases below 2.0 V)");
	check(released, "HOLD releases at 1.5 V");
	check(std::fabs(m.synth.hz[4] / 1200.f - 2.f) < 1e-3, "SHIFT +1 oct during HOLD moved the synthesis bank (band 5 at 2400 Hz)", m.synth.hz[4]);
}

static void testEgAndVca() {
	InstrumentParams p; p.egMode = true; p.decay = 0.25f;
	Instrument full = make(p), half = make(p);
	double ratioErr = 0, egAtT = 0;
	int samples = 0;
	for (int i = 0; i < 24000; i++) {
		InstrumentIn a; a.trig = (i >= 100 && i < 200) ? 10.f : 0.f;
		InstrumentIn b = a; b.vcaCvConnected = true; b.vcaCv = 4.f;
		auto oa = full.process(a), ob = half.process(b);
		if (std::fabs(oa.main) > 1e-3) { ratioErr = std::max(ratioErr, std::fabs(ob.main / oa.main - 0.5)); samples++; }
		if (i == 100 + 12000) egAtT = oa.eg;
	}
	check(samples > 1000 && ratioErr < 1e-5, "EG mode with VCA CV at 4 V gives exactly half the amplitude", ratioErr);
	check(std::fabs(egAtT / 8.0 - 0.001) < 2e-5, "DECAY 0.25 s reaches -60 dB after 0.25 s", egAtT / 8.0, 0.001);

	InstrumentParams q; q.egMode = true; q.progTrigToEg = false;
	Instrument m = make(q);
	auto loop = drumLoop(48000);
	double egPk = 0; int pulse = 0, edges = 0; float prev = 0;
	for (int i = 0; i < 48000; i++) {
		InstrumentIn in; in.program = loop[i];
		auto o = m.process(in);
		egPk = std::max(egPk, (double)o.eg);
		if (i < 12000) pulse += o.progTrig > 0;
		edges += o.progTrig > 0 && prev == 0;
		prev = o.progTrig;
	}
	check(egPk == 0 && edges >= 3 && edges <= 8, "PROG TRIG out fires on onsets (3 kicks + 5 hats in 1 s) while PROG TRIG -> EG is off", edges);
	check(pulse == 48 || pulse == 96, "PROG TRIG pulses last 1 ms (48 samples each)", pulse);

	InstrumentParams r = q; r.progTrigToEg = true;
	Instrument k = make(r);
	egPk = 0;
	for (int i = 0; i < 48000; i++) { InstrumentIn in; in.program = loop[i]; egPk = std::max(egPk, (double)k.process(in).eg); }
	check(egPk == 8, "PROG TRIG -> EG on: program onsets fire the decay EG (8 V)", egPk);
}

static void testSourcesAndSilence() {
	InstrumentParams p; p.wave = Wave::OFF; p.carrierMix = 0;
	Instrument m = make(p);
	float last = 1;
	for (int i = 0; i < 48000; i++) last = m.process(InstrumentIn{}).main;
	check(last == 0.f, "internal sources off, nothing patched: the settled output is exactly zero");

	InstrumentParams ref;
	Instrument r = make(ref);
	double rms = 0;
	for (int i = 0; i < 48000; i++) { float y = r.process(InstrumentIn{}).main; rms += y * y; }
	rms = std::sqrt(rms / 48000);
	check(rms > 0.3, "Reference 10 makes sound with only the output connected (V rms)", rms);

	auto crossings = [](float hz, float voct, Wave w, float pw) {
		Vco v; int c = 0; float prev = 0; double mean = 0;
		for (int i = 0; i < 48000; i++) {
			float y = v.process(hz, voct, pw, 0, w, FS);
			if (prev < 0 && y >= 0) c++;
			prev = y; mean += y;
		}
		return std::pair<int, double>(c, mean / 48000);
	};
	auto a = crossings(100, 0, Wave::SAW, 1), b = crossings(100, 1, Wave::SAW, 1);
	check(std::abs(a.first - 100) <= 1 && std::abs(b.first - 200) <= 1, "1 V/oct doubles the VCO frequency (crossings per second)", a.first, b.first);
	auto pl = crossings(100, 0, Wave::PULSE, (0.2f - 0.01f) / 0.49f);
	check(std::fabs(pl.second) < 0.01, "pulse at 20% duty has no DC", pl.second);
	Vco cap; cap.process(2000, 8, 1, 0, Wave::SAW, FS);
	check(cap.freq == 0.45f * FS, "VCO fundamental capped at 0.45 Fs", cap.freq);

	InstrumentParams g; g.gainDb = 6.0206f;
	Instrument gm = make(g);
	InstrumentIn in; in.program = 1.f;
	check(std::fabs(gm.process(in).programOut - 2.f) < 1e-4, "PROGRAM gain +6 dB doubles PROGRAM OUT");

	InstrumentIn bad; bad.program = NAN; bad.a = INFINITY; bad.aConnected = true; bad.shift = NAN;
	auto o = r.process(bad);
	check(std::isfinite(o.main), "non-finite inputs never reach the output");
}

static void testHissTypeSwitch() {
	// BUZZ -> HISS switches band 10 BP -> HP with a 3 ms crossfade. An HP passes the saw's own
	// edges, so compare the switch window with steady HISS: the switch adds no larger step.
	InstrumentParams p; p.synth.resonance = 0.5f;
	Instrument m = make(p);
	double switchStep = 0, steadyStep = 0, prev = 0;
	for (int i = 0; i < 9600; i++) {
		if (i == 4800) { InstrumentParams q = p; q.synth.hiss = true; m.setParams(q); }
		m.process(InstrumentIn{});
		double y = m.stem[9], d = std::fabs(y - prev);
		if (i >= 4800 && i < 4800 + 200) switchStep = std::max(switchStep, d);
		if (i >= 6000) steadyStep = std::max(steadyStep, d);
		prev = y;
	}
	check(std::isfinite(switchStep) && switchStep <= steadyStep * 1.05, "BUZZ -> HISS switch adds no step beyond steady HISS on band 10", switchStep, steadyStep);
}

int main() {
	std::printf("-- stage 2: routing and normals\n");
	testRouteAlgebra();
	testInstrumentRouting();
	std::printf("-- stage 3: reference instrument\n");
	testDiagnosticPatch();
	testHiss();
	testHoldGateAndShift();
	testEgAndVca();
	testSourcesAndSilence();
	testHissTypeSwitch();
	std::printf("\n%d/%d checks passed\n", checks - failures, checks);
	return failures ? 1 : 0;
}
