// RACKTRAVOX mono core, stage 1 (DESIGN.md §13): fixed analysis -> identity routing ->
// movable synthesis bank (SHIFT, LFO, RESONANCE, spread) -> band VCAs -> sum.
// The excitation is an input here; VCO, noise, HISS, EG and the final VCA come in stage 3.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "analysis.hpp"

namespace racktravox {

struct EngineParams {
	bool vocoder = true;            // false: FILTER BANK (levels are static gains)
	float level[kBands] = {.7f, .7f, .7f, .7f, .7f, .7f, .7f, .7f, .7f, .7f};
	float shift = 0.f;              // panel, octaves, +-2
	float shiftCvDepth = 0.4f;      // octaves per volt at the SHIFT input
	float lfoRate = 1.f;            // Hz, before 2^RATE CV
	float lfoAmount = 0.f;          // octaves, 0..2
	float resonance = 0.f;          // 0..1
	float pivot = 1200.f, spread = 1.f;
	float semis[kBands] = {};
	AnalysisParams analysis;
};

struct EngineIn {
	float program = 0.f;   // normalized
	float carrier = 0.f;   // normalized excitation, same for every band in stage 1
	float shiftVolts = 0.f;
	float lfoRateVolts = 0.f;
	bool hold = false;
};

class Engine {
public:
	Analyzer analyzer;
	float gain[kBands] = {};    // final band gains (GAIN POLY)
	float stem[kBands] = {};    // post band VCA (STEM POLY)
	float lfo = 0.f;            // triangle, +-1 (LFO OUT / 5 V)
	float shiftOct = 0.f;       // total synthesis shift this sample
	float hz[kBands] = {};      // unclamped synthesis targets this sample (for the panel)

	void setSampleRate(float fs) {
		fs_ = fs;
		analyzer.setSampleRate(fs);
		analyzer.setParams(p_.analysis);
		smoothCoef_ = (float)-std::expm1(-1.0 / (fs * 0.005));  // 5 ms log-frequency smoothing
		reset();
	}
	void setParams(const EngineParams& p) {
		p_ = p;
		analyzer.setParams(p.analysis);
	}
	const EngineParams& params() const { return p_; }
	void reset() {
		analyzer.reset();
		for (auto& b : synth_) b.reset();
		phase_ = 0.75;  // triangle starts at 0 going up
		panelShift_ = p_.shift;
		for (int i = 0; i < kBands; i++) semis_[i] = p_.semis[i];
		lastS_ = 1e9f;
	}

	float process(const EngineIn& in) {
		analyzer.process(in.program, in.hold);

		// LFO: continuous triangle, rate bounded to 0.001..min(2000, Fs/16) Hz.
		float rate = std::min(std::max(p_.lfoRate * std::exp2(in.lfoRateVolts), 0.001f), std::min(2000.f, fs_ / 16.f));
		phase_ += rate / fs_;
		phase_ -= std::floor(phase_);
		lfo = (float)(4.0 * std::fabs(phase_ - 0.5) - 1.0);

		// Manual offsets glide in log frequency over 5 ms; CV and LFO act every sample.
		panelShift_ += smoothCoef_ * (p_.shift - panelShift_);
		bool semisMoving = false;
		for (int i = 0; i < kBands; i++) {
			float d = p_.semis[i] - semis_[i];
			if (std::fabs(d) > 1e-6f) { semis_[i] += smoothCoef_ * d; semisMoving = true; }
			else semis_[i] = p_.semis[i];
		}
		shiftOct = panelShift_ + p_.shiftCvDepth * in.shiftVolts + p_.lfoAmount * lfo;

		// Recompute synthesis coefficients only when something moved (cached otherwise).
		if (shiftOct != lastS_ || semisMoving || p_.resonance != lastR_ || p_.spread != lastSpread_ || p_.pivot != lastPivot_) {
			for (int i = 0; i < kBands; i++) {
				Type t = synthesisType(i, false);
				hz[i] = targetHz(kNominal[i], shiftOct, p_.pivot, p_.spread, semis_[i]);
				float q = synthesisQ(t, p_.resonance);
				synth_[i].setup(clampHz(hz[i], fs_), q, fs_);
				peak_[i] = t == Type::BP ? bpPeak(q) : 1.f;
				edge_[i] = edgeMix(t, hz[i], fs_);
			}
			lastS_ = shiftOct; lastR_ = p_.resonance; lastSpread_ = p_.spread; lastPivot_ = p_.pivot;
		}

		float sum = 0.f;
		for (int i = 0; i < kBands; i++) {
			Type t = synthesisType(i, false);
			float ctrl = p_.vocoder ? analyzer.env[i] : 1.f;
			gain[i] = p_.level[i] * std::min(std::max(ctrl, 0.f), 1.f);
			float y = synth_[i].process(in.carrier, t);
			float band = edge_[i].wet * peak_[i] * y + edge_[i].dry * in.carrier;
			if (!synth_[i].finite() || !std::isfinite(band)) {  // a failed lane never poisons the bus
				synth_[i].reset();
				band = 0.f;
			}
			stem[i] = band * gain[i];
			sum += stem[i];
		}
		return sum;
	}

private:
	float fs_ = 48000.f;
	EngineParams p_;
	Svf<float> synth_[kBands];
	float peak_[kBands] = {};
	EdgeMix edge_[kBands] = {};
	double phase_ = 0.75;
	float smoothCoef_ = 0.f, panelShift_ = 0.f;
	float semis_[kBands] = {};
	float lastS_ = 1e9f, lastR_ = -1.f, lastSpread_ = -1.f, lastPivot_ = -1.f;
};

}  // namespace racktravox
