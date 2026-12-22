// SUBMARINICON dub return: a bounded stereo delay with tape-style time
// changes, high-pass then low-pass in the loop, crossfeed, soft clip and an
// O(1) clear (DESIGN.md §8.3).
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Memory is reserved by setSampleRate(), never inside process().
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

#include <submarinicon/mixer.hpp>

namespace submarinicon {

constexpr double kMaxDelaySeconds = 3.0;

// Delay time from the TIME setting: `sixteenths` 1..8 of the quarter, or
// free milliseconds; clamped to 5 ms .. 3 s.
inline double delaySeconds(bool sync, int sixteenths, double quarterS, double freeMs) {
	double s = sync ? 0.25 * std::clamp(sixteenths, 1, 8) * quarterS : 0.001 * freeMs;
	if (!std::isfinite(s) || s <= 0.0) s = 0.25;
	return std::clamp(s, 0.005, kMaxDelaySeconds);
}

struct DubParams {
	double seconds = 0.310345;  // 3/16 at 145
	double feedback = 0.64;     // 0..0.88
	double cross = 1.0;         // 0 same side .. 1 ping-pong
	double hpHz = 205.0, lpHz = 3900.0;
	double sendL = 1.48, sendR = 0.45;  // the study's alternating write weights
};

struct DubDelay {
	std::vector<float> bl, br;
	size_t size = 0, idx = 0;
	size_t valid = 0;            // samples written since the last clear
	double fs = 48000.0;
	double dt = 0.0;             // the read head (samples), slewed toward the target
	double hpL = 0.0, hpR = 0.0, lpL = 0.0, lpR = 0.0;
	double fade = 1.0;           // wet fade-in after a clear
	double ah = 0.0, al = 0.0, cHp = -1.0, cLp = -1.0, cFs = -1.0;  // cached loop coefficients
	bool primed = false;

	void setSampleRate(double sr) {
		fs = sr > 0.0 ? sr : 48000.0;
		size = size_t(std::ceil(kMaxDelaySeconds * fs)) + 4;
		bl.assign(size, 0.f);
		br.assign(size, 0.f);
		idx = 0;
		valid = 0;
		primed = false;
		hpL = hpR = lpL = lpR = 0.0;
	}
	// Logical clear: history beyond `valid` reads as silence; filters reset;
	// the wet output fades back in over 5 ms.
	void clear() {
		valid = 0;
		hpL = hpR = lpL = lpR = 0.0;
		fade = 0.0;
	}

	double tap(const std::vector<float>& b, double back) const {
		if (back >= double(valid)) return 0.0;
		double p = double(idx) - back;
		while (p < 0.0) p += double(size);
		const size_t j = size_t(p);
		const double m = p - double(j);
		const size_t u = j + 1 < size ? j + 1 : 0;
		return double(b[j]) + (double(b[u]) - double(b[j])) * m;  // u is newer than j
	}

	// One sample. `inL/inR`: the send (stab x send gate). Writes the loop and
	// returns the filtered wet pair `w` (before the RETURN level).
	void process(double inL, double inR, const DubParams& p, double& wL, double& wR) {
		if (size == 0) {
			wL = wR = 0.0;
			return;
		}
		const double target = std::clamp(p.seconds * fs, 1.0, double(size - 3));
		if (!primed) {
			dt = target;
			primed = true;
		}
		dt += (target - dt) * 0.00032 * (48000.0 / fs);  // tape: pitch moves with the head
		const double x = tap(bl, dt), y = tap(br, dt);
		if (p.hpHz != cHp || p.lpHz != cLp || fs != cFs) {
			ah = 1.0 - std::exp(-6.283185307179586 * std::clamp(p.hpHz, 20.0, 2000.0) / fs);
			al = 1.0 - std::exp(-6.283185307179586 * std::clamp(p.lpHz, std::max(p.hpHz, 200.0), 0.45 * fs) / fs);
			cHp = p.hpHz;
			cLp = p.lpHz;
			cFs = fs;
		}
		hpL += ah * (x - hpL);
		hpR += ah * (y - hpR);
		lpL += al * ((x - hpL) - lpL);
		lpR += al * ((y - hpR) - lpR);
		if (!std::isfinite(lpL) || !std::isfinite(lpR) || !std::isfinite(hpL) || !std::isfinite(hpR)) {
			hpL = hpR = lpL = lpR = 0.0;
		}
		const double m = std::clamp(p.cross, 0.0, 1.0);
		const double fb = std::clamp(p.feedback, 0.0, 0.88);
		const double cL = (1.0 - m) * lpL + m * lpR;
		const double cR = (1.0 - m) * lpR + m * lpL;
		bl[idx] = float(sat(p.sendL * inL + fb * cL));
		br[idx] = float(sat(p.sendR * inR + fb * cR));
		if (++idx >= size) idx = 0;
		if (valid < size) ++valid;
		fade = std::min(1.0, fade + 1.0 / (0.005 * fs));
		wL = fade * lpL;
		wR = fade * lpR;
	}
};

}  // namespace submarinicon
