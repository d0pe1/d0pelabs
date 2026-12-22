// MAMA64 PRINT 64: the rolling history of resolved visits and printing it into
// an ordinary pattern (DESIGN.md §7.2).
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Every visit (not every ratchet hit) writes one record into a preallocated
// ring: the final step as played (pitch after transpose, rest after condition,
// probability and mute, articulation, accent, locks) plus where each lane read
// and the timing it played under. PRINT takes the last n records in order and
// flattens them into a pattern: no donors, no rotation, no generators, every
// lane linked. The printed take replays the same resolved steps; it cannot
// replay continuous modulation, external audio or the slide that came before
// the window (the first-step policy decides that).
#pragma once
#include <array>
#include <cstdint>

#include "lanes.hpp"

namespace mama64 {

constexpr int kHistory = 64;

struct VisitRecord {
	Step step;
	int cell = 0;                       // master cell
	int content = 0;                    // content visit count
	std::array<int, kLanes> laneCell{};
	std::array<int, kLanes> lanePattern{};
	int stepDiv = kSixteenth, swingDiv = kEighth;
	float share = 0.5f, bpm = 120.f;
};

struct History {
	std::array<VisitRecord, kHistory> ring{};
	int head = 0;     // next write
	int count = 0;    // valid records, up to kHistory

	void clear() { head = 0; count = 0; }
	void record(const VisitRecord& r) {
		ring[head] = r;
		head = (head + 1) % kHistory;
		if (count < kHistory) count++;
	}
	// Record i (0 = oldest) of the last n.
	const VisitRecord& last(int n, int i) const {
		return ring[((head - n + i) % kHistory + kHistory) % kHistory];
	}
};

struct PrintOptions {
	int length = 64;          // 8, 16, 32, 64 or any count up to 64
	int rotate = 0;           // move the loop seam: cell 0 = record `rotate`
	bool wrapTie = false;     // keep a tie from the last cell into the first
	bool pickup = false;      // keep the first cell's slide (else it attacks fresh)
};

struct PrintResult {
	Pattern pattern;
	int length = 0;           // records printed (fewer than asked if history is short)
	bool timingChanged = false;
};

inline PrintResult printHistory(const History& h, const PrintOptions& o) {
	PrintResult r;
	const int n = std::clamp(std::min(o.length, h.count), 0, kHistory);
	r.length = n;
	r.pattern = Pattern{};
	if (n == 0) return r;
	const int rot = posMod(o.rotate, n);
	const VisitRecord& first = h.last(n, 0);
	for (int i = 0; i < n; i++) {
		const VisitRecord& v = h.last(n, (i + rot) % n);
		const Step& s = v.step;
		Cell& c = r.pattern.cells[i];
		c.note = s.note;
		c.fine = s.fine;
		c.rest = s.rest;
		c.gate = s.gate;
		c.tie = s.tie;
		c.glide = s.glide;
		c.hits = uint8_t(std::clamp(s.hits, 1, 8));
		c.accent = s.accent;
		c.prob = 100;
		c.condB = 0;
		c.locks = s.locks;
		if (v.stepDiv != first.stepDiv || v.swingDiv != first.swingDiv || v.share != first.share || v.bpm != first.bpm)
			r.timingChanged = true;
	}
	Cell& head = r.pattern.cells[0];
	Cell& tail = r.pattern.cells[n - 1];
	if (!o.pickup) head.glide = false;
	if (!(o.wrapTie && !head.rest)) tail.tie = false;
	r.pattern.length = n;
	r.pattern.keepRests = true;  // its own row: the same thing
	return r;
}

// Storing a print: into an empty slot, or a replacement the player confirmed.
// One undo restores the slot as it was.
struct StoreUndo {
	int slot = -1;
	Pattern before;
	bool wasUsed = false;
};
struct Store {
	std::array<bool, kPatterns> used{};
	StoreUndo undo;
	bool canUndo = false;

	// false: the slot is occupied and the replacement was not confirmed.
	bool store(std::array<Pattern, kPatterns>& bank, int slot, const Pattern& p, bool confirmReplace) {
		if (slot < 0 || slot >= kPatterns) return false;
		if (used[slot] && !confirmReplace) return false;
		undo.slot = slot;
		undo.before = bank[slot];
		undo.wasUsed = used[slot];
		canUndo = true;
		bank[slot] = p;
		used[slot] = true;
		return true;
	}
	bool undoLast(std::array<Pattern, kPatterns>& bank) {
		if (!canUndo) return false;
		bank[undo.slot] = undo.before;
		used[undo.slot] = undo.wasUsed;
		canUndo = false;
		return true;
	}
};

}  // namespace mama64
