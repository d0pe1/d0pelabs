// Renders a listening test of RACKTRAVOX to a stereo WAV: two-bar passes at 145 BPM, 48 kHz, each
// trimmed to about -18 dBFS RMS (compare colour and timing, not level). Passes 1-8 are the reference
// instrument (stages 1-3); 9-12 add TIME, ROUTE morph, MEMORY and stereo (stage 4).
// Original synthetic drums and chord; no samples.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Build: g++ -std=c++17 -O2 -Idsp/include tools/render_demo.cpp -o build/render_demo
// Run:   build/render_demo <out.wav>
#include <racktravox/instrument.hpp>

#include <cstdio>
#include <random>
#include <vector>

using namespace racktravox;

constexpr float FS = 48000.f, BPM = 145.f;
const int STEP = (int)std::lround(FS * 60 / BPM / 4);
const int PASS = 32 * STEP;  // two bars

// Drum program in volts: kick, clap, hats and pitched metallic hits (after the design sketch).
static std::vector<float> program() {
	std::vector<float> y(PASS, 0.f);
	std::mt19937 rng(8149);
	std::normal_distribution<float> g(0.f, 1.f);
	const float metal[5] = {349, 523, 659, 932, 395};
	for (int k = 0; k < 32; k++) {
		int p = k * STEP;
		Svf<float> clapF, hatF;
		clapF.setup(1720, 1.3, FS);
		hatF.setup(7000, 0.8, FS);
		bool kick = k == 0 || k == 4 || k == 8 || k == 11 || k == 14 || k == 16 || k == 20 || k == 23 || k == 26 || k == 28;
		bool clap = k % 16 == 4 || k % 16 == 12 || k == 30;
		bool hat = k % 4 == 2 || k % 4 == 3;
		bool met = k == 1 || k == 7 || k == 9 || k == 13 || k == 17 || k == 21 || k == 24 || k == 29 || k == 31;
		for (int i = 0; i < (int)(0.41f * FS) && p + i < PASS; i++) {
			float t = i / FS, w = g(rng), x = 0;
			if (kick) {
				float ph = 49 * t + 3.45f * (1 - std::exp(-t / 0.017f));
				x += 0.82f * std::tanh(1.7f * std::sin(2 * (float)kPi * ph)) * std::exp(-t / 0.096f) + 0.14f * w * std::exp(-t / 0.002f);
			}
			if (clap) {
				float env = 0;
				for (float d : {0.f, 0.009f, 0.017f}) if (t >= d) env += std::exp(-(t - d) / 0.042f);
				x += 0.5f * clapF.process(w, Type::BP) * env + 0.34f * std::sin(2 * (float)kPi * 207 * t) * std::exp(-t / 0.055f);
			}
			if (hat) x += (k % 4 == 2 ? 0.26f : 0.12f) * hatF.process(w, Type::HP) * std::exp(-t / (k % 4 == 2 ? 0.048f : 0.012f));
			if (met) {
				float f = metal[k % 5];
				x += 0.31f * std::sin(2 * (float)kPi * f * t + 2.7f * std::sin(2 * (float)kPi * f * 1.41f * t)) * std::exp(-t / 0.058f);
			}
			y[p + i] += x;
		}
	}
	for (float& v : y) v = 5.f * std::tanh(1.5f * v);
	return y;
}

// Detuned saw chord in volts: A minor add9, switching to F minor at `changeAt` samples.
static std::vector<float> chord(int changeAt) {
	const float am[5] = {55, 110, 130.8128f, 164.8138f, 246.9417f};
	const float fm[5] = {43.6535f, 87.3071f, 103.8262f, 130.8128f, 195.9977f};
	const float amp[5] = {1, .75f, .68f, .58f, .47f};
	Vco v[10];
	std::mt19937 rng(1);
	for (auto& o : v) o.phase = std::uniform_real_distribution<double>(0, 1)(rng);
	std::vector<float> y(PASS);
	for (int i = 0; i < PASS; i++) {
		const float* f = i < changeAt ? am : fm;
		float s = 0;
		for (int n = 0; n < 5; n++)
			for (int d = 0; d < 2; d++) s += amp[n] * v[2 * n + d].process(f[n] * std::exp2((d ? 4 : -4) / 1200.f), 0, 1, 0, Wave::SAW, FS);
		y[i] = 5.f * std::tanh(0.28f * s);
	}
	return y;
}

struct Pass {
	const char* name;
	InstrumentParams p;
	Route route = Route::identity(10), routeB = Route::identity(10);
	bool programOnly = false, carrierOnly = false;
	int holdFrom = -1, chordChange = PASS;
	bool clock = false;        // 1 PPQN clock on every beat (TIME syncs to it)
	bool morphRamp = false;    // ROUTE CV 0 -> 10 V across the pass
	bool afterimage = false;   // play three captured shapes, PROGRAM unplugged
};

// Captures 21 ms into the kick (step 0), the metal hit (step 1) and the open hat (step 2).
static Memory captureShapes(const std::vector<float>& prog) {
	InstrumentParams p;
	Instrument m;
	m.setParams(p);
	m.setSampleRate(FS);
	const int at[3] = {0, 1, 2};
	for (int i = 0; i < 3 * STEP; i++) {
		InstrumentIn in;
		in.program = prog[i];
		int k = i / STEP;
		in.address = at[k] * 10.f / 15.f;
		in.capture = i - k * STEP == (int)(0.021f * FS) ? 10.f : 0.f;
		m.process(in);
	}
	return m.memory;
}

int main(int argc, char** argv) {
	if (argc < 2) { std::fprintf(stderr, "usage: render_demo <out.wav>\n"); return 2; }
	auto prog = program();
	InstrumentParams voc;
	voc.vocoder = true;
	std::vector<Pass> passes;
	{ Pass s{"PROGRAM alone", voc}; s.programOnly = true; passes.push_back(s); }
	{ Pass s{"CARRIER alone", voc}; s.carrierOnly = true; passes.push_back(s); }
	passes.push_back({"Direct: VOCODER, BUZZ", voc});
	{ Pass s{"SHIFT +9 semitones", voc}; s.p.synth.shift = 0.75f; passes.push_back(s); }
	{ Pass s{"ROUTE rotate +3", voc}; s.route = Route::rotate(10, 3); passes.push_back(s); }
	{ Pass s{"HISS: bands 9-10 switched noise", voc}; s.p.synth.hiss = true; passes.push_back(s); }
	{ Pass s{"HOLD from bar 2, chord -> F minor one beat later", voc}; s.holdFrom = 16 * STEP + STEP / 4; s.chordChange = 20 * STEP; passes.push_back(s); }
	{ Pass s{"RESONANCE 0.8, LFO 0.27 Hz over 1 octave", voc}; s.p.synth.resonance = 0.8f; s.p.synth.lfoRate = 0.27f; s.p.synth.lfoAmount = 1.f; passes.push_back(s); }

	// Stage 4. "Late Metal": bands 1-2 locked on the beat, 3-10 answer 1-3 sixteenths late, panned,
	// noise mixed into 8-10. The chord moves to F minor at bar 2: late answers play the new chord.
	InstrumentParams late = voc;
	const float d16[kBands] = {0, 0, 1, 2, 3, 1, 2, 3, 1, 2};
	const float pan[kBands] = {0, 0, -.6f, .6f, -.7f, .7f, -.5f, .5f, -.4f, .4f};
	for (int j = 0; j < kBands; j++) { late.lane[j].delay16 = d16[j]; late.lane[j].pan = pan[j]; }
	late.lane[0].lock = late.lane[1].lock = true;
	for (int j = 7; j < kBands; j++) { late.lane[j].a = 0.5f; late.lane[j].n = 0.5f; }
	{ Pass s{"TIME: 3-10 answer 1-3 sixteenths late, panned (Late Metal)", late}; s.clock = true; s.chordChange = 16 * STEP; passes.push_back(s); }
	{ Pass s{"ROUTE morph: identity -> mirror over two bars", voc}; s.routeB = Route::mirror(10); s.morphRamp = true; passes.push_back(s); }
	InstrumentParams after = voc;
	after.memMix = 1.f; after.egMode = true; after.decay = 0.35f;
	{ Pass s{"MEMORY: kick/metal/hat shapes, drums unplugged (Afterimage)", after}; s.afterimage = true; s.chordChange = 16 * STEP; passes.push_back(s); }
	InstrumentParams all = late;
	all.synth.resonance = 0.6f; all.synth.lfoRate = 0.12f; all.synth.lfoAmount = 0.5f; all.synth.hiss = true;
	{ Pass s{"Late Metal + ROUTE rotate +3 + HISS + resonance", all}; s.clock = true; s.route = Route::rotate(10, 3); s.chordChange = 16 * STEP; passes.push_back(s); }

	Memory shapes = captureShapes(prog);
	const int seq[8] = {0, 1, 2, 1, 0, 2, 1, 2};
	std::vector<int16_t> pcm;
	double t0 = 0;
	int n = 1;
	for (auto& ps : passes) {
		auto car = chord(ps.chordChange);
		Instrument m;
		m.setParams(ps.p);
		m.setSampleRate(FS);
		m.routes.a = ps.route;
		m.routes.b = ps.routeB;
		m.routes.prepare();
		if (ps.afterimage) m.memory = shapes;
		std::vector<float> l(PASS), r(PASS);
		for (int i = 0; i < PASS; i++) {
			InstrumentIn in;
			in.program = ps.afterimage ? 0.f : prog[i];
			in.aConnected = true;
			in.a = car[i];
			in.rConnected = true;
			in.holdGate = ps.holdFrom >= 0 && i >= ps.holdFrom ? 10.f : 0.f;
			if (ps.clock) in.clock = i % (4 * STEP) < 48 ? 10.f : 0.f;
			if (ps.morphRamp) in.routeCv = 10.f * i / PASS;
			if (ps.afterimage) {
				in.address = seq[std::min(i / (4 * STEP), 7)] * 10.f / 15.f;
				in.trig = i % (2 * STEP) < 48 ? 10.f : 0.f;  // EG on every eighth
			}
			auto o = m.process(in);
			float dry = ps.programOnly ? prog[i] : ps.carrierOnly ? car[i] : NAN;
			l[i] = std::isnan(dry) ? o.main : dry;
			r[i] = std::isnan(dry) ? o.right : dry;
		}
		double rms = 0, pk = 0;
		for (int i = 0; i < PASS; i++) { rms += 0.5 * (l[i] * l[i] + r[i] * r[i]); pk = std::max({pk, (double)std::fabs(l[i]), (double)std::fabs(r[i])}); }
		rms = std::sqrt(rms / PASS);
		double trim = rms > 0 ? std::min(0.125 / rms, 0.88 / pk) : 0;
		for (int i = 0; i < PASS; i++) {
			double fade = std::min(1.0, std::min(i, PASS - 1 - i) / (0.004 * FS));
			for (float v : {l[i], r[i]}) pcm.push_back((int16_t)std::lround(32767 * std::max(-1.0, std::min(1.0, v * trim * fade))));
		}
		std::printf("%2d  %6.3f s  %-62s peak %.2f V\n", n++, t0, ps.name, pk);
		t0 += PASS / FS;
	}

	std::FILE* f = std::fopen(argv[1], "wb");
	if (!f) { std::perror(argv[1]); return 1; }
	auto u32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
	auto u16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
	uint32_t bytes = (uint32_t)pcm.size() * 2;
	std::fwrite("RIFF", 1, 4, f); u32(36 + bytes); std::fwrite("WAVEfmt ", 1, 8, f);
	u32(16); u16(1); u16(2); u32((uint32_t)FS); u32((uint32_t)FS * 4); u16(4); u16(16);
	std::fwrite("data", 1, 4, f); u32(bytes);
	std::fwrite(pcm.data(), 2, pcm.size(), f);
	std::fclose(f);
	std::printf("wrote %s, %.1f s stereo\n", argv[1], t0);
	return 0;
}
