// SUBMARINICON step memory: per step gate, probability, tie, hits (ratchets),
// glide, a shape override, velocity and up to four locks, and the per-lane
// state that turns an accepted lane step into articulations (DESIGN.md §9.4).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

#include <submarinicon/clock.hpp>

namespace submarinicon {

constexpr int kLocks = 4;
constexpr int kMaxHits = 4;

// What a lock replaces while its step is the lane's current one.
enum LockType : int {
	LockNone = 0,
	LockDen1,      // the group's first divisor: an integer 1..16 (value)
	LockDen2,      // the second divisor
	LockCutoff,    // classic and stab cutoff, +-octaves
	LockDecay,     // the group's Bass / Stab decays x 2^value
	LockPosition,  // the group's wavetable position 0..1 (and PM ratio, modal material)
	LockWidth,     // unison width 0..1, at the step's strikes
	LockSend,      // > 0.5: this step's stabs go to the echo; <= 0.5: they never do
	kLockTypes
};
inline const char* lockName(int t) {
	static const char* n[kLockTypes] = {"None", "Divisor 1", "Divisor 2", "Cutoff (+oct)", "Decay (x 2^v)", "Position", "Width", "Send"};
	return n[std::clamp(t, 0, kLockTypes - 1)];
}

struct Lock {
	int type = LockNone;
	float value = 0.f;
};

struct Step {
	bool gate = true;
	float prob = 1.f;      // 0..1, drawn once per scheduled step
	bool tie = false;      // carries the previous sounding step: no new attack
	int hits = 1;          // 1..4 inside the predicted step duration
	bool glide = false;    // the parent glides into this step's pitch
	int shape = -1;        // -1: no override; else the chord the lane's strikes play
	int invert = 0;        // added to the chord's inversion on this step, -3..3
	float velocity = 1.f;  // 0..1: strike level and filter gesture
	Lock locks[kLocks];
	bool isDefault() const {
		if (!gate || prob != 1.f || tie || hits != 1 || glide || shape != -1 || invert != 0 || velocity != 1.f) return false;
		for (const Lock& l : locks)
			if (l.type != LockNone) return false;
		return true;
	}
};

// A deterministic uniform draw in [0, 1) per (seed, lane, visit): its own
// stream, independent of anything else.
inline double drawUnit(uint32_t seed, int lane, uint64_t visit) {
	uint64_t x = (uint64_t(seed) << 32) ^ (uint64_t(lane + 1) * 0x9e3779b97f4a7c15ull) ^ (visit * 0xbf58476d1ce4e5b9ull);
	x ^= x >> 30;
	x *= 0xbf58476d1ce4e5b9ull;
	x ^= x >> 27;
	x *= 0x94d049bb133111ebull;
	x ^= x >> 31;
	return double(x >> 11) * (1.0 / 9007199254740992.0);
}

// Ticks until the lane's next accepted step after the tick `t` just played.
inline int ticksToNextDue(const Pattern& p, int lane, uint64_t t, int horizon = 64) {
	for (int k = 1; k <= horizon; ++k)
		if (accept(p.maskAt(t + uint64_t(k)), p.routes[lane], p.logic[lane])) return k;
	return 0;
}

// What one accepted lane event asks for.
struct LaneHit {
	bool sound = false;     // articulate (strikes, contour requests)
	bool tied = false;      // a tie: pitch moves, nothing re-attacks
	bool glide = false;
	int shape = -1;
	int invert = 0;
	float velocity = 1.f;
	bool first = true;      // the step's first hit (ratchets follow)
};

// The lane's live step state.
struct LaneState {
	uint32_t seed = 0x51ab0001u;
	uint64_t visits = 0;
	bool lastSounded = false;
	Lock active[kLocks];     // locks of the current step until the lane's next accepted step
	int step = 0;
	// Pending ratchet hits: samples to go.
	int pending[kMaxHits - 1] = {};
	int nPending = 0;
	LaneHit pendingHit;

	void reset() {
		visits = 0;
		lastSounded = false;
		for (Lock& l : active) l = Lock{};
		nPending = 0;
	}
	void cancel() { nPending = 0; }

	// An accepted lane event on step `s` (its data `st`). `stepSamples`: the
	// predicted step duration (0: unknown: the first hit only).
	LaneHit enter(int lane, int s, const Step& st, double stepSamples) {
		LaneHit h;
		step = s;
		for (int i = 0; i < kLocks; ++i) active[i] = st.locks[i];  // a rest too replaces the locks
		cancel();
		const double u = drawUnit(seed, lane, visits++);
		const bool pass = st.gate && u < double(std::clamp(st.prob, 0.f, 1.f));
		h.glide = st.glide;
		h.shape = st.shape;
		h.invert = std::clamp(st.invert, -3, 3);
		h.velocity = std::clamp(st.velocity, 0.f, 1.f);
		if (!pass) {
			lastSounded = false;
			return h;
		}
		if (st.tie && lastSounded) {
			h.tied = true;
			return h;
		}
		h.sound = true;
		lastSounded = true;
		const int hits = std::clamp(st.hits, 1, kMaxHits);
		if (hits > 1 && stepSamples > 0.0) {
			int last = 0;
			for (int j = 1; j < hits; ++j) {
				const int at = int(std::lround(double(j) * stepSamples / hits));
				if (at <= last) continue;  // duplicate sample indices merge
				pending[nPending++] = at;
				last = at;
			}
			pendingHit = h;
			pendingHit.first = false;
		}
		return h;
	}
	// Once per sample after the entering one: a ratchet hit due now?
	bool advance(LaneHit& out) {
		bool due = false;
		for (int i = 0; i < nPending; ++i)
			if (--pending[i] == 0) due = true;
		while (nPending > 0 && pending[0] <= 0) {
			for (int i = 1; i < nPending; ++i) pending[i - 1] = pending[i];
			--nPending;
		}
		if (due) out = pendingHit;
		return due;
	}
	float lock(int type, float fallback) const {
		for (const Lock& l : active)
			if (l.type == type) return l.value;
		return fallback;
	}
	bool hasLock(int type) const {
		for (const Lock& l : active)
			if (l.type == type) return true;
		return false;
	}
};

}  // namespace submarinicon
