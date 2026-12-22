// MAMA64 timing: the 24 note divisions and the swing map (DESIGN.md §8.1).
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Score time x counts quarter notes from the take's origin. Swing is a
// piecewise-linear map W(x) applied to every boundary (step starts, ratchet
// hits, gate ends): within each pair of length 2I the first half gets the share
// a of the pair, the second 1-a. W(2Ij) = 2Ij, so whole pairs are conserved and
// a straight clock and a swung one meet again at every pair boundary. Boundaries
// are quantized to samples once, from absolute score time: rounded step lengths
// never accumulate.
#pragma once
#include <algorithm>
#include <cmath>

namespace mama64 {

// Divisions: 8 lengths (two whole notes down to a sixty-fourth) in three
// families. Index = family * 8 + p; p 0 is the longest. Family 0 straight,
// 1 dotted (x 3/2), 2 triplet (x 2/3).
constexpr int kDivisions = 24;
inline double divisionQuarters(int i) {
	if (i < 0) i = 0;
	if (i >= kDivisions) i = kDivisions - 1;
	static const double family[3] = {1.0, 1.5, 2.0 / 3.0};
	return std::ldexp(8.0, -(i % 8)) * family[i / 8];
}
// Named divisions used by defaults and tests.
constexpr int kSixteenth = 5;         // 1/4 quarter
constexpr int kEighth = 4;            // 1/2 quarter
constexpr int kQuarter = 3;           // 1 quarter
constexpr int kEighthTriplet = 20;    // 1/3 quarter

// The swing share is bounded: at 0 or 1 one half of the pair would vanish
// (DESIGN.md §8.1 keeps the collapse policy for later).
constexpr double kShareMin = 0.05, kShareMax = 0.95;
inline double clampShare(double a) { return std::clamp(a, kShareMin, kShareMax); }

// W(x): x >= 0 score quarters, I > 0 the half-pair length, a the share of the
// pair given to its first half (0.5 = straight).
inline double warp(double x, double I, double a) {
	const double pair = 2.0 * I * std::floor(x / (2.0 * I));
	const double r = x - pair;
	return pair + 2.0 * a * std::min(r, I) + 2.0 * (1.0 - a) * std::max(0.0, r - I);
}

// Voltage to region (DESIGN.md §7.1): u = clamp((V-low)/(high-low)), the top
// rail is the last cell. Used for the master ADDRESS and the lane addresses.
inline int addressCell(double v, double low, double high, int length) {
	if (length <= 1) return 0;
	const double u = std::clamp((v - low) / (high - low), 0.0, 1.0);
	return std::min(length - 1, int(std::floor(u * length)));
}

}  // namespace mama64
