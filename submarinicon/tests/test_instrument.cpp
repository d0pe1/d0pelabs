// SUBMARINICON stages 2-3: the instrument. Divider tuning, the PWM and VCO
// normals, independent attacks, the dub scene against the study's events,
// pre-fader throw, echo isolation, bass isolation, safety, capacity, CPU.
// SPDX-License-Identifier: GPL-3.0-or-later
#include <chrono>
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

static std::unique_ptr<Instrument> make(const Params& p, double fs = 48000.0) {
	auto in = std::make_unique<Instrument>();
	in->p = p;
	in->setSampleRate(fs);
	in->clearLive();
	return in;
}

static double rms(const std::vector<float>& x, size_t a = 0, size_t b = SIZE_MAX) {
	b = std::min(b, x.size());
	double s = 0.0;
	for (size_t i = a; i < b; ++i) s += double(x[i]) * x[i];
	return b > a ? std::sqrt(s / double(b - a)) : 0.0;
}

// Fixed parent, integer divisions: the phase of a raw child over 10 s agrees
// with the theory within 0.1 cent (§11.3).
static void testDividerTuning() {
	Params p = divideScene();
	auto ins = make(p);
	Inputs in;
	const int N = 480000;
	int crossings = 0;
	double first = -1, last = -1;
	float prev = 0.f;
	bool armedX = false;  // Schmitt-style: the decimator rings around the wrap
	for (int n = 0; n < N; ++n) {
		const Outputs o = ins->process(in);
		const float v = o.raw[4];  // B1 = 660 / 6
		if (v < -2.5f) armedX = true;
		if (armedX && prev < 0.f && v >= 0.f) {
			armedX = false;
			const double t = n - 1 + double(-prev) / double(v - prev);
			if (first < 0) first = t;
			last = t;
			crossings++;
		}
		prev = v;
	}
	const double hz = (crossings - 1) / ((last - first) / 48000.0);
	CHECK(std::fabs(1200.0 * std::log2(hz / 110.0)) < 0.1, "B1 %.6f Hz", hz);
	CHECK(ins->pitch[0].den[0] == 12 && ins->pitch[0].den[1] == 5 && ins->pitch[1].den[0] == 6 && ins->pitch[1].den[1] == 4,
	      "denominators");
	CHECK(std::fabs(ins->anchorHz(1) - 55.0) < 1e-3 && std::fabs(ins->anchorHz(2) - 132.0) < 1e-3 &&
	          std::fabs(ins->anchorHz(5) - 165.0) < 1e-3,
	      "55 / 132 / 165");
}

// The middle position: the first sub's saw sets the parent's duty, a PWM
// cable replaces that normal even at 0 V. VCO 2 inherits VCO 1's cable.
static void testNormals() {
	GroupOsc g;
	const int den[2] = {3, 5};
	double dMin = 1, dMax = 0;
	for (int n = 0; n < 20000; ++n) {
		const GroupWaves w = g.process(220.0 / 96000.0, den, Wave::Middle, false, 0.0);
		dMin = std::min(dMin, w.duty);
		dMax = std::max(dMax, w.duty);
	}
	CHECK(dMin < 0.15 && dMax > 0.85, "sub-modulated duty %.3f..%.3f", dMin, dMax);
	GroupOsc h;
	bool flat = true;
	for (int n = 0; n < 20000; ++n) flat = flat && h.process(220.0 / 96000.0, den, Wave::Middle, true, 0.0).duty == 0.5;
	CHECK(flat, "a 0 V PWM cable breaks the normal");

	Params p = divideScene();
	auto a = make(p);
	Inputs in;
	in.vco[0] = 1.f;
	in.vcoConnected[0] = true;
	a->process(in);
	CHECK(std::fabs(a->pitch[1].parentHz - 1320.0) < 0.05, "VCO 2 inherits VCO 1: %g", a->pitch[1].parentHz);
	in.vcoConnected[1] = true;
	in.vco[1] = 0.f;
	a->process(in);
	CHECK(std::fabs(a->pitch[1].parentHz - 660.0) < 0.05, "a 0 V cable replaces the normal");
}

// Filter attack 300 ms, amp attack 2 ms, triggers every 100 ms: the amp
// articulates again while the filter is still rising (§1.2).
static void testIndependentAttacks() {
	ContourPair c;
	const double fs = 48000.0;
	int ampAccepted = 0, fltAccepted = 0;
	for (int n = 0; n < int(0.25 * fs); ++n) {
		const bool trig = n == 0 || n == int(0.1 * fs) || n == int(0.2 * fs);
		const auto o = c.process(EgMode::On, trig, false, false, int(0.3 * fs), int(0.5 * fs), int(0.002 * fs), int(0.05 * fs));
		ampAccepted += o.acceptedVca;
		fltAccepted += o.acceptedVcf;
	}
	CHECK(ampAccepted == 3 && fltAccepted == 1, "amp %d filter %d", ampAccepted, fltAccepted);
	CHECK(c.vcf.stage == Contour::Attack, "filter still rising");
	// HELD: both rise and hold; leaving releases.
	ContourPair h;
	for (int n = 0; n < 1000; ++n) h.process(EgMode::Held, false, true, false, 10, 100, 10, 100);
	CHECK(h.vcf.env == 1.0 && h.vca.env == 1.0, "held at peak");
	for (int n = 0; n < 50; ++n) h.process(EgMode::On, false, false, false, 10, 100, 10, 100);
	CHECK(h.vca.env < 1.0 && h.vca.stage == Contour::Decay, "leaving HELD releases");
	// OFF: the sequencer moves but does not request; the button is a gate.
	ContourPair f;
	const auto o1 = f.process(EgMode::Off, true, false, false, 10, 100, 10, 100);
	CHECK(!o1.acceptedVca, "OFF ignores sequencer requests");
}

// The dub scene: strikes on the study's ticks, the chord on B1 = 110 Hz with
// the step transposes, the bass at 55 Hz on R1 only.
static void testDubEvents() {
	for (int pass = 1; pass <= 5; ++pass) {
		Params p = dubScene(pass);
		auto ins = make(p);
		Inputs in;
		const double period = 48000.0 * 15.0 / 145.0;
		int stabs = 0, bassHits = 0, bad = 0, sent = 0;
		const int transpose[4] = {0, 0, 5, -2};
		int ticks = 0;
		for (int n = 0; ticks < 64 && n < 400000; ++n) {
			const Outputs o = ins->process(in);
			if (!o.tick) continue;
			if (n != std::lround(ticks * period)) bad++;
			const int t = int(o.t);
			const bool r1 = t % 4 == 2, r2 = t % 3 == 0, r3 = t % 5 == 0;
			if (r1) bassHits++;
			if (r2 || r3) {
				stabs++;
				// The anchor follows lane B's step; the chord stays minor 9.
				const double want = 110.0 * std::exp2(transpose[o.pos[1]] / 12.0);
				const double b1 = ins->anchorHz(4);
				if (std::fabs(b1 - want) > 1e-3) bad++;
				if (pass >= 2) {
					const SlotState& st = ins->slot[4];
					if (st.tones != 4 || std::fabs(st.toneSemi[0] - 3.0) > 1e-9 || std::fabs(st.toneSemi[3] - 19.0) > 1e-9) bad++;
				}
				if (o.sending) sent++;
			}
			ticks++;
		}
		CHECK(ticks == 64 && bad == 0, "pass %d: ticks %d bad %d", pass, ticks, bad);
		CHECK(stabs == 30 && bassHits == 16, "pass %d: stabs %d bass %d", pass, stabs, bassHits);
		CHECK(sent == (pass == 5 ? 13 : 0), "pass %d: sent %d", pass, sent);
		CHECK(std::fabs(ins->anchorHz(1) - 55.0) < 1e-3, "bass 55 Hz");
	}
}

// An R3 answer: a collision selects it once and does not advance twice.
static void testAnswer() {
	Params p = dubScene(2);
	p.slot[4].answerShape = Sus9NoRoot;
	auto ins = make(p);
	Inputs in;
	std::vector<std::pair<int, int>> seen;
	for (int n = 0; n < 32000; ++n) {
		const Outputs o = ins->process(in);
		if (o.tick && (o.t % 3 == 0 || o.t % 5 == 0)) seen.push_back({int(o.t), ins->slot[4].shapeNow});
	}
	CHECK(seen.size() >= 4 && seen[0] == std::make_pair(0, int(Sus9NoRoot)) && seen[1] == std::make_pair(3, int(Min9NoRoot)) &&
	          seen[2] == std::make_pair(5, int(Sus9NoRoot)) && seen[3] == std::make_pair(6, int(Min9NoRoot)),
	      "answers on R3");
}

// The bass is centred and never reaches the echo; the throw returns at 3/16
// before the dry fader; the echo keeps the old chord after stop and edits.
static void testDub() {
	// Bass level 0 vs 1: identical delay buffers.
	Params a = dubScene(5), b = dubScene(5);
	a.slot[1].level = 0.f;
	auto A = make(a), B = make(b);
	Inputs in;
	std::vector<float> l, r;
	for (int n = 0; n < 64000; ++n) {
		A->process(in);
		const Outputs o = B->process(in);
		l.push_back(o.mainL);
		r.push_back(o.mainR);
	}
	bool same = A->delay.bl == B->delay.bl && A->delay.br == B->delay.br;
	CHECK(same, "bass never in the echo");
	// Bass alone (no stab dry, no return) is mono.
	Params c = dubScene(5);
	c.dry = 0.f;
	c.ret = 0.f;
	auto C = make(c);
	double gap = 0.0, e = 0.0;
	for (int n = 0; n < 64000; ++n) {
		const Outputs o = C->process(in);
		gap = std::max(gap, double(std::fabs(o.mainL - o.mainR)));
		e += o.mainL * o.mainL;
	}
	CHECK(gap == 0.0 && e > 1.0, "bass centred: gap %g energy %g", gap, e);

	// Pre-fader throw at 120 BPM, 3/16 = 375 ms: silence before, echo after.
	Params t = dubScene(5);
	t.autoRhythm = -1;
	t.dry = 0.f;
	t.slot[1].level = 0.f;
	t.bpm = 120.f;
	auto T = make(t);
	Inputs th;
	th.throwV = 10.f;
	std::vector<float> out;
	for (int n = 0; n < 21000; ++n) {
		const Outputs o = T->process(th);
		th.throwV = n < 20 ? 10.f : 0.f;  // a short tap
		out.push_back(o.mainL);
	}
	CHECK(rms(out, 0, 18000) == 0.0 && rms(out, 18000) > 0.01, "throw returns after 3/16: %g %g", rms(out, 0, 18000),
	      rms(out, 18000));
	CHECK(!T->armed, "the throw was consumed");
	// The next hit does not reopen the send.
	CHECK(!T->firedGate || T->transport.lanes.t <= 1, "next hit not sent");

	// Dry test: RETURN 0, THROW changes nothing in the dry signal.
	Params d1 = dubScene(5), d2 = dubScene(5);
	d1.ret = d2.ret = 0.f;
	d1.autoRhythm = d2.autoRhythm = -1;
	auto D1 = make(d1), D2 = make(d2);
	Inputs thr;
	thr.throwV = 10.f;
	double diff = 0.0;
	for (int n = 0; n < 30000; ++n) {
		const Outputs o1 = D1->process(in), o2 = D2->process(thr);
		thr.throwV = n < 20 ? 10.f : 0.f;
		diff = std::max(diff, double(std::fabs(o1.mainL - o2.mainL)));
	}
	CHECK(diff == 0.0, "dry unchanged by THROW: %g", diff);

	// Echo continues after stop and ignores a changed chord.
	Params e1 = dubScene(5), e2 = dubScene(5);
	e1.dry = e2.dry = 0.f;
	e1.slot[1].level = e2.slot[1].level = 0.f;
	auto E1 = make(e1), E2 = make(e2);
	Inputs stop;
	for (int n = 0; n < 12000; ++n) {
		E1->process(in);
		E2->process(in);
	}
	stop.playButton = true;
	E1->process(stop);
	E2->process(stop);
	// Stop lets the dry release finish; then retune and change the chord.
	for (int n = 0; n < 31000; ++n) {
		E1->process(in);
		E2->process(in);
	}
	E2->p.slot[4].shape = Dom7;
	E2->p.transposeSemis = 7.f;
	std::vector<float> w1, w2;
	for (int n = 0; n < 28000; ++n) {
		w1.push_back(E1->process(in).mainL);
		w2.push_back(E2->process(in).mainL);
	}
	double g2 = 0.0;
	for (size_t i = 0; i < w1.size(); ++i) g2 = std::max(g2, double(std::fabs(w1[i] - w2[i])));
	CHECK(rms(w1) > 0.001 && g2 == 0.0, "echo after stop: rms %g gap %g", rms(w1), g2);
	CHECK(!E1->transport.running, "stopped");

	// CLEAR flushes the return.
	Inputs clr;
	clr.clear = true;
	E1->process(clr);
	double after = 0.0;
	for (int n = 0; n < 4800; ++n) after += std::fabs(E1->process(in).mainL);
	CHECK(after == 0.0, "clear: %g", after);
}

// Hot controls stay finite and bounded; the stack reaches its capacity rules.
static void testSafety() {
	Params p = dubScene(5);
	p.slot[4].copies = 7;
	p.slot[4].shape = Minor11;
	p.slot[4].detuneCents = 22.f;
	p.slot[4].width = 1.f;
	p.feedback = 0.88f;
	p.delaySixteenths = 1;
	p.dry = p.ret = p.main = 1.f;
	p.stabRes = 0.95f;
	p.bpm = 200.f;
	p.rhythm[1] = knobForDen(1);
	p.rhythm[2] = knobForDen(1);
	p.resonance = 1.f;
	p.volume = 1.f;
	p.slot[2].engine = Engine::Divide;
	p.slot[2].dest = Dest::Classic;
	p.slot[2].level = 1.f;
	auto ins = make(p);
	Inputs in;
	in.cutoff = 5.f;
	in.vca = 8.f;
	bool ok = true;
	for (int n = 0; n < 240000; ++n) {
		const Outputs o = ins->process(in);
		ok = ok && std::isfinite(o.mainL) && std::isfinite(o.mainR) && std::fabs(o.mainL) <= 5.f && std::fabs(o.mainR) <= 5.f &&
		     std::isfinite(o.classic);
	}
	CHECK(ok, "finite and bounded");
	CHECK(ins->slot[4].voices == 35, "35 upper oscillators: %d", ins->slot[4].voices);
	// Capacity 48: 4 tones x 7 copies does not fit with the bass; copies drop
	// in pairs, the centre copy of every note stays.
	Params q = dubScene(5);
	q.slot[4].copies = 7;
	q.capacity = 20;
	auto Q = make(q);
	Q->process(in);
	CHECK(Q->slot[4].copies == 3 && Q->slot[4].voices == 12, "capacity: copies %d", Q->slot[4].copies);
	// Non-finite CV reads as zero.
	Inputs bad;
	bad.vco[0] = std::nanf("");
	bad.vcoConnected[0] = true;
	bad.cutoff = std::nanf("");
	auto Z = make(divideScene());
	bool fin = true;
	for (int n = 0; n < 4800; ++n) {
		const Outputs o = Z->process(bad);
		fin = fin && std::isfinite(o.classic) && std::isfinite(o.mainL);
	}
	CHECK(fin, "nan inputs");
}

// Sample rates: tick times follow absolute rounding at 44.1 / 96 kHz.
static void testRates() {
	for (double fs : {44100.0, 96000.0}) {
		auto ins = make(dubScene(5), fs);
		Inputs in;
		const double period = fs * 15.0 / 145.0;
		int k = 0, bad = 0;
		for (int n = 0; n < int(fs * 2); ++n)
			if (ins->process(in).tick) {
				if (n != std::lround(k * period)) bad++;
				k++;
			}
		CHECK(bad == 0 && k > 10, "fs %g: %d ticks, %d off", fs, k, bad);
	}
}

static void testCpu() {
	auto ins = make(dubScene(5));
	Inputs in;
	const int N = 48000 * 4;
	const auto t0 = std::chrono::steady_clock::now();
	float sink = 0.f;
	for (int n = 0; n < N; ++n) sink += ins->process(in).mainL;
	const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
	std::printf("CPU: dub scene (1 + 20 oscillators, delay): %.2f %% of one core at 48 kHz (%g)\n", 100.0 * s / 4.0, double(sink) * 0.0);
	auto d = make(divideScene());
	const auto t1 = std::chrono::steady_clock::now();
	for (int n = 0; n < N; ++n) sink += d->process(in).classic;
	const double s1 = std::chrono::duration<double>(std::chrono::steady_clock::now() - t1).count();
	std::printf("CPU: divide scene (six dividers, ladder 2x): %.2f %%\n", 100.0 * s1 / 4.0);
	CHECK(s < 4.0 * 0.2, "realtime with margin");
}

int main() {
	testDividerTuning();
	testNormals();
	testIndependentAttacks();
	testDubEvents();
	testAnswer();
	testDub();
	testSafety();
	testRates();
	testCpu();
	std::printf("test_instrument: %d/%d checks passed\n", checks - failures, checks);
	return failures ? 1 : 0;
}
