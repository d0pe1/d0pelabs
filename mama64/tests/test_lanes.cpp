// MAMA64 stage 3 (M3 expression) checks: lanes, donors, locks. Headless, no Rack.
// SPDX-License-Identifier: GPL-3.0-or-later
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

#include <mama64/lanes.hpp>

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
static Step rowOf(const Cell& c) {
	Step s;
	s.note = c.note; s.fine = c.fine; s.rest = c.rest; s.gate = c.gate; s.tie = c.tie; s.glide = c.glide;
	s.hits = c.hits; s.accent = c.accent; s.locks = c.locks;
	return s;
}
static void scramble(Pattern& p, uint32_t seed) {
	for (int i = 0; i < kCells; i++) {
		Cell& c = p.cells[i];
		const uint32_t h = hash32(seed + i);
		c.note = 24 + h % 60; c.fine = float(h % 7) * 0.1f; c.rest = h % 5 == 0; c.gate = float(1 + h % 8) / 8.f;
		c.tie = h % 9 == 0; c.glide = h % 4 == 0; c.hits = 1 + h % 8; c.accent = float(h % 3) / 2.f;
		c.locks[0] = {LockCutoff, float(int(h % 11) - 5) * 0.2f};
	}
}

// ---- the study (mama64/tools/mama64_study.cpp), passes C and D ----
namespace study {
constexpr int SR = 48000, N = 64;
constexpr double quarter = SR * 60.0 / 145.0;
constexpr int notes[16] = {33, 33, 45, 36, 33, 43, 33, 40, 33, 33, 36, 43, 33, 45, 40, 36};
constexpr int widths[16] = {3, 2, 8, 4, 2, 3, 2, 4, 3, 3, 8, 4, 2, 2, 3, 4};
constexpr int art[7] = {3, 8, 5, 2, 4, 8, 3};
constexpr float colour[8] = {0, .6f, -.2f, .25f, -.1f, 1.05f, .28f, .8f};
int address(double v, int length) { return std::min(length - 1, int(std::floor(std::clamp((v + 5.) / 10., 0., 1.) * length))); }
struct S { int note, eighths, pulses; bool rest, glide, accent; float cutoff, mix; };
S perform(int k, int pass) {
	const int p = k % 16;
	S s{notes[p], widths[p], p == 14 ? 2 : 1, p == 1 || p == 6 || p == 9 || p == 12, p == 3 || p == 11, p == 0 || p == 5 || p == 10, 0.f, 0.f};
	if (pass >= 2) {
		s.eighths = art[k % 7]; s.glide = k % 7 == 2 || k % 7 == 6; s.pulses = k % 7 == 3 ? 2 : 1; s.accent = k % 5 == 0 || k % 5 == 3;
	}
	if (pass == 3) {
		int j = address(4.95 * std::sin(k * .39), 8);
		s.cutoff = colour[j];
		s.mix = .10f + .8f * j / 7;
	}
	return s;
}
struct Event { long long begin, end; int note; bool join, glide, accent; float cutoff, mix; };
std::vector<Event> schedule(int pass) {
	std::vector<Event> ev;
	auto frame = [](double x) { return (long long)std::llround(quarter * warp(x, 1. / 3., .61)); };
	bool tied = false;
	for (int k = 0; k < N; k++) {
		const auto s = perform(k, pass);
		if (s.rest) { tied = false; continue; }
		for (int j = 0; j < s.pulses; j++) {
			double u = (k + double(j) / s.pulses) * .25, v = (k + double(j + 1) / s.pulses) * .25;
			long long a = frame(u), b = frame(v);
			bool more = j + 1 < s.pulses;
			long long z = std::clamp(frame(u + (v - u) * s.eighths / 8.), a + 1, b - (more ? 1 : 0));
			ev.push_back({a, z, s.note, tied && j == 0, j == 0 && s.glide, j == 0 && s.accent, s.cutoff, s.mix});
		}
		tied = s.eighths == 8;
	}
	return ev;
}
}  // namespace study

// The study's material as MAMA64 data: pattern 0 is the sixteen-note row, 1 the
// seven articulation cells, 2 the five accent cells, 3 the eight colours.
static void studyBank(Bank& b, int pass) {
	Pattern& m = b[0];
	m = Pattern{};
	m.length = 16;
	for (int p = 0; p < 16; p++) {
		Cell& c = m.cells[p];
		c.note = study::notes[p]; c.gate = study::widths[p] / 8.f; c.tie = study::widths[p] == 8; c.hits = p == 14 ? 2 : 1;
		c.rest = p == 1 || p == 6 || p == 9 || p == 12; c.glide = p == 3 || p == 11; c.accent = (p == 0 || p == 5 || p == 10) ? 1.f : 0.f;
	}
	Pattern& a = b[1];
	for (int i = 0; i < 7; i++) {
		Cell& c = a.cells[i];
		c.gate = study::art[i] / 8.f; c.tie = study::art[i] == 8; c.glide = i == 2 || i == 6; c.hits = i == 3 ? 2 : 1;
	}
	Pattern& x = b[2];
	for (int i = 0; i < 5; i++) x.cells[i].accent = (i == 0 || i == 3) ? 1.f : 0.f;
	Pattern& col = b[3];
	for (int j = 0; j < 8; j++) {
		col.cells[j].locks[0] = {LockCutoff, study::colour[j]};
		col.cells[j].locks[1] = {LockWave, .10f + .8f * j / 7};
	}
	if (pass >= 2) {
		m.keepRests = true;
		m.lanes[LaneArt] = Lane{1, 0, 7, 0, Order::Forward, LaneMode::Free, 1, 1, 1};
		m.lanes[LaneAcc] = Lane{2, 0, 5, 0, Order::Forward, LaneMode::Free, 1, 1, 1};
	}
	if (pass == 3) m.lanes[LaneColour] = Lane{3, 0, 8, 0, Order::Forward, LaneMode::Follow, 1, 1, 1};
}

static float lockOf(const Step& s, uint8_t target) {
	for (auto& l : s.locks) if (l.target == target) return l.value;
	return 0.f;
}

static void testStudyCD() {
	for (int pass = 2; pass < 4; pass++) {
		auto bank = std::make_unique<Bank>();
		studyBank(*bank, pass);
		Resolver r;
		r.bank = bank.get();
		r.active = 0;
		r.perf.cvConnected[LaneColour] = pass == 3;
		Transport tr;
		tr.set.bpm = 145; tr.set.stepDiv = kSixteenth; tr.set.swingDiv = kEighthTriplet; tr.set.share = 0.61;
		tr.set.length = r.masterLength();
		tr.setSampleRate(48000);
		tr.start();
		std::vector<study::Event> got;
		bool was = false;
		float cut = 0, mix = 0;
		for (long long i = 0; i < std::llround(16 * study::quarter); i++) {
			// The sampled gesture: the voltage the next visit will read.
			r.perf.cv[LaneColour] = float(4.95 * std::sin(tr.content * .39));
			Tick t = tr.process(r, Input{});
			if (t.visit) { cut = lockOf(t.step, LockCutoff); mix = lockOf(t.step, LockWave); }
			if (t.attack || t.join) {
				if (t.join && !got.empty()) got.back().end = i;
				got.push_back({i, -1, t.note, t.join, t.glide, t.accent > 0.f, cut, mix});
			}
			if (was && !t.gate && !got.empty() && got.back().end < 0) got.back().end = i;
			was = t.gate;
		}
		auto want = study::schedule(pass);
		bool same = got.size() == want.size();
		for (size_t i = 0; same && i < got.size(); i++) {
			const auto &g = got[i], &w = want[i];
			same = g.begin == w.begin && g.end == w.end && g.note == w.note && g.join == w.join && g.glide == w.glide &&
				g.accent == w.accent && g.cutoff == w.cutoff && g.mix == w.mix;
			if (!same) std::printf("  first difference at %zu: got %lld-%lld n%d c%.3f m%.3f, want %lld-%lld n%d c%.3f m%.3f\n", i, g.begin, g.end, g.note, g.cutoff, g.mix, w.begin, w.end, w.note, w.cutoff, w.mix);
		}
		CHECK(same, "pass %c: %zu events, study %zu", 'A' + pass, got.size(), want.size());
		if (same) std::printf("  pass %c: %zu events, identical to the study (timing, notes, ties, accents, colours)\n", 'A' + pass, got.size());
	}
}

static void testLinkedIsOneRow() {
	auto bank = std::make_unique<Bank>();
	for (int p = 0; p < kPatterns; p++) scramble((*bank)[p], 1000u * p);
	Resolver r;
	r.bank = bank.get();
	bool same = true;
	for (int pat : {0, 17, 63}) {
		r.active = pat;
		for (int L : {1, 7, 16, 64}) {
			(*bank)[pat].length = L;
			(*bank)[pat].keepRests = true;
			for (int k = 0; k < 200; k++) {
				const int c = orderCell(Order::Pendulum, k, L, 1);
				same = same && sameStep(r.resolve(k, c), rowOf((*bank)[pat].cells[c]));
			}
		}
	}
	CHECK(same, "all lanes linked = one row read at the master cell");
}

static void testCycle560() {
	auto bank = std::make_unique<Bank>();
	Pattern& p = (*bank)[0];
	for (int i = 0; i < kCells; i++) { p.cells[i].note = 30 + i; p.cells[i].gate = (1 + i % 8) / 8.f; p.cells[i].accent = i / 64.f; }
	p.length = 16;
	p.keepRests = false;
	p.lanes[LaneArt] = Lane{-1, 16, 7, 0, Order::Forward, LaneMode::Free, 1, 1, 1};
	p.lanes[LaneAcc] = Lane{-1, 32, 5, 0, Order::Forward, LaneMode::Free, 1, 1, 1};
	Resolver r;
	r.bank = bank.get();
	std::vector<Step> seq;
	for (int k = 0; k < 2 * 560; k++) seq.push_back(r.resolve(k, k % 16));
	bool periodic = true;
	for (int k = 0; k < 560; k++) periodic = periodic && sameStep(seq[k], seq[k + 560]);
	CHECK(periodic, "repeats after 560 visits");
	bool shorter = false;
	for (int d : {1, 2, 4, 5, 7, 8, 10, 14, 16, 20, 28, 35, 40, 56, 70, 80, 112, 140, 280}) {
		bool rep = true;
		for (int k = 0; k + d < 2 * 560 && rep; k++) rep = sameStep(seq[k], seq[k + d]);
		shorter = shorter || rep;
	}
	CHECK(!shorter, "and not sooner: 16 x 7 x 5 = 560 (35 bars of sixteenths)");
	// A 3/2 rate scans 0, 1, 3, 4, 6 ... without intermediate visits.
	p.lanes[LaneArt] = Lane{-1, 0, 64, 0, Order::Forward, LaneMode::Free, 3, 2, 1};
	std::vector<int> idx;
	for (int k = 0; k < 5; k++) { r.resolve(k, 0); idx.push_back(r.lastCell[LaneArt]); }
	CHECK((idx == std::vector<int>{0, 1, 3, 4, 6}), "rate 3/2 scans 0 1 3 4 6");
}

static void testDonors() {
	auto bank = std::make_unique<Bank>();
	scramble((*bank)[0], 11);
	scramble((*bank)[1], 22);
	(*bank)[0].lanes[LaneArt].source = 1;
	(*bank)[1].lanes[LaneArt].source = 0;
	(*bank)[0].keepRests = (*bank)[1].keepRests = false;
	Resolver r;
	r.bank = bank.get();
	r.active = 0;
	Step a = r.resolve(3, 3);
	CHECK(a.note == (*bank)[0].cells[3].note && a.gate == (*bank)[1].cells[3].gate && a.hits == (*bank)[1].cells[3].hits, "A plays B's articulation");
	r.active = 1;
	Step b = r.resolve(3, 3);
	CHECK(b.note == (*bank)[1].cells[3].note && b.gate == (*bank)[0].cells[3].gate, "B plays A's raw cells, not A's borrowed lane");
	// Cell 64, window bounds, rotation with a negative offset.
	Pattern& p = (*bank)[0];
	p.lanes[LanePitch] = Lane{-1, 63, 1, 0, Order::Forward, LaneMode::Follow, 1, 1, 1};
	r.active = 0;
	r.resolve(5, 5);
	CHECK(r.lastCell[LanePitch] == 63, "the 64th cell");
	p.lanes[LanePitch] = Lane{-1, 60, 10, 0, Order::Forward, LaneMode::Follow, 1, 1, 1};
	bool inside = true;
	for (int k = 0; k < 40; k++) { r.resolve(k, k % 16); inside = inside && r.lastCell[LanePitch] >= 60 && r.lastCell[LanePitch] <= 63; }
	CHECK(inside, "origin + length never passes cell 64");
	p.lanes[LanePitch] = Lane{-1, 0, 8, -3, Order::Forward, LaneMode::Follow, 1, 1, 1};
	r.resolve(1, 1);
	CHECK(r.lastCell[LanePitch] == 6, "rotation -3: cell %d", r.lastCell[LanePitch]);
}

static void testAddressLanes() {
	auto bank = std::make_unique<Bank>();
	scramble((*bank)[0], 5);
	Resolver r;
	r.bank = bank.get();
	(*bank)[0].lanes[LaneColour] = Lane{-1, 0, 8, 0, Order::Forward, LaneMode::Free, 1, 1, 1};
	r.perf.cvConnected[LaneColour] = true;
	r.perf.cv[LaneColour] = 5.f;
	r.resolve(0, 0);
	CHECK(r.lastCell[LaneColour] == 7, "top rail = last cell");
	r.perf.cv[LaneColour] = -5.f;
	r.resolve(1, 1);
	CHECK(r.lastCell[LaneColour] == 0, "bottom rail");
	r.perf.cv[LaneColour] = 0.f;
	r.resolve(2, 2);
	CHECK(r.lastCell[LaneColour] == 4, "a patched 0 V is data (cell %d)", r.lastCell[LaneColour]);
	r.perf.cvConnected[LaneColour] = false;
	r.resolve(5, 5);
	CHECK(r.lastCell[LaneColour] == 5, "unpatched: back to the lane's own reader");
	// Sampled at the visit only: a voltage jumping around between visits plays nothing.
	(*bank)[0].length = 16;
	r.perf.cvConnected[LaneColour] = true;
	Transport tr;
	tr.set.length = 16;
	tr.setSampleRate(48000);
	tr.start();
	int visits = 0;
	std::vector<int> seen;
	for (int i = 0; i < 6000 * 4; i++) {
		r.perf.cv[LaneColour] = (i % 997) * 0.01f - 5.f;
		Tick t = tr.process(r, Input{});
		if (t.visit) { visits++; seen.push_back(r.lastCell[LaneColour]); }
	}
	CHECK(visits == 4, "address jumps make no visits (%d)", visits);
}

static void testProbabilityMuteFreeze() {
	auto bank = std::make_unique<Bank>();
	Pattern& p = (*bank)[0];
	for (int i = 0; i < kCells; i++) { p.cells[i].note = 40 + i % 12; p.cells[i].prob = 50; }
	p.length = 16;
	Resolver a, b, c;
	a.bank = b.bank = c.bank = bank.get();
	c.perf.probSeed = 99;
	std::vector<Step> sa, sb, sc;
	for (int k = 0; k < 256; k++) { sa.push_back(a.resolve(k, k % 16)); sb.push_back(b.resolve(k, k % 16)); sc.push_back(c.resolve(k, k % 16)); }
	bool same = true, differ = false, notes = true;
	int played = 0;
	for (int k = 0; k < 256; k++) {
		same = same && sameStep(sa[k], sb[k]);
		differ = differ || sa[k].rest != sc[k].rest;
		notes = notes && sa[k].note == sc[k].note;
		played += !sa[k].rest;
	}
	CHECK(same, "probability reproducible");
	CHECK(differ && notes, "another seed changes which steps play, never the notes");
	CHECK(played > 90 && played < 166, "50 %% plays about half: %d of 256", played);

	// Mute advances and plays rests; unmuted it carries on where it is.
	for (auto& cell : p.cells) cell.prob = 100;
	Resolver m;
	m.bank = bank.get();
	Transport tr;
	tr.set.length = 16;
	tr.setSampleRate(48000);
	tr.start();
	std::vector<int> cells;
	int attacks = 0;
	for (int i = 0; i < 6000 * 8; i++) {
		m.perf.mute = i >= 6000 * 2 && i < 6000 * 5;
		Tick t = tr.process(m, Input{});
		if (t.visit) cells.push_back(t.cell);
		if (t.attack) attacks++;
	}
	CHECK((cells == std::vector<int>{0, 1, 2, 3, 4, 5, 6, 7}) && attacks == 5, "mute advances silently (%d attacks)", attacks);

	// Freeze: ART holds its index while PITCH moves on.
	p.lanes[LaneArt] = Lane{-1, 0, 7, 0, Order::Forward, LaneMode::Free, 1, 1, 1};
	Resolver f;
	f.bank = bank.get();
	f.resolve(0, 0);
	f.resolve(1, 1);
	f.perf.freeze[LaneArt] = true;
	f.resolve(2, 2);
	const int art = f.lastCell[LaneArt];
	f.resolve(3, 3);
	CHECK(f.lastCell[LaneArt] == art && art == 1 && f.lastCell[LanePitch] == 3, "freeze holds the lane");

	// Condition 1:2 plays on every other loop of the master row.
	for (auto& cell : p.cells) { cell.condA = 2; cell.condB = 2; }
	Resolver q;
	q.bank = bank.get();
	CHECK(q.resolve(3, 3).rest && !q.resolve(16 + 3, 3).rest && q.resolve(32 + 3, 3).rest, "condition 2:2");

	// Reference 32: one row, 4 hits, 32 steps.
	for (auto& cell : p.cells) { cell.condB = 0; cell.hits = 8; }
	p.length = 64;
	Resolver ref;
	ref.bank = bank.get();
	ref.perf.reference = true;
	Step s = ref.resolve(5, 5);
	CHECK(s.hits == 4 && ref.masterLength() == 32 && ref.lastCell[LaneArt] == 5, "Reference: linked, 4 hits, 32 steps");
	CHECK(p.length == 64, "switching templates never truncates the data");
}

int main() {
	testStudyCD();
	testLinkedIsOneRow();
	testCycle560();
	testDonors();
	testAddressLanes();
	testProbabilityMuteFreeze();
	std::printf("%d/%d checks passed\n", checks - failures, checks);
	return failures ? 1 : 0;
}
