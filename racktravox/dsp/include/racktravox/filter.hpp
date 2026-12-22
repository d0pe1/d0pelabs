// RACKTRAVOX filters: the trapezoidal state-variable section (DESIGN.md §9.2, Simper),
// the ten-band frequency layout (§2) and the synthesis tuning map with its band-edge fades.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cmath>

namespace racktravox {

constexpr int kBands = 10;
constexpr double kPi = 3.14159265358979323846;

// Nominal frequencies, Hz (DESIGN.md §2). Not an equal log spacing: keep the table.
constexpr float kNominal[kBands] = {230, 320, 560, 830, 1200, 1700, 2300, 3200, 4500, 5400};

enum class Type { LP, BP, HP };

// Fixed analysis bank: LP at 1, HP at 10, BP between.
inline Type analysisType(int band) { return band == 0 ? Type::LP : band == kBands - 1 ? Type::HP : Type::BP; }
// Synthesis bank: band 10 is BP in BUZZ and HP in HISS (DESIGN.md §2, footnote; U: BP centre provisional).
inline Type synthesisType(int band, bool hiss) {
	if (band == 0) return Type::LP;
	if (band == kBands - 1) return hiss ? Type::HP : Type::BP;
	return Type::BP;
}

constexpr float kAnalysisQ_BP = 2.5f, kAnalysisQ_LPHP = 0.70710678f;
constexpr float kSynthQbase_BP = 2.5f, kSynthQbase_LPHP = 0.85f;
constexpr float kQmin = 0.5f, kQmax = 18.f;

inline float analysisQ(Type t) { return t == Type::BP ? kAnalysisQ_BP : kAnalysisQ_LPHP; }

// RESONANCE r in [0,1] -> Qbase * (18/Qbase)^r, plus a per-lane offset in octaves; clamped 0.5..18.
inline float synthesisQ(Type t, float r, float offsetOct = 0.f) {
	float qb = t == Type::BP ? kSynthQbase_BP : kSynthQbase_LPHP;
	r = std::min(std::max(r, 0.f), 1.f);
	float q = qb * std::pow(kQmax / qb, r) * std::exp2(offsetOct);
	return std::min(std::max(q, kQmin), kQmax);
}

// BP resonance peak factor for the live synthesis model: min(3, sqrt(Q/Qbase)).
inline float bpPeak(float q) { return std::min(3.f, std::sqrt(q / kSynthQbase_BP)); }

// fTarget = p * 2^(spread*log2(F/p) + s + semis/12)   (DESIGN.md §9.2). Unclamped.
inline float targetHz(float nominal, float shiftOct, float pivot = 1200.f, float spread = 1.f, float semis = 0.f) {
	return pivot * std::exp2(spread * std::log2(nominal / pivot) + shiftOct + semis / 12.f);
}

// Coefficient frequency clamp: [10 Hz, 0.45 Fs].
inline float clampHz(float f, float fs) { return std::min(std::max(f, 10.f), 0.45f * fs); }

// Band-edge treatment from the UNCLAMPED target (§9.2). Returns the weight of the filter
// output; 1 - weight goes to the dry input (only LP near Nyquist, only HP near 10 Hz).
struct EdgeMix { float wet, dry; };
inline EdgeMix edgeMix(Type t, float target, float fs) {
	auto ramp = [](float x, float a, float b) { return std::min(std::max((x - a) / (b - a), 0.f), 1.f); };
	float hi = ramp(target, 0.40f * fs, 0.45f * fs);  // 0 below 0.40 Fs, 1 at/above 0.45 Fs
	float lo = 1.f - ramp(target, 10.f, 20.f);        // 1 at/below 10 Hz, 0 at/above 20 Hz
	switch (t) {
	case Type::LP: return {(1.f - hi) * (1.f - lo), hi * (1.f - lo)};  // above: blend toward dry; below: fade away
	case Type::HP: return {(1.f - hi) * (1.f - lo), lo * (1.f - hi)};  // below: pass dry (low cut at ~0 Hz); above: fade
	default: return {(1.f - hi) * (1.f - lo), 0.f};                      // BP fades away at both edges
	}
}

// Two-state trapezoidal SVF. BP output is unity at centre (k*v1).
template <typename T>
struct Svf {
	T s1 = 0, s2 = 0;
	T g = 0, k = 1, a = 1, b = 0, c = 0;

	void setup(double hz, double q, double fs) {
		g = (T)std::tan(kPi * hz / fs);
		k = (T)(1.0 / q);
		a = (T)1 / ((T)1 + g * (g + k));
		b = g * a;
		c = g * b;
	}
	void reset() { s1 = s2 = 0; }

	struct Out { T lp, bp, hp; };
	Out process(T in) {
		T v3 = in - s2;
		T v1 = a * s1 + b * v3;
		T v2 = s2 + b * s1 + c * v3;
		s1 = 2 * v1 - s1;
		s2 = 2 * v2 - s2;
		return {v2, k * v1, in - k * v1 - v2};
	}
	T process(T in, Type t) {
		Out o = process(in);
		return t == Type::LP ? o.lp : t == Type::BP ? o.bp : o.hp;
	}
	bool finite() const { return std::isfinite((double)s1) && std::isfinite((double)s2); }
};

}  // namespace racktravox
