// MAMA64 transport: clock sources, visits, hits, gates (DESIGN.md §5.2, §8).
// SPDX-License-Identifier: GPL-3.0-or-later
//
// One visit = one step played. The transport decides WHEN visits happen and
// turns each resolved step into gate, pitch and accent events; WHAT a visit
// plays comes from a Source (stage 1: one pattern row; stage 3: four lanes).
//
// Clock modes:
//   Internal       BPM knob. Visit k sits at score time x_k = k * D; every
//                  boundary is quantized once from absolute score time:
//                  sample = origin + round((W(x) - y0) * samplesPerQuarter).
//   Ppqn           External pulses, ppqnIn per quarter. Beat time y is
//                  integrated between pulses from the last period, never runs
//                  past the next pulse's position and jumps forward (never back)
//                  when a pulse arrives. Events between pulses are predicted; a
//                  visit on a pulse waits for that pulse. After 2.5 periods
//                  without a pulse the transport waits: gates close.
//   SingleAdvance  Each clock edge plays one step at once. Ratchets and gate
//                  lengths use the median of the last three edge periods.
//   Address        A new cell from the master ADDRESS plays that cell at once;
//                  gates use the panel tempo, ratchets are off by default.
//
// Gates: hit j of R hits with gate fraction h runs from x + jD/R to
// x + (j+h)D/R (warped). Every hit gets at least one high sample and interior
// hits end at least one sample before the next starts. A tied step's last hit
// has no end of its own: the next visit decides (a sounding step joins without
// a new attack, a rest closes the gate at the boundary). A new attack while the
// gate is high is moved one sample later, so GATE OUT always shows a low sample.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

#include "timing.hpp"

namespace mama64 {

// A typed parameter lock (DESIGN.md §8.3): a stable target id and a value whose
// meaning the target fixes (lanes.hpp). Target 0 = empty slot.
struct Lock {
	uint8_t target = 0;
	float value = 0.f;
	bool operator==(const Lock& o) const { return target == o.target && value == o.value; }
};
constexpr int kLocks = 8;

// One resolved visit (what the lanes decided for this step).
struct Step {
	int note = 60;        // MIDI-style note, 60 = 0 V
	float fine = 0.f;     // semitones
	bool rest = false;
	float gate = 0.5f;    // fraction of a hit, (0, 1]
	bool tie = false;     // the last hit runs into the next step
	bool glide = false;   // slide INTO this step (belongs to the destination)
	int hits = 1;         // 1..8
	float accent = 0.f;   // 0..1
	std::array<Lock, kLocks> locks{};  // the COLOUR lane's locks for this visit
};

struct Source {
	// `visit` counts the visits since the last reset (lanes in FREE mode read
	// it), `cell` is the master cell 0..63.
	virtual Step resolve(int visit, int cell) = 0;
	virtual ~Source() = default;
};

enum class ClockMode { Internal, Ppqn, SingleAdvance, Address };
enum class Order { Forward, Reverse, Pendulum, Random };

inline uint32_t hash32(uint32_t x) {
	x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
	return x;
}

// Master cell for content visit k in a window of L cells.
inline int orderCell(Order o, int k, int L, uint32_t seed) {
	if (L <= 1) return 0;
	switch (o) {
		case Order::Reverse: return L - 1 - k % L;
		case Order::Pendulum: {
			const int m = k % (2 * (L - 1));
			return m < L ? m : 2 * (L - 1) - m;
		}
		case Order::Random: return int(hash32(seed * 0x9e3779b9U + uint32_t(k)) % uint32_t(L));
		default: return k % L;
	}
}
// Whether content visit k completes a traversal (END out, queued pattern change).
inline bool orderEnd(Order o, int k, int L) {
	if (L <= 1) return true;
	if (o == Order::Pendulum) return k % (2 * (L - 1)) == 2 * (L - 1) - 1;
	return k % L == L - 1;
}

struct Settings {
	double bpm = 120.0;
	int stepDiv = kSixteenth;
	int swingDiv = kEighth;
	double share = 0.5;
	ClockMode mode = ClockMode::Internal;
	int ppqnIn = 4;
	int ppqnOut = 4;
	bool clockOutSwing = true;
	int length = 16;            // 1..64
	Order order = Order::Forward;
	uint32_t seed = 1;
	bool addressRatchets = false;
};

// Per-sample inputs, edges already detected by the caller.
struct Input {
	bool clock = false;        // rising edge on the clock input (Ppqn / SingleAdvance)
	bool resetEdge = false;
	bool resetHigh = false;
	bool hold = false;
	int address = -1;          // Address mode: the cell the voltage selects
};

struct Tick {
	bool gate = false;
	bool attack = false;       // a new note starts with an attack (envelope retrigger)
	bool join = false;         // a tie continues into a new note: no attack
	int note = 60;
	float fine = 0.f;
	bool glide = false;        // valid with attack / join
	float accent = 0.f;        // > 0 on the first hit of an accented visit
	bool visit = false;        // STEP: a visit happened this sample
	bool end = false;          // the visit completed a traversal
	bool clock = false;        // clock-out pulse (ppqnOut per quarter)
	bool waiting = false;      // Ppqn: armed or timed out
	int cell = 0;              // the master cell of the latest visit
	int content = 0;           // its content visit count
	Step step;                 // valid when visit
};

struct Transport {
	Settings set;

	// Re-anchor the beat clock at the OLD rate first: beat time so far stays what it was, and
	// from here on a quarter lasts the same time in samples of the new rate.
	void setSampleRate(double fs) {
		rebase();
		sampleRate = fs;
	}
	void setBpm(double bpm) {
		if (bpm == set.bpm) return;
		rebase();
		set.bpm = bpm;
	}
	void setStepDiv(int d) {
		if (d == set.stepDiv) return;
		// Keep the next visit where it is; later visits use the new length.
		xBase = nextX();
		kBase = vk;
		set.stepDiv = d;
	}

	bool running() const { return run; }
	void start() {
		if (run) return;
		run = true;
		if (set.mode == ClockMode::Internal) {
			// Play from the current location: the next visit happens now.
			n0 = n;
			y0 = warpX(nextX());
			clockIndex = int(std::ceil(nextX() * set.ppqnOut - 1e-9));
		}
		else if (set.mode == ClockMode::Ppqn) {
			armed = true;
		}
	}
	void stop() {
		if (!run) return;
		run = false;
		cancelStarts();
		closeAll();
	}

	Tick process(Source& src, const Input& in) {
		Tick t;
		const double spq = samplesPerQuarter();
		gateWas = gate;
		endedNow = false;
		deferred = false;

		if (in.resetEdge) reset();
		resetHeld = in.resetHigh;

		bool clockEdge = in.clock && n >= suppressUntil;
		bool visitNow = false;
		if (run) {
			switch (set.mode) {
				case ClockMode::Internal:
					yNow = y0 + double(n - n0) / spq;
					visitNow = n >= sampleOfW(warpX(nextX()));
					break;
				case ClockMode::Ppqn:
					advancePpqn(clockEdge);
					visitNow = !armed && dueW(warpX(nextX()));
					break;
				case ClockMode::SingleAdvance:
					if (clockEdge) {
						notePeriod();
						visitNow = true;
					}
					yNow = y0 + double(n - n0) / spq;
					break;
				case ClockMode::Address:
					yNow = y0 + double(n - n0) / spq;
					if (in.address >= 0 && in.address != lastAddress) {
						lastAddress = in.address;
						visitNow = true;
					}
					break;
			}
		}
		if (set.mode == ClockMode::Ppqn) t.waiting = armed || timedOut;

		fireEnds();
		if (visitNow) doVisit(src, in, t);
		fireStarts(t);
		if (run) clockOut(t);

		t.gate = gate;
		t.cell = cell;
		t.content = contentShown;
		n++;
		return t;
	}

	// Locate step 1 (DESIGN.md §8.2.2): running, step 1 plays at once; stopped,
	// the next start begins there. Divider phase and clock suppression reset.
	void reset() {
		cancelStarts();
		closeAll();
		vk = 0; kBase = 0; xBase = 0.0;
		content = 0;
		n0 = n; y0 = 0.0; yNow = 0.0;
		pulse = 0; pulseY0 = 0.0;
		clockIndex = 0;
		suppressUntil = n + int64_t(std::ceil(sampleRate * 0.001));
		lastAddress = -1;
		tied = false;
		if (set.mode == ClockMode::Ppqn && run) {
			// The pulse that comes with the reset is the downbeat: count it as pulse 0.
			armed = false;
			lastPulseAt = n;
			timedOut = false;
		}
	}

	// ---- internals ----
	double sampleRate = 48000.0;
	int64_t n = 0;               // samples since construction
	bool run = false;

	// Score time and visits.
	int vk = 0, kBase = 0;       // timing visit counter, rebase point
	double xBase = 0.0;
	int content = 0;             // content visit counter (lanes, order)
	int contentShown = 0;
	bool resetHeld = false;
	int cell = 0;
	Step last;                   // for HOLD
	bool haveLast = false;
	int lastAddress = -1;

	// Internal clock: y = y0 + (n - n0) / spq.
	int64_t n0 = 0;
	double y0 = 0.0, yNow = 0.0;

	// Ppqn.
	int pulse = 0;               // pulses since the grid origin
	double pulseY0 = 0.0;        // beat time of pulse 0
	int64_t lastPulseAt = -1;
	double pulsePeriod = 0.0;    // samples
	bool armed = false, timedOut = false;
	int64_t suppressUntil = 0;

	// SingleAdvance period estimate.
	std::array<double, 3> periods{};
	int periodCount = 0;
	int64_t lastEdgeAt = -1;

	// Clock out.
	int clockIndex = 0;

	// Gate state and pending events.
	bool gate = false, gateWas = false, endedNow = false, deferred = false;
	bool tied = false;           // the sounding note is tied into the next visit
	struct Ev {
		bool start = false;
		bool byW = false;
		double w = 0.0;
		int64_t at = 0;
		bool first = false, join = false;
		Step step;
	};
	std::array<Ev, 24> ev{};
	int evCount = 0;

	double samplesPerQuarter() const { return sampleRate * 60.0 / set.bpm; }
	double stepQuarters() const { return divisionQuarters(set.stepDiv); }
	double halfPair() const { return divisionQuarters(set.swingDiv); }
	double share() const { return clampShare(set.share); }
	double warpX(double x) const { return warp(x, halfPair(), share()); }
	double nextX() const { return xBase + double(vk - kBase) * stepQuarters(); }

	void rebase() {
		if (sampleRate <= 0.0) return;
		y0 = y0 + double(n - n0) / samplesPerQuarter();
		n0 = n;
	}
	int64_t sampleOfW(double w) const { return n0 + std::llround((w - y0) * samplesPerQuarter()); }

	// Ppqn: the beat time of pulse p, and whether an event at beat time w is due.
	double pulseY(int p) const { return pulseY0 + double(p) / double(std::max(1, set.ppqnIn)); }
	bool dueW(double w) const {
		if (w <= pulseY(pulse)) return true;
		const double dy = pulsePeriod > 0.0 ? 1.0 / (double(set.ppqnIn) * pulsePeriod) : 0.0;
		return w < pulseY(pulse + 1) && w <= yNow + 0.5 * dy;
	}
	void advancePpqn(bool edge) {
		const double fallback = samplesPerQuarter() / double(std::max(1, set.ppqnIn));
		if (edge) {
			if (armed) {
				// First pulse after start: it carries the next visit.
				armed = false;
				pulse = 0;
				pulseY0 = warpX(nextX());
				yNow = pulseY0;
				clockIndex = int(std::ceil(nextX() * set.ppqnOut - 1e-9));
			}
			else {
				if (lastPulseAt >= 0) pulsePeriod = double(n - lastPulseAt);
				pulse++;
				yNow = std::max(yNow, pulseY(pulse));
			}
			lastPulseAt = n;
			timedOut = false;
			return;
		}
		if (armed || timedOut) return;
		const double period = pulsePeriod > 0.0 ? pulsePeriod : fallback;
		if (lastPulseAt >= 0 && double(n - lastPulseAt) > 2.5 * period) {
			timedOut = true;
			cancelStarts();
			closeAll();
			return;
		}
		yNow = std::min(yNow + 1.0 / (double(set.ppqnIn) * period), pulseY(pulse + 1));
	}

	void notePeriod() {
		if (lastEdgeAt >= 0) {
			periods[periodCount % 3] = double(n - lastEdgeAt);
			periodCount++;
		}
		lastEdgeAt = n;
	}
	double edgePeriod() const {
		if (periodCount == 0) return samplesPerQuarter() * stepQuarters();
		if (periodCount < 3) return periods[(periodCount - 1) % 3];
		std::array<double, 3> p = periods;
		std::sort(p.begin(), p.end());
		return p[1];
	}

	void push(const Ev& e) {
		if (evCount < int(ev.size())) ev[evCount++] = e;
	}
	void cancelStarts() {
		int j = 0;
		for (int i = 0; i < evCount; i++)
			if (!ev[i].start) ev[j++] = ev[i];
		evCount = j;
	}
	// Close the gate now and drop every pending end.
	void closeAll() {
		int j = 0;
		for (int i = 0; i < evCount; i++)
			if (ev[i].start) ev[j++] = ev[i];
		evCount = j;
		if (gate) endedNow = true;
		gate = false;
		tied = false;
	}
	bool due(const Ev& e) const {
		if (!e.byW) return e.at <= n;
		if (set.mode == ClockMode::Internal) return sampleOfW(e.w) <= n;
		return dueW(e.w);
	}
	void fireEnds() {
		int j = 0;
		for (int i = 0; i < evCount; i++) {
			if (!ev[i].start && due(ev[i])) {
				if (gate) endedNow = true;
				gate = false;
			}
			else {
				ev[j++] = ev[i];
			}
		}
		evCount = j;
	}
	void fireStarts(Tick& t) {
		int j = 0;
		for (int i = 0; i < evCount; i++) {
			Ev& e = ev[i];
			if (!(e.start && due(e))) {
				ev[j++] = e;
				continue;
			}
			if (!e.join && (gateWas || endedNow) && !deferred) {
				// The gate was high a moment ago: one low sample first.
				gate = false;
				e.byW = false;
				e.at = n + 1;
				deferred = true;
				ev[j++] = e;
				continue;
			}
			gate = true;
			if (e.join) t.join = true;
			else t.attack = true;
			t.note = e.step.note;
			t.fine = e.step.fine;
			t.glide = e.first && e.step.glide;
			if (e.first && e.step.accent > 0.f) t.accent = e.step.accent;
		}
		evCount = j;
	}

	void doVisit(Source& src, const Input& in, Tick& t) {
		const int L = std::clamp(set.length, 1, 64);
		Step s;
		int c;
		if (in.hold && haveLast) {
			s = last;
			c = cell;
		}
		else {
			if (set.mode == ClockMode::Address) c = std::clamp(in.address, 0, L - 1);
			else c = resetHeld ? 0 : orderCell(set.order, content, L, set.seed);
			s = src.resolve(content, c);
			t.end = set.mode != ClockMode::Address && orderEnd(set.order, content, L);
			contentShown = content;
			content = resetHeld ? 1 : content + 1;
			last = s;
			haveLast = true;
		}
		cell = c;
		t.visit = true;
		t.step = s;

		// Timing of this visit's hits.
		const double D = stepQuarters();
		const double x = nextX();
		vk++;
		cancelStarts();  // offspring of an obsolete visit
		const bool wasTied = tied && gate;
		tied = false;
		if (s.rest) {
			if (wasTied) closeAll();
			return;
		}
		int R = std::clamp(s.hits, 1, 8);
		if (set.mode == ClockMode::Address && !set.addressRatchets) R = 1;
		const double h = std::clamp(double(s.gate), 1e-6, 1.0);
		const bool tieOut = s.tie;
		if (!wasTied) {
			// A sounding untied gate from before ends here at the latest.
			int k = 0;
			for (int i = 0; i < evCount; i++) if (!ev[i].start) k++;
			if (k || gate) {
				int j = 0;
				for (int i = 0; i < evCount; i++) if (ev[i].start) ev[j++] = ev[i];
				evCount = j;
				if (gate) endedNow = true;
				gate = false;
			}
		}
		for (int j = 0; j < R; j++) {
			Ev st, en;
			st.start = true;
			st.first = j == 0;
			st.join = wasTied && j == 0;
			st.step = s;
			const bool more = j + 1 < R;
			const bool lastTied = !more && tieOut;
			if (set.mode == ClockMode::Internal) {
				// Quantize every boundary once, from absolute score time.
				const double u = x + (double(j) / R) * D, v = x + (double(j + 1) / R) * D;
				const int64_t a = sampleOfW(warpX(u)), b = sampleOfW(warpX(v));
				int64_t z = sampleOfW(warpX(u + (v - u) * h));
				z = std::clamp(z, a + 1, std::max(a + 1, b - (more ? 1 : 0)));
				st.at = a;
				en.at = z;
			}
			else if (set.mode == ClockMode::Ppqn) {
				const double u = x + (double(j) / R) * D, v = x + (double(j + 1) / R) * D;
				st.byW = true;
				st.w = warpX(u);
				en.byW = true;
				en.w = warpX(u + (v - u) * h);
				if (more) en.w = std::min(en.w, warpX(v) - 1e-9);
			}
			else {
				const double P = set.mode == ClockMode::SingleAdvance ? edgePeriod() : samplesPerQuarter() * D;
				const int64_t a = n + std::llround(P * j / R), b = n + std::llround(P * (j + 1) / R);
				int64_t z = n + std::llround(P * (j + h) / R);
				z = std::clamp(z, a + 1, std::max(a + 1, b - (more ? 1 : 0)));
				st.at = a;
				en.at = z;
			}
			push(st);
			if (lastTied) tied = true;
			else push(en);
		}
	}

	void clockOut(Tick& t) {
		const double q = double(clockIndex) / double(std::max(1, set.ppqnOut));
		if (set.mode == ClockMode::SingleAdvance) {
			t.clock = t.visit;
			return;
		}
		const double w = set.clockOutSwing ? warpX(q) : q;
		bool d;
		if (set.mode == ClockMode::Ppqn) d = !armed && dueW(w);
		else d = sampleOfW(w) <= n;
		if (d) {
			t.clock = true;
			clockIndex++;
		}
	}
};

}  // namespace mama64
