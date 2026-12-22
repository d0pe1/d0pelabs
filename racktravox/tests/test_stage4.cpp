// RACKTRAVOX stage-4 tests (DESIGN.md §13): control delays and clock sync (TIME), envelope MEMORY,
// ROUTE morph CV, per-lane sources, CTRL/EXCITE buses and stereo placement.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Build: g++ -std=c++17 -O2 -Wall -Wextra -Idsp/include tests/test_stage4.cpp -o build/test_stage4
#include <racktravox/instrument.hpp>

#include <chrono>
#include <cstdio>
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

static Instrument make(const InstrumentParams& p) {
	Instrument m;
	m.setParams(p);
	m.setSampleRate(FS);
	return m;
}

// ---------- delay line and clock ----------

static void testDelayLine() {
	ControlDelay d;
	d.setSampleRate(FS);
	bool zero = true;
	for (int i = 0; i < 100; i++) { float x = (float)i; zero &= d.process(x, 0.f) == x; }
	check(zero, "a zero tap is the input of the same sample (write before read, no latency)");

	for (float tap : {100.3f, 4965.517f, 0.25f}) {
		ControlDelay e;
		e.setSampleRate(FS);
		e.process(0.f, tap);
		for (int i = 0; i < 600; i++) e.process(0.f, tap);  // let the tap crossfade finish first
		double num = 0, den = 0;
		for (int i = 0; i < 6000; i++) {
			float y = e.process(i == 0 ? 1.f : 0.f, tap);
			num += i * (double)y; den += y;
		}
		char what[120];
		std::snprintf(what, sizeof what, "fractional delay %.3f: impulse centroid within 0.01 sample", tap);
		check(std::fabs(num / den - tap) < 0.01 && std::fabs(den - 1) < 1e-6, what, num / den, tap);
	}

	ControlDelay r;
	r.setSampleRate(FS);
	for (int i = 0; i < 5000; i++) r.process(1.f, 1000.f);
	r.reset();
	double pk = 0;
	for (int i = 0; i < 990; i++) pk = std::max(pk, (double)r.process(0.f, 1000.f));
	check(pk == 0, "RESET clears the logical history immediately (no stale envelopes)", pk);

	ControlDelay c;
	c.setSampleRate(FS);
	for (int i = 0; i < 2000; i++) c.process((float)i, 0.f);
	double maxStep = 0, prev = 1999;
	int changing = 0;
	for (int i = 2000; i < 4000; i++) {
		float y = c.process((float)i, 1000.f);
		maxStep = std::max(maxStep, std::fabs(y - prev));
		if (std::fabs(y - (float)i) > 0.5f && std::fabs(y - (float)(i - 1000)) > 0.5f) changing++;
		prev = y;
	}
	check(changing > 470 && changing < 490 && maxStep < 3.2, "a tap change crossfades over 10 ms instead of jumping (max step, samples)", maxStep, changing);
}

static void testClock() {
	ClockTracker c;
	c.setSampleRate(FS);
	c.reset();
	check(std::fabs(c.sixteenth() - 6000) < 1e-6 && !c.locked, "120 BPM before lock: one sixteenth = 6000 samples");
	const double beat = 60.0 * FS / 145.0;
	double next = 100;
	for (int i = 0; i < 4 * 19863; i++) {
		bool e = i == (int)next;
		if (e) next += beat;
		c.process(e, 1);
	}
	check(c.locked && std::fabs(c.sixteenth() - 4965.517) < 1.5, "1 PPQN clock at 145 BPM: one sixteenth = 4965.5 samples", c.sixteenth(), 4965.517);
	for (int i = 0; i < 10 * 48000; i++) c.process(false, 1);
	check(std::fabs(c.bpm - 145) < 0.05, "clock loss holds the last tempo", c.bpm, 145);

	ClockTracker p;
	p.setSampleRate(FS);
	p.reset();
	next = 100;
	for (int i = 0; i < 48000; i++) {
		bool e = i == (int)next;
		if (e) next += 60.0 * FS / 128.0 / 24.0;
		p.process(e, 24);
	}
	check(std::fabs(p.bpm - 128) < 1.5, "24 PPQN clock at 128 BPM", p.bpm, 128);

	ClockTracker r;
	r.setSampleRate(FS);
	r.reset();
	r.process(true, 1);  // inside the 1 ms after reset: ignored
	for (int i = 0; i < 1000; i++) r.process(false, 1);
	r.process(true, 1);
	for (int i = 0; i < 1000; i++) r.process(false, 1);
	check(!r.locked, "clock edges in the first 1 ms after RESET are ignored");
}

static void testClockResetAndRearm() {
	// reset() is the ordinary-load reset: after a lock it unlocks and restores the 120 BPM default.
	ClockTracker c;
	c.setSampleRate(FS);
	c.reset();
	const double beat = 60.0 * FS / 145.0;
	double next = 100;
	for (int i = 0; i < 4 * 19863; i++) {
		bool e = i == (int)next;
		if (e) next += beat;
		c.process(e, 1);
	}
	check(c.locked && std::fabs(c.bpm - 145) < 1.5, "precondition: locked at 145 BPM before reset()", c.bpm, 145);
	c.reset();
	check(!c.locked && c.bpm == 120.f, "reset() after a lock unlocks and restores 120 BPM", c.bpm, 120);
	check(std::fabs(c.sixteenth() - 6000) < 1e-6, "after reset(), one sixteenth is 6000 samples again", c.sixteenth(), 6000);

	// rearm() is the RESET-jack flush: it re-arms edge tracking only, keeping lock and tempo.
	ClockTracker r;
	r.setSampleRate(FS);
	r.reset();
	next = 100;
	for (int i = 0; i < 4 * 19863; i++) {
		bool e = i == (int)next;
		if (e) next += beat;
		r.process(e, 1);
	}
	check(r.locked && std::fabs(r.bpm - 145) < 1.5, "precondition: locked at 145 BPM before rearm()", r.bpm, 145);
	r.rearm();
	check(r.locked && std::fabs(r.bpm - 145) < 1.5, "rearm() keeps the lock and the last tempo", r.bpm, 145);
	r.process(true, 1);  // inside the 1 ms after rearm: ignored
	for (int i = 0; i < 1000; i++) r.process(false, 1);  // drain the ignore window
	// One more edge a whole second after the ignored one: a 60 BPM interval. If edge tracking had
	// survived rearm(), this would re-measure and move the tempo to 60; it must not.
	for (int i = 0; i < 48000; i++) r.process(false, 1);
	r.process(true, 1);
	check(r.locked && std::fabs(r.bpm - 145) < 1.5, "an edge inside the re-armed 1 ms window plus one more edge does not re-measure the tempo", r.bpm, 145);
	// The tracker is still live: a fresh pair of edges at 60 BPM measures the new tempo.
	for (int i = 0; i < 47999; i++) r.process(false, 1);
	r.process(true, 1);
	check(r.locked && std::fabs(r.bpm - 60) < 1.5, "after rearm, fresh edges re-lock at the new tempo (60 BPM)", r.bpm, 60);
}

static void testResetJackKeepsTempo() {
	// The RESET jack flushes history and restarts the LFO; unlike an ordinary load it keeps the
	// clock lock and the last tempo.
	Instrument inst = make(InstrumentParams{});
	for (int i = 0; i < 20000; i++) {
		InstrumentIn in;
		if (i == 100 || i == 100 + 19863) in.clock = 10.f;  // two 1 PPQN edges, 19863 samples apart
		inst.process(in);
	}
	check(inst.clock.locked && std::fabs(inst.clock.bpm - 145) < 1.5, "precondition: two 1 PPQN edges 19863 samples apart lock at 145 BPM", inst.clock.bpm, 145);
	InstrumentIn rst; rst.reset = 10.f;
	inst.process(rst);
	check(inst.clock.locked && std::fabs(inst.clock.bpm - 145) < 1.5, "a RESET-jack pulse keeps the lock and the last tempo", inst.clock.bpm, 145);
}

// ---------- TIME in the instrument ----------

static void testWarmReloadMatchesFresh() {
	// A warm reload must behave like a fresh construction, except for the memory frames and an
	// intentionally restored HOLD frame: live filter, follower, delay-history, EG, noise and clock
	// state from the old patch must not leak into the new one. VOCODER on, FREE mode, TIME 100%,
	// all levels 1, DLY 125 ms on every band, internal carrier on (SAW), HOLD off, memory empty.
	InstrumentParams p;
	p.vocoder = true; p.timeSync = false; p.time = 1.f; p.wave = Wave::SAW;
	for (int j = 0; j < kBands; j++) { p.level[j] = 1.f; p.lane[j].delayMs = 125.f; }
	Instrument warm = make(p);
	// Phase 1: delay history. A 1 kHz, 5 V peak burst for 50 ms fills every control delay; the
	// reload then runs 8.5 s of quiet input. The 125 ms history must be gone: gain[4] and |main|
	// stay exactly 0, and every output sample is bit-identical to a fresh instance.
	for (int i = 0; i < 2400; i++) {
		InstrumentIn in;
		in.program = 5.f * std::sin(2 * (float)kPi * 1000 * i / FS);
		warm.process(in);
	}
	warm.reset();
	Instrument fresh = make(p);
	bool bitIdentical = true;
	float gain4Pk = 0, mainPk = 0;
	for (int i = 0; i < 8500; i++) {
		InstrumentIn in;  // PROGRAM 0 V, everything else idle
		InstrumentOut a = warm.process(in);
		InstrumentOut b = fresh.process(in);
		gain4Pk = std::max(gain4Pk, warm.gain[4]);
		mainPk = std::max(mainPk, std::fabs(a.main));
		bitIdentical &= a.main == b.main && a.right == b.right && a.programOut == b.programOut
			&& a.eg == b.eg && a.progEnv == b.progEnv;
		for (int j = 0; j < kBands; j++) bitIdentical &= a.env[j] == b.env[j];
	}
	check(gain4Pk == 0.f, "warm reload: gain[4] stays exactly 0 over 8500 quiet samples", gain4Pk, 0);
	check(mainPk == 0.f, "warm reload: |main| stays exactly 0 over 8500 quiet samples", mainPk, 0);
	check(bitIdentical, "warm reload: main/right/env/eg/programOut bit-identical to a fresh instance");

	// Phase 2: clock lock. Two 1 PPQN edges 18000 samples apart lock at 160 BPM; the reload
	// unlocks the tracker and restores the 120 BPM default.
	Instrument clocked = make(p);
	for (int i = 0; i < 20000; i++) {
		InstrumentIn in;
		if (i == 100 || i == 100 + 18000) in.clock = 10.f;
		clocked.process(in);
	}
	check(clocked.clock.locked && std::fabs(clocked.clock.bpm - 160) < 1.5, "precondition: two 1 PPQN edges 18000 samples apart lock at 160 BPM", clocked.clock.bpm, 160);
	clocked.reset();
	check(!clocked.clock.locked && clocked.clock.bpm == 120.f, "warm reload: clock unlocked and back at 120 BPM", clocked.clock.bpm, 120);

	// Phase 3: saved HOLD. Drive envelopes open, press HOLD for >= 480 samples, snapshot the held
	// frame, then reset() + restoreHold() in adapter order. The restored frame drives ENV F at
	// scale 8 with HOLD asserted, and the run matches a fresh instance given the same restore.
	Instrument held = make(p);
	for (int i = 0; i < 4800; i++) {
		InstrumentIn in;
		in.program = 5.f * std::sin(2 * (float)kPi * 1000 * i / FS);
		held.process(in);
	}
	float snapshot[kBands];
	for (int i = 0; i < 480; i++) {
		InstrumentIn in; in.holdButton = true;
		in.program = 5.f * std::sin(2 * (float)kPi * 1000 * i / FS);
		held.process(in);
	}
	for (int j = 0; j < kBands; j++) snapshot[j] = held.analyzer.held(j);
	held.reset();
	held.restoreHold(snapshot);
	Instrument freshHold = make(p);
	freshHold.restoreHold(snapshot);
	bool holdOk = true, holdIdentical = true;
	for (int i = 0; i < 480; i++) {
		InstrumentIn in; in.holdButton = true;  // PROGRAM 0 V
		InstrumentOut a = held.process(in);
		InstrumentOut b = freshHold.process(in);
		holdOk &= held.analyzer.holding;
		for (int j = 0; j < kBands; j++) holdOk &= a.env[j] == 8.f * snapshot[j];
		holdIdentical &= a.main == b.main && a.right == b.right;
		for (int j = 0; j < kBands; j++) holdIdentical &= a.env[j] == b.env[j];
	}
	check(holdOk, "restored HOLD: holding, and o.env == 8 * held frame exactly on every sample");
	check(holdIdentical, "restored HOLD: main/right/env bit-identical to a fresh instance given the same restoreHold()");

	// Phase 4: memory kept. Capture a frame into a scratch instance, then confirm reset() leaves
	// the memory intact and the frame replays through a memMix = 1, delayMs = 0 instance as
	// gain[i] == level[i] * frame[i] on the first sample.
	Instrument rec = make(p);
	for (int i = 0; i < 4800; i++) {
		InstrumentIn in;
		in.program = 5.f * std::sin(2 * (float)kPi * 1000 * i / FS);
		rec.process(in);
	}
	{ InstrumentIn in; in.captureButton = true; rec.process(in); }
	Memory saved = rec.memory;
	Instrument warmMem = make(p);
	warmMem.memory = saved;
	warmMem.reset();
	check(warmMem.memory.valid[0] && warmMem.memory.frame[0][4] == saved.frame[0][4],
	      "reset() keeps the captured memory frame intact");
	InstrumentParams q = p; q.memMix = 1.f; q.timeSync = false; q.time = 1.f;
	for (int j = 0; j < kBands; j++) q.lane[j].delayMs = 0.f;
	Instrument play = make(q);
	play.memory = saved;
	play.process(InstrumentIn{});
	bool memOk = true;
	for (int j = 0; j < kBands; j++) memOk &= std::fabs(play.gain[j] - q.level[j] * saved.frame[0][j]) < 1e-6f;
	check(memOk, "a memory frame kept through reset() replays as level[i] * frame[i] with no PROGRAM");
}

static void testDelayedOpeningPlaysTheNewChord() {
	// Band 4 (830 Hz) answers one sixteenth late. The carrier is silent at the hit and only starts
	// half a sixteenth later: an audio delay would replay silence; the control delay plays the new note.
	const double six = 60.0 * FS / 145.0 / 4.0;
	auto run = [&](float delay16, double& stemEnergy, int& peakAt) {
		InstrumentParams p; p.vocoder = true; p.lane[3].delay16 = delay16;
		p.analysis.release = 0.005f;  // isolate the delay from the follower's own tail
		Instrument m = make(p);
		double next = 0;
		const int hit = 40000;
		stemEnergy = 0; peakAt = -1;
		float gpk = 0;
		for (int i = 0; i < 60000; i++) {
			InstrumentIn in;
			if (i == (int)next) { in.clock = 10.f; next += 4 * six; }
			if (i >= hit && i < hit + 480) in.program = 2.f * std::sin(2 * (float)kPi * 830 * (i - hit) / FS);
			in.aConnected = true;
			in.a = i >= hit + six / 2 ? 4.f * std::sin(2 * (float)kPi * 830 * i / FS) : 0.f;
			m.process(in);
			if (m.gain[3] > gpk) { gpk = m.gain[3]; peakAt = i - hit; }
			if (i >= hit + six / 2) stemEnergy += m.stem[3] * m.stem[3];
		}
	};
	double eDelayed, eDirect;
	int pkDelayed, pkDirect;
	run(1.f, eDelayed, pkDelayed);
	run(0.f, eDirect, pkDirect);
	check(std::fabs(pkDelayed - pkDirect - six) < 2, "band 4's gain peaks exactly one sixteenth later (samples)", pkDelayed - pkDirect, six);
	check(eDelayed > 20 * eDirect, "the delayed opening plays the carrier that sounds then (energy delayed vs direct)", eDelayed, eDirect);
}

// Samples until lane `lane`'s delayed control first exceeds 0.5 after a 230 Hz burst (band 1 source,
// routed to every lane by a fan-out route).
static int arrival(InstrumentParams p, int lane, float timeCv) {
	Instrument m = make(p);
	Route fan; fan.n = 10;
	for (int j = 0; j < 10; j++) fan.m[j][0] = 1.f;
	m.routes.a = fan;
	m.routes.prepare();
	for (int i = 0; i < 30000; i++) {
		InstrumentIn in;
		in.timeCv = timeCv;
		in.program = i < 2400 ? 3.f * std::sin(2 * (float)kPi * 230 * i / FS) : 0.f;
		m.process(in);
		if (m.timed[lane] > 0.5f) return i;
	}
	return -1;
}

static void testLockAndTimeMacro() {
	InstrumentParams p; p.vocoder = true; p.time = 0.f;  // 120 BPM before lock: 2 sixteenths = 12000
	p.lane[0].delay16 = 2; p.lane[0].lock = true;
	p.lane[1].delay16 = 2;
	int direct = arrival(p, 2, 0), locked = arrival(p, 0, 0), unlocked = arrival(p, 1, 0), half = arrival(p, 1, 5.f);
	check(std::abs(locked - direct - 12000) < 3, "a LOCKed lane keeps its 2 sixteenths with TIME at 0", locked - direct, 12000);
	check(unlocked == direct, "an unlocked lane follows TIME = 0 (no delay)", unlocked - direct);
	check(std::abs(half - direct - 6000) < 3, "TIME CV +5 V on a panel at 0 gives 50% (1 of 2 sixteenths)", half - direct, 6000);
	InstrumentParams f = p; f.timeSync = false; f.time = 1.f; f.lane[1].delayMs = 250;
	int ms = arrival(f, 1, 0);
	check(std::abs(ms - direct - 12000) < 3, "free mode: 250 ms = 12000 samples", ms - direct, 12000);
}

// ---------- MEMORY ----------

static void testMemory() {
	Memory mem;
	float a[kBands], out[kBands];
	for (int i = 0; i < kBands; i++) a[i] = 0.1f * (i + 1);
	bool mask[kBands] = {};
	mask[2] = true;
	mem.capture(4, a, mask);
	mem.read(4 * 10.f / 15, false, out);
	bool maskOk = out[2] == a[2];
	for (int i = 0; i < kBands; i++) if (i != 2) maskOk &= out[i] == 0.f;
	check(maskOk, "a masked CAPTURE writes only chosen components; a new slot starts at zero");
	mem.read(7 * 10.f / 15, false, out);
	bool empty = true;
	for (float v : out) empty &= v == 0.f;
	check(empty && !mem.valid[7], "an empty slot reads as zeros and is marked empty");
	check(Memory::slotAt(0) == 0 && Memory::slotAt(10.f / 15) == 1 && Memory::slotAt(10) == 15 && Memory::slotAt(12) == 15,
	      "ADDRESS 0..10 V maps to slots 1..16, clamped at the last");
	float b[kBands];
	for (int i = 0; i < kBands; i++) b[i] = 1.f;
	mem.capture(0, a, nullptr); mem.capture(1, b, nullptr);
	mem.read(10.f / 15 * 0.5f, true, out);
	check(std::fabs(out[0] - 0.55f) < 1e-6, "scan mode interpolates adjacent frames", out[0], 0.55);
}

static void testAfterimage() {
	// Capture kick, metal and hat shapes into frames 1-3, "save" (memory is plain data), reload into
	// a fresh instrument with PROGRAM disconnected, MEM full, address 0 / 0.667 / 1.333 V stepped.
	InstrumentParams p; p.vocoder = true;
	Instrument rec = make(p);
	auto hit = [&](int slot, float hz, float amp) {
		for (int i = 0; i < 4800; i++) {
			InstrumentIn in;
			in.program = amp * std::sin(2 * (float)kPi * hz * i / FS);
			in.address = slot * 10.f / 15.f;
			in.capture = i == 1000 ? 10.f : 0.f;  // 21 ms in
			rec.process(in);
		}
		for (int i = 0; i < 4800; i++) rec.process(InstrumentIn{});
	};
	hit(0, 120, 4); hit(1, 1700, 3); hit(2, 5400, 3);
	check(rec.memory.valid[0] && rec.memory.valid[1] && rec.memory.valid[2] && !rec.memory.valid[3], "three CAPTUREs filled slots 1-3 only");

	Memory saved = rec.memory;
	InstrumentParams q = p; q.memMix = 1.f;
	Instrument play = make(q);
	play.memory = saved;
	bool exact = true;
	for (int s = 0; s < 3; s++) {
		InstrumentIn in; in.address = s * 10.f / 15.f;
		play.process(in);
		for (int j = 0; j < kBands; j++) exact &= std::fabs(play.gain[j] - 0.7f * saved.frame[s][j]) < 1e-6f;
	}
	check(exact, "reloaded frames play with no PROGRAM: band gains equal the stored shapes");
	check(saved.frame[0][0] > saved.frame[0][5] && saved.frame[1][5] > saved.frame[1][0] && saved.frame[2][9] > saved.frame[2][2],
	      "the shapes differ: low for the kick, mids for the metal, top for the hat");

	InstrumentParams e = q; e.egMode = true;
	Instrument eg = make(e);
	eg.memory = saved;
	double egPk = 0;
	for (int i = 0; i < 4800; i++) { InstrumentIn in; in.address = (i / 1600) * 10.f / 15.f; egPk = std::max(egPk, (double)eg.process(in).eg); }
	check(egPk == 0, "a memory change alone never retriggers the EG");

	Instrument hl = make(p);
	for (int i = 0; i < 4800; i++) { InstrumentIn in; in.program = 3.f * std::sin(2 * (float)kPi * 1700 * i / FS); hl.process(in); }
	for (int i = 0; i < 4800; i++) {
		InstrumentIn in; in.holdButton = true; in.program = 3.f * std::sin(2 * (float)kPi * 120 * i / FS);
		in.captureButton = i == 4700;
		hl.process(in);
	}
	check(hl.memory.frame[0][0] > hl.memory.frame[0][5] && hl.analyzer.env[5] > hl.analyzer.env[0],
	      "CAPTURE under HOLD samples LIVE (the new low tone), not the held frame");
}

// ---------- routing CV, sources, buses, stereo ----------

static void testRouteMorphCv() {
	InstrumentParams p; p.vocoder = true;
	Instrument m = make(p);
	m.routes.b = Route::mirror(10);
	m.routes.prepare();
	for (int i = 0; i < 4800; i++) {
		InstrumentIn in; in.program = 3.f * std::sin(2 * (float)kPi * 230 * i / FS); in.routeCv = 10.f;
		m.process(in);
	}
	check(m.routed[9] == m.source[0] && m.routed[0] == m.source[9] && m.source[0] > 0.5f, "ROUTE CV +10 V reaches route B (mirror: band 1 -> band 10)");
}

static void testSourcesAndBuses() {
	InstrumentParams p; p.lane[0].a = 0; p.lane[0].b = 1;
	p.lane[5].a = 2; p.lane[5].b = 2;  // normalized to 0.5 / 0.5
	Instrument m = make(p);
	double s0 = 0, s1 = 0;
	for (int i = 0; i < 4800; i++) { m.process(InstrumentIn{}); s0 = std::max(s0, (double)std::fabs(m.stem[0])); s1 = std::max(s1, (double)std::fabs(m.stem[1])); }
	check(s0 == 0 && s1 > 0.01, "a lane set to B stays silent with B unpatched while A lanes sound", s0, s1);
	check(m.params().lane[5].a == 0.5f && m.params().lane[5].b == 0.5f, "lane source weights are normalized to sum <= 1");

	Instrument x = make(InstrumentParams{});
	double ex = 0, other = 0;
	for (int i = 0; i < 4800; i++) {
		InstrumentIn in; in.exciteChannels = 1; in.excitePoly[0] = 0.f;
		x.process(in);
		ex = std::max(ex, (double)std::fabs(x.stem[0])); other = std::max(other, (double)std::fabs(x.stem[1]));
	}
	check(ex == 0 && other > 0.01, "a 1-channel EXCITE bus replaces lane 1 only", ex, other);

	Instrument c = make(InstrumentParams{});
	InstrumentIn in; in.ctrlChannels = 3; in.ctrlPoly[0] = 8; in.ctrlPoly[1] = 4; in.ctrlPoly[2] = 0;
	in.bandCvConnected[1] = true; in.bandCv[1] = 8;
	c.process(in);
	check(c.gain[0] == 0.7f && c.gain[1] == 0.7f && c.gain[2] == 0.f && c.gain[3] == 0.7f,
	      "CTRL POLY overrides only its present lanes; an individual cable takes priority");
}

static void testStereo() {
	InstrumentParams p; p.lane[4].pan = 1.f;
	for (int j = 0; j < kBands; j++) if (j != 4) p.level[j] = 0.f;
	Instrument m = make(p), mono = make(p);
	double maxErr = 0, monoErr = 0;
	for (int i = 0; i < 4800; i++) {
		InstrumentIn st; st.rConnected = true;
		auto o = m.process(st);
		auto u = mono.process(InstrumentIn{});
		double s = 5 * 0.35 * m.stem[4];
		maxErr = std::max({maxErr, (double)std::fabs(o.main), std::fabs(o.right - std::sqrt(2.0) * s)});
		monoErr = std::max(monoErr, std::fabs(u.main - std::sqrt(2.0) / 2 * s));
	}
	check(maxErr < 1e-5, "hard right: L silent, R = sqrt 2 x stem", maxErr);
	check(monoErr < 1e-5, "R unpatched: L carries the half-sum of both buses", monoErr);

	Instrument k = make(InstrumentParams{});
	bool same = true;
	for (int i = 0; i < 480; i++) { InstrumentIn in; in.rConnected = true; auto o = k.process(in); same &= o.main == o.right; }
	check(same, "centred lanes: unity on each side, L = R");
}

static void testCpu() {
	// Everything on: dense morph, scanning memory, all lanes delayed, LFO, stereo.
	InstrumentParams p; p.vocoder = true; p.memMix = 0.5f; p.memScan = true; p.routeMorph = 0.5f;
	p.synth.lfoAmount = 1; p.synth.lfoRate = 3;
	for (int j = 0; j < kBands; j++) { p.lane[j].delay16 = (float)(j % 3 + 1); p.lane[j].pan = j % 2 ? 0.5f : -0.5f; p.lane[j].n = 0.2f; }
	Instrument m = make(p);
	m.routes.a = Route::rotateFrac(10, 2.5f);
	m.routes.b = Route::rotateFrac(10, 6.3f);
	m.routes.prepare();
	for (int s = 0; s < 16; s++) { float v[kBands]; for (int i = 0; i < kBands; i++) v[i] = 0.05f * ((s + i) % 10); m.memory.capture(s, v, nullptr); }
	auto t0 = std::chrono::steady_clock::now();
	double acc = 0;
	for (int i = 0; i < 480000; i++) {
		InstrumentIn in; in.program = 3.f * std::sin(0.05f * i); in.address = 5.f + 5.f * std::sin(i * 1e-4f); in.rConnected = true;
		acc += m.process(in).main;
	}
	double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
	check(std::isfinite(acc), "everything on for 10 s stays finite");
	std::printf("      cpu: %.2f%% of one core at 48 kHz, worst routing + memory scan + 10 delays + LFO\n", 100 * secs / 10);
}

int main() {
	std::printf("-- TIME: delay lines and clock\n");
	testDelayLine();
	testClock();
	std::printf("-- load: clock reset, warm reload\n");
	testClockResetAndRearm();
	testResetJackKeepsTempo();
	testWarmReloadMatchesFresh();
	testDelayedOpeningPlaysTheNewChord();
	testLockAndTimeMacro();
	std::printf("-- MEMORY\n");
	testMemory();
	testAfterimage();
	std::printf("-- ROUTE CV, sources, buses, stereo\n");
	testRouteMorphCv();
	testSourcesAndBuses();
	testStereo();
	testCpu();
	std::printf("\n%d/%d checks passed\n", checks - failures, checks);
	return failures ? 1 : 0;
}
