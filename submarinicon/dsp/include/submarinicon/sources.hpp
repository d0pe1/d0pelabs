// SUBMARINICON sources: the divided group oscillator (parent + two integer
// children, three wave positions, first-sub PWM), per-tone VA oscillators and
// the study's procedural wavetable bank (DESIGN.md §1.1, §7, §7.1, §7.2).
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Waves are +-1. Phases are double and wrap by subtracting floor; a child
// integrates the parent's increment divided by its denominator, so a live
// denominator change keeps the child's phase (§7.1).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include <fdam/wavetable.hpp>

namespace submarinicon {

// 2-sample polyBLEP for a downward jump of 2 at phase 0 (t: phase, dt: |inc|).
inline double polyBlep(double t, double dt) {
	if (dt <= 0.0) return 0.0;
	if (t < dt) {
		const double x = t / dt;
		return x + x - x * x - 1.0;
	}
	if (t > 1.0 - dt) {
		const double x = (t - 1.0) / dt;
		return x * x + x + x + 1.0;
	}
	return 0.0;
}

// A rising saw 2p - 1 with its wrap corrected.
inline double sawAt(double p, double dt) { return 2.0 * p - 1.0 - polyBlep(p, dt); }
// A pulse high below `duty`, both edges corrected.
inline double pulseAt(double p, double dt, double duty) {
	duty = std::clamp(duty, 0.01, 0.99);
	double y = p < duty ? 1.0 : -1.0;
	y += polyBlep(p, dt);
	double t = p - duty;
	if (t < 0.0) t += 1.0;
	y -= polyBlep(t, dt);
	return y;
}

enum class Wave : int { Square = 0, Middle, Saw };  // the group's WAVE switch: up, middle, down

struct GroupWaves {
	double parent = 0.0, sub[2] = {0.0, 0.0};
	double duty = 0.5;
};

// One group: parent phase and two children. process() evaluates at the
// current phases, then advances (the kit's convention).
struct GroupOsc {
	double phase = 0.0;
	double child[2] = {0.0, 0.0};

	// `inc`: parent cycles per sample; `pwmPatched` / `pwmV`: the PWM jack.
	GroupWaves process(double inc, const int den[2], Wave w, bool pwmPatched, double pwmV) {
		GroupWaves o;
		if (!std::isfinite(inc) || inc < 0.0) inc = 0.0;
		const double dtP = std::min(inc, 0.5);
		double dtC[2];
		for (int k = 0; k < 2; ++k) dtC[k] = dtP / double(std::clamp(den[k], 1, 16));
		// Children first: the middle position's first-sub saw sets the parent's duty.
		for (int k = 0; k < 2; ++k) {
			const double c = child[k];
			if (w == Wave::Square) {
				const double d = pwmPatched ? std::clamp(0.5 + 0.098 * pwmV, 0.01, 0.99) : 0.5;
				o.sub[k] = pulseAt(c, dtC[k], d);
			} else {
				o.sub[k] = sawAt(c, dtC[k]);
			}
		}
		switch (w) {
			case Wave::Square:
				o.duty = pwmPatched ? std::clamp(0.5 + 0.098 * pwmV, 0.01, 0.99) : 0.5;
				o.parent = pulseAt(phase, dtP, o.duty);
				break;
			case Wave::Middle:
				// A PWM cable replaces the first-sub normal, even at 0 V.
				o.duty = pwmPatched ? std::clamp(0.5 + 0.098 * pwmV, 0.01, 0.99)
				                    : std::clamp(0.5 + 0.39 * o.sub[0], 0.01, 0.99);
				o.parent = pulseAt(phase, dtP, o.duty);
				break;
			case Wave::Saw: o.parent = sawAt(phase, dtP); break;
		}
		phase += dtP;
		phase -= std::floor(phase);
		for (int k = 0; k < 2; ++k) {
			child[k] += dtC[k];
			child[k] -= std::floor(child[k]);
		}
		return o;
	}
};

// ---- Wavetable: six procedural spectra, 2048 samples, 8 mip levels ----
constexpr int kTableSize = 2048;
constexpr int kFrames = 6;
constexpr int kLevels = 8;

// The study's bank (engine.js bank()): saw-like, hollow, brass, organ,
// metallic and glass. Level l holds the harmonics h with (1 << l) <= 128 / h.
struct WaveBank {
	std::vector<float> data;  // (kTableSize + 1) * kFrames * kLevels, guard sample at the end
	WaveBank() : data(size_t(kTableSize + 1) * kFrames * kLevels, 0.f) {
		std::vector<double> sn(kTableSize);
		const double tau = 6.283185307179586;
		for (int i = 0; i < kTableSize; ++i) sn[size_t(i)] = std::sin(tau * i / kTableSize);
		std::vector<double> acc(size_t(kTableSize + 1));
		for (int f = 0; f < kFrames; ++f) {
			double norm = 0.0;
			std::vector<std::vector<double>> lev(kLevels, std::vector<double>(size_t(kTableSize + 1), 0.0));
			for (int h = 1; h <= 128; ++h) {
				double a = 0.0;
				switch (f) {
					case 0: a = 1.0 / h; break;
					case 1: a = ((h % 2) ? 1.0 : 0.04) / std::pow(double(h), 0.93); break;
					case 2: a = (h == 1 ? 0.7 : 0.0) + std::exp(-double((h - 4) * (h - 4)) / 7.0) * 0.78 + 0.22 / h; break;
					case 3: a = h == 1 ? 1.0 : h == 2 ? 0.75 : h == 4 ? 0.54 : h == 8 ? 0.29 : 0.043 / h; break;
					case 4: a = h == 1 ? 0.89 : (h == 3 || h == 7 || h == 11 || h == 16 || h == 19 || h == 23) ? 0.55 : 0.0; break;
					case 5: a = h == 1 ? 0.83 : (h == 2 || h == 5 || h == 9 || h == 14 || h == 21 || h == 30) ? 0.49 : 0.0; break;
				}
				norm += a * a;
				if (a == 0.0) continue;
				for (int l = 0; (1 << l) <= 128 / h && l < kLevels; ++l)
					for (int i = 0; i <= kTableSize; ++i) lev[size_t(l)][size_t(i)] += a * sn[size_t((i * h) & (kTableSize - 1))];
			}
			const double g = 0.78 / std::sqrt(norm);
			for (int l = 0; l < kLevels; ++l)
				for (int i = 0; i <= kTableSize; ++i) data[index(l, f) + size_t(i)] = float(g * lev[size_t(l)][size_t(i)]);
		}
	}
	static size_t index(int level, int frame) { return size_t(level * kFrames + frame) * size_t(kTableSize + 1); }
	float read(int level, int frame, int i, float w) const {
		const float* p = data.data() + index(level, frame) + size_t(i);
		return p[0] + (p[1] - p[0]) * w;
	}
	// `frame01`: 0..1 across the six frames; `dHost`: f / host Fs (the band
	// edge stays at the host rate even when rendering oversampled).
	// The mip level for f / host Fs: integer part and blend.
	static void level(double dHost, int& L, float& lw) {
		double lvl = std::log2(128.0 * std::max(dHost, 1e-9) / 0.44) + 1.0;
		lvl = std::clamp(lvl, 0.0, double(kLevels) - 1.0001);
		L = int(lvl);
		lw = float(lvl - L);
	}
	float sample(double phase, double dHost, double frame01) const {
		int L;
		float lw;
		level(dHost, L, lw);
		return sampleAt(phase, L, lw, frame01);
	}
	float sampleAt(double phase, int L, float lw, double frame01) const {
		const double z = std::clamp(frame01, 0.0, 0.99999) * (kFrames - 1);
		const int F = int(z);
		const float m = float(z - F);
		const double t = phase * kTableSize;
		int i = int(t);
		if (i >= kTableSize) i = kTableSize - 1;
		const float w = float(t - i);
		const float u = read(L, F, i, w), v = read(L, F + 1, i, w);
		const float r = read(L + 1, F, i, w), s = read(L + 1, F + 1, i, w);
		return (1.f - lw) * (u + (v - u) * m) + lw * (r + (s - r) * m);
	}
};

inline const WaveBank& studyBank() {
	static const WaveBank b;
	return b;
}

// Append-only: these values are in saved patches.
enum class Engine : int { Divide = 0, Sine, Triangle, SawVa, PulseVa, Table, External, Off, Pm, Modal };
constexpr int kEngines = 10;
inline const char* engineName(int e) {
	static const char* n[kEngines] = {"Divide", "Sine", "Triangle", "Saw", "Pulse", "Wavetable", "External", "Off", "PM", "Modal"};
	return n[std::clamp(e, 0, kEngines - 1)];
}
// Oscillator equivalents per rendered copy for the capacity budget (§11.2).
inline int engineWeight(Engine e) {
	switch (e) {
		case Engine::Pm: return 2;
		case Engine::Modal: return 4;
		case Engine::External: case Engine::Off: case Engine::Divide: return 0;
		default: return 1;
	}
}

// A 4096-point sine with linear interpolation (PM runs two per copy).
inline double fastSin(double phase) {
	static const std::vector<float> t = [] {
		std::vector<float> v(4097);
		for (int i = 0; i <= 4096; ++i) v[size_t(i)] = float(std::sin(6.283185307179586 * i / 4096.0));
		return v;
	}();
	phase -= std::floor(phase);
	const double x = phase * 4096.0;
	const int i = int(x);
	const double f = x - i;
	return double(t[size_t(i)]) + (double(t[size_t(i) + 1]) - double(t[size_t(i)])) * f;
}

// PM (§7.4): ratio 1/8..16 from a 0..1 knob, index 0..8 radians.
inline double pmRatio(float knob) { return 0.125 * std::pow(128.0, double(std::clamp(knob, 0.f, 1.f))); }

// One modal tone: eight two-pole resonators struck by a short noise burst
// (§7.4). `material` 0 (string: harmonic) .. 1 (bar: inharmonic), `strike`
// 0..1 the striking position, `damping` 0..1 how much faster the upper modes
// die. Partials at or above 0.42 of the rate are left out.
struct ModalTone {
	static constexpr int kModes = 8;
	float a1[kModes] = {}, a2[kModes] = {}, g[kModes] = {};
	float y1[kModes] = {}, y2[kModes] = {};
	int modes = 0;
	int burst = 0;
	uint32_t rng = 0x1234567u;
	void setup(double f0, double rate, double t60, float material, float strike, float damping) {
		static const double bar[kModes] = {1.0, 2.756, 5.404, 8.933, 13.34, 18.64, 24.81, 31.87};
		const double m = std::clamp(double(material), 0.0, 1.0);
		const double x = 0.05 + 0.45 * std::clamp(double(strike), 0.0, 1.0);
		const double dmp = std::clamp(double(damping), 0.0, 1.0);
		modes = 0;
		for (int k = 0; k < kModes; ++k) {
			const double ratio = (1.0 - m) * (k + 1) + m * bar[k];
			const double f = f0 * ratio;
			if (!(f > 0.0) || f >= 0.42 * rate) break;
			const double T = std::max(0.005, t60 * std::pow(double(k + 1), -1.5 * dmp));
			const double r = std::exp(-6.907755278982137 / (rate * T));
			const double w = 6.283185307179586 * f / rate;
			a1[k] = float(2.0 * r * std::cos(w));
			a2[k] = float(-r * r);
			g[k] = float((1.0 - r) * std::fabs(std::sin(3.141592653589793 * (k + 1) * x)) / std::sqrt(double(k + 1)));
			modes = k + 1;
		}
	}
	void strike(double rate) { burst = std::max(1, int(0.002 * rate)); }
	double next() {
		double x = 0.0;
		if (burst > 0) {
			--burst;
			rng = rng * 1664525u + 1013904223u;
			x = double(rng >> 8) / 8388608.0 - 1.0;
		}
		double y = 0.0;
		for (int k = 0; k < modes; ++k) {
			const float v = a1[k] * y1[k] + a2[k] * y2[k] + g[k] * float(x) * 8.f;
			y2[k] = y1[k];
			y1[k] = v;
			y += v;
		}
		if (!std::isfinite(y)) {
			for (int k = 0; k < kModes; ++k) y1[k] = y2[k] = 0.f;
			return 0.0;
		}
		return y;
	}
	void clear() {
		for (int k = 0; k < kModes; ++k) y1[k] = y2[k] = 0.f;
		burst = 0;
	}
};

// A user wavetable (FDAM's bank: 2048 samples, up to 64 frames, 10 mip
// levels with harmonics up to 512 >> L).
inline float userTableSample(const fdam::WavetableBank& b, double phase, double dHost, double frame01) {
	double lvl = std::log2(512.0 * std::max(dHost, 1e-9) / 0.44);
	lvl = std::clamp(lvl, 0.0, double(fdam::WavetableBank::kLevels) - 1.0001);
	const int L = int(lvl);
	const float lw = float(lvl - L);
	const int nf = std::max(1, b.frames());
	const double z = std::clamp(frame01, 0.0, 1.0) * (nf - 1);
	const int F = std::min(int(z), nf - 1);
	const int F2 = std::min(F + 1, nf - 1);
	const float m = float(z - F);
	const float ph = float(phase);
	const float u = b.sample(F, L, ph), v = b.sample(F2, L, ph);
	const float r = b.sample(F, L + 1, ph), w = b.sample(F2, L + 1, ph);
	return (1.f - lw) * (u + (v - u) * m) + lw * (r + (w - r) * m);
}

// One rendered tone copy: a free phase; the table's mip level is refreshed
// at the control rate by the owner (setLevel).
struct ToneOsc {
	double phase = 0.0;
	int L = 0;
	float lw = 0.f;
	double dHost = 0.0;
	double mphase = 0.0, prevMod = 0.0;  // PM modulator
	void setLevel(double d) {
		dHost = d;
		WaveBank::level(d, L, lw);
	}
	double next(Engine e, double inc, double frame01, const WaveBank* bank) {
		const double p = phase;
		double y = 0.0;
		switch (e) {
			case Engine::Sine: y = std::sin(6.283185307179586 * p); break;
			case Engine::Triangle: y = 1.0 - 4.0 * std::fabs(p - 0.5); break;
			case Engine::SawVa: y = sawAt(p, inc); break;
			case Engine::PulseVa: y = pulseAt(p, inc, 0.5); break;
			case Engine::Table: y = bank ? bank->sampleAt(p, L, lw, frame01) : 0.0; break;
			default: y = 0.0; break;
		}
		phase += inc;  // inc < 0.5
		if (phase >= 1.0) phase -= 1.0;
		return y;
	}
};

}  // namespace submarinicon
