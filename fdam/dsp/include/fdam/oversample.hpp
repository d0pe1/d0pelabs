// FDAM decimation: half-band FIR stages that bring an oversampled signal back
// to the base rate.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// One stage halves the rate. Kaiser-windowed half-band sinc, 47 taps (beta 8,
// about -80 dB stopband): what folds back onto the audible band is the
// stopband. In a half-band filter every tap at an even distance from the
// centre is zero (except the centre), so a stage costs ~25 multiplies per
// output sample. 4x is two stages (4x -> 2x -> 1x).
#pragma once
#include <cmath>

namespace fdam {

class HalfbandDecimator {
  public:
	static constexpr int kTaps = 47;
	static constexpr int kCenter = kTaps / 2;  // 23, odd: the non-zero taps sit at even indices

	HalfbandDecimator() {
		const double beta = 8.0;
		const double i0b = besselI0(beta);
		double sum = 0;
		for (int n = 0; n < kTaps; n++) {
			const int m = n - kCenter;
			const double sinc = (m == 0) ? 0.5 : std::sin(0.5 * 3.141592653589793 * m) / (3.141592653589793 * m);
			const double r = double(m) / kCenter;
			const double w = besselI0(beta * std::sqrt(std::fmax(0.0, 1.0 - r * r))) / i0b;
			h[n] = float(sinc * w);
			sum += h[n];
		}
		for (float& v : h) v = float(v / sum);  // unity DC gain
		for (float& v : buf) v = 0.f;
	}

	// Two input samples (oldest first) -> one output sample.
	float process(float a, float b) {
		push(a);
		push(b);
		const float* x = buf + pos;  // the newest kTaps inputs, contiguous
		float acc = h[kCenter] * x[kCenter];
		for (int n = 0; n < kTaps; n += 2) acc += h[n] * x[n];
		return acc;
	}

	// Group delay in output samples.
	static constexpr float delay() { return float(kCenter) / 2.f; }

  private:
	float h[kTaps];
	float buf[2 * kTaps];  // ring of kTaps, mirrored so a read never wraps
	int pos = 0;

	void push(float v) {
		pos = (pos == 0) ? kTaps - 1 : pos - 1;
		buf[pos] = v;
		buf[pos + kTaps] = v;
	}

	static double besselI0(double x) {
		double sum = 1.0, term = 1.0;
		for (int k = 1; k < 30; k++) {
			term *= (x / (2.0 * k)) * (x / (2.0 * k));
			sum += term;
		}
		return sum;
	}
};

// Brings `factor` (1, 2 or 4) oversampled samples down to one.
struct Decimator {
	int factor = 1;
	float process(const float* x) {
		if (factor == 2) return last.process(x[0], x[1]);
		if (factor == 4) {
			const float y0 = first.process(x[0], x[1]);
			const float y1 = first.process(x[2], x[3]);
			return last.process(y0, y1);
		}
		return x[0];
	}

  private:
	HalfbandDecimator first, last;  // 4x -> 2x, 2x -> 1x
};

}  // namespace fdam
