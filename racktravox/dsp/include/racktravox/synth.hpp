// RACKTRAVOX synthesis bank: ten movable filters with SHIFT (panel glide, CV, triangle LFO),
// RESONANCE, spread around a pivot, per-band tuning, band-edge fades and a 3 ms tap crossfade
// when band 10 changes type (BUZZ BP <-> HISS HP). DESIGN.md §9.2.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "filter.hpp"

namespace racktravox {

struct SynthParams {
	float shift = 0.f;          // panel, octaves, +-2
	float shiftCvDepth = 0.4f;  // octaves per volt
	float lfoRate = 1.f;        // Hz, before 2^RATE CV
	float lfoAmount = 0.f;      // octaves, 0..2
	float resonance = 0.f;      // 0..1
	float pivot = 1200.f, spread = 1.f;
	float semis[kBands] = {};
	bool hiss = false;          // band 10 HP instead of BP
};

class SynthBank {
public:
	float lfo = 0.f;        // triangle +-1
	float shiftOct = 0.f;   // total shift this sample
	float hz[kBands] = {};  // unclamped targets

	void setSampleRate(float fs) {
		fs_ = fs;
		smooth_ = (float)-std::expm1(-1.0 / (fs * 0.005));
		tapStep_ = 1.f / (0.003f * fs);
		reset();
	}
	void setParams(const SynthParams& p) { p_ = p; }
	const SynthParams& params() const { return p_; }
	void setSpread(float s) { p_.spread = s; }  // panel + SPREAD CV, per sample
	void restartLfo() { phase_ = 0.75; }
	void reset() {
		for (auto& b : f_) b.reset();
		phase_ = 0.75;
		panel_ = p_.shift;
		for (int i = 0; i < kBands; i++) {
			semis_[i] = p_.semis[i];
			type_[i] = (int)synthesisType(i, p_.hiss);
			for (int k = 0; k < 3; k++) w_[i][k] = type_[i] == k ? 1.f : 0.f;
		}
		dirty_ = true;
	}

	// Filters each band's own excitation once. out[i] is the band signal before its VCA.
	void process(const float excite[kBands], float shiftVolts, float lfoRateVolts, float out[kBands]) {
		float rate = std::min(std::max(p_.lfoRate * std::exp2(lfoRateVolts), 0.001f), std::min(2000.f, fs_ / 16.f));
		phase_ += rate / fs_;
		phase_ -= std::floor(phase_);
		lfo = (float)(4.0 * std::fabs(phase_ - 0.5) - 1.0);

		panel_ += smooth_ * (p_.shift - panel_);
		bool moving = dirty_;
		for (int i = 0; i < kBands; i++) {
			float d = p_.semis[i] - semis_[i];
			if (std::fabs(d) > 1e-6f) { semis_[i] += smooth_ * d; moving = true; }
			else semis_[i] = p_.semis[i];
		}
		shiftOct = panel_ + p_.shiftCvDepth * shiftVolts + p_.lfoAmount * lfo;

		// Tap weights: ramp toward the current type over 3 ms (the three taps share one state).
		for (int i = 0; i < kBands; i++) {
			int t = (int)synthesisType(i, p_.hiss);
			for (int k = 0; k < 3; k++) {
				float d = (k == t ? 1.f : 0.f) - w_[i][k];
				w_[i][k] += std::min(std::max(d, -tapStep_), tapStep_);
			}
			if (t != type_[i]) { type_[i] = t; moving = true; }
		}

		if (moving || shiftOct != lastS_ || p_.resonance != lastR_ || p_.spread != lastSpread_ || p_.pivot != lastPivot_) {
			for (int i = 0; i < kBands; i++) {
				Type t = (Type)type_[i];
				hz[i] = targetHz(kNominal[i], shiftOct, p_.pivot, p_.spread, semis_[i]);
				float q = synthesisQ(t, p_.resonance);
				f_[i].setup(clampHz(hz[i], fs_), q, fs_);
				peakBP_[i] = t == Type::BP ? bpPeak(q) : 1.f;
				for (int k = 0; k < 3; k++) edge_[i][k] = edgeMix((Type)k, hz[i], fs_);
			}
			lastS_ = shiftOct; lastR_ = p_.resonance; lastSpread_ = p_.spread; lastPivot_ = p_.pivot;
			dirty_ = false;
		}

		for (int i = 0; i < kBands; i++) {
			float x = excite[i];
			auto o = f_[i].process(x);
			float tap[3] = {o.lp, o.bp * peakBP_[i], o.hp};
			float y = 0.f;
			for (int k = 0; k < 3; k++)
				if (w_[i][k] > 0.f) y += w_[i][k] * (edge_[i][k].wet * tap[k] + edge_[i][k].dry * x);
			if (!f_[i].finite() || !std::isfinite(y)) {  // a failed lane is cleared and never poisons the bus
				f_[i].reset();
				y = 0.f;
			}
			out[i] = y;
		}
	}

private:
	float fs_ = 48000.f;
	SynthParams p_;
	Svf<float> f_[kBands];
	float peakBP_[kBands] = {};
	EdgeMix edge_[kBands][3] = {};
	float w_[kBands][3] = {};
	int type_[kBands] = {};
	double phase_ = 0.75;
	float smooth_ = 0.f, tapStep_ = 1.f, panel_ = 0.f;
	float semis_[kBands] = {};
	float lastS_ = 1e9f, lastR_ = -1.f, lastSpread_ = -1.f, lastPivot_ = -1.f;
	bool dirty_ = true;
};

}  // namespace racktravox
