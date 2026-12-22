// MAMA64 stage 4 (M4 PRINT 64) checks. Headless, no Rack.
// SPDX-License-Identifier: GPL-3.0-or-later
#include <cmath>
#include <cstdio>
#include <functional>
#include <memory>
#include <vector>

#include <mama64/history.hpp>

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

using Bank = std::array<Pattern, kPatterns>;

static bool sameStep(const Step& a, const Step& b) {
	return a.note == b.note && a.fine == b.fine && a.rest == b.rest && a.gate == b.gate && a.tie == b.tie &&
		a.glide == b.glide && a.hits == b.hits && a.accent == b.accent && a.locks == b.locks;
}
static Step stepOf(const Cell& c) {
	Step s;
	s.note = c.note; s.fine = c.fine; s.rest = c.rest; s.gate = c.gate; s.tie = c.tie; s.glide = c.glide;
	s.hits = c.hits; s.accent = c.accent; s.locks = c.locks;
	return s;
}

// The study's pass C material with borrowed articulation and accents, plus a
// colour lane on a free length-3 reader so locks move too.
static void material(Bank& b) {
	constexpr int notes[16] = {33, 33, 45, 36, 33, 43, 33, 40, 33, 33, 36, 43, 33, 45, 40, 36};
	constexpr int art[7] = {3, 8, 5, 2, 4, 8, 3};
	Pattern& m = b[0];
	m.length = 16;
	for (int p = 0; p < 16; p++) { m.cells[p].note = notes[p]; m.cells[p].rest = p == 1 || p == 6 || p == 9 || p == 12; }
	for (int i = 0; i < 7; i++) {
		Cell& c = b[1].cells[i];
		c.gate = art[i] / 8.f; c.tie = art[i] == 8; c.glide = i == 2 || i == 6; c.hits = i == 3 ? 2 : 1;
	}
	for (int i = 0; i < 5; i++) b[2].cells[i].accent = (i == 0 || i == 3) ? 1.f : 0.f;
	for (int j = 0; j < 3; j++) b[3].cells[j].locks[0] = {LockCutoff, 0.3f * j};
	m.lanes[LaneArt] = Lane{1, 0, 7, 0, Order::Forward, LaneMode::Free, 1, 1, 1};
	m.lanes[LaneAcc] = Lane{2, 0, 5, 0, Order::Forward, LaneMode::Free, 1, 1, 1};
	m.lanes[LaneColour] = Lane{3, 0, 3, 0, Order::Forward, LaneMode::Free, 1, 1, 1};
}

struct Ev { long long begin, end; int note; bool join, glide, accent; };

// Plays `samples` with the resolver, recording visits into `hist` and events.
static std::vector<Ev> play(Resolver& r, History* hist, long long samples, std::vector<Step>* steps = nullptr,
                            const std::function<void(long long, Transport&, Resolver&, Input&)>& hook = nullptr) {
	Transport tr;
	tr.set.bpm = 145; tr.set.stepDiv = kSixteenth; tr.set.swingDiv = kEighthTriplet; tr.set.share = 0.61;
	tr.set.length = r.masterLength();
	tr.setSampleRate(48000);
	tr.start();
	std::vector<Ev> ev;
	bool was = false;
	for (long long i = 0; i < samples; i++) {
		Input in;
		if (hook) hook(i, tr, r, in);
		Tick t = tr.process(r, in);
		if (t.visit) {
			if (steps) steps->push_back(t.step);
			if (hist) {
				VisitRecord v;
				v.step = t.step; v.cell = t.cell; v.content = t.content;
				v.laneCell = r.lastCell; v.lanePattern = r.lastPattern;
				v.stepDiv = tr.set.stepDiv; v.swingDiv = tr.set.swingDiv; v.share = float(tr.set.share); v.bpm = float(tr.set.bpm);
				hist->record(v);
			}
		}
		if (t.attack || t.join) {
			if (t.join && !ev.empty()) ev.back().end = i;
			ev.push_back({i, -1, t.note, t.join, t.glide, t.accent > 0.f});
		}
		if (was && !t.gate && !ev.empty() && ev.back().end < 0) ev.back().end = i;
		was = t.gate;
	}
	return ev;
}

static const double kSamplesPerQuarter = 48000 * 60.0 / 145.0;

static void testPrintReplays() {
	// Four bars of the borrowed performance, printed, auditioned from a cold start:
	// the same events, sample for sample (the study's PRINT check, now with lanes).
	auto bank = std::make_unique<Bank>();
	material(*bank);
	const Bank before = *bank;
	Resolver live;
	live.bank = bank.get();
	History h;
	const long long window = std::llround(16 * kSamplesPerQuarter);
	auto take = play(live, &h, window);
	CHECK(h.count == 64, "64 visits recorded: %d", h.count);
	PrintResult p = printHistory(h, PrintOptions{});
	CHECK(p.length == 64 && p.pattern.length == 64 && !p.timingChanged, "printed 64");
	for (int l = 0; l < kLanes; l++) CHECK(p.pattern.lanes[l].source == -1 && p.pattern.lanes[l].mode == LaneMode::Follow, "no donors left (lane %d)", l);
	Resolver aud;
	aud.bank = bank.get();
	aud.audition = &p.pattern;
	auto replay = play(aud, nullptr, window);
	bool same = take.size() == replay.size();
	for (size_t i = 0; same && i < take.size(); i++)
		same = take[i].begin == replay[i].begin && take[i].end == replay[i].end && take[i].note == replay[i].note &&
			take[i].join == replay[i].join && take[i].glide == replay[i].glide && take[i].accent == replay[i].accent;
	CHECK(same, "printed take replays identically: %zu vs %zu events", take.size(), replay.size());
	std::printf("  printed 64 visits (%zu events) replay sample-identical\n", take.size());
	bool bankSame = true;
	for (int i = 0; i < kPatterns && bankSame; i++)
		for (int c = 0; c < kCells && bankSame; c++) bankSame = sameStep(stepOf((*bank)[i].cells[c]), stepOf(before[i].cells[c]));
	CHECK(bankSame, "PRINT and audition leave the bank alone");
}

static void testRingWrap() {
	auto bank = std::make_unique<Bank>();
	material(*bank);
	Resolver r;
	r.bank = bank.get();
	History h;
	std::vector<Step> steps;
	play(r, &h, std::llround(50 * kSamplesPerQuarter) + 10, &steps);  // 200 visits: the ring wraps three times
	CHECK(steps.size() == 201 && h.count == 64, "%zu visits", steps.size());
	PrintResult p = printHistory(h, PrintOptions{64, 0, true, true});
	bool match = true;
	for (int i = 0; i < 64; i++) match = match && sameStep(stepOf(p.pattern.cells[i]), steps[steps.size() - 64 + i]);
	CHECK(match, "the last 64 visits, oldest first, across the wrap");
	// The printed pattern replays the same resolved trace.
	Resolver aud;
	aud.bank = bank.get();
	aud.audition = &p.pattern;
	bool trace = true;
	for (int k = 0; k < 64; k++) trace = trace && sameStep(aud.resolve(k, k), steps[steps.size() - 64 + k]);
	CHECK(trace, "resolved traces match");
	// Shorter prints and a rotated seam.
	PrintResult q = printHistory(h, PrintOptions{16, 3, false, false});
	CHECK(q.length == 16 && q.pattern.length == 16, "print 16");
	bool rot = true;
	for (int i = 0; i < 16; i++) {
		Step want = steps[steps.size() - 16 + (i + 3) % 16];
		Step got = stepOf(q.pattern.cells[i]);
		if (i == 0) want.glide = false;
		if (i == 15) want.tie = false;
		rot = rot && sameStep(got, want);
	}
	CHECK(rot, "rotate 3: the seam moves");
	// Fewer visits than asked: print what there is.
	History s;
	Resolver r2;
	r2.bank = bank.get();
	play(r2, &s, std::llround(2.4 * kSamplesPerQuarter));
	CHECK(printHistory(s, PrintOptions{}).length == 10, "10 visits available: %d", printHistory(s, PrintOptions{}).length);
}

static void testPolicies() {
	History h;
	auto rec = [&](Step s) { VisitRecord v; v.step = s; h.record(v); };
	Step a; a.note = 40; a.glide = true;   // the window starts mid-slide
	Step b; b.note = 41;
	Step z; z.note = 43; z.tie = true;     // and ends tied
	rec(a); rec(b); rec(z);
	PrintResult p = printHistory(h, PrintOptions{3, 0, false, false});
	CHECK(!p.pattern.cells[0].glide && !p.pattern.cells[2].tie, "default: fresh attack, no wrap tie");
	p = printHistory(h, PrintOptions{3, 0, true, true});
	CHECK(p.pattern.cells[0].glide && p.pattern.cells[2].tie, "pickup and wrap tie kept");
	h.clear();
	Step r; r.rest = true;
	rec(r); rec(b); rec(z);
	p = printHistory(h, PrintOptions{3, 0, true, false});
	CHECK(!p.pattern.cells[2].tie, "no wrap tie into a rest");
	// A timing change inside the window is reported.
	h.clear();
	VisitRecord v1, v2;
	v2.bpm = 130.f;
	h.record(v1); h.record(v2);
	CHECK(printHistory(h, PrintOptions{}).timingChanged, "tempo change flagged");
}

static void testHoldMuteRecorded() {
	auto bank = std::make_unique<Bank>();
	material(*bank);
	Resolver r;
	r.bank = bank.get();
	History h;
	std::vector<Step> steps;
	const long long step = std::llround(kSamplesPerQuarter / 4);
	play(r, &h, step * 12, &steps, [&](long long i, Transport&, Resolver& rr, Input& in) {
		// Visit k sits at the swung time W(k/4) (61 % share, eighth-triplet pairs).
		auto at = [](int k) { return std::llround(kSamplesPerQuarter * warp(k * 0.25, 1.0 / 3.0, 0.61)); };
		in.hold = i >= at(3) && i < at(5);
		rr.perf.mute = i >= at(8) && i < at(10);
	});
	CHECK(h.count == int(steps.size()), "every visit recorded, repeats included (%d)", h.count);
	(void)step;
	bool held = sameStep(h.last(h.count, 3).step, h.last(h.count, 2).step) && sameStep(h.last(h.count, 4).step, h.last(h.count, 2).step)
		&& h.last(h.count, 5).cell == 3;  // the counter stood still
	CHECK(held, "HOLD repeats land in the history");
	CHECK(h.last(h.count, 8).step.rest && h.last(h.count, 9).step.rest, "mute writes rests");
}

static void testStoreUndo() {
	auto bank = std::make_unique<Bank>();
	Store st;
	Pattern p;
	p.length = 7;
	p.cells[0].note = 99;
	CHECK(st.store(*bank, 5, p, false), "an empty slot takes it");
	CHECK((*bank)[5].length == 7 && st.used[5], "stored");
	Pattern q;
	q.length = 3;
	CHECK(!st.store(*bank, 5, q, false) && (*bank)[5].length == 7, "an occupied slot needs confirmation");
	CHECK(st.store(*bank, 5, q, true) && (*bank)[5].length == 3, "confirmed replacement");
	CHECK(st.undoLast(*bank) && (*bank)[5].length == 7 && (*bank)[5].cells[0].note == 99 && st.used[5], "one undo restores the slot");
	CHECK(!st.undoLast(*bank), "one undo, not a stack");
}

int main() {
	testPrintReplays();
	testRingWrap();
	testPolicies();
	testHoldMuteRecorded();
	testStoreUndo();
	std::printf("%d/%d checks passed\n", checks - failures, checks);
	return failures ? 1 : 0;
}
