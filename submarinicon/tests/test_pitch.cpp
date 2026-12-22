// SUBMARINICON stage 1: pitch and voicing. Temperaments, the parent and its
// integer children, SEQ jacks, the chord vocabulary and its operations.
// SPDX-License-Identifier: GPL-3.0-or-later
#include <cmath>
#include <cstdio>
#include <vector>

#include <submarinicon/pitch.hpp>
#include <submarinicon/voicing.hpp>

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

static bool near(double a, double b, double tol) { return std::fabs(a - b) <= tol; }

static void testGrids() {
	// 660 Hz free stays 660; 12-ET makes it E5 (659.255 Hz).
	const double x = std::log2(660.0 / kC4);
	CHECK(near(kC4 * std::exp2(quantize(x, Grid::Free)), 660.0, 1e-9), "free");
	CHECK(near(kC4 * std::exp2(quantize(x, Grid::Et12)), 659.2551, 1e-3), "E5 %g", kC4 * std::exp2(quantize(x, Grid::Et12)));
	// 8-ET is the major scale; 8-JI its just ratios.
	CHECK(near(quantize(1.0 / 12, Grid::Et8), 0.0, 1e-12), "C# ties down to C in 8-ET");
	CHECK(near(quantize(3.0 / 12, Grid::Et8), 2.0 / 12, 1e-12), "D# ties down to D");
	CHECK(near(quantize(std::log2(1.24), Grid::Ji8), std::log2(5.0 / 4), 1e-12), "JI third");
	CHECK(near(quantize(std::log2(1.19), Grid::Ji12), std::log2(6.0 / 5), 1e-12), "JI minor third");
	// Negative values: floor-based octaves, the endpoint wraps.
	CHECK(near(quantize(-1.0 / 12 - 1e-6, Grid::Et12), -1.0 / 12, 1e-12), "just below C");
	CHECK(near(quantize(-0.02, Grid::Et8), 0.0, 1e-12), "wraps up to C");
	CHECK(near(quantize(0.97, Grid::Ji8), 1.0, 1e-12), "endpoint 2/1");
	// Hysteresis: 2 cents on continuous movement, none for steps.
	Quantizer q;
	CHECK(near(q.process(0.5 / 12 - 0.001, Grid::Et12, true), 0.0, 1e-12), "below half");
	CHECK(near(q.process(0.5 / 12 + 0.001, Grid::Et12, true), 0.0, 1e-12), "held by hysteresis");
	CHECK(near(q.process(0.5 / 12 + 0.003, Grid::Et12, true), 1.0 / 12, 1e-12), "past hysteresis");
	Quantizer s;
	s.process(0.0, Grid::Et12, false);
	CHECK(near(s.process(0.5 / 12 + 0.0001, Grid::Et12, false), 1.0 / 12, 1e-12), "steps: no hysteresis");
}

// Knob position for a denominator: the middle of its cell.
static float knobFor(int d) { return (16.f - float(d)) / 16.f + 1.f / 32.f; }

static void testGroup() {
	GroupPitchIn in;
	in.freqKnob = parentKnobFor(660.0);
	in.subKnob[0] = knobFor(12);
	in.subKnob[1] = knobFor(5);
	GroupPitch g;
	g.init(in);
	g.process(in);
	CHECK(near(g.parentHz, 660.0, 1e-3), "parent %g", g.parentHz);  // the knob is a float
	CHECK(g.den[0] == 12 && g.den[1] == 5, "dens %d %d", g.den[0], g.den[1]);
	CHECK(near(g.childHz(0), 55.0, 1e-4) && near(g.childHz(1), 132.0, 1e-4), "55 and 132 Hz");

	// A step assigned to SUB 1 only: the denominator moves, the parent stays.
	in.assignSub[0] = true;
	in.stepS = 0.25;  // range 1 octave: u += 0.025, inside half a cell (1/32) less hysteresis
	g.process(in);
	CHECK(near(g.parentHz, 660.0, 1e-3) && g.den[0] == 12, "small step stays in the cell");
	in.stepS = 1.0;  // u += 0.1 = 1.6 cells from the middle of 12: 10
	g.process(in);
	CHECK(g.den[0] == 10, "full step: %d", g.den[0]);
	in.range = 2;  // 5 octaves: u += 0.5 -> 8 cells
	g.process(in);
	CHECK(g.den[0] == 4, "5-octave range: %d", g.den[0]);

	// Parent assignment carries the children in fixed proportion.
	GroupPitchIn p;
	p.freqKnob = parentKnobFor(660.0);
	p.subKnob[0] = knobFor(6);
	p.subKnob[1] = knobFor(4);
	p.assignParent = true;
	p.stepS = 7.0 / 12.0;  // a fifth at range 1
	GroupPitch h;
	h.init(p);
	h.process(p);
	CHECK(near(h.parentHz, 660.0 * std::exp2(7.0 / 12), 1e-3), "parent moved a fifth");
	CHECK(near(h.childHz(0) / h.childHz(1), 4.0 / 6.0, 1e-12), "children keep their ratio");
	// 12-ET applies to the step as an interval rooted at zero.
	p.grid = Grid::Et12;
	p.stepS = 0.6 / 12.0;
	h.process(p);
	CHECK(near(h.parentOct, quantize(std::log2(660.0 / kC4), Grid::Et12) + 1.0 / 12, 1e-9), "step quantized");
	// VCO jack and fine tune add after quantization; the range clamps.
	GroupPitchIn j;
	j.freqKnob = 1.f;
	j.jack = 5.0;
	GroupPitch k;
	k.init(j);
	k.process(j);
	CHECK(near(k.parentHz, 10000.0, 1e-9), "clamped to 10 kHz");
	j.jack = std::nan("");
	j.freqKnob = 0.f;
	j.fineCents = 50.0;
	k.process(j);
	CHECK(near(k.parentHz, kC4 * std::exp2(50.0 / 1200), 1e-6), "nan jack is 0 V, +50 cents");
}

static void testSeqAndFold() {
	CHECK(near(seqOutVolts(1.0, 0, false, false, Grid::Free), 1.0, 0), "range 1");
	CHECK(near(seqOutVolts(-1.0, 2, false, false, Grid::Free), -5.0, 0), "range 5");
	CHECK(near(seqOutVolts(0.5, 0, true, false, Grid::Free), 2.5, 0), "forced 5 V");
	CHECK(near(seqOutVolts(0.03, 0, false, true, Grid::Et12), 0.0, 1e-12), "quantized jack");
	CHECK(near(foldInto(55.0, 100.0), 110.0, 1e-9) && near(foldInto(440.0, 100.0), 110.0, 1e-9), "fold");
	CHECK(near(foldInto(200.0, 100.0), 100.0, 1e-9) && near(foldInto(199.0, 100.0), 199.0, 1e-9), "fold edges [L, 2L)");
	CHECK(near(voltsFor(523.25113), 1.0, 1e-6), "C5 is 1 V");
}

static std::vector<double> hz(const Voicing& v, double anchor) {
	std::vector<double> out;
	for (int i = 0; i < v.count; ++i) out.push_back(anchor * std::exp2(v.semi[i] / 12.0));
	return out;
}

static void testVoicing() {
	// Minor 9 on A2: C3 G3 B3 E4.
	const Voicing m9 = shapeVoicing(Min9NoRoot);
	const auto f = hz(m9, 110.0);
	CHECK(m9.count == 4 && near(f[0], 130.8128, 1e-3) && near(f[1], 195.9977, 1e-3) && near(f[2], 246.9417, 1e-3) &&
	          near(f[3], 329.6276, 1e-3),
	      "minor 9 on A2");
	// Lift: C3 passes E4 and lands on C5.
	Voicing l = m9;
	lift(l, 1);
	CHECK(near(hz(l, 110.0)[3], 523.2511, 1e-3) && l.count == 4, "lift to C5");
	// Invert: C3 goes up exactly one octave, between B3 and E4.
	Voicing iv = m9;
	invert(iv, 1);
	const auto fi = hz(iv, 110.0);
	CHECK(near(fi[2], 261.6256, 1e-3) && near(fi[3], 329.6276, 1e-3), "invert to C4");
	Voicing neg = m9;
	invert(neg, -1);
	CHECK(near(hz(neg, 110.0)[1], 164.8138, 1e-3) && near(hz(neg, 110.0)[0], 130.8128, 1e-3), "negative inversion takes E4 down to E3");
	// Minor 9 -> sus 9: one voice moves two semitones.
	const Voicing s9 = shapeVoicing(Sus9NoRoot);
	int moved = 0;
	for (int i = 0; i < 4; ++i)
		if (!near(m9.semi[i], s9.semi[i], 1e-12)) {
			moved++;
			CHECK(near(s9.semi[i] - m9.semi[i], 2.0, 1e-12), "two semitones");
		}
	CHECK(moved == 1, "one voice moves");
	// Just minor 9 on 110 Hz.
	const auto j = hz(shapeVoicing(JustMin9NoRoot), 110.0);
	CHECK(near(j[0], 132.0, 1e-9) && near(j[1], 198.0, 1e-9) && near(j[2], 247.5, 1e-9) && near(j[3], 330.0, 1e-9), "just");
	// Open and drop 2.
	Voicing o = m9;
	open(o, 1);
	CHECK(near(o.semi[0], 3.0, 1e-12) && near(o.semi[1], 14.0, 1e-12) && near(o.semi[2], 22.0, 1e-12) && near(o.semi[3], 31.0, 1e-12), "open: ranks 1 and 3 up an octave");
	Voicing d = m9;
	drop2(d);
	CHECK(near(d.semi[0], 2.0, 1e-12) && near(d.semi[1], 3.0, 1e-12), "drop 2: B3 to B2");
	// Lift on a single tone does nothing.
	Voicing one = shapeVoicing(Single);
	lift(one, 3);
	CHECK(one.count == 1 && one.semi[0] == 0.0, "single");
	// Ids follow the tones.
	Voicing t = m9;
	lift(t, 1);
	CHECK(t.id[3] == 0 && t.id[0] == 1, "ids travel");
}

static void testResolveAndCopies() {
	CHECK(resolveShape(Min9NoRoot, Sus9NoRoot, 2, 0b0110u, false, 0.f) == Sus9NoRoot, "R3 in the mask answers");
	CHECK(resolveShape(Min9NoRoot, Sus9NoRoot, 2, 0b0010u, false, 0.f) == Min9NoRoot, "R2 alone: default");
	CHECK(resolveShape(Min9NoRoot, -1, 2, 0b0110u, false, 0.f) == Min9NoRoot, "no answer shape");
	CHECK(resolveShape(Min9NoRoot, Sus9NoRoot, 2, 0b0110u, true, 0.f) == 0, "patched 0 V picks bin 0");
	CHECK(shapeAddress(10.f) == 7 && shapeAddress(1.3f) == 1 && shapeAddress(-3.f) == 0, "address");
	CHECK(copyPosition(0, 1) == 0.0 && copyPosition(0, 5) == -1.0 && copyPosition(2, 5) == 0.0 && copyPosition(4, 5) == 1.0,
	      "copy positions");
	CHECK(validCopies(4) == 3 && validCopies(9) == 7 && validCopies(0) == 1, "odd copies");
	double l, r;
	panGains(0.0, l, r);
	CHECK(l == 1.0 && r == 1.0, "unity at the centre");
	panGains(1.0, l, r);
	CHECK(l == 0.0 && near(r, std::sqrt(2.0), 1e-12), "hard right");
}

int main() {
	testGrids();
	testGroup();
	testSeqAndFold();
	testVoicing();
	testResolveAndCopies();
	std::printf("test_pitch: %d/%d checks passed\n", checks - failures, checks);
	return failures ? 1 : 0;
}
