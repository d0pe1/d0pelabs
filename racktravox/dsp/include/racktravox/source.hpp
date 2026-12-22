// RACKTRAVOX excitation: band-limited saw/pulse VCO, white noise, decay EG (DESIGN.md §9.1, §9.7).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace racktravox {

enum class Wave { SAW, PULSE, OFF };

// Two-sample polyBLEP residual for a unit step at fractional position t, phase increment dt.
inline float polyBlep(float t, float dt) {
	if (t < dt) { t /= dt; return t + t - t * t - 1.f; }
	if (t > 1.f - dt) { t = (t - 1.f) / dt; return t * t + t + t + 1.f; }
	return 0.f;
}

struct Vco {
	double phase = 0.0;
	float freq = 0.f;
	// hz is the knob frequency (0.1..2000), voct adds 2^V; pw in [0,1] is the PULSE WIDTH knob.
	// Returns saw or pulse in [-1,1]; OFF returns 0 but keeps the phasor running (phase survives).
	float process(float hz, float voct, float pw, float pwmVolts, Wave w, float fs) {
		freq = std::min(hz * std::exp2(voct), 0.45f * fs);
		float dt = freq / fs;
		phase += dt;
		phase -= std::floor(phase);
		float p = (float)phase;
		float saw = 2.f * p - 1.f - polyBlep(p, dt);
		if (w == Wave::SAW) return saw;
		if (w == Wave::OFF) return 0.f;
		float duty = 0.01f + 0.49f * std::min(std::max(pw + pwmVolts / 10.f, 0.f), 1.f);
		float p2 = p + (1.f - duty);
		p2 -= std::floor(p2);
		float saw2 = 2.f * p2 - 1.f - polyBlep(p2, dt);
		// Difference of two zero-mean saws: zero DC for any duty, +-1 at 50%.
		// High (2 - 2d) for the first `duty` of the cycle, low (-2d) for the rest.
		return saw2 - saw;
	}
	void reset() { phase = 0.0; }
};

// Deterministic white noise in [-1,1) (xorshift32); Clean uses the saved seed.
struct Noise {
	uint32_t s = 0x9E3779B9u;
	void seed(uint32_t v) { s = v ? v : 0x9E3779B9u; }
	float process() {
		s ^= s << 13; s ^= s >> 17; s ^= s << 5;
		return (float)(int32_t)s * (1.f / 2147483648.f);
	}
};

// Decay EG: an edge sets 1; multiply by exp(ln(0.001)/(Fs*T)) per sample, so -60 dB after T.
struct DecayEg {
	float v = 0.f;
	float process(bool edge, float decaySec, float fs) {
		if (edge) v = 1.f;
		float out = v;
		v *= (float)std::exp(std::log(0.001) / (fs * std::min(std::max(decaySec, 0.001f), 8.f)));
		if (v < 1e-7f) v = 0.f;  // flush negligible tails
		return out;
	}
};

// Rack-style Schmitt for gate/trigger inputs in volts.
struct GateIn {
	bool high = false;
	// Returns the rising edge; `high` holds the level.
	bool process(float v, float lo, float hi) {
		if (high) { if (v < lo) high = false; return false; }
		if (v >= hi) { high = true; return true; }
		return false;
	}
};

}  // namespace racktravox
