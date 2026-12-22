// SUBMARINICON stage 1: time. The study fixture (events_145.csv from Nico's
// kit), the logic truth table, transport, internal and external clocks.
// SPDX-License-Identifier: GPL-3.0-or-later
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include <submarinicon/clock.hpp>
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

// Every mask x routing x logic against the definitions in §9.1.
static void testLogicTable() {
	for (unsigned m = 0; m < 16; ++m)
		for (unsigned r = 0; r < 16; ++r) {
			int n = 0, nr = 0;
			for (int j = 0; j < 4; ++j)
				if ((r >> j) & 1u) {
					nr++;
					n += (m >> j) & 1u;
				}
			CHECK(accept(m, r, Logic::Any) == (n > 0), "ANY m=%u r=%u", m, r);
			CHECK(accept(m, r, Logic::One) == (n == 1), "ONE m=%u r=%u", m, r);
			CHECK(accept(m, r, Logic::All) == (nr > 0 && n == nr), "ALL m=%u r=%u", m, r);
			CHECK(accept(m, r, Logic::Parity) == (n % 2 == 1), "PARITY m=%u r=%u", m, r);
		}
	// The design's table: R2 /3 and R3 /5, t 0..15.
	Pattern p;
	p.div[1] = 3;
	p.div[2] = 5;
	p.routes[1] = 6u;
	const std::vector<std::vector<int>> want = {{0, 3, 5, 6, 9, 10, 12, 15}, {3, 5, 6, 9, 10, 12}, {0, 15}};
	for (int l = 0; l < 3; ++l) {
		std::vector<int> got;
		for (int t = 0; t < 16; ++t)
			if (accept(p.maskAt(uint64_t(t)), 6u, Logic(l))) got.push_back(t);
		CHECK(got == want[l], "logic %d table", l);
	}
	// Three-way coincidence: exactly one and parity differ.
	CHECK(!accept(7u, 7u, Logic::One) && accept(7u, 7u, Logic::Parity), "three sources");
}

static std::vector<std::string> split(const std::string& s, char c) {
	std::vector<std::string> out;
	std::string x;
	std::istringstream in(s);
	while (std::getline(in, x, c)) out.push_back(x);
	if (!s.empty() && s.back() == c) out.push_back("");
	return out;
}

// The kit's fixture: 5 passes x 64 ticks at 145 BPM, 48 kHz. Masks, lane
// events, step positions, sends and every upper pitch, plus the sample of
// each tick from the internal clock.
static void testStudyFixture(const char* path) {
	std::ifstream in(path);
	CHECK(bool(in), "open %s", path);
	if (!in) return;
	std::string line;
	std::getline(in, line);
	Pattern p;  // dub study defaults
	Lanes lanes;
	MasterClock clk;
	clk.fs = 48000.0;
	clk.bpm = 145.0;
	clk.recompute();
	int64_t clkSample = 0;
	int rows = 0, pitches = 0;
	const int transpose[4] = {0, 0, 5, -2};
	while (std::getline(in, line)) {
		if (!line.empty() && line.back() == '\r') line.pop_back();
		const auto f = split(line, ',');
		CHECK(f.size() == 12, "row %d fields %zu", rows, f.size());
		if (f.size() != 12) break;
		const int pass = rows / 64 + 1, t = rows % 64;
		if (t == 0) {
			lanes.reset();
			clk = MasterClock();
			clk.fs = 48000.0;
			clk.bpm = 145.0;
			clk.recompute();
			clkSample = 0;
		}
		// The internal clock's tick t.
		while (!clk.process(true, 0.f)) ++clkSample;
		const int64_t at = clkSample++;
		const TickEvent e = lanes.tick(p);
		CHECK(std::atoi(f[0].c_str()) == pass, "pass row %d", rows);
		CHECK(std::atoi(f[2].c_str()) == t, "tick row %d", rows);
		CHECK(std::atoll(f[3].c_str()) == at, "local sample row %d: %s vs %lld", rows, f[3].c_str(), (long long)at);
		CHECK(std::atoi(f[5].c_str()) == int(e.mask), "mask row %d", rows);
		CHECK(std::atoi(f[6].c_str()) == int(e.due[0]), "bass row %d", rows);
		CHECK(std::atoi(f[7].c_str()) == int(e.due[1]), "stab row %d", rows);
		CHECK(std::atoi(f[8].c_str()) == 1 + e.pos[1], "step row %d", rows);
		const int off = transpose[e.pos[1]];
		CHECK(std::atoi(f[9].c_str()) == off, "transpose row %d", rows);
		CHECK(std::atoi(f[10].c_str()) == int(pass == 5 && e.due[1] && (e.mask & 4u)), "send row %d", rows);
		if (e.due[1]) {
			// Pass 1: the raw ratios 660/6, 660/5, 660/4; later: rootless
			// minor 9 on B1 = 660/6.
			std::vector<double> want;
			if (pass == 1) {
				for (double d : {6.0, 5.0, 4.0}) want.push_back(660.0 / d * std::exp2(off / 12.0));
			} else {
				const Voicing v = shapeVoicing(Min9NoRoot);
				for (int i = 0; i < v.count; ++i) want.push_back(110.0 * std::exp2((v.semi[i] + off) / 12.0));
			}
			std::istringstream tones(f[11]);
			double hz;
			size_t k = 0;
			while (tones >> hz) {
				CHECK(k < want.size() && std::fabs(want[k] - hz) <= 0.0000501, "pitch row %d tone %zu", rows, k);
				++k;
				++pitches;
			}
			CHECK(k == want.size(), "tone count row %d", rows);
		} else {
			CHECK(f[11].empty(), "no tones row %d", rows);
		}
		++rows;
	}
	CHECK(rows == 320, "rows %d", rows);
	CHECK(pitches == 570, "pitches %d", pitches);
}

// Constant tempo for one minute: every tick on round(k * period) (§11.3).
static void testInternalTrace() {
	for (double fs : {44100.0, 48000.0, 96000.0}) {
		MasterClock c;
		c.fs = fs;
		c.bpm = 133.0;
		c.recompute();
		const double period = fs * 60.0 / (133.0 * 4);
		uint64_t k = 0;
		int bad = 0;
		for (int64_t n = 0; n < int64_t(60 * fs); ++n)
			if (c.process(true, 0.f)) {
				if (n != std::llround(double(k) * period)) bad++;
				++k;
			}
		CHECK(bad == 0, "trace fs=%g bad=%d", fs, bad);
		uint64_t want = 0;
		while (std::llround(double(want) * period) < int64_t(60 * fs)) ++want;
		CHECK(k == want, "count %llu want %llu", (unsigned long long)k, (unsigned long long)want);
	}
}

// A tempo change keeps the musical phase: half way to tick 1 at 120 BPM,
// switch to 240: tick 1 lands half a new period later.
static void testTempoChange() {
	MasterClock c;
	c.fs = 48000.0;
	c.bpm = 120.0;
	c.recompute();  // 6000 samples per tick
	std::vector<int64_t> at;
	for (int64_t n = 0; n < 20000; ++n) {
		if (n == 3000) c.setBpm(240.0);
		if (c.process(true, 0.f)) at.push_back(n);
	}
	CHECK(at.size() >= 3 && at[0] == 0 && at[1] == 4500 && at[2] == 7500, "tempo change %lld %lld",
	      at.size() > 1 ? (long long)at[1] : -1LL, at.size() > 2 ? (long long)at[2] : -1LL);
	// Sample-rate change: the position survives, the period follows.
	MasterClock d;
	d.fs = 48000.0;
	d.bpm = 120.0;
	d.recompute();
	std::vector<int64_t> bt;
	for (int64_t n = 0; n < 20000; ++n) {
		if (n == 3000) d.setSampleRate(96000.0);
		if (d.process(true, 0.f)) bt.push_back(n);
	}
	CHECK(bt.size() >= 2 && bt[1] == 9000, "rate change tick 1 at %lld", bt.size() > 1 ? (long long)bt[1] : -1LL);
}

// Stop freezes; restart continues from the frozen position.
static void testStopContinue() {
	Transport tr;
	tr.clock.fs = 48000.0;
	tr.clock.bpm = 120.0;
	tr.clock.recompute();
	Pattern p;
	std::vector<int64_t> at;
	std::vector<uint64_t> ts;
	for (int64_t n = 0; n < 40000; ++n) {
		TransportIn in;
		in.playButton = (n == 9000 || n == 20000);  // stop at 9000 (1.5 ticks), start at 20000
		const TransportOut o = tr.process(in, p);
		if (o.tick) {
			at.push_back(n);
			ts.push_back(o.ev.t);
		}
	}
	// Ticks at 0, 6000; stopped 9000..20000; then tick 2 half a period later.
	CHECK(at.size() >= 4 && at[0] == 0 && at[1] == 6000 && at[2] == 23000 && at[3] == 29000, "stop/continue %lld %lld",
	      at.size() > 2 ? (long long)at[2] : -1LL, at.size() > 3 ? (long long)at[3] : -1LL);
	CHECK(ts.size() >= 3 && ts[2] == 2, "tick index continues");
}

// RESET held keeps the step while rhythms articulate; NEXT moves; release.
static void testHeldResetAndNext() {
	Pattern p;
	Lanes q;
	CHECK(q.tick(p).pos[1] == 0, "downbeat");
	q.reset();
	const TickEvent h = q.tick(p, true);
	CHECK(h.due[1] && !h.moved[1], "held reset still articulates");
	q.next(p);
	CHECK(q.pos[1] == 1, "next while held");
	q.tick(p);
	q.tick(p);
	CHECK(q.tick(p).pos[1] == 2, "release moves on");

	// Through the transport: a held RESET with the internal clock.
	Transport tr;
	tr.clock.fs = 1000.0;
	tr.clock.bpm = 60.0;
	tr.clock.recompute();  // 250 samples per tick
	int moved = 0, due = 0;
	for (int n = 0; n < 2000; ++n) {
		TransportIn in;
		in.resetV = (n >= 100 && n < 1600) ? 10.f : 0.f;
		const TransportOut o = tr.process(in, p);
		if (o.tick && n >= 100 && n < 1600) {
			if (o.ev.moved[1]) moved++;
			if (o.ev.due[1]) due++;
		}
	}
	CHECK(moved == 0 && due > 0, "held: moved %d due %d", moved, due);

	// NEXT and a clock on the same sample: one move (NEXT's), the clock articulates.
	Transport t2;
	t2.clock.fs = 1000.0;
	t2.clock.bpm = 60.0;
	t2.clock.recompute();
	int pos0 = -1, pos1 = -1;
	for (int n = 0; n < 300; ++n) {
		TransportIn in;
		in.nextButton = (n == 250);
		const TransportOut o = t2.process(in, p);
		if (o.tick && n == 0) pos0 = o.ev.pos[1];
		if (o.tick && n == 250) {
			pos1 = o.ev.pos[1];
			CHECK(!o.ev.moved[1], "NEXT took the movement");
		}
	}
	CHECK(pos0 == 0 && pos1 == 1, "NEXT+clock moved once: %d %d", pos0, pos1);
}

// External clock: each edge a tick; RESET with the edge on the same sample is
// the downbeat; a RESET one sample late re-anchors at once; a RESET just
// before the edge makes that edge tick 0.
static void testExternal() {
	auto run = [](int resetAt, int samples, bool convert, int ppqn, int every) {
		Transport tr;
		tr.clock.fs = 48000.0;
		tr.clock.setSource(ClockSource::External);
		tr.clock.convert = convert;
		tr.clock.ppqn = ppqn;
		Pattern p;
		std::vector<std::pair<int, uint64_t>> out;
		for (int n = 0; n < samples; ++n) {
			TransportIn in;
			in.clockV = (n % every) < 10 ? 10.f : 0.f;
			in.resetV = (resetAt >= 0 && n >= resetAt && n < resetAt + 48) ? 10.f : 0.f;
			const TransportOut o = tr.process(in, p);
			if (o.tick) out.push_back({n, o.ev.t});
		}
		return out;
	};
	auto a = run(3000, 6000, false, 4, 1000);  // reset on the edge at 3000
	CHECK(a.size() == 6 && a[3].first == 3000 && a[3].second == 0 && a[4].second == 1, "coincident reset");
	auto b = run(3001, 6000, false, 4, 1000);  // one sample late
	CHECK(b.size() == 7 && b[3].first == 3000 && b[4].first == 3001 && b[4].second == 0 && b[5].first == 4000 &&
	          b[5].second == 1,
	      "late reset: %zu", b.size());
	auto c = run(2980, 6000, false, 4, 1000);  // early: the next edge is tick 0
	CHECK(c.size() == 6 && c[3].first == 3000 && c[3].second == 0, "early reset");
	auto d = run(-1, 48000, true, 24, 100);  // 24 PPQN in, every 6th edge a tick
	CHECK(d.size() == 80 && d[0].first == 0 && d[1].first == 600, "convert 24 -> 4: %zu", d.size());
	auto e = run(2650, 48000, true, 24, 100);  // reset mid-quarter: count restarts
	bool okE = false;
	for (size_t i = 0; i < e.size(); ++i)
		if (e[i].second == 0 && e[i].first == 2700) okE = i + 1 < e.size() && e[i + 1].first == 3300;
	CHECK(okE, "convert reset restarts the count");

	// Waiting and the quarter estimate.
	MasterClock m;
	m.fs = 48000.0;
	m.setSource(ClockSource::External);
	m.ppqn = 4;
	for (int n = 0; n < 34000; ++n) m.process(true, (n % 6000) < 10 && n < 18001 ? 10.f : 0.f);
	CHECK(m.waiting, "waits after 2.5 intervals");
	CHECK(std::fabs(m.quarterSeconds() - 0.5) < 1e-9, "quarter estimate kept: %g", m.quarterSeconds());
	// The knob's BPM does not matter on the external clock.
	Transport tr;
	tr.clock.fs = 48000.0;
	tr.clock.bpm = 120.0;
	tr.clock.recompute();
	tr.clock.setSource(ClockSource::External);
	Pattern p;
	int ticks = 0;
	for (int n = 0; n < 48000; ++n) {
		TransportIn in;
		in.clockV = (n % 4800) < 10 ? 10.f : 0.f;  // 150 BPM sixteenths
		ticks += tr.process(in, p).tick;
	}
	CHECK(ticks == 10, "external 150 BPM: %d ticks", ticks);
	// Stopped: no ticks, the Schmitt state still follows the cable.
	Transport st;
	st.clock.setSource(ClockSource::External);
	st.running = false;
	TransportIn hi;
	hi.clockV = 10.f;
	CHECK(!st.process(hi, p).tick, "no tick while stopped");
	CHECK(st.clock.edge.high, "Schmitt tracked while stopped");
}

static void testMeet() {
	Pattern p;
	p.div[1] = 3;
	p.div[2] = 5;
	p.phase[0] = p.phase[1] = p.phase[2] = p.phase[3] = 0;
	CHECK(nextMeet(p, 6u, 0) == 15, "3 and 5 meet every 15");
	Pattern q;
	q.div[0] = 4;
	q.phase[0] = 1;
	q.div[1] = 2;
	q.phase[1] = 0;
	CHECK(nextMeet(q, 3u, 0) == -2, "never");
	Pattern r;
	r.div[0] = 16;
	r.div[1] = 15;
	r.div[2] = 13;
	r.phase[0] = r.phase[1] = r.phase[2] = 0;
	CHECK(nextMeet(r, 7u, 0) == -1, ">256");
	// MEET pulses on the tick where all members fire.
	Pattern s;
	s.div[1] = 3;
	s.div[2] = 5;
	s.meetMask = 6u;
	Lanes l;
	int meets = 0;
	for (int t = 0; t < 60; ++t) meets += l.tick(s).meet;
	CHECK(meets == 4, "meets in 60 ticks: %d", meets);
	// Linked 6, 5, 4: in 60 ticks they hit 10, 12, 15 times.
	Pattern k;
	k.div[0] = 6;
	k.div[1] = 5;
	k.div[2] = 4;
	k.phase[0] = k.phase[1] = k.phase[2] = 0;
	int hits[3] = {};
	for (uint64_t t = 0; t < 60; ++t)
		for (int j = 0; j < 3; ++j) hits[j] += k.fires(j, t);
	CHECK(hits[0] == 10 && hits[1] == 12 && hits[2] == 15, "event-count ratios");
}

static void testDivisorSelect() {
	DivisorSelect s;
	s.init(0.f);
	CHECK(s.d == 16, "CCW 16");
	s.init(1.f);
	CHECK(s.d == 1, "CW 1");
	s.init(0.5f);
	CHECK(s.d == 8, "centre 8");
	CHECK(s.update(0.4985f) == 8, "inside hysteresis");
	CHECK(s.update(0.4960f) == 9, "past hysteresis");
	CHECK(s.update(0.5015f) == 9, "back inside");
	CHECK(s.update(0.5035f) == 8, "back out");
	s.force(5);
	CHECK(s.d == 5, "force");
	CHECK(DivisorSelect::raw(std::nanf("")) == 16, "nan");
}

int main(int argc, char** argv) {
	testLogicTable();
	testStudyFixture(argc > 1 ? argv[1] : "tests/fixtures/events_145.csv");
	testInternalTrace();
	testTempoChange();
	testStopContinue();
	testHeldResetAndNext();
	testExternal();
	testMeet();
	testDivisorSelect();
	std::printf("test_clock: %d/%d checks passed\n", checks - failures, checks);
	return failures ? 1 : 0;
}
