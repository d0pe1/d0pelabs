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
constexpr int kShapes = 9;
constexpr int kMaxCopies = 7;

enum Shape : int { Single = 0, Min9, Min11, Maj9, Sus9, Min69, Dom9, Fifth, JustMin9 };

inline const char* shapeName(int s) {
	static const char* n[kShapes] = {"Single", "Minor 9", "Minor 11", "Major 9", "Sus 9",
	                                 "Minor 6/9", "Dominant 9", "Fifth", "Just minor 9"};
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
		case Min9: set({3, 10, 14, 19}); break;
		case Min11: set({3, 10, 14, 17, 19}); break;
		case Maj9: set({4, 11, 14, 19}); break;
		case Sus9: set({5, 10, 14, 19}); break;
		case Min69: set({3, 9, 14, 19}); break;
		case Dom9: set({4, 10, 14, 19}); break;
		case Fifth: set({0, 7, 12}); break;
		case JustMin9:
			set({12.0 * std::log2(6.0 / 5), 12.0 * std::log2(9.0 / 5), 12.0 * std::log2(9.0 / 4), 12.0 * std::log2(3.0)});
			break;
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

inline Voicing buildVoicing(int shape, const VoicingOps& ops) {
	Voicing v = shapeVoicing(shape);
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
