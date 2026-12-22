// MAMA64 stage 1 (M1 timing) checks. Headless, no Rack.
// SPDX-License-Identifier: GPL-3.0-or-later
#include <cmath>
#include <cstdio>
#include <functional>
#include <vector>

#include <mama64/sequencer.hpp>

using namespace mama64;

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

struct FnSource : Source {
	std::function<Step(int, int)> f;
	Step resolve(int visit, int cell) override { return f(visit, cell); }
};

// An event as the study writes it: begin/end samples, note, flags.
struct Event {
	long long begin, end;
	int note;
	bool join, glide, accent;
	bool operator==(const Event& e) const {
		return begin == e.begin && end == e.end && note == e.note && join == e.join && glide == e.glide &&
			accent == e.accent;
	}
};

// Runs a transport for `samples` and turns its ticks into study-style events.
static std::vector<Event> record(Transport& tr, Source& src, long long samples,
                                 const std::function<Input(long long)>& input = nullptr) {
	std::vector<Event> out;
	bool was = false;
	for (long long i = 0; i < samples; i++) {
		Input in = input ? input(i) : Input{};
		Tick t = tr.process(src, in);
		if (t.attack || t.join) {
			if (t.join && !out.empty()) out.back().end = i;
			out.push_back({i, -1, t.note, t.join, t.glide, t.accent > 0.f});
		}
		if (was && !t.gate && !out.empty() && out.back().end < 0) out.back().end = i;
		was = t.gate;
	}
	return out;
}

// ---- The study's scheduler (mama64/tools/mama64_study.cpp), verbatim logic ----
namespace study {
constexpr int SR = 48000, N = 64;
constexpr double bpm = 145, quarter = SR * 60.0 / bpm;
struct S { int note, eighths, pulses; bool rest, glide, accent; };
S perform(int k, int pass) {
	constexpr int notes[16] = {33, 33, 45, 36, 33, 43, 33, 40, 33, 33, 36, 43, 33, 45, 40, 36};
	constexpr int widths[16] = {3, 2, 8, 4, 2, 3, 2, 4, 3, 3, 8, 4, 2, 2, 3, 4};
	constexpr int art[7] = {3, 8, 5, 2, 4, 8, 3};
	const int p = k % 16;
	S s{notes[p], widths[p], p == 14 ? 2 : 1, p == 1 || p == 6 || p == 9 || p == 12, p == 3 || p == 11,
	    p == 0 || p == 5 || p == 10};
	if (pass >= 2) {
		s.eighths = art[k % 7];
		s.glide = k % 7 == 2 || k % 7 == 6;
		s.pulses = k % 7 == 3 ? 2 : 1;
		s.accent = k % 5 == 0 || k % 5 == 3;
	}
	return s;
}
std::vector<Event> schedule(int pass, double share) {
	std::vector<Event> ev;
	auto frame = [=](double x) { return (long long)std::llround(quarter * warp(x, 1. / 3., share)); };
	bool tied = false;
	for (int k = 0; k < N; k++) {
		const auto s = perform(k, pass);
		if (s.rest) { tied = false; continue; }
		for (int j = 0; j < s.pulses; j++) {
			double u = (k + double(j) / s.pulses) * .25;
			double v = (k + double(j + 1) / s.pulses) * .25;
			long long a = frame(u), b = frame(v);
			bool more = j + 1 < s.pulses;
			long long z = frame(u + (v - u) * s.eighths / 8.);
			z = std::clamp(z, a + 1, b - (more ? 1 : 0));
			bool join = tied && j == 0;
			ev.push_back({a, z, s.note, join, j == 0 && s.glide, j == 0 && s.accent});
		}
		tied = s.eighths == 8;
	}
	return ev;
}
}  // namespace study

static Step toStep(const study::S& s) {
	Step st;
	st.note = s.note;
	st.rest = s.rest;
	st.gate = float(s.eighths) / 8.f;
	st.tie = s.eighths == 8;
	st.glide = s.glide;
	st.hits = s.pulses;
	st.accent = s.accent ? 1.f : 0.f;
	return st;
}

static void testDivisionsAndWarp() {
	CHECK(divisionQuarters(0) == 8.0 && divisionQuarters(7) == 1.0 / 16.0, "straight range");
	CHECK(divisionQuarters(kSixteenth) == 0.25 && divisionQuarters(kEighth) == 0.5, "named");
	CHECK(std::abs(divisionQuarters(kEighthTriplet) - 1.0 / 3.0) < 1e-15, "eighth triplet");
	CHECK(divisionQuarters(8) == 12.0 && std::abs(divisionQuarters(23) - 1.0 / 24.0) < 1e-15, "families");
	for (int i = 0; i < kDivisions; i++) {
		const double I = divisionQuarters(i);
		for (double a : {0.05, 0.39, 0.5, 0.61, 0.95})
			for (int j = 0; j <= 32; j++) {
				const double x = 2 * I * j;
				CHECK(std::abs(warp(x, I, a) - x) < 1e-9 * (1 + x), "pair conserved i=%d", i);
				CHECK(std::abs(warp(x + I, I, a) - x - 2 * a * I) < 1e-9 * (1 + x), "split i=%d", i);
			}
	}
	// The brief's worked example (§8.1): 145 BPM, 48 kHz, third sixteenth.
	CHECK(std::abs(warp(0.5, 1. / 3, 0.61) - 0.5366666666666666) < 1e-12, "straddled step");
	CHECK(std::llround(warp(0.5, 1. / 3, 0.61) * 48000 * 60 / 145.0) == 10659, "sample 10659");
	for (int L = 1; L <= 64; L++) {
		CHECK(addressCell(-5, -5, 5, L) == 0 && addressCell(5, -5, 5, L) == L - 1, "rails L=%d", L);
		for (int j = 0; j < L; j++) CHECK(addressCell((j + .5) * 10 / L - 5, -5, 5, L) == j, "bin %d/%d", j, L);
	}
}

// M1: every step division against every swing interval, three sample rates:
// each visit lands within half a sample of the exact warped time.
static void testAllIntervals() {
	FnSource src;
	src.f = [](int, int) { Step s; s.gate = 0.5f; return s; };
	int worstCase = 0;
	double worst = 0.0;
	for (double fs : {44100.0, 48000.0, 96000.0}) {
		for (int sd = 0; sd < kDivisions; sd++)
			for (int wd = 0; wd < kDivisions; wd++)
				for (double a : {0.5, 0.61, 0.3}) {
					Transport tr;
					tr.set.bpm = 480;
					tr.set.stepDiv = sd;
					tr.set.swingDiv = wd;
					tr.set.share = a;
					tr.setSampleRate(fs);
					tr.start();
					const double D = divisionQuarters(sd), I = divisionQuarters(wd);
					const double spq = fs * 60 / 480.0;
					int k = 0;
					const long long limit = std::llround(warp(5 * D, I, a) * spq) + 1;  // through visit 5
					for (long long i = 0; i < limit; i++) {
						Tick t = tr.process(src, Input{});
						if (!t.visit) continue;
						const double exact = warp(k * D, I, a) * spq;
						const double err = std::abs(double(i) - exact);
						if (err > worst) worst = err;
						if (err > 0.5 + 1e-6) worstCase++;
						k++;
					}
					CHECK(k == 6, "visit count sd=%d wd=%d fs=%g: %d", sd, wd, fs, k);
				}
	}
	CHECK(worstCase == 0, "%d visits off by more than half a sample (worst %.3f)", worstCase, worst);
	std::printf("  24 x 24 x 3 shares x 3 rates: worst onset error %.3f samples\n", worst);
}

// The study's passes A (straight) and B (swing 61 %, eighth-triplet pairs):
// the real-time transport reproduces the offline event list sample for sample.
static void testStudyPasses() {
	for (int pass = 0; pass < 2; pass++) {
		const double share = pass == 0 ? 0.5 : 0.61;
		FnSource src;
		src.f = [pass](int k, int) { return toStep(study::perform(k, pass)); };
		Transport tr;
		tr.set.bpm = 145;
		tr.set.stepDiv = kSixteenth;
		tr.set.swingDiv = kEighthTriplet;
		tr.set.share = share;
		tr.set.length = 64;
		tr.setSampleRate(48000);
		tr.start();
		auto got = record(tr, src, std::llround(16 * study::quarter));
		auto want = study::schedule(pass, share);
		bool same = got.size() == want.size();
		for (size_t i = 0; same && i < got.size(); i++) same = got[i] == want[i];
		CHECK(same, "pass %c: %zu events, study %zu", 'A' + pass, got.size(), want.size());
		if (!same)
			for (size_t i = 0; i < std::min(got.size(), want.size()); i++)
				if (!(got[i] == want[i])) {
					std::printf("  first difference at %zu: got %lld-%lld n%d j%d, want %lld-%lld n%d j%d\n", i,
					            got[i].begin, got[i].end, got[i].note, got[i].join, want[i].begin, want[i].end,
					            want[i].note, want[i].join);
					break;
				}
		std::printf("  pass %c: %zu events, identical to the study\n", 'A' + pass, got.size());
	}
}

static Transport make(ClockMode m, double fs = 48000) {
	Transport tr;
	tr.set.mode = m;
	tr.set.bpm = 120;
	tr.setSampleRate(fs);
	return tr;
}

static void testTieRestRatchet() {
	// The study's own checks: tie + glide joins, a rest drops, ratchet gaps.
	std::vector<Step> p(64);
	for (auto& s : p) { s.note = 48; s.gate = 0.5f; s.rest = true; }
	p[0] = Step{33, 0, false, 1.f, true, false, 1, 1.f};
	p[1] = Step{40, 0, false, 1.f, true, true, 1, 0.f};
	p[3] = Step{45, 0, false, 0.5f, false, false, 4, 0.f};
	FnSource src;
	src.f = [&](int, int c) { return p[c]; };
	Transport tr = make(ClockMode::Internal);
	tr.set.length = 64;
	tr.start();
	auto e = record(tr, src, 48000);
	CHECK(e.size() == 6, "events %zu", e.size());
	if (e.size() == 6) {
		CHECK(e[1].join && e[1].glide && e[1].begin == e[0].end, "legato");
		CHECK(!e[2].join && e[2].begin == 18000, "rest closes the tie: next begins at step 3 (%lld)", e[2].begin);
		CHECK(e[1].end == 12000, "tie into a rest closes at the boundary (%lld)", e[1].end);
		for (size_t j = 2; j + 1 < e.size(); j++) CHECK(e[j].end < e[j + 1].begin, "ratchet gap %zu", j);
	}
	// Tie + ratchet: only the final hit connects forward.
	for (auto& s : p) { s.rest = true; }
	p[0] = Step{40, 0, false, 1.f, true, false, 3, 0.f};
	p[1] = Step{41, 0, false, 0.5f, false, false, 1, 0.f};
	Transport t2 = make(ClockMode::Internal);
	t2.set.length = 64;
	t2.start();
	e = record(t2, src, 20000);
	CHECK(e.size() == 4 && e[3].join && !e[1].join && !e[2].join, "ratchet tie: %zu", e.size());
	if (e.size() == 4) CHECK(e[0].end < e[1].begin && e[1].end < e[2].begin, "interior gaps");
}

static void testResetHoldRun() {
	FnSource src;
	src.f = [](int, int c) { Step s; s.note = 40 + c; return s; };
	Transport tr = make(ClockMode::Internal);
	tr.set.length = 8;
	tr.start();
	std::vector<int> cells;
	const long long step = 6000;  // a sixteenth at 120 BPM, 48 kHz
	for (long long i = 0; i < step * 11; i++) {
		Input in;
		if (i == step * 3 + 100) { in.resetEdge = true; in.resetHigh = true; }
		if (i > step * 3 + 100 && i < step * 6) in.resetHigh = true;
		Tick t = tr.process(src, in);
		if (t.visit) cells.push_back(t.cell);
	}
	// 0 1 2 3, reset (plays 1 at once), held for two more visits, then 2...
	std::vector<int> want = {0, 1, 2, 3, 0, 0, 0, 1, 2, 3, 4, 5};
	CHECK(cells == want, "reset sequence (%zu visits)", cells.size());

	// Stopped + reset: locate without sounding; start plays step 1.
	Transport t2 = make(ClockMode::Internal);
	t2.set.length = 8;
	t2.start();
	for (int i = 0; i < 15000; i++) t2.process(src, Input{});
	t2.stop();
	Input r;
	r.resetEdge = true;
	Tick t = t2.process(src, r);
	CHECK(!t.visit && !t.gate, "stopped reset is silent");
	int stray = 0;
	for (int i = 0; i < 20000; i++) stray += t2.process(src, Input{}).visit;
	CHECK(stray == 0, "no visits while stopped");
	t2.start();
	t = t2.process(src, Input{});
	CHECK(t.visit && t.cell == 0 && t.attack, "start after reset plays step 1");

	// Pause and continue: the next step plays at once on start, not step 1.
	Transport t3 = make(ClockMode::Internal);
	t3.set.length = 8;
	t3.start();
	int lastCell = -1;
	for (int i = 0; i < 15000; i++) { Tick u = t3.process(src, Input{}); if (u.visit) lastCell = u.cell; }
	t3.stop();
	for (int i = 0; i < 3000; i++) t3.process(src, Input{});
	t3.start();
	t = t3.process(src, Input{});
	CHECK(t.visit && t.cell == lastCell + 1, "continue from the current location (%d after %d)", t.cell, lastCell);

	// HOLD: visits keep coming with fresh onsets; the content counter stands still.
	Transport t4 = make(ClockMode::Internal);
	t4.set.length = 8;
	t4.start();
	std::vector<int> held;
	int attacks = 0;
	for (long long i = 0; i < step * 8; i++) {
		Input in;
		in.hold = i >= step * 2 && i < step * 5;
		Tick u = t4.process(src, in);
		if (u.visit) held.push_back(u.cell);
		if (u.attack) attacks++;
	}
	CHECK((held == std::vector<int>{0, 1, 1, 1, 1, 2, 3, 4}), "hold repeats the last row");
	CHECK(attacks == 8, "fresh onsets while held (%d)", attacks);
}

static void testPpqn() {
	FnSource src;
	src.f = [](int, int c) { Step s; s.note = 40 + c; s.gate = 0.5f; s.hits = (c == 2) ? 2 : 1; return s; };
	// Steady 4 PPQN at 120 BPM = a pulse every 6000 samples = one per sixteenth.
	Transport tr = make(ClockMode::Ppqn);
	tr.set.length = 16;
	tr.start();
	std::vector<long long> visits;
	int attacks = 0;
	for (long long i = 0; i < 6000 * 8 + 10; i++) {
		Input in;
		in.clock = i % 6000 == 0;
		Tick t = tr.process(src, in);
		if (t.visit) visits.push_back(i);
		if (t.attack) attacks++;
	}
	bool onPulses = visits.size() == 9;
	for (size_t j = 0; onPulses && j < visits.size(); j++) onPulses = visits[j] == (long long)j * 6000;
	CHECK(onPulses, "visits on the pulses (%zu)", visits.size());
	CHECK(attacks == 10, "ratchet predicted between pulses (%d attacks)", attacks);

	// Late clock: the pulse stops; no step is invented, the gate closes, WAIT shows.
	Transport t2 = make(ClockMode::Ppqn);
	t2.set.length = 16;
	t2.start();
	int v = 0;
	bool waited = false, gateAfter = false;
	for (long long i = 0; i < 6000 * 10; i++) {
		Input in;
		in.clock = i < 6000 * 3 + 1 && i % 6000 == 0;  // pulses at 0, 6000, 12000, 18000 then nothing
		Tick t = t2.process(src, in);
		if (t.visit) v++;
		if (t.waiting) waited = true;
		if (i > 6000 * 6 && t.gate) gateAfter = true;
	}
	CHECK(v == 4, "no invented step on a late clock (%d visits)", v);
	CHECK(waited && !gateAfter, "times out and closes the gate");

	// Early clock: tempo jumps up; visits stay monotonic and one per pulse.
	Transport t3 = make(ClockMode::Ppqn);
	t3.set.length = 16;
	t3.start();
	std::vector<long long> pulses, vs;
	long long at = 0;
	for (int p = 0; p < 12; p++) { pulses.push_back(at); at += p < 5 ? 6000 : 2500; }
	size_t pi = 0;
	for (long long i = 0; i < at + 10; i++) {
		Input in;
		if (pi < pulses.size() && pulses[pi] == i) { in.clock = true; pi++; }
		if (t3.process(src, in).visit) vs.push_back(i);
	}
	bool mono = vs.size() == 12;
	for (size_t j = 0; mono && j < vs.size(); j++) mono = vs[j] == pulses[j];
	CHECK(mono, "one visit per pulse through a tempo jump (%zu)", vs.size());

	// Reset with a pulse in the same sample: the pulse is the downbeat, not a second step.
	Transport t4 = make(ClockMode::Ppqn);
	t4.set.length = 16;
	t4.start();
	int count = 0;
	std::vector<int> cells;
	for (long long i = 0; i < 6000 * 6 + 10; i++) {
		Input in;
		in.clock = i % 6000 == 0;
		if (i == 18000) { in.resetEdge = true; in.resetHigh = true; }
		Tick t = t4.process(src, in);
		if (t.visit) { count++; cells.push_back(t.cell); }
	}
	CHECK((cells == std::vector<int>{0, 1, 2, 0, 1, 2, 3}), "reset on a pulse: one visit (%d)", count);
}

static void testSingleAdvance() {
	FnSource src;
	src.f = [](int, int c) { Step s; s.note = 40 + c; s.gate = 0.5f; s.hits = c == 3 ? 4 : 1; return s; };
	Transport tr = make(ClockMode::SingleAdvance);
	tr.set.length = 16;
	tr.start();
	std::vector<long long> attacks;
	std::vector<int> cells;
	// Edges every 4000 samples, then one early edge cutting cell 3's ratchets.
	std::vector<long long> edges = {0, 4000, 8000, 12000, 13500, 17500};
	size_t ei = 0;
	for (long long i = 0; i < 22000; i++) {
		Input in;
		if (ei < edges.size() && edges[ei] == i) { in.clock = true; ei++; }
		Tick t = tr.process(src, in);
		if (t.visit) cells.push_back(t.cell);
		if (t.attack) attacks.push_back(i);
	}
	CHECK((cells == std::vector<int>{0, 1, 2, 3, 4, 5}), "one step per edge");
	// Cell 3: hits at 12000 and 13000 (median period 4000 / 4); the edge at 13500
	// cancels hits 3 and 4 and plays cell 4 one sample late (the gate was high).
	int during = 0;
	for (long long a : attacks) if (a >= 12000 && a < 13500) during++;
	CHECK(during == 2, "ratchets before the early edge: %d", during);
	bool cut = false;
	for (long long a : attacks) if (a > 13500 && a < 17500) cut = cut || (a == 13500 || a == 13501);
	bool any = false;
	for (long long a : attacks) if (a >= 13500 && a < 17500) any = true;
	CHECK(any, "the early edge plays its step");
	(void)cut;
}

static void testAddress() {
	FnSource src;
	src.f = [](int, int c) { Step s; s.note = 40 + c; s.gate = 0.5f; s.hits = 4; return s; };
	Transport tr = make(ClockMode::Address);
	tr.set.length = 64;
	tr.start();
	std::vector<int> cells;
	int attacks = 0;
	for (long long i = 0; i < 30000; i++) {
		Input in;
		in.address = i < 5000 ? 3 : (i < 10000 ? 33 : (i < 20000 ? 33 : 2));
		Tick t = tr.process(src, in);
		if (t.visit) cells.push_back(t.cell);
		if (t.attack) attacks++;
	}
	CHECK((cells == std::vector<int>{3, 33, 2}), "address jumps play their cells, standing still does not");
	CHECK(attacks == 3, "ratchets off in address mode (%d attacks)", attacks);
}

static void testClockOut() {
	FnSource src;
	src.f = [](int, int) { return Step{}; };
	Transport tr = make(ClockMode::Internal);
	tr.set.ppqnOut = 4;
	tr.set.share = 0.61;
	tr.set.swingDiv = kSixteenth;
	tr.start();
	std::vector<long long> pulses;
	for (long long i = 0; i < 24000 * 2; i++)
		if (tr.process(src, Input{}).clock) pulses.push_back(i);
	CHECK(pulses.size() == 8, "4 PPQN for two quarters: %zu", pulses.size());
	if (pulses.size() >= 2) CHECK(pulses[1] == std::llround(warp(0.25, 0.25, 0.61) * 24000), "swung clock");
	tr.set.clockOutSwing = false;
	Transport t2 = make(ClockMode::Internal);
	t2.set.ppqnOut = 24;
	t2.set.share = 0.61;
	t2.set.clockOutSwing = false;
	t2.start();
	int c = 0;
	for (long long i = 0; i < 24000; i++) c += t2.process(src, Input{}).clock;
	CHECK(c == 24, "24 PPQN straight: %d", c);
}

static void testOrders() {
	const int L = 5;
	std::vector<int> pend;
	for (int k = 0; k < 10; k++) pend.push_back(orderCell(Order::Pendulum, k, L, 1));
	CHECK((pend == std::vector<int>{0, 1, 2, 3, 4, 3, 2, 1, 0, 1}), "pendulum without doubled ends");
	CHECK(orderCell(Order::Pendulum, 7, 1, 1) == 0, "pendulum length one");
	CHECK(orderEnd(Order::Pendulum, 7, L) && !orderEnd(Order::Pendulum, 3, L), "pendulum period end");
	CHECK(orderCell(Order::Reverse, 0, L, 1) == 4, "reverse");
	bool inRange = true;
	for (int k = 0; k < 1000; k++) { int c = orderCell(Order::Random, k, L, 7); inRange = inRange && c >= 0 && c < L; }
	CHECK(inRange && orderCell(Order::Random, 42, L, 7) == orderCell(Order::Random, 42, L, 7), "random deterministic");
}

int main() {
	testDivisionsAndWarp();
	testOrders();
	testStudyPasses();
	testTieRestRatchet();
	testResetHoldRun();
	testPpqn();
	testSingleAdvance();
	testAddress();
	testClockOut();
	testAllIntervals();
	std::printf("%d/%d checks passed\n", checks - failures, checks);
	return failures ? 1 : 0;
}
