// MINOTAUR quantizer: the 16 Labyrinth modes (spec §6.2, docs/LABYRINTH_REFERENCE.md §2.6).
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Works on volts at 1 V/oct, 0 V = root. Never writes back: callers keep the raw stored CV
// and quantize a copy every time range, scale or root changes.
#pragma once
#include <cmath>
#include <cstdint>
#include <initializer_list>

namespace minotaur {

struct Scale {
	const char* name;
	uint16_t mask; // bit n = semitone n above the root is in the scale; 0 = unquantized
	bool extDefault; // intervals chosen by MINOTAUR, not printed by Moog
};

constexpr int kScaleCount = 16;

constexpr uint16_t notes(std::initializer_list<int> s) {
	uint16_t m = 0;
	for (int n : s) m |= uint16_t(1u << (n % 12));
	return m;
}

// Index = MINOTAUR scale id = Labyrinth manual number - 1 = LED (SEQ1 bits 1-8, SEQ2 bits 1-8).
inline const Scale kScales[kScaleCount] = {
	{"Unquantized", 0, false},
	{"Chromatic", notes({0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}), false},
	{"Major", notes({0, 2, 4, 5, 7, 9, 11}), false},
	{"Pentatonic", notes({0, 2, 4, 7, 9}), true},
	{"Melodic Minor", notes({0, 2, 3, 5, 7, 9, 11}), false},
	{"Harmonic Minor", notes({0, 2, 3, 5, 7, 8, 11}), false},
	{"Diminished 6th", notes({0, 2, 4, 5, 7, 8, 9, 11}), true},
	{"Whole Tone", notes({0, 2, 4, 6, 8, 10}), false},
	{"Hirajoshi Pentatonic", notes({0, 2, 3, 7, 8}), true},
	{"7 Sus 4", notes({0, 5, 7, 10}), false},
	{"Major 7th", notes({0, 4, 7, 11}), false},
	{"Major 13th", notes({0, 2, 4, 7, 9, 11}), true},
	{"Minor 7th", notes({0, 3, 7, 10}), false},
	{"Minor 11th", notes({0, 2, 3, 5, 7, 10}), true},
	{"Hang Drum Tuning", notes({0, 2, 3, 5, 7, 8, 10}), true},
	{"Quads Tuning", notes({0, 3, 6, 9}), false},
};

constexpr int kScaleMajor = 2;

// Nearest scale note to `v` volts; a tie goes to the lower note. Mode 0 passes `v` through.
// Non-finite input gives 0 V, so a bad CV can never reach an oscillator as NaN.
inline float quantize(float v, int scale) {
	if (!std::isfinite(v)) return 0.f;
	if (scale <= 0 || scale >= kScaleCount) return v;
	uint16_t mask = kScales[scale].mask;
	double semis = double(v) * 12.0;
	int below = int(std::floor(semis));
	// Scan outward; every mask has a note within 6 semitones of any point (Quads is the
	// sparsest: minor thirds), so 12 steps each way is always enough.
	int lo = below, hi = below + 1;
	for (int i = 0; i < 12 && !(mask >> (((lo % 12) + 12) % 12) & 1u); i++) lo--;
	for (int i = 0; i < 12 && !(mask >> (((hi % 12) + 12) % 12) & 1u); i++) hi++;
	double dLo = semis - lo, dHi = hi - semis;
	int n = dHi < dLo ? hi : lo;
	return float(n / 12.0);
}

} // namespace minotaur
