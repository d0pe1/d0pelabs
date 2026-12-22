// SUBMARINICON stage 5: step memory. Gates and rests, probability, ties,
// ratchets, glide, locks, shape and velocity per step (DESIGN.md §9.4).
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

// A plain scene: 120 BPM (6000 samples a tick), lane B on R2 = /1 (every
// tick), B1 a Stab single saw struck by lane B.
static Params plain() {
	Params p = dubScene(2);
	p.bpm = 120.f;
	p.rhythm[1] = knobForDen(1);
	p.routes[1] = 2u;
	p.slot[4].shape = Single;
	p.autoRhythm = -1;
	p.accentRhythm = -1;
	return p;
}

struct Run {
	std::vector<int> strikes;  // samples where B1 was struck
	std::vector<int> seqClk;   // lane B step clocks
	std::vector<Outputs> outs;
};
static Run run(Instrument& ins, int samples, Inputs in = Inputs{}) {
	Run r;
	int last = 1 << 30;
	bool clkHigh = false;
	for (int n = 0; n < samples; ++n) {
		const Outputs o = ins.process(in);
		if (ins.slot[4].sinceStrike < last) r.strikes.push_back(n);
		last = ins.slot[4].sinceStrike;
		if (o.seqClk[1] > 0.f && !clkHigh) r.seqClk.push_back(n);
		clkHigh = o.seqClk[1] > 0.f;
		r.outs.push_back(o);
	}
	return r;
}

// A rest still moves the lane and clocks SEQ, but articulates nothing.
static void testGate() {
	Params p = plain();
	p.stepData[1][1].gate = false;
	auto ins = make(p);
	const Run r = run(*ins, 24001);
	CHECK(r.strikes == std::vector<int>({0, 12000, 18000, 24000}), "strikes skip the rest: %zu", r.strikes.size());
	CHECK(r.seqClk.size() == 5, "SEQ clock on all five steps (0..24000), the rest too: %zu", r.seqClk.size());
}

// Probability: one draw per scheduled step, deterministic, about the rate.
static void testProbability() {
	Params p = plain();
	for (int i = 0; i < 4; ++i) p.stepData[1][i].prob = 0.5f;
	auto a = make(p), b = make(p);
	const Run ra = run(*a, 6000 * 400), rb = run(*b, 6000 * 400);
	CHECK(ra.strikes == rb.strikes, "deterministic");
	const double rate = double(ra.strikes.size()) / 400.0;
	CHECK(rate > 0.42 && rate < 0.58, "about half: %.3f", rate);
	// Probability 0 never sounds, 1 always.
	for (int i = 0; i < 4; ++i) p.stepData[1][i].prob = 0.f;
	auto z = make(p);
	CHECK(run(*z, 6000 * 20).strikes.empty(), "prob 0 silent");
	CHECK(drawUnit(1, 0, 5) == drawUnit(1, 0, 5) && drawUnit(1, 0, 5) != drawUnit(1, 1, 5), "streams per lane");
}

// A tie carries the previous sounding step: no new strike; a tie from a rest
// is an ordinary attack. The pitch still moves on a tie.
static void testTie() {
	Params p = plain();
	p.group[1].steps[1] = 7.f / 12.f;
	p.stepData[1][1].tie = true;   // tied to step 1: no strike at 6000
	p.stepData[1][2].gate = false;
	p.stepData[1][3].tie = true;   // tie from a rest: strikes at 18000
	auto ins = make(p);
	const Run r = run(*ins, 24001);
	CHECK(r.strikes == std::vector<int>({0, 18000, 24000}), "tie strikes %zu", r.strikes.size());
	CHECK(std::fabs(r.outs[6100].anchorHz[4] - 110.0 * std::exp2(7.0 / 12)) < 0.01, "a tie moves the pitch: %g", r.outs[6100].anchorHz[4]);
}

// Ratchets: hits spread over the predicted step; Stop cancels what is pending.
static void testRatchets() {
	Params p = plain();
	p.stepData[1][0].hits = 3;
	auto ins = make(p);
	const Run r = run(*ins, 6001);
	CHECK(r.strikes == std::vector<int>({0, 2000, 4000, 6000}), "3 hits in a 6000-sample step: %zu", r.strikes.size());
	// Lane B every second tick: the step lasts 12000 samples.
	Params q = plain();
	q.rhythm[1] = knobForDen(2);
	q.stepData[1][0].hits = 4;
	auto b = make(q);
	const Run rb = run(*b, 12001);
	CHECK(rb.strikes == std::vector<int>({0, 3000, 6000, 9000, 12000}), "4 hits over two ticks: %zu", rb.strikes.size());
	// Stop at 2500 cancels the hits at 3000, 6000, 9000.
	auto c = make(q);
	Inputs in;
	std::vector<int> s;
	int last = 1 << 30;
	for (int n = 0; n < 12001; ++n) {
		in.playButton = n == 2500;
		c->process(in);
		if (c->slot[4].sinceStrike < last) s.push_back(n);
		last = c->slot[4].sinceStrike;
	}
	CHECK(s == std::vector<int>({0}), "stop cancels pending hits: %zu", s.size());
	// Each hit is a lane articulation (the classic contours see it too).
	Params d = plain();
	d.stepData[1][0].hits = 2;
	auto e = make(d);
	int sounds = 0;
	for (int n = 0; n < 5999; ++n) sounds += e->process(Inputs{}).laneSound[1];
	CHECK(sounds == 2, "lane sounds twice: %d", sounds);
}

// Glide: the parent moves in log frequency over the glide time.
static void testGlide() {
	Params p = plain();
	p.group[1].steps[1] = 1.f;  // an octave (range 1)
	p.stepData[1][1].glide = true;
	p.glideSeconds = 0.02f;
	auto ins = make(p);
	const Run r = run(*ins, 12000);
	const double a = r.outs[6000 + 48].anchorHz[4], b = r.outs[6000 + 240].anchorHz[4], c = r.outs[6000 + 5000].anchorHz[4];
	CHECK(a > 110.5 && a < 180.0, "starts gliding: %g", a);
	CHECK(b > a && b < 219.0, "still gliding at 5 ms: %g", b);
	CHECK(std::fabs(c - 220.0) < 0.05, "arrives: %g", c);
	// Without the flag the step lands at once.
	Params q = plain();
	q.group[1].steps[1] = 1.f;
	auto j = make(q);
	const Run rj = run(*j, 6100);
	CHECK(std::fabs(rj.outs[6001].anchorHz[4] - 220.0) < 0.01, "jump: %g", rj.outs[6001].anchorHz[4]);
}

// Locks: last until the lane's next accepted step, a rest included.
static void testLocks() {
	Params p = plain();
	p.stepData[1][1].locks[0] = {LockDen1, 3.f};  // B1 = 660 / 3 on step 2
	p.stepData[1][1].locks[1] = {LockCutoff, 2.f};
	p.stepData[1][2].gate = false;                 // a rest ends the locks
	auto ins = make(p);
	const Run r = run(*ins, 18100);
	CHECK(r.outs[3000].den[4] == 6 && r.outs[6100].den[4] == 3 && r.outs[12100].den[4] == 6, "divisor lock %d %d %d",
	      r.outs[3000].den[4], r.outs[6100].den[4], r.outs[12100].den[4]);
	// Send lock: AUTO off, the step's stab goes to the echo anyway.
	Params s = plain();
	s.stepData[1][2].locks[0] = {LockSend, 1.f};
	auto t = make(s);
	const Run rs = run(*t, 18100);
	CHECK(!rs.outs[6100].sending && rs.outs[12100].sending && !rs.outs[18050].sending, "send lock");
	// Width lock: the strike's copies spread as locked.
	Params w = plain();
	w.slot[4].copies = 5;
	w.slot[4].width = 0.f;
	w.stepData[1][1].locks[0] = {LockWidth, 1.f};
	auto x = make(w);
	run(*x, 100);
	CHECK(x->slot[4].gL[0] == x->slot[4].gR[0], "no width before the lock");
	run(*x, 6000);
	CHECK(x->slot[4].gL[0] > x->slot[4].gR[0] * 1.5f, "width lock pans the outer copy");
	// Decay lock doubles the contour.
	Params dcy = plain();
	dcy.stepData[1][0].locks[0] = {LockDecay, 1.f};
	auto dd = make(dcy);
	dd->process(Inputs{});
	CHECK(std::fabs(dd->slotDecay(4) - 2.0 * dcy.slot[4].decay) < 1e-5, "decay lock x2");
}

// Shape override and velocity per step.
static void testShapeVelocity() {
	Params p = plain();
	p.stepData[1][1].shape = Sus9NoRoot;
	p.stepData[1][2].velocity = 0.5f;
	auto ins = make(p);
	run(*ins, 100);
	CHECK(ins->slot[4].shapeNow == Single, "default shape");
	run(*ins, 6000);
	CHECK(ins->slot[4].shapeNow == Sus9NoRoot && ins->slot[4].tones == 4, "step shape");
	run(*ins, 6000);
	CHECK(ins->slot[4].shapeNow == Single && std::fabs(ins->slot[4].accent - 0.4) < 1e-6, "velocity 0.5: %g", ins->slot[4].accent);
}

// Each chord its own inversion: the main chord, the answer chord, a step's offset.
static void testInversions() {
	Params p = plain();
	p.routes[1] = 2u | 4u;              // R2 (/1) and R3 (/5)
	p.rhythm[2] = knobForDen(5);
	p.slot[4].shape = Minor7;           // A C E G
	p.slot[4].invert = 1;               // main chord: C E G A
	p.slot[4].answerShape = Sus4;       // A D E
	p.slot[4].answerRhythm = 2;
	p.slot[4].answerInvert = -1;        // answer: E A D (top down)
	p.stepData[1][1].invert = 1;        // step 2 lifts its chord one more inversion
	auto ins = make(p);
	run(*ins, 100);                     // tick 0: R3 fires -> the answer
	const SlotState& st = ins->slot[4];
	CHECK(st.shapeNow == Sus4 && std::fabs(st.toneSemi[0] - (-5.0)) < 1e-9 && std::fabs(st.toneSemi[2] - 5.0) < 1e-9,
	      "answer inverted down: %g %g %g", st.toneSemi[0], st.toneSemi[1], st.toneSemi[2]);
	run(*ins, 6000);                    // tick 1, step 2: main chord, invert 1 + 1
	CHECK(st.shapeNow == Minor7 && std::fabs(st.toneSemi[0] - 7.0) < 1e-9 && std::fabs(st.toneSemi[3] - 15.0) < 1e-9,
	      "main chord, step +1: %g .. %g", st.toneSemi[0], st.toneSemi[3]);
	run(*ins, 6000);                    // tick 2, step 3: main chord, invert 1
	CHECK(std::fabs(st.toneSemi[0] - 3.0) < 1e-9 && std::fabs(st.toneSemi[3] - 12.0) < 1e-9, "main chord: %g .. %g",
	      st.toneSemi[0], st.toneSemi[3]);
}

// Sixteen steps and length.
static void testSixteen() {
	Params p = plain();
	p.length[1] = 16;
	for (int i = 0; i < 16; ++i) p.group[1].steps[i] = float(i) / 24.f;
	auto ins = make(p);
	const Run r = run(*ins, 6000 * 17 + 1);
	CHECK(r.outs[6000 * 15 + 10].pos[1] == 15 && r.outs[6000 * 16 + 10].pos[1] == 0, "16 steps wrap");
	CHECK(std::fabs(r.outs[6000 * 15 + 10].anchorHz[4] - 110.0 * std::exp2(15.0 / 24)) < 0.01, "step 16 pitch");
}

int main() {
	testGate();
	testProbability();
	testTie();
	testRatchets();
	testGlide();
	testLocks();
	testShapeVelocity();
	testSixteen();
	testInversions();
	std::printf("test_sequence: %d/%d checks passed\n", checks - failures, checks);
	return failures ? 1 : 0;
}
