// SUBMARINICON gain staging: the reference mixer into FDAM's ladder and the
// shared VCA, the stereo stab filter pair, soft clipping (DESIGN.md §1.1, §8, §8.1).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

#include <fdam/parts.hpp>

namespace submarinicon {

// The study's rational soft clip, exact tanh-like within +-3.
inline double sat(double x) {
	const double t = std::clamp(x, -3.0, 3.0);
	return t * (27.0 + t * t) / (27.0 + 9.0 * t * t);
}

// Cutoff knob 0..1 -> 20 Hz .. 20 kHz.
inline double cutoffKnobHz(float knob) { return 20.0 * std::pow(1000.0, double(std::clamp(knob, 0.f, 1.f))); }

// The reference path: mix = tanh(0.42 drive sum), ladder LP4 with
// k = 4.25 res^2, stage saturation 0.14, input trim 0.56 (§8.1).
struct ClassicPath {
	fdam::Ladder ladder;
	uint32_t noise = 0x9e3779b9u;
	bool excite = true;  // a tiny seeded excitation so a silent ladder can self-oscillate
	double cutoffHz = 1000.0;

	// `fsOs`: the rate this runs at; `cutHz` already includes EG and CV.
	double process(double mixSum, double drive, double cutHz, double res, double fsOs) {
		double x = std::tanh(0.42 * std::clamp(drive, 0.25, 4.0) * mixSum);
		const double r = std::clamp(res, 0.0, 1.0);
		if (excite && r > 0.9) {
			noise = noise * 1664525u + 1013904223u;
			x += 1e-5 * (double(noise >> 8) / 8388608.0 - 1.0);
		}
		cutoffHz = std::clamp(cutHz, 20.0, std::min(20000.0, 0.42 * fsOs));
		ladder.process(float(0.56 * x), float(cutoffHz), float(4.25 * r * r), float(fsOs), 0.14f);
		double y = ladder.lp;
		if (!std::isfinite(y)) {
			ladder = fdam::Ladder();
			y = 0.0;
		}
		return y;
	}
	void clear() { ladder = fdam::Ladder(); }
};

// A two-pole TPT low pass (the study's stab filter), per channel.
struct TptLow {
	double a = 0.0, b = 0.0;
	double run(double x, double g, double k) {
		const double u = (a + g * (x - b)) / (1.0 + g * (g + k));
		const double v = b + g * u;
		a = 2.0 * u - a;
		b = 2.0 * v - b;
		if (!std::isfinite(a) || !std::isfinite(b)) a = b = 0.0;
		return v;
	}
};

// The upper chord's stereo filter pair: linked cutoff, independent states.
struct StabFilter {
	TptLow l, r;
	double g = 0.1, k = 1.0;
	// cutHz at the rate fsRun; res 0..1 (k from 1.36 down to 0.30).
	void set(double cutHz, double res, double fsRun) {
		const double f = std::clamp(cutHz, 10.0, 0.41 * fsRun);
		g = std::tan(3.141592653589793 * f / fsRun);
		k = 1.36 - 1.06 * std::clamp(res, 0.0, 1.0);
	}
	void process(double& L, double& R) {
		L = l.run(L, g, k);
		R = r.run(R, g, k);
	}
	void clear() { l = TptLow{}; r = TptLow{}; }
};

// A 3 ms linear ramp toward 0 or 1 (CUT, mutes).
struct Ramp {
	double v = 1.0;
	double process(bool on, double fs, double seconds = 0.003) {
		const double step = 1.0 / std::max(1.0, fs * seconds);
		v = on ? std::min(1.0, v + step) : std::max(0.0, v - step);
		return v;
	}
};

// A one-pole smoother in the time domain (2-10 ms for gains and cutoff).
struct Smooth {
	double y = 0.0, c = 0.0, cfs = -1.0, cs = -1.0;
	bool init = false;
	double process(double x, double fs, double seconds = 0.005) {
		if (!init) {
			y = x;
			init = true;
			return y;
		}
		if (fs != cfs || seconds != cs) {
			c = 1.0 - std::exp(-1.0 / (fs * seconds));
			cfs = fs;
			cs = seconds;
		}
		y += c * (x - y);
		return y;
	}
};

}  // namespace submarinicon
