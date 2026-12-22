// SUBMARINICON time: Schmitt edges, the master tick (internal tempo or the
// CLOCK jack), four integer rhythms, two step lanes with ANY / ONE / ALL /
// PARITY logic, and MEET (DESIGN.md §2, §9.1-9.3).
// SPDX-License-Identifier: GPL-3.0-or-later
//
// No Rack headers, no allocation. The master tick t counts accepted master
// edges; rhythm j fires on t when t mod d_j == phase_j mod d_j.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace submarinicon {

constexpr int kRhythms = 4;
constexpr int kLanes = 2;
constexpr int kMaxSteps = 16;

// Rising threshold 1 V, re-arm below 0.1 V (§9.1). Non-finite reads as 0 V.
struct Schmitt {
	bool high = false;
	// True on the rising edge.
	bool process(float v) {
		if (!std::isfinite(v)) v = 0.f;
		if (high) {
			if (v <= 0.1f) high = false;
			return false;
		}
		if (v >= 1.f) {
			high = true;
			return true;
		}
		return false;
	}
};

// A fixed-length pulse in samples (1 ms by default).
struct Pulse {
	int remaining = 0;
	void fire(double fs, double seconds = 0.001) {
		remaining = std::max(remaining, int(std::ceil(fs * seconds)));
	}
	bool process() {
		if (remaining <= 0) return false;
		--remaining;
		return true;
	}
};

// An integer 16 (full CCW) .. 1 (full CW) selector with 0.003 of travel as
// hysteresis on either side of an interior boundary (§5.1 step 3).
struct DivisorSelect {
	int d = 16;
	static int raw(float u) {
		if (!std::isfinite(u)) u = 0.f;
		u = std::clamp(u, 0.f, 1.f);
		return 16 - std::min(15, int(std::floor(16.f * u)));
	}
	void init(float u) { d = raw(u); }
	int update(float u) {
		if (!std::isfinite(u)) u = 0.f;
		u = std::clamp(u, 0.f, 1.f);
		const int target = raw(u);
		if (target == d) return d;
		const int c = 16 - d;  // the current cell spans [c/16, (c+1)/16)
		const float lo = float(c) / 16.f - 0.003f, hi = float(c + 1) / 16.f + 0.003f;
		if (u < lo || u >= hi) d = target;
		return d;
	}
	// Host changes to an explicit integer bypass hysteresis.
	void force(int v) { d = std::clamp(v, 1, 16); }
};

enum class Logic : int { Any = 0, One, All, Parity };

inline int popcount4(unsigned m) {
	m &= 15u;
	return int((m & 1u) + ((m >> 1) & 1u) + ((m >> 2) & 1u) + ((m >> 3) & 1u));
}

// Per lane: m = rawMask & routeMask; zero routed bits never fire (§9.1).
inline bool accept(unsigned mask, unsigned routes, Logic l) {
	const unsigned r = routes & 15u;
	const unsigned m = mask & r;
	if (!m) return false;
	switch (l) {
		case Logic::Any: return true;
		case Logic::One: return (m & (m - 1u)) == 0u;
		case Logic::All: return m == r;
		case Logic::Parity: return (popcount4(m) & 1) != 0;
	}
	return false;
}

struct Pattern {
	int div[kRhythms] = {4, 3, 5, 8};
	int phase[kRhythms] = {2, 0, 0, 0};
	unsigned routes[kLanes] = {1u, 6u};
	int len[kLanes] = {4, 4};
	Logic logic[kLanes] = {Logic::Any, Logic::Any};
	unsigned meetMask = 0u;  // MEET: all of these fire together (empty: never)

	bool fires(int j, uint64_t t) const {
		const int d = std::clamp(div[j], 1, 16);
		const int ph = ((phase[j] % d) + d) % d;
		return int(t % uint64_t(d)) == ph;
	}
	unsigned maskAt(uint64_t t) const {
		unsigned m = 0;
		for (int j = 0; j < kRhythms; ++j)
			if (fires(j, t)) m |= 1u << j;
		return m;
	}
};

struct TickEvent {
	uint64_t t = 0;
	unsigned mask = 0;
	bool due[kLanes] = {};    // the lane accepted this tick (articulation)
	bool moved[kLanes] = {};  // the lane's step clock (not while RESET is held)
	int pos[kLanes] = {};     // the step each lane plays on this tick
	bool meet = false;
};

// The two step lanes and the tick counter. reset() selects step 1 and rhythm
// phase 0; the first accepted event after it plays step 1 without moving.
struct Lanes {
	uint64_t t = 0;
	int pos[kLanes] = {0, 0};
	bool first[kLanes] = {true, true};

	void reset() { *this = Lanes{}; }
	// NEXT: advance both lanes once, independently of the clock.
	void next(const Pattern& p) {
		for (int i = 0; i < kLanes; ++i) {
			pos[i] = (pos[i] + 1) % std::clamp(p.len[i], 1, kMaxSteps);
			first[i] = false;
		}
	}
	// One accepted master edge. `hold`: RESET is held (or NEXT took the
	// movement this sample): due events still articulate, nothing moves.
	TickEvent tick(const Pattern& p, bool hold = false) {
		TickEvent e;
		e.t = t;
		e.mask = p.maskAt(t);
		++t;
		e.meet = p.meetMask != 0u && (e.mask & p.meetMask) == (p.meetMask & 15u);
		for (int i = 0; i < kLanes; ++i) {
			const int count = std::clamp(p.len[i], 1, kMaxSteps);
			pos[i] %= count;
			e.due[i] = accept(e.mask, p.routes[i], p.logic[i]);
			e.moved[i] = e.due[i] && !hold;
			if (e.moved[i] && !first[i]) pos[i] = (pos[i] + 1) % count;
			if (e.due[i]) first[i] = false;
			e.pos[i] = pos[i];
		}
		return e;
	}
};

// Ticks from the time the bars meet: the first tick > `from` where every
// rhythm in `mask` fires, within `horizon` ticks; -1 if none, -2 if never
// (two residues disagree modulo the gcd of their periods) (§9.2).
inline int64_t nextMeet(const Pattern& p, unsigned mask, uint64_t from, int horizon = 256) {
	mask &= 15u;
	if (!mask) return -2;
	for (int a = 0; a < kRhythms; ++a)
		for (int b = a + 1; b < kRhythms; ++b) {
			if (!((mask >> a) & 1u) || !((mask >> b) & 1u)) continue;
			const int da = std::clamp(p.div[a], 1, 16), db = std::clamp(p.div[b], 1, 16);
			int x = da, y = db;
			while (y) { const int r = x % y; x = y; y = r; }
			const int pa = ((p.phase[a] % da) + da) % da, pb = ((p.phase[b] % db) + db) % db;
			if ((pa - pb) % x != 0) return -2;
		}
	for (int k = 1; k <= horizon; ++k)
		if ((p.maskAt(from + uint64_t(k)) & mask) == mask) return int64_t(k);
	return -1;
}

// MIDI: 24 clocks per quarter, every 6th a tick; it outranks the CLOCK jack.
enum class ClockSource : int { Internal = 0, External, Midi };

// The master clock: decides on which samples a master edge happens.
// Internal: tick k of a constant-tempo segment lands on
// nBase + round((k - tBase) * period); a tempo change rebases at the current
// fractional position, so musical phase survives it. External: each accepted
// rising CLOCK edge is one tick (direct), or every (ppqn / ticksPerQuarter)th
// edge (convert). Stop freezes the position; a restart continues from it.
struct MasterClock {
	double fs = 48000.0;
	double bpm = 120.0;
	int ticksPerQuarter = 4;
	int ppqn = 4;              // external pulses per quarter (echo sync and convert)
	bool convert = false;      // external: divide ppqn to ticksPerQuarter
	double guardS = 0.001;     // late-RESET lookback window

	ClockSource source = ClockSource::Internal;
	int64_t n = 0;             // sample counter
	// Internal segment
	int64_t nBase = 0;
	double tBase = 0.0, period = 6000.0;
	uint64_t kNext = 0;
	double frozen = 0.0;       // fractional position while stopped
	bool wasRunning = false;
	// External
	Schmitt edge;
	uint64_t edgeCount = 0;    // accepted edges since reset (convert divides these)
	int64_t lastEdge = -1, lastTickAt = -1;
	double interval = 0.0;     // samples between external edges (0: unknown)
	bool waiting = true;       // external: no recent edges

	void setSampleRate(double sr) {
		if (!(sr > 0.0) || sr == fs) return;
		const double f = position();
		fs = sr;
		recompute();
		rebase(f);
		interval = 0.0;  // the old estimate is in old samples
	}
	double periodFor(double b) const { return fs * 60.0 / (std::clamp(b, 1.0, 3000.0) * ticksPerQuarter); }
	void recompute() { period = periodFor(bpm); }
	// Fractional internal tick position at sample n.
	double position() const { return tBase + double(n - nBase) / period; }
	void rebase(double f) {
		nBase = n;
		tBase = f;
	}
	void setBpm(double b) {
		if (!std::isfinite(b)) return;
		b = std::clamp(b, 1.0, 3000.0);
		if (b == bpm) return;
		const double f = position();
		bpm = b;
		recompute();
		rebase(f);
	}
	void setSource(ClockSource s) {
		if (s == source) return;
		source = s;
		interval = 0.0;
		lastEdge = -1;
		waiting = s == ClockSource::External;
	}
	// Tick 0 at the next opportunity: internal at once, external on the
	// first accepted edge at or after this sample.
	void reset() {
		rebase(0.0);
		kNext = 0;
		frozen = 0.0;
		edgeCount = 0;
	}
	// Seconds per quarter note for tempo-synced effects; 0 when unknown.
	double quarterSeconds() const {
		if (source == ClockSource::Internal) return 60.0 / bpm;
		if (interval <= 0.0) return 0.0;
		return interval * double(source == ClockSource::Midi ? 24 : std::max(1, ppqn)) / fs;
	}
	// External pulses per master tick.
	uint64_t pulsesPerTick() const {
		if (source == ClockSource::Midi) return 6u;
		return convert ? uint64_t(std::max(1, ppqn / std::max(1, ticksPerQuarter))) : 1u;
	}
	// Samples per master tick (0 when unknown): ratchets divide this.
	double tickSamples() const {
		if (source == ClockSource::Internal) return period;
		return interval > 0.0 ? interval * double(pulsesPerTick()) : 0.0;
	}

	// One sample. `running`: the transport plays. Returns true on a master
	// edge. The CLOCK input's Schmitt state is tracked even while stopped.
	bool process(bool running, float clockV, bool midiPulse = false) {
		bool fire = false;
		bool rise = edge.process(clockV);
		if (source == ClockSource::Midi) rise = midiPulse;
		if (source == ClockSource::Internal) {
			if (running && !wasRunning) rebase(frozen);
			if (!running && wasRunning) frozen = position();
			if (running) {
				const double due = double(kNext) - tBase;
				if (due <= 0.0 || n >= nBase + int64_t(std::llround(due * period))) {
					fire = true;
					++kNext;
				}
			}
		} else {
			if (rise) {
				if (lastEdge >= 0) {
					const double gap = double(n - lastEdge);
					interval = interval > 0.0 ? 0.5 * (interval + gap) : gap;
				}
				lastEdge = n;
				waiting = false;
				if (running) {
					if (edgeCount % pulsesPerTick() == 0) fire = true;
					++edgeCount;
				}
			} else if (lastEdge >= 0 && !waiting) {
				const double limit = std::max(interval > 0.0 ? 2.5 * interval : 0.0, 0.1 * fs);
				if (double(n - lastEdge) > limit) waiting = true;
			}
		}
		wasRunning = running;
		if (fire) lastTickAt = n;
		++n;
		return fire;
	}
	// A RESET on this sample: was the last tick so recent (within the guard)
	// that it was meant as the downbeat? (Call before process() of the sample.)
	bool tickJustBefore() const {
		return lastTickAt >= 0 && double(n - lastTickAt) <= guardS * fs && n != lastTickAt;
	}
};

// PLAY / RESET / NEXT handling around the clock (§2, §9.3 steps 1-3).
struct TransportIn {
	bool playButton = false;            // rising edge toggles
	float playJack = 0.f;
	bool playJackConnected = false;
	float resetV = 0.f;                 // jack + button, volts
	bool nextButton = false;            // rising edge
	float clockV = 0.f;
	bool midiPulse = false;             // a MIDI timing clock this sample
	bool midiStart = false, midiStop = false, midiContinue = false;
};

struct TransportOut {
	bool tick = false;          // a master edge was accepted this sample
	bool resetEdge = false;
	bool held = false;          // RESET level high
	bool next = false;
	TickEvent ev;               // valid when tick
};

struct Transport {
	MasterClock clock;
	Lanes lanes;
	bool running = true;
	Schmitt playJack, resetIn;
	bool playButtonLast = false, nextLast = false;

	void setSampleRate(double sr) { clock.setSampleRate(sr); }

	TransportOut process(const TransportIn& in, const Pattern& p) {
		TransportOut o;
		// 1. Run state. Coincident stop and start: stop wins.
		bool start = false, stop = false;
		if (in.playButton && !playButtonLast) (running ? stop : start) = true;
		playButtonLast = in.playButton;
		if (in.playJackConnected) {
			const bool wasHigh = playJack.high;
			if (playJack.process(in.playJack)) start = true;
			if (wasHigh && !playJack.high) stop = true;
		} else {
			playJack.process(0.f);
		}
		// MIDI Start: step 1, phase 0, run. Continue: run. Stop: stop.
		if (in.midiStop) stop = true;
		if (in.midiContinue) start = true;
		if (in.midiStart) start = true;
		if (stop) running = false;
		else if (start) running = true;

		// 2. RESET: step 1, phase 0; a tick just before it was the downbeat.
		o.resetEdge = resetIn.process(in.resetV) || (in.midiStart && !stop);
		o.held = resetIn.high;
		bool lateDownbeat = false;
		if (o.resetEdge) {
			lateDownbeat = running && clock.source == ClockSource::External && clock.tickJustBefore();
			lanes.reset();
			clock.reset();
			if (lateDownbeat) clock.edgeCount = 1;
		}
		o.next = in.nextButton && !nextLast;
		nextLast = in.nextButton;
		if (o.next) lanes.next(p);

		// 3. The master edge.
		const bool edge = clock.process(running, in.clockV, in.midiPulse);
		if ((edge || lateDownbeat) && running) {
			o.tick = true;
			o.ev = lanes.tick(p, o.held || o.next);
		}
		return o;
	}
};

}  // namespace submarinicon
