// FDAM building blocks: noise, the decay envelope, the filters, ABUSE.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cmath>
#include <cstdint>

namespace fdam {

constexpr float kPi = 3.14159265358979f;

struct Noise {
	uint32_t s = 0x9e3779b9u;
	float next() {
		s ^= s << 13;
		s ^= s >> 17;
		s ^= s << 5;
		return float(int32_t(s)) * (1.f / 2147483648.f);
	}
};

// Decay time for a 0..1 knob position: 10 ms .. 10 s, exponential (the
// published VCF EG range; the VCO and VCA EG ranges are not published, U3).
inline float decaySeconds(float knob) {
	if (knob < 0.f) knob = 0.f;
	if (knob > 1.f) knob = 1.f;
	return 0.01f * std::pow(1000.f, knob);
}

// Shape of the decay. x runs 1 -> 0 over the decay time. curve -1 is a sharp
// exponential-like drop, 0 linear, +1 holds and then collapses late.
inline float decayShape(float x, float curve) {
	if (curve < 0.f) return std::pow(x, 1.f - 6.f * curve);
	if (curve > 0.f) return 1.f - std::pow(1.f - x, 1.f + 6.f * curve);
	return x;
}

// Attack-decay envelope, retriggerable. A trigger starts the attack from the
// current level (no click), up to `peak` (the latched velocity), then decays.
struct DecayEnv {
	float out = 0.f;  // 0 .. 1 (x peak)
	void trigger(float peak) {
		this->peak = peak;
		start = out;
		stage = 1;
		pos = 0.f;
	}
	float process(float dt, float attackS, float decayS, float curve) {
		if (stage == 1) {
			pos += dt / attackS;
			if (pos >= 1.f) {
				stage = 2;
				pos = 0.f;
				out = peak;
			}
			else {
				out = start + (peak - start) * pos;
			}
		}
		if (stage == 2) {
			pos += dt / decayS;
			if (pos >= 1.f) {
				stage = 0;
				out = 0.f;
			}
			else {
				out = peak * decayShape(1.f - pos, curve);
			}
		}
		return out;
	}
	bool active() const { return stage != 0; }

  private:
	int stage = 0;  // 0 idle, 1 attack, 2 decay
	float pos = 0.f, peak = 0.f, start = 0.f;
};

// ABUSE: one sound-destruction stage, placed before or after the filter.
// `amount` 0 leaves the signal untouched for every algorithm; `character`
// 0..1 is each algorithm's second dimension. Runs at the voice's
// (oversampled) rate; a 10 Hz DC blocker follows, since folding and
// rectifying shift the signal's centre.
struct Abuse {
	enum Algo { Fold, Rectify, Decimate, Crush, Comb, Slew, kAlgos };

	float process(float x, int algo, float amount, float character, float sampleRate) {
		const float a = amount < 0.f ? 0.f : (amount > 1.f ? 1.f : amount);
		const float c = character < 0.f ? 0.f : (character > 1.f ? 1.f : character);
		float y = x;
		switch (algo) {
			case Fold: {  // gain into a sine folder; character biases it (asymmetry)
				const float bias = c - 0.5f;
				const float w = std::sin(1.5707963f * (x * (1.f + 7.f * a) + bias)) - std::sin(1.5707963f * bias);
				y = x + std::fmin(1.f, a * 3.f) * (w - x);
				break;
			}
			case Rectify: {  // full-wave around a movable centre (character)
				const float b = c - 0.5f;
				const float w = 2.f * (std::fabs(x + b) - std::fabs(b));
				y = x + std::fmin(1.f, a * 3.f) * (w - x);
				break;
			}
			case Decimate: {  // sample-and-hold down to rate / 512; character adds jitter
				hold += std::exp2(-9.f * a) * (1.f + c * (noise() * 0.9f));
				if (hold >= 1.f) {
					hold -= std::floor(hold);
					held = x;
				}
				y = held;
				break;
			}
			case Crush: {  // 16 -> 2 bits; character offsets the grid (odd/even balance)
				const float q = std::exp2(15.f - 14.f * a);
				y = (std::round(x * q + (c - 0.5f)) - (c - 0.5f)) / q;
				break;
			}
			case Comb: {  // short feedback delay, 0.3..20 ms (character), saturating loop
				const float ms = 0.3f + c * c * 19.7f;
				float d = ms * 0.001f * sampleRate;
				if (d > float(kBuf - 2)) d = float(kBuf - 2);
				float rp = float(wpos) - d;
				if (rp < 0.f) rp += float(kBuf);
				const int i0 = int(rp);
				const float fr = rp - float(i0);
				const float r = buf[i0 % kBuf] + (buf[(i0 + 1) % kBuf] - buf[i0 % kBuf]) * fr;
				y = x + 0.97f * a * std::tanh(r);
				buf[wpos] = y;
				wpos = (wpos + 1) % kBuf;
				break;
			}
			case Slew: {  // rate limit; character skews rise against fall
				const float m = 4.f * std::exp2(-14.f * a);
				const float up = m * (0.2f + 1.6f * c), down = m * (1.8f - 1.6f * c);
				float dlt = x - slewY;
				if (dlt > up) dlt = up;
				if (dlt < -down) dlt = -down;
				slewY += dlt;
				y = slewY;
				break;
			}
			default:
				break;
		}
		// DC blocker (10 Hz).
		const float R = 1.f - 6.2831853f * 10.f / sampleRate;
		const float out = y - dcX + R * dcY;
		dcX = y;
		dcY = out;
		return out;
	}

  private:
	static constexpr int kBuf = 8192;  // 20 ms at 4 x 96 kHz fits
	float buf[kBuf] = {};
	int wpos = 0;
	float hold = 0.f, held = 0.f, slewY = 0.f, dcX = 0.f, dcY = 0.f;
	uint32_t rng = 0x68e31da4u;
	float noise() {
		rng ^= rng << 13;
		rng ^= rng >> 17;
		rng ^= rng << 5;
		return float(int32_t(rng)) * (1.f / 2147483648.f);
	}
};

// tanh within 0.2 % for |x| < 3, and saturated beyond: cheap enough to run
// in every filter stage at the oversampled rate.
inline float fastTanh(float x) {
	if (x > 3.f) return 1.f;
	if (x < -3.f) return -1.f;
	const float x2 = x * x;
	return x * (27.f + x2) / (27.f + 9.f * x2);
}

enum FilterMode { LowPass, BandPass, HighPass };

// 4-pole transistor ladder, trapezoidal (TPT) one-poles with the feedback loop
// solved implicitly; tanh on the loop input. `k` 0..4.2, past 4 it
// self-oscillates. Taps give LP (the last stage), BP (LP2 x HP2) and HP
// ((1 - LP1)^4). `sat` 0 is the clean 2.0.0 ladder, bit for bit; above 0 every
// stage saturates (the ladder thickens as it is driven) and part of the
// resonance makeup goes, so resonance thins the bass as on the hardware.
struct Ladder {
	float s[4] = {0.f, 0.f, 0.f, 0.f};
	float lp = 0.f, bp = 0.f, hp = 0.f;
	void process(float x, float cutoffHz, float k, float sampleRate, float sat = 0.f) {
		float fc = cutoffHz;
		const float fmax = 0.45f * sampleRate;
		if (fc < 10.f) fc = 10.f;
		if (fc > fmax) fc = fmax;
		const float g = std::tan(kPi * fc / sampleRate);
		const float G = g / (1.f + g), beta = 1.f / (1.f + g);
		const float G2 = G * G, G3 = G2 * G, G4 = G3 * G;
		const float S = G3 * beta * s[0] + G2 * beta * s[1] + G * beta * s[2] + beta * s[3];
		// Resonance makeup: full when clean (DC gain stays 1), half with `sat`.
		const float makeup = sat > 0.f ? 1.f - 0.5f * (sat > 1.f ? 1.f : sat) : 1.f;
		float u = (x * (1.f + k * makeup) - k * S) / (1.f + k * G4);
		u = sat > 0.f ? fastTanh(u) : std::tanh(u);
		float y[4];
		float in = u;
		if (sat > 0.f) {
			// Each stage's input through the transistor pair's tanh, driven
			// harder the more worn the unit.
			const float d = 1.f + 0.4f * sat, id = 1.f / d;
			for (int i = 0; i < 4; i++) {
				float v = (fastTanh(d * in) * id - s[i]) * G;
				y[i] = v + s[i];
				s[i] = y[i] + v;
				in = y[i];
			}
		}
		else {
			for (int i = 0; i < 4; i++) {
				float v = (in - s[i]) * G;
				y[i] = v + s[i];
				s[i] = y[i] + v;
				in = y[i];
			}
		}
		lp = y[3];
		bp = 4.f * (y[1] - 2.f * y[2] + y[3]);
		hp = u - 4.f * y[0] + 6.f * y[1] - 4.f * y[2] + y[3];
	}
};

// 2-pole state-variable filter (trapezoidal, Simper's form) with its two
// integrators clipped, which is what makes analog SVFs sing instead of
// ring. `res` 0..1; near the top the damping goes slightly negative and the
// filter self-oscillates, held in level by the clipping.
//   Smooth: soft, roomy integrator limits: a round, open 12 dB sound.
//   Diode:  the band-pass state runs through asymmetric diode clipping at a
//           low level, and the input is driven: resonance screams and
//           tears instead of whistling.
struct Svf {
	float ic1 = 0.f, ic2 = 0.f;
	float lp = 0.f, bp = 0.f, hp = 0.f;
	void process(float x, float cutoffHz, float res, float sampleRate, bool diode) {
		float fc = cutoffHz;
		const float fmax = 0.45f * sampleRate;
		if (fc < 10.f) fc = 10.f;
		if (fc > fmax) fc = fmax;
		const float r = res < 0.f ? 0.f : (res > 1.f ? 1.f : res);
		const float g = std::tan(kPi * fc / sampleRate);
		const float k = diode ? 2.f - 2.25f * r : 2.f - 2.06f * r;
		const float a1 = 1.f / (1.f + g * (g + k)), a2 = g * a1, a3 = g * a2;
		const float v0 = diode ? 0.7f * fastTanh(1.8f * x) : x;
		const float v3 = v0 - ic2;
		const float v1 = a1 * ic1 + a2 * v3;
		const float v2 = ic2 + a2 * ic1 + a3 * v3;
		ic1 = 2.f * v1 - ic1;
		ic2 = 2.f * v2 - ic2;
		if (diode) {
			// Silicon diodes: about 0.6 V one way, a little less the other.
			ic1 = ic1 > 0.f ? 0.6f * fastTanh(ic1 * (1.f / 0.6f)) : 0.5f * fastTanh(ic1 * (1.f / 0.5f));
			ic2 = 1.5f * fastTanh(ic2 * (1.f / 1.5f));
		}
		else {
			ic1 = 1.6f * fastTanh(ic1 * (1.f / 1.6f));
			ic2 = 2.f * fastTanh(ic2 * 0.5f);
		}
		lp = v2;
		bp = v1;
		hp = v0 - k * v1 - v2;
	}
};

// The VCF: one of three models, LP / BP / HP.
struct Filter {
	enum Type { Ladder24, Svf12, Diode12, kTypes };
	Ladder ladder;
	Svf svf;
	// `res` is the RESO knob, 0..1; `sat` the analog character (0 = clean).
	float process(float x, float cutoffHz, float res, float sampleRate, int type, int mode, float sat) {
		if (type == Svf12 || type == Diode12) {
			svf.process(x, cutoffHz, res, sampleRate, type == Diode12);
			return mode == HighPass ? svf.hp : (mode == BandPass ? svf.bp : svf.lp);
		}
		ladder.process(x, cutoffHz, res * 4.2f, sampleRate, sat);
		return mode == HighPass ? ladder.hp : (mode == BandPass ? ladder.bp : ladder.lp);
	}
};

}  // namespace fdam
