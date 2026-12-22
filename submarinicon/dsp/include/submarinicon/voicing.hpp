// SUBMARINICON voicings: the factory chord vocabulary, lift / invert / open /
// drop 2, unison copies, and the shape a strike plays (DESIGN.md §6, §7.3).
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A voicing is 1..8 tones in semitones relative to the sounding anchor (the
// anchor itself need not be played). Fixed storage only.
#pragma once
#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <utility>

namespace submarinicon {

constexpr int kMaxTones = 8;
constexpr int kShapes = 15;
constexpr int kMaxCopies = 7;

// Chords built on the slot's note (its root sounds unless the name says
// "no root"; the rootless ones are the design study's, for a bass that plays
// the root). Learned: the slot's own chord, sampled by LEARN.
enum Shape : int {
	Single = 0, Fifth, Minor, Minor7, Minor9, Minor11, Sus2, Sus4, Major7, Dom7,
	Min9NoRoot, Sus9NoRoot, JustMinor7, JustMin9NoRoot, Learned
};

inline const char* shapeName(int s) {
	static const char* n[kShapes] = {"Single note", "Root + 5th", "Minor", "Minor 7", "Minor 9", "Minor 11",
	                                 "Sus 2", "Sus 4", "Major 7", "Dominant 7", "Minor 9 (no root)",
	                                 "Sus 9 (no root)", "Minor 7 (just)", "Minor 9 (just, no root)", "Learned"};
	return n[std::clamp(s, 0, kShapes - 1)];
}
// Short names for the panel's text switches.
inline const char* shapeShort(int s) {
	static const char* n[kShapes] = {"NOTE", "5TH", "MIN", "MIN7", "MIN9", "MIN11", "SUS2", "SUS4",
	                                 "MAJ7", "DOM7", "m9 noR", "sus9 noR", "m7 just", "m9 just", "LEARNED"};
	return n[std::clamp(s, 0, kShapes - 1)];
}

struct Voicing {
	int count = 0;
	double semi[kMaxTones] = {};
	int id[kMaxTones] = {};  // the tone's place in the shape as written

	void sortAscending() {
		for (int i = 1; i < count; ++i)
			for (int j = i; j > 0 && semi[j] < semi[j - 1]; --j) {
				std::swap(semi[j], semi[j - 1]);
				std::swap(id[j], id[j - 1]);
			}
	}
};

// §6.1: semitones relative to the anchor. Just minor 9 is literal ratios.
inline Voicing shapeVoicing(int s) {
	Voicing v;
	auto set = [&](std::initializer_list<double> l) {
		for (double x : l) {
			v.id[v.count] = v.count;
			v.semi[v.count++] = x;
		}
	};
	switch (std::clamp(s, 0, kShapes - 1)) {
		case Single: set({0}); break;
		case Fifth: set({0, 7, 12}); break;
		case Minor: set({0, 3, 7}); break;
		case Minor7: set({0, 3, 7, 10}); break;
		case Minor9: set({0, 3, 7, 10, 14}); break;
		case Minor11: set({0, 7, 10, 15, 17}); break;  // open: root, 5th, 7th, minor 3rd and 11th above
		case Sus2: set({0, 2, 7}); break;
		case Sus4: set({0, 5, 7}); break;
		case Major7: set({0, 4, 7, 11}); break;
		case Dom7: set({0, 4, 7, 10}); break;
		case Min9NoRoot: set({3, 10, 14, 19}); break;
		case Sus9NoRoot: set({5, 10, 14, 19}); break;
		case JustMinor7: set({0.0, 12.0 * std::log2(6.0 / 5), 12.0 * std::log2(3.0 / 2), 12.0 * std::log2(9.0 / 5)}); break;
		case JustMin9NoRoot:
			set({12.0 * std::log2(6.0 / 5), 12.0 * std::log2(9.0 / 5), 12.0 * std::log2(9.0 / 4), 12.0 * std::log2(3.0)});
			break;
		case Learned: set({0}); break;  // the instrument substitutes the slot's learned chord
	}
	return v;
}

// Lift: take the lowest tone, add octaves until it is strictly above the
// highest, put it on top. Repeat `n` times (§6.1).
inline void lift(Voicing& v, int n) {
	if (v.count < 2) return;
	n = std::clamp(n, 0, 7);
	for (int k = 0; k < n; ++k) {
		double x = v.semi[0];
		const int id = v.id[0];
		do x += 12.0;
		while (x <= v.semi[v.count - 1] + 1e-9);
		for (int i = 1; i < v.count; ++i) {
			v.semi[i - 1] = v.semi[i];
			v.id[i - 1] = v.id[i];
		}
		v.semi[v.count - 1] = x;
		v.id[v.count - 1] = id;
	}
}

// Invert: the bottom tone up exactly one octave and re-sort; negative counts
// take the top tone down an octave.
inline void invert(Voicing& v, int n) {
	if (v.count < 2) return;
	n = std::clamp(n, -7, 7);
	v.sortAscending();
	for (int k = 0; k < std::abs(n); ++k) {
		if (n > 0) v.semi[0] += 12.0;
		else v.semi[v.count - 1] -= 12.0;
		v.sortAscending();
	}
}

// Open: 0..2 octaves added to the odd ranks of the sorted tones.
inline void open(Voicing& v, int octaves) {
	octaves = std::clamp(octaves, 0, 2);
	if (!octaves || v.count < 2) return;
	v.sortAscending();
	for (int i = 1; i < v.count; i += 2) v.semi[i] += 12.0 * octaves;
	v.sortAscending();
}

// Drop 2: the second highest tone down an octave.
inline void drop2(Voicing& v) {
	if (v.count < 2) return;
	v.sortAscending();
	v.semi[v.count - 2] -= 12.0;
	v.sortAscending();
}

struct VoicingOps {
	int lift = 0, invert = 0, open = 0;
	bool drop2 = false;
};

// Learn (§6.2): a polyphonic pitch cable sampled on an edge. Relative:
// intervals from `refVolts` (the slot's anchor); lowest: from the lowest valid
// pitch. Sorted, duplicates within one cent merged, the first eight kept.
// Returns false (and leaves `out` alone) when nothing valid came in;
// `overflow` reports more than eight distinct notes.
inline bool learnVoicing(const float* volts, int channels, double refVolts, bool lowest, Voicing& out, bool* overflow = nullptr) {
	double v[16];
	int n = 0;
	for (int c = 0; c < channels && c < 16; ++c)
		if (std::isfinite(volts[c]) && volts[c] > -10.f && volts[c] < 10.f) v[n++] = double(volts[c]);
	if (overflow) *overflow = false;
	if (!n) return false;
	std::sort(v, v + n);
	const double ref = lowest ? v[0] : refVolts;
	Voicing r;
	for (int i = 0; i < n; ++i) {
		const double semi = 12.0 * (v[i] - ref);
		if (r.count > 0 && semi - r.semi[r.count - 1] < 0.01) continue;
		if (r.count == kMaxTones) {
			if (overflow) *overflow = true;
			break;
		}
		r.id[r.count] = r.count;
		r.semi[r.count++] = semi;
	}
	out = r;
	return true;
}

// Lead (§6.3): which sounding voice each new tone continues from. `oldAbs` /
// `newAbs` are absolute pitches in semitones. Each target may move +-1
// octave from its written register; cost = semitone distance + 0.35 per
// octave moved + 0.10 for a tone-ID change; a minimum-cost distinct
// assignment, ties to the lower old ID, then the lower target, then the lower
// register. `from[j]`: the old voice for target j or -1 (a birth); `octave[j]`:
// the register chosen. Fixed storage, no allocation.
inline void leadAssign(const double* oldAbs, const int* oldId, int n, const double* newAbs, const int* newId, int m, int* from,
                       int* octave) {
	n = std::clamp(n, 0, kMaxTones);
	m = std::clamp(m, 0, kMaxTones);
	double cost[kMaxTones][kMaxTones];
	int oct[kMaxTones][kMaxTones];
	for (int i = 0; i < n; ++i)
		for (int j = 0; j < m; ++j) {
			double best = 1e30;
			int bo = 0;
			for (int o = -1; o <= 1; ++o) {
				const double c = std::fabs(oldAbs[i] - (newAbs[j] + 12.0 * o)) + 0.35 * std::abs(o) + (oldId[i] != newId[j] ? 0.10 : 0.0);
				if (c < best - 1e-12) {
					best = c;
					bo = o;
				}
			}
			cost[i][j] = best;
			oct[i][j] = bo;
		}
	for (int j = 0; j < m; ++j) {
		from[j] = -1;
		octave[j] = 0;
	}
	if (!n || !m) return;
	// DP over the smaller side's sequence and a mask of the larger side.
	const bool byTarget = m <= n;  // each target gets a distinct old voice
	const int rows = byTarget ? m : n, cols = byTarget ? n : m;
	double dp[kMaxTones + 1][1 << kMaxTones];  // about 27 KB of stack, no heap
	int choice[kMaxTones + 1][1 << kMaxTones] = {};
	const int full = 1 << cols;
	for (int r = 0; r <= rows; ++r)
		for (int mask = 0; mask < full; ++mask) dp[r][mask] = 1e30;
	dp[0][0] = 0.0;
	for (int r = 0; r < rows; ++r)
		for (int mask = 0; mask < full; ++mask) {
			if (dp[r][mask] >= 1e29) continue;
			for (int c = 0; c < cols; ++c) {
				if (mask & (1 << c)) continue;
				const double w = byTarget ? cost[c][r] : cost[r][c];
				const double v = dp[r][mask] + w;
				const int nm = mask | (1 << c);
				if (v < dp[r + 1][nm] - 1e-12) {
					dp[r + 1][nm] = v;
					choice[r + 1][nm] = c;
				}
			}
		}
	int bestMask = -1;
	double best = 1e30;
	for (int mask = 0; mask < full; ++mask)
		if (dp[rows][mask] < best - 1e-12) {
			best = dp[rows][mask];
			bestMask = mask;
		}
	int mask = bestMask;
	for (int r = rows; r > 0; --r) {
		const int c = choice[r][mask];
		const int i = byTarget ? c : r - 1, j = byTarget ? r - 1 : c;
		from[j] = i;
		octave[j] = oct[i][j];
		mask &= ~(1 << c);
	}
}

// `learned`: the slot's learned chord, used when `shape` is Learned (an
// empty one falls back to Single).
inline Voicing buildVoicing(int shape, const VoicingOps& ops, const Voicing* learned = nullptr) {
	Voicing v = (shape == Learned && learned && learned->count > 0) ? *learned : shapeVoicing(shape);
	lift(v, ops.lift);
	invert(v, ops.invert);
	open(v, ops.open);
	if (ops.drop2) drop2(v);
	return v;
}

// Which shape a strike plays: patched SHAPE address, then the answer rhythm
// in the strike's mask, then the slot default (§6.2). A SHAPE address is
// min(7, floor(clamp(V, 0, 10) * 0.8)); a patched 0 V picks shape bin 0.
inline int shapeAddress(float volts) {
	if (!std::isfinite(volts)) volts = 0.f;
	return std::min(7, int(std::floor(std::clamp(volts, 0.f, 10.f) * 0.8f)));
}
inline int resolveShape(int defaultShape, int answerShape, int answerRhythm, unsigned mask, bool shapePatched,
                        float shapeV) {
	if (shapePatched) return shapeAddress(shapeV);
	if (answerShape >= 0 && answerRhythm >= 0 && answerRhythm < 4 && ((mask >> answerRhythm) & 1u)) return answerShape;
	return std::clamp(defaultShape, 0, kShapes - 1);
}

// Unison copy j of U: x = 0 for one copy, else 2j/(U-1) - 1 (§7.3).
inline double copyPosition(int j, int copies) { return copies <= 1 ? 0.0 : 2.0 * j / (copies - 1) - 1.0; }
inline int validCopies(int u) {
	u = std::clamp(u, 1, kMaxCopies);
	return (u & 1) ? u : u - 1;
}

// Constant-power pan: unity at the centre, sqrt(1 -+ pan) on the sides.
inline void panGains(double pan, double& l, double& r) {
	pan = std::clamp(pan, -1.0, 1.0);
	l = std::sqrt(1.0 - pan);
	r = std::sqrt(1.0 + pan);
}

}  // namespace submarinicon
