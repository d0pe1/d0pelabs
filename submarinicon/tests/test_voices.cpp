// SUBMARINICON stage 5: voices. Lead voice leading, Learn, strum, the PM and
// modal engines, poly EXT returns, event re-strikes, MIDI, user wavetables.
// SPDX-License-Identifier: GPL-3.0-or-later
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

#include <submarinicon/scenes.hpp>

using namespace submarinicon;

static int checks = 0, failures = 0;
#define CHECK(cond, ...)                                       \
	do {                                                       \
		checks++;                                              \
		if (!(cond)) {                                         \
			failures++;                                        \
			std::printf("FAIL %s:%d: ", __FILE__, __LINE__);   \
			std::printf(__VA_ARGS__);                          \
			std::printf("\n");                                 \
		}                                                      \
	} while (0)

static std::unique_ptr<Instrument> make(const Params& p) {
	auto in = std::make_unique<Instrument>();
	in->p = p;
	in->setSampleRate(48000.0);
	in->clearLive();
	return in;
}
static Params plain() {
	Params p = dubScene(2);
	p.bpm = 120.f;
	p.rhythm[1] = knobForDen(1);
	p.routes[1] = 2u;
	p.autoRhythm = -1;
	p.accentRhythm = -1;
	p.slot[4].engine = Engine::SawVa;
	return p;
}
static void run(Instrument& ins, int n, const Inputs& in = Inputs{}) {
	for (int i = 0; i < n; ++i) ins.process(in);
}

// The leadAssign cost rule on the design's example: minor 9 -> sus 9 moves
// one voice two semitones, the others stay put.
static void testLeadAssign() {
	const Voicing a = shapeVoicing(Min9NoRoot), b = shapeVoicing(Sus9NoRoot);
	int from[kMaxTones], oct[kMaxTones];
	leadAssign(a.semi, a.id, a.count, b.semi, b.id, b.count, from, oct);
	CHECK(from[0] == 0 && from[1] == 1 && from[2] == 2 && from[3] == 3, "identity mapping");
	CHECK(oct[0] == 0 && oct[1] == 0 && oct[2] == 0 && oct[3] == 0, "no octave moves");
	// Single (A) -> minor 9: the one voice continues into the nearest tone.
	const Voicing s = shapeVoicing(Single);
	leadAssign(s.semi, s.id, 1, a.semi, a.id, a.count, from, oct);
	int cont = 0;
	for (int j = 0; j < a.count; ++j) cont += from[j] >= 0;
	// A to G an octave down costs 2 + 0.35 + 0.10 = 2.45, less than A to C (3).
	CHECK(cont == 1 && from[1] == 0 && oct[1] == -1, "one continuation: A into G2, the rest births");
	// More old than new: G3 and B3 tie for A3 (2.45 each): the lower old ID wins.
	leadAssign(a.semi, a.id, a.count, s.semi, s.id, 1, from, oct);
	CHECK(from[0] == 1 && oct[0] == 1, "A3 continues from G3: %d %d", from[0], oct[0]);
}

// Lead in the instrument: common tones keep their phase, the moving voice glides.
static void testLead() {
	Params p = plain();
	p.slot[4].shape = Min9NoRoot;
	p.slot[4].change = Change::Lead;
	p.slot[4].leadGlide = 0.05f;
	p.stepData[1][1].shape = Sus9NoRoot;
	auto ins = make(p);
	run(*ins, 6000);  // samples 0..5999; step 2 strikes on sample 6000
	SlotState& st = ins->slot[4];
	double before[4];
	for (int i = 0; i < 4; ++i) before[i] = st.osc[i].phase;
	ins->process(Inputs{});  // the strike
	const double inc = 110.0 / 48000.0;
	// The voice at tone 1 (G3) kept running: its phase advanced by one step.
	const double expect = std::fmod(before[1] + inc * std::exp2(10.0 / 12), 1.0);
	CHECK(std::fabs(st.osc[1].phase - expect) < 1e-9, "common tone keeps its phase");
	CHECK(st.gliding, "the moving voice glides");
	CHECK(std::fabs(st.logRatio[0] - 3.0 / 12) < 0.01 && std::fabs(st.logTarget[0] - 5.0 / 12) < 1e-9, "C3 heads for D3");
	run(*ins, 4800);
	CHECK(std::fabs(st.logRatio[0] - 5.0 / 12) < 1e-4, "arrived after 100 ms");
	// Hit mode: a jump.
	Params h = p;
	h.slot[4].change = Change::Hit;
	auto j = make(h);
	run(*j, 6001);
	CHECK(!j->slot[4].gliding && std::fabs(j->slot[4].logRatio[0] - 5.0 / 12) < 1e-9, "hit jumps");
	// Births ramp in, deaths fade out after the new voices.
	Params b = plain();
	b.slot[4].shape = Single;
	b.slot[4].change = Change::Lead;
	b.stepData[1][1].shape = Min9NoRoot;
	b.stepData[1][2].shape = Single;
	auto k = make(b);
	run(*k, 6001);
	SlotState& sk = k->slot[4];
	int born = 0;
	for (int n = 0; n < sk.voices; ++n) born += sk.vg[n] < 0.2f;
	CHECK(sk.voices == 4 && born == 3, "three births ramp in: %d", born);
	run(*k, 6000);
	CHECK(sk.voices == 1 && sk.dying == 3, "three deaths fade: %d", sk.dying);
	run(*k, 600);
	CHECK(sk.dying == 0, "gone after 5 ms");
}

// Learn: a poly pitch cable becomes the slot's chord.
static void testLearn() {
	Params p = plain();
	p.slot[4].shape = Learned;
	p.learnSlot = 4;
	auto ins = make(p);
	Inputs in;
	// Relative to the anchor (A2 = 110 Hz): a major triad plus a doubled third.
	const double a = voltsFor(110.0);
	const float v[5] = {float(a), float(a + 4.0 / 12), float(a + 7.0 / 12), float(a + 4.0 / 12 + 1e-5), float(a + 1.0)};
	for (int i = 0; i < 5; ++i) in.learnPitch[i] = v[i];
	in.learnChannels = 5;
	in.learnTrig = 10.f;
	ins->process(in);
	CHECK(ins->learned[4].count == 4, "deduplicated: %d", ins->learned[4].count);
	CHECK(std::fabs(ins->learned[4].semi[1] - 4.0) < 1e-3 && std::fabs(ins->learned[4].semi[3] - 12.0) < 1e-3, "intervals");
	in.learnTrig = 0.f;
	run(*ins, 6000, in);
	CHECK(ins->slot[4].tones == 4 && std::fabs(ins->slot[4].toneSemi[2] - 7.0) < 1e-3, "the strike plays it");
	// Lowest mode, and an empty cable leaves the chord alone.
	Params q = p;
	q.learnLowest = true;
	auto l = make(q);
	Inputs e;
	e.learnPitch[0] = 1.f;
	e.learnPitch[1] = 1.25f;
	e.learnChannels = 2;
	e.learnTrig = 10.f;
	l->process(e);
	CHECK(l->learned[4].count == 2 && l->learned[4].semi[0] == 0.0 && std::fabs(l->learned[4].semi[1] - 3.0) < 1e-3, "lowest");
	Inputs none;
	none.learnTrig = 0.f;
	l->process(none);
	none.learnTrig = 10.f;
	l->process(none);
	CHECK(l->learned[4].count == 2, "empty cable keeps the chord");
	Voicing big;
	float many[12];
	for (int i = 0; i < 12; ++i) many[i] = float(i) / 12.f;
	bool over = false;
	learnVoicing(many, 12, 0.0, false, big, &over);
	CHECK(big.count == 8 && over, "first eight kept, overflow reported");
}

// Strum: ranks start apart, all copies of a tone together.
static void testStrum() {
	Params p = plain();
	p.slot[4].shape = Min9NoRoot;
	p.slot[4].copies = 3;
	p.slot[4].strumMs = 30.f;
	p.slot[4].strumDir = StrumDir::Up;
	auto ins = make(p);
	ins->process(Inputs{});
	const SlotState& st = ins->slot[4];
	// 0, 10, 20, 30 ms (one sample already counted down in the strike's own sample).
	CHECK(st.startDelay[0] == 0 && st.startDelay[3] == 479 && st.startDelay[9] == 1439 && st.startDelay[11] == 1439, "up: %d %d %d",
	      st.startDelay[3], st.startDelay[9], st.startDelay[11]);
	CHECK(st.vg[9] == 0.f, "the top waits");
	run(*ins, 1500);
	CHECK(st.vg[9] > 0.f, "then enters");
	Params d = p;
	d.slot[4].strumDir = StrumDir::OutsideIn;
	auto o = make(d);
	o->process(Inputs{});
	CHECK(o->slot[4].startDelay[0] == 0 && o->slot[4].startDelay[9] == 0 && o->slot[4].startDelay[3] > 0, "outside in");
}

static double rmsOf(Instrument& ins, int n, bool stab = true) {
	double e = 0.0;
	for (int i = 0; i < n; ++i) {
		const Outputs o = ins.process(Inputs{});
		const double x = stab ? o.stabL : o.mainL;
		e += x * x;
	}
	return std::sqrt(e / n);
}

// PM and modal: they sound, stay finite and bounded; modal rings out.
static void testEngines() {
	for (Engine e : {Engine::Pm, Engine::Modal}) {
		Params p = plain();
		p.slot[4].engine = e;
		p.slot[4].shape = Min9NoRoot;
		p.slot[4].copies = 3;
		p.slot[4].pmRatio = 0.5724f;
		p.slot[4].pmIndex = 2.2f;
		auto ins = make(p);
		bool ok = true;
		double energy = 0.0;
		for (int n = 0; n < 48000; ++n) {
			const Outputs o = ins->process(Inputs{});
			ok = ok && std::isfinite(o.stabL) && std::fabs(o.mainL) <= 5.f;
			energy += o.stabL * o.stabL;
		}
		CHECK(ok && energy > 10.0, "%s sounds: %g", engineName(int(e)), energy);
	}
	CHECK(std::fabs(pmRatio(0.5724f) - 2.01) < 0.01, "PM ratio knob: %g", pmRatio(0.5724f));
	// Modal: a struck tone decays toward silence after its T60.
	Params m = plain();
	m.slot[4].engine = Engine::Modal;
	m.slot[4].decay = 0.3f;
	m.rhythm[1] = knobForDen(16);
	auto mi = make(m);
	const double early = rmsOf(*mi, 4800), late = rmsOf(*mi, 4800 * 6);
	CHECK(early > 0.01 && late < early * 0.05, "modal decays: %g %g", early, late);
	// Capacity weights: modal costs 4 per copy.
	Params c = plain();
	c.slot[4].engine = Engine::Modal;
	c.slot[4].shape = Min9NoRoot;
	c.slot[4].copies = 7;
	c.capacity = 48;
	auto ci = make(c);
	ci->process(Inputs{});
	CHECK(ci->slot[4].copies == 1, "modal 4 x 7 x 4 > 48: one copy each: %d", ci->slot[4].copies);
}

// Poly EXT: channel i is tone i; a mono feed sounds once.
static void testExt() {
	Params p = plain();
	p.slot[4].engine = Engine::External;
	p.slot[4].shape = Min9NoRoot;
	auto ins = make(p);
	Inputs in;
	in.extChannels[1] = 2;
	in.extPoly[1][0] = 1.f;
	in.extPoly[1][1] = 1.f;
	ins->process(in);
	double l, r, m;
	ins->renderSlot(4, 48000.0, 1.0, in, l, r, m);
	const double two = m;
	in.extPoly[1][1] = 0.f;
	ins->renderSlot(4, 48000.0, 1.0, in, l, r, m);
	CHECK(two > m * 1.5 && m > 0.0, "two channels into two tones");
	Inputs mono;
	mono.ext[1] = 2.5f;
	mono.extChannels[1] = 1;
	ins->renderSlot(4, 48000.0, 1.0, mono, l, r, m);
	CHECK(std::fabs(m - 0.5) < 1e-9, "mono once: %g", m);
}

// Re-strikes: a sent stab returns as events, quieter each time, at most four
// generations; Stop ends them.
static void testRestrike() {
	Params p = dubScene(5);
	p.echoMode = EchoMode::Restrike;
	p.routes[1] = 4u;  // R3 only: every stab is sent (AUTO R3)
	p.feedback = 0.8f;
	auto ins = make(p);
	int re = 0;
	bool sent = false;
	for (int n = 0; n < 48000 * 3; ++n) {
		const Outputs o = ins->process(Inputs{});
		re += o.restrikes;
		sent = sent || o.sending;
	}
	CHECK(re > 4, "re-strikes played: %d", re);
	CHECK(!sent, "Restrike mode sends no audio");
	CHECK(ins->delay.valid == 0 || ins->delay.tap(ins->delay.bl, 100.0) == 0.0, "the audio echo stays empty");
	// Stop: nothing more.
	Inputs stop;
	stop.playButton = true;
	ins->process(stop);
	int after = 0;
	for (int n = 0; n < 48000; ++n) after += ins->process(Inputs{}).restrikes;
	CHECK(after == 0 && ins->nrq == 0, "stop ends them");
	// Generations stay within four.
	auto g = make(p);
	g->scheduleRestrike(4, Min9NoRoot, 1.f, kMaxGenerations + 1, 10.0);
	CHECK(g->nrq == 0, "no fifth generation");
}

// MIDI: transpose while running, play while stopped, bend, divisor and logic
// replacements with takeover, the 24-ppqn clock.
static void testMidi() {
	Params p = plain();
	auto ins = make(p);
	ins->process(Inputs{});
	ins->midi.noteOn(67, 100);
	ins->process(Inputs{});
	CHECK(std::fabs(ins->pitch[1].parentHz - 660.0 * std::exp2(7.0 / 12)) < 0.05, "transpose +7: %g", ins->pitch[1].parentHz);
	ins->midi.bend(16383);
	ins->process(Inputs{});
	CHECK(std::fabs(ins->pitch[0].parentHz - 660.0 * std::exp2((7.0 + 2.0 * 8191.0 / 8192.0) / 12)) < 0.05, "bend");
	ins->midi.bend(8192);
	ins->midi.noteOff(67);
	ins->process(Inputs{});
	CHECK(std::fabs(ins->pitch[0].parentHz - 660.0 * std::exp2(7.0 / 12)) < 0.05, "transpose latches after release");
	// CC 105: B1 divisor = 16 - 40 / 8 = 11, until the knob moves.
	ins->midi.cc(105, 40);
	ins->process(Inputs{});
	CHECK(ins->pitch[1].den[0] == 11, "CC 105: %d", ins->pitch[1].den[0]);
	ins->p.group[1].sub[0] += 0.01f;
	ins->process(Inputs{});
	CHECK(ins->pitch[1].den[0] == 6, "the knob reclaims it: %d", ins->pitch[1].den[0]);
	// CC 113: ONE (XOR).
	ins->midi.cc(113, 100);
	ins->process(Inputs{});
	CHECK(ins->pattern.logic[0] == Logic::One && ins->pattern.logic[1] == Logic::One, "CC 113");
	// Contour takeover: CC 29 replaces the amp decay until its knob moves.
	ins->midi.cc(29, 127);
	ins->midi.cc(61, 127);  // LSB: exactly the top
	ins->process(Inputs{});
	for (int n = 0; n < 16; ++n) ins->process(Inputs{});
	CHECK(ins->dA == int(std::lround(decaySeconds(1.f) * 48000.0)), "CC 29 decay");
	// Stopped: a note plays (manual trigger with gate).
	Params s = plain();
	auto st = make(s);
	Inputs stop;
	stop.playButton = true;
	st->process(stop);
	st->process(Inputs{});
	st->midi.noteOn(60, 100);
	const Outputs o = st->process(Inputs{});
	CHECK(o.trigger > 0.f && st->egs.vca.stage == Contour::Attack, "a note while stopped plays");
	// Clock: 24 per quarter, every 6th a tick; Start resets to step 1.
	auto c = make(plain());
	Inputs mc;
	mc.midiClockPresent = true;
	mc.midiStart = true;
	c->process(mc);
	mc.midiStart = false;
	int ticks = 0;
	for (int n = 0; n < 48 * 1000; ++n) {
		mc.midiPulse = n % 1000 == 0;
		ticks += c->process(mc).tick;
	}
	CHECK(ticks == 8, "48 clocks, 8 ticks: %d", ticks);
	CHECK(std::fabs(c->transport.clock.quarterSeconds() - 24000.0 / 48000.0) < 1e-9, "quarter from MIDI clock");
}

// A user wavetable replaces the study bank, with a 5 ms crossfade.
static void testUserTable() {
	std::vector<fdam::WavetableBank::Spectrum> spectra(2, fdam::WavetableBank::Spectrum(fdam::WavetableBank::kMaxHarmonic + 1));
	spectra[0][1] = 1.0;
	spectra[1][3] = 1.0;
	fdam::WavetableBank bank(spectra, {"sine", "third"}, true);
	Params p = plain();
	p.slot[4].engine = Engine::Table;
	auto a = make(p), b = make(p);
	run(*a, 2000);
	run(*b, 2000);
	b->table[4] = &bank;
	double diff = 0.0;
	bool fin = true;
	for (int n = 0; n < 4800; ++n) {
		const Outputs x = a->process(Inputs{}), y = b->process(Inputs{});
		diff = std::max(diff, double(std::fabs(x.stabL - y.stabL)));
		fin = fin && std::isfinite(y.stabL);
	}
	CHECK(diff > 0.01 && fin, "the user table sounds different: %g", diff);
	CHECK(b->tableFade[4] == 1.0, "crossfade done");
	CHECK(std::fabs(userTableSample(bank, 0.0, 0.001, 0.0) - 1.f) < 1e-3, "frame 0 is the fundamental (cosine phase)");
}

int main() {
	testLeadAssign();
	testLead();
	testLearn();
	testStrum();
	testEngines();
	testExt();
	testRestrike();
	testMidi();
	testUserTable();
	std::printf("test_voices: %d/%d checks passed\n", checks - failures, checks);
	return failures ? 1 : 0;
}
