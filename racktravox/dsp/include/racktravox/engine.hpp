// RACKTRAVOX mono core, stage 1 (DESIGN.md §13): fixed analysis -> identity routing ->
// movable synthesis bank -> band VCAs -> sum, with one shared excitation input.
// The full reference instrument (VCO, noise, HISS, CV overrides, EG, VCA) is instrument.hpp.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "analysis.hpp"
#include "synth.hpp"

namespace racktravox {

struct EngineParams {
	bool vocoder = true;            // false: FILTER BANK (levels are static gains)
	float level[kBands] = {.7f, .7f, .7f, .7f, .7f, .7f, .7f, .7f, .7f, .7f};
	float shift = 0.f, shiftCvDepth = 0.4f;
	float lfoRate = 1.f, lfoAmount = 0.f;
	float resonance = 0.f;
	float pivot = 1200.f, spread = 1.f;
	float semis[kBands] = {};
	AnalysisParams analysis;
};

struct EngineIn {
	float program = 0.f;   // normalized
	float carrier = 0.f;   // normalized excitation, same for every band
	float shiftVolts = 0.f;
	float lfoRateVolts = 0.f;
	bool hold = false;
};

class Engine {
public:
	Analyzer analyzer;
	SynthBank synth;
	float gain[kBands] = {};
	float stem[kBands] = {};

	void setSampleRate(float fs) {
		analyzer.setSampleRate(fs);
		synth.setSampleRate(fs);
		setParams(p_);
		reset();
	}
	void setParams(const EngineParams& p) {
		p_ = p;
		analyzer.setParams(p.analysis);
		SynthParams s;
		s.shift = p.shift; s.shiftCvDepth = p.shiftCvDepth;
		s.lfoRate = p.lfoRate; s.lfoAmount = p.lfoAmount;
		s.resonance = p.resonance; s.pivot = p.pivot; s.spread = p.spread;
		for (int i = 0; i < kBands; i++) s.semis[i] = p.semis[i];
		synth.setParams(s);
	}
	void reset() { analyzer.reset(); synth.reset(); }

	float process(const EngineIn& in) {
		analyzer.process(in.program, in.hold);
		float x[kBands], y[kBands];
		for (float& v : x) v = in.carrier;
		synth.process(x, in.shiftVolts, in.lfoRateVolts, y);
		float sum = 0.f;
		for (int i = 0; i < kBands; i++) {
			float ctrl = p_.vocoder ? analyzer.env[i] : 1.f;
			gain[i] = p_.level[i] * std::min(std::max(ctrl, 0.f), 1.f);
			stem[i] = y[i] * gain[i];
			sum += stem[i];
		}
		return sum;
	}

private:
	EngineParams p_;
};

}  // namespace racktravox
