// MINOTAUR decimation and small shared DSP helpers. The half-band decimator is FDAM's
// (d0pe1/fdam, dsp/include/fdam/oversample.hpp, GPL-3.0-or-later, same author), unchanged.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// One stage halves the rate: Kaiser-windowed half-band sinc, 47 taps (beta 8, about -80 dB
// stopband), ~25 multiplies per output sample. 4x is two stages.
#pragma once
#include <cmath>
#include <cstdint>

namespace minotaur {

constexpr float kPi = 3.14159265358979f;
constexpr float kTwoPi = 6.28318530717959f;

// tanh within 0.2 % for |x| < 3, saturated beyond.
inline float fastTanh(float x) {
	if (x > 3.f) return 1.f;
	if (x < -3.f) return -1.f;
	const float x2 = x * x;
	return x * (27.f + x2) / (27.f + 9.f * x2);
}

// Audio-rate noise; a voice's own generator, independent of the sequencer's streams.
struct WhiteNoise {
	uint32_t s = 0x9e3779b9u;
	float next() {
		s ^= s << 13;
		s ^= s >> 17;
		s ^= s << 5;
		return float(int32_t(s)) * (1.f / 2147483648.f);
	}
};

class HalfbandDecimator {
public:
	static constexpr int kTaps = 47;
	static constexpr int kCenter = kTaps / 2;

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
		for (float& v : h) v = float(v / sum);
		for (float& v : buf) v = 0.f;
	}
	float process(float a, float b) {
		push(a);
		push(b);
		const float* x = buf + pos;
		float acc = h[kCenter] * x[kCenter];
		for (int n = 0; n < kTaps; n += 2) acc += h[n] * x[n];
		return acc;
	}

private:
	float h[kTaps];
	float buf[2 * kTaps];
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

// `factor` (1, 2 or 4) oversampled samples down to one.
struct Decimator {
	int factor = 1;
	float process(const float* x) {
		if (factor == 2) return last.process(x[0], x[1]);
		if (factor == 4) return last.process(first.process(x[0], x[1]), first.process(x[2], x[3]));
		return x[0];
	}

private:
	HalfbandDecimator first, last;
};

// One-pole DC blocker at `hz`.
struct DcBlock {
	float x1 = 0.f, y1 = 0.f;
	float process(float x, float hz, float sampleRate) {
		const float R = 1.f - kTwoPi * hz / sampleRate;
		const float y = x - x1 + R * y1;
		x1 = x;
		y1 = y;
		return y;
	}
};

} // namespace minotaur
