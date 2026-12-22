// MAMA64 patterns, memories and the four read positions (DESIGN.md §7).
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A pattern is 64 cells plus four lane descriptors. On every visit each lane
// computes its own cell (FOLLOW the master cell, run FREE on the visit count,
// or take a voltage sampled at the visit), optionally in another pattern (a
// donor), and the four results are combined into one Step:
//   PITCH   note, fine
//   ART     rest, gate, tie, destination glide, hits, condition, probability
//           (KEEP RESTS takes rest from the master row instead)
//   ACC     accent 0..1
//   COLOUR  up to eight typed locks
// A lane always reads the donor's RAW cells, never the donor's own lanes, so
// two patterns may borrow from each other. With every lane FOLLOW on SELF and
// no rotation, the result is exactly one row read at the master cell.
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>

#include "sequencer.hpp"

namespace mama64 {

constexpr int kCells = 64;
constexpr int kPatterns = 64;

// Stable lock targets. Their value is the knob position they replace (0..1)
// except Cutoff (additive octaves) and FilterMode (0, 1, 2).
enum LockTarget : uint8_t {
	LockNone = 0,
	LockCutoff = 1,      // + octaves
	LockResonance = 2,
	LockWave = 3,        // saw .. pulse blend
	LockWidth = 4,
	LockMix = 5,
	LockDecay = 6,
	LockGlide = 7,
	LockFilterMode = 8,  // discrete
	kLockTargets
};

struct Cell {
	int note = 48;
	float fine = 0.f;
	bool rest = false;
	float gate = 0.5f;
	bool tie = false;
	bool glide = false;
	uint8_t hits = 1;
	float accent = 0.f;
	uint8_t prob = 100;    // percent
	uint8_t condA = 1;     // play on loop condA of every condB (condB 0 = always)
	uint8_t condB = 0;
	std::array<Lock, kLocks> locks{};
};

enum class LaneMode { Follow, Free };
enum LaneId { LanePitch, LaneArt, LaneAcc, LaneColour, kLanes };

struct Lane {
	int source = -1;       // -1 SELF, else a pattern 0..63
	int origin = 0;        // first cell 0..63
	int length = 0;        // 0 = the pattern's length
	int rotation = 0;      // signed
	Order order = Order::Forward;
	LaneMode mode = LaneMode::Follow;
	int num = 1, den = 1;  // FREE rate: index floor(k * num / den)
	uint32_t seed = 1;
};

struct Pattern {
	std::array<Cell, kCells> cells{};
	int length = 16;
	std::array<Lane, kLanes> lanes{};
	bool keepRests = true;
};

// The per-visit performance state the resolver needs besides the patterns.
struct Performance {
	bool reference = false;        // Reference 32: one linked row, 4 hits max, 32 steps max
	bool mute = false;             // advance, play rests
	int transpose = 0;             // semitones, never written into the pattern
	std::array<bool, kLanes> freeze{};
	std::array<bool, kLanes> cvConnected{};
	std::array<float, kLanes> cv{};
	float cvLow = -5.f, cvHigh = 5.f;
	uint32_t probSeed = 0x51ed27u; // probability draws, separate from order and CV
};

inline int posMod(int a, int m) { return ((a % m) + m) % m; }

struct Resolver : Source {
	std::array<Pattern, kPatterns>* bank = nullptr;
	int active = 0;
	// A printed take being auditioned: played as one linked row in place of the
	// active pattern; the bank and the history stay as they are.
	const Pattern* audition = nullptr;
	static constexpr int kAudition = -2;
	const Pattern& pat(int id) const { return id == kAudition ? *audition : (*bank)[id]; }
	int selfId() const { return audition ? kAudition : active; }
	Performance perf;
	// Inspector: which cell (and pattern) each lane read on the latest visit.
	std::array<int, kLanes> lastCell{};
	std::array<int, kLanes> lastPattern{};
	std::array<int, kLanes> lastIndex{};
	bool haveLast = false;

	int masterLength() const {
		const int L = pat(selfId()).length;
		return std::clamp(perf.reference ? std::min(L, 32) : L, 1, kCells);
	}

	// Where lane `id` reads on visit k at master cell c: {pattern, cell}.
	std::pair<int, int> locate(int id, int k, int c) {
		const Pattern& self = pat(selfId());
		if (perf.reference || audition) return {selfId(), c};
		const Lane& l = self.lanes[id];
		const int origin = std::clamp(l.origin, 0, kCells - 1);
		const int L = std::clamp(l.length > 0 ? l.length : masterLength(), 1, kCells - origin);
		int j;
		if (perf.freeze[id] && haveLast) {
			j = lastIndex[id];
		}
		else if (perf.cvConnected[id]) {
			// A patched 0 V is data; sampled once, at the visit.
			j = addressCell(perf.cv[id], perf.cvLow, perf.cvHigh, L);
		}
		else if (l.mode == LaneMode::Free) {
			const int den = std::max(1, l.den), num = std::max(0, l.num);
			const int idx = int((int64_t(k) * num) / den);
			j = orderCell(l.order, idx, L, l.seed);
		}
		else {
			j = posMod(c, L);
		}
		lastIndex[id] = j;
		j = posMod(j + l.rotation, L);
		const int src = (l.source >= 0 && l.source < kPatterns) ? l.source : selfId();
		return {src, origin + j};
	}

	Step resolve(int k, int c) override {
		const Pattern& self = pat(selfId());
		std::array<std::pair<int, int>, kLanes> at;
		for (int id = 0; id < kLanes; id++) {
			at[id] = locate(id, k, c);
			lastPattern[id] = at[id].first;
			lastCell[id] = at[id].second;
		}
		haveLast = true;
		const Cell& pc = pat(at[LanePitch].first).cells[at[LanePitch].second];
		const Cell& ac = pat(at[LaneArt].first).cells[at[LaneArt].second];
		const Cell& xc = pat(at[LaneAcc].first).cells[at[LaneAcc].second];
		const Cell& cc = pat(at[LaneColour].first).cells[at[LaneColour].second];
		Step s;
		s.note = std::clamp(pc.note + perf.transpose, 0, 127);
		s.fine = pc.fine;
		s.rest = (self.keepRests && !perf.reference && !audition) ? self.cells[std::clamp(c, 0, kCells - 1)].rest : ac.rest;
		s.gate = ac.gate;
		s.tie = ac.tie;
		s.glide = ac.glide;
		s.hits = std::clamp(int(ac.hits), 1, perf.reference ? 4 : 8);
		s.accent = xc.accent;
		s.locks = cc.locks;
		// Condition on the master loop count, then probability (its own random stream).
		const int loop = k / masterLength();
		if (ac.condB > 0 && loop % ac.condB != (std::max(1, int(ac.condA)) - 1) % ac.condB) s.rest = true;
		if (ac.prob < 100 && int(hash32(perf.probSeed ^ (uint32_t(k) * 0x9e3779b9U)) % 100U) >= ac.prob) s.rest = true;
		if (perf.mute) s.rest = true;
		return s;
	}
};

}  // namespace mama64
