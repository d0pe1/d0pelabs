// SUBMARINICON pitch: temperaments, the parent pitch, the integer child
// denominators, register fold and the SEQ jack values (DESIGN.md §1.3, §5.1, §5.2).
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Pitches are carried in octaves relative to C4 (261.625565 Hz) until a
// frequency is needed; ratios are exact divisions of a parent.
#pragma once
#include <algorithm>
#include <cmath>

#include <submarinicon/clock.hpp>

namespace submarinicon {

constexpr double kC4 = 261.625565;

enum class Grid : int { Free = 0, Et12, Et8, Ji8, Ji12 };
constexpr int kGrids = 5;

// Grid entries as log2 ratios in [0, 1), strictly increasing (§5.2).
struct GridTable {
	double e[12];
	int n;
};
inline const GridTable& gridTable(Grid g) {
	static const GridTable t[kGrids] = {
		{{0.0}, 0},
		{{0 / 12., 1 / 12., 2 / 12., 3 / 12., 4 / 12., 5 / 12., 6 / 12., 7 / 12., 8 / 12., 9 / 12., 10 / 12., 11 / 12.}, 12},
		{{0 / 12., 2 / 12., 4 / 12., 5 / 12., 7 / 12., 9 / 12., 11 / 12.}, 7},
		{{0.0, std::log2(9.0 / 8), std::log2(5.0 / 4), std::log2(4.0 / 3), std::log2(3.0 / 2), std::log2(5.0 / 3),
		  std::log2(15.0 / 8)}, 7},
		{{0.0, std::log2(16.0 / 15), std::log2(9.0 / 8), std::log2(6.0 / 5), std::log2(5.0 / 4), std::log2(4.0 / 3),
		  std::log2(45.0 / 32), std::log2(3.0 / 2), std::log2(8.0 / 5), std::log2(5.0 / 3), std::log2(9.0 / 5),
		  std::log2(15.0 / 8)}, 12},
	};
	return t[std::clamp(int(g), 0, kGrids - 1)];
}

// Nearest grid point to x (octaves), floor-based octave handling for negative
// values, ties to the lower pitch.
inline double quantize(double x, Grid g) {
	const GridTable& t = gridTable(g);
	if (t.n == 0 || !std::isfinite(x)) return std::isfinite(x) ? x : 0.0;
	const double o = std::floor(x);
	const double f = x - o;
	double best = o + t.e[0];
	double bestD = std::fabs(f - t.e[0]);
	for (int i = 1; i <= t.n; ++i) {
		const double v = i < t.n ? t.e[i] : 1.0;
		const double d = std::fabs(f - v);
		if (d < bestD - 1e-12) {  // strictly closer: a tie keeps the lower point
			bestD = d;
			best = o + v;
		}
	}
	return best;
}

// A quantizer with memory: continuous panel movement must pass a boundary by
// 2 cents before the output changes; new steps have no hysteresis. clear() forgets the memory (mute, reset).
struct Quantizer {
	bool valid = false;
	double last = 0.0;
	void clear() { valid = false; }
	double process(double x, Grid g, bool hysteresis) {
		if (g == Grid::Free) {
			valid = false;
			return std::isfinite(x) ? x : 0.0;
		}
		const double q = quantize(x, g);
		if (hysteresis && valid && q != last && std::fabs(x - last) - std::fabs(x - q) <= 4.0 / 1200.0) return last;
		valid = true;
		last = q;
		return q;
	}
};

// Range selector 1 / 2 / 5 octaves.
inline double rangeOctaves(int sel) {
	static const double r[3] = {1.0, 2.0, 5.0};
	return r[std::clamp(sel, 0, 2)];
}

// The parent frequency knob: 0..1 spans C4..C8 (about 262-4186 Hz).
inline double parentKnobOctaves(float knob) { return 4.0 * double(std::clamp(knob, 0.f, 1.f)); }
inline float parentKnobFor(double hz) { return float(std::log2(hz / kC4) / 4.0); }

// Clamp a parent to the documented model range 1..10000 Hz.
inline double clampParentHz(double hz) {
	if (!std::isfinite(hz)) return kC4;
	return std::clamp(hz, 1.0, 10000.0);
}

// Inputs for one group's pitch (§5.1 steps 1-3).
struct GroupPitchIn {
	float freqKnob = 0.5f;         // 0..1 -> C4..C8
	float subKnob[2] = {0.5f, 0.5f};
	double stepS = 0.0;            // raw step value -1..1
	int range = 0;                 // 0 / 1 / 2 -> 1 / 2 / 5 octaves
	bool assignParent = false, assignSub[2] = {false, false};
	double jack = 0.0;             // effective VCO jack volts (normals applied)
	double subCv = 0.0;            // SUB jack volts
	double fineCents = 0.0;        // global +-50
	double transposeOct = 0.0;     // global musical transpose
	Grid grid = Grid::Free;
	double glideCoef = 1.0;        // 1: the step lands at once; less: a log-frequency glide
};

struct GroupPitch {
	Quantizer qPanel, qStep;
	DivisorSelect sel[2];
	double parentHz = kC4;
	double parentOct = 0.0;
	int den[2] = {8, 8};
	double stepNow = 0.0;          // the stepped octave offset, after glide

	void init(const GroupPitchIn& in) {
		const double v = in.stepS * rangeOctaves(in.range);
		for (int k = 0; k < 2; ++k)
			sel[k].init(float(in.subKnob[k] + 0.1 * (in.subCv + (in.assignSub[k] ? v : 0.0))));
		qPanel.clear();
		qStep.clear();
	}
	// The panel quantizer has 2 cents of hysteresis; step values have none.
	void process(const GroupPitchIn& in) {
		const double v = (std::isfinite(in.stepS) ? std::clamp(in.stepS, -1.0, 1.0) : 0.0) * rangeOctaves(in.range);
		const double panel = qPanel.process(parentKnobOctaves(in.freqKnob), in.grid, true);
		const double stepTarget = in.assignParent ? qStep.process(v, in.grid, false) : 0.0;
		if (in.glideCoef >= 1.0) stepNow = stepTarget;
		else stepNow += in.glideCoef * (stepTarget - stepNow);
		const double step = stepNow;
		const double jack = std::isfinite(in.jack) ? std::clamp(in.jack, -10.0, 10.0) : 0.0;
		const double fine = std::isfinite(in.fineCents) ? std::clamp(in.fineCents, -50.0, 50.0) : 0.0;
		parentOct = panel + step + jack + fine / 1200.0 + in.transposeOct;
		parentHz = clampParentHz(kC4 * std::exp2(std::clamp(parentOct, -10.0, 10.0)));
		parentOct = std::log2(parentHz / kC4);
		const double cv = std::isfinite(in.subCv) ? std::clamp(in.subCv, -10.0, 10.0) : 0.0;
		for (int k = 0; k < 2; ++k) den[k] = sel[k].update(float(in.subKnob[k] + 0.1 * (cv + (in.assignSub[k] ? v : 0.0))));
	}
	double childHz(int k) const { return parentHz / double(den[std::clamp(k, 0, 1)]); }
};

// Fold f into [L, 2L) by whole octaves (§5.1 step 5). L <= 0: no fold.
inline double foldInto(double f, double L) {
	if (!(L > 0.0) || !(f > 0.0) || !std::isfinite(f)) return f;
	return f * std::exp2(-std::floor(std::log2(f / L)));
}

// SEQ jack: (force5 ? 5 : r) * s, as an interval on the grid when asked,
// bounded to +-5 V (§5.1).
inline double seqOutVolts(double s, int range, bool force5, bool quantizeJack, Grid g) {
	if (!std::isfinite(s)) s = 0.0;
	s = std::clamp(s, -1.0, 1.0);
	double v = (force5 ? 5.0 : rangeOctaves(range)) * s;
	if (quantizeJack) v = quantize(v, g);
	return std::clamp(v, -5.0, 5.0);
}

// 1 V/oct in the C4 convention.
inline double voltsFor(double hz) { return hz > 0.0 ? std::log2(hz / kC4) : -10.0; }

}  // namespace submarinicon
