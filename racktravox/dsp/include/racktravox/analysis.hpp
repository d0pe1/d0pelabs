// RACKTRAVOX analysis: fixed ten-band filters, envelope followers, HOLD latch and the
// separate wideband program detector with its trigger comparator (DESIGN.md §3.3, §9.3).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "filter.hpp"

namespace racktravox {

// Full-wave rectifier + asymmetric one-pole. Each time is a 63% time constant (seconds).
struct Follower {
	float e = 0.f, up = 1.f, down = 1.f;
	void setTimes(float attack, float release, float fs) {
		up = (float)-std::expm1(-1.0 / (fs * std::max(attack, 1e-6f)));
		down = (float)-std::expm1(-1.0 / (fs * std::max(release, 1e-6f)));
	}
	float process(float x) {
		float u = std::fabs(x);
		e += (u > e ? up : down) * (u - e);
		return e;
	}
};

// Schmitt comparator: high once x >= hi, low again once x < lo.
struct Schmitt {
	bool high = false;
	// Returns true on the rising edge only.
	bool process(float x, float lo, float hi) {
		if (high) {
			if (x < lo) high = false;
			return false;
		}
		if (x >= hi) { high = true; return true; }
		return false;
	}
};

struct AnalysisParams {
	float attack = 0.002f, release = 0.045f;  // per band (§9.3 defaults)
	float sensitivity = 4.f;
	float wideAttack = 0.001f, wideRelease = 0.035f, wideSensitivity = 1.f;
	float trigLow = 0.06f, trigHigh = 0.10f;  // wideband comparator, normalized amplitude
};

class Analyzer {
public:
	// Values published for this sample.
	float live[kBands] = {};   // follower values, clamped 0..1
	float env[kBands] = {};    // what ENV F shows: held frame while HOLD, else live
	float wide = 0.f;          // PROG ENV F, 0..1 (never held)
	bool trigger = false;      // one-sample rising edge of the wideband comparator
	bool holding = false;

	void setSampleRate(float fs) {
		fs_ = fs;
		for (int i = 0; i < kBands; i++) {
			Type t = analysisType(i);
			bank_[i].setup(kNominal[i], analysisQ(t), fs);  // fixed: cached, never moved by SHIFT
		}
		setParams(p_);
		reset();
	}
	void setParams(const AnalysisParams& p) {
		p_ = p;
		for (auto& f : follow_) f.setTimes(p.attack, p.release, fs_);
		wideF_.setTimes(p.wideAttack, p.wideRelease, fs_);
	}
	void reset() {
		for (auto& b : bank_) b.reset();
		for (auto& f : follow_) f.e = 0.f;
		wideF_.e = 0.f;
		comp_ = {};
		for (int i = 0; i < kBands; i++) live[i] = env[i] = held_[i] = 0.f;
		wide = 0.f;
		trigger = false;
		holding = false;
	}

	// A patch saved while holding: restore the latched frame before the first sample (§11.2).
	void restoreHold(const float* frame) {
		for (int i = 0; i < kBands; i++) held_[i] = env[i] = std::min(std::max(frame[i], 0.f), 1.f);
		holding = true;
	}
	float held(int i) const { return held_[i]; }

	// `program` is post-gain, normalized (5 V peak = 1). `hold` is the combined panel/gate level.
	void process(float program, bool hold) {
		for (int i = 0; i < kBands; i++) {
			float y = bank_[i].process(program, analysisType(i));
			live[i] = std::min(std::max(p_.sensitivity * follow_[i].process(y), 0.f), 1.f);
		}
		// HOLD captures this sample's live vector after the follower update (§9.3).
		if (hold && !holding)
			for (int i = 0; i < kBands; i++) held_[i] = live[i];
		holding = hold;
		for (int i = 0; i < kBands; i++) env[i] = holding ? held_[i] : live[i];

		wide = std::min(std::max(p_.wideSensitivity * wideF_.process(program), 0.f), 1.f);
		trigger = comp_.process(wide, p_.trigLow, p_.trigHigh);
	}

private:
	float fs_ = 48000.f;
	AnalysisParams p_;
	Svf<float> bank_[kBands];
	Follower follow_[kBands];
	Follower wideF_;
	Schmitt comp_;
	float held_[kBands] = {};
};

}  // namespace racktravox
