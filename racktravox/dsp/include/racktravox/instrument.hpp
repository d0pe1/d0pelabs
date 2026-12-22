// RACKTRAVOX reference instrument, stage 3 (DESIGN.md §3, §9, §11.1): program gain, VCO + noise
// carrier, fixed analysis with HOLD, routing (identity by default), HISS, band CV overrides,
// movable synthesis bank, band VCAs, decay EG and the final VCA. Volts in, volts out.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "analysis.hpp"
#include "routes.hpp"
#include "source.hpp"
#include "synth.hpp"

namespace racktravox {

struct InstrumentParams {
	float gainDb = 0.f;               // PROGRAM trim, -24..+36 dB
	float vcoHz = 261.6256f;          // knob, 0.1..2000 Hz
	Wave wave = Wave::SAW;
	float pulseWidth = 1.f;           // duty 0.01 + 0.49 * w (1 = 50%)
	float carrierMix = 0.f;           // 0 oscillator side, 1 white noise
	bool vocoder = false;             // Reference 10 starts in FILTER BANK
	float level[kBands] = {.7f, .7f, .7f, .7f, .7f, .7f, .7f, .7f, .7f, .7f};
	SynthParams synth;                // SHIFT, LFO, RESONANCE, spread, tuning, HISS (band 10 type)
	AnalysisParams analysis;
	bool progTrigToEg = false;
	float decay = 0.5f;               // s to -60 dB, 0.001..8
	bool egMode = false;              // false = VCA ON
	float volume = 1.f;
	float sumTrim = 0.35f;
	float hissLow = 0.10f, hissHigh = 0.18f;  // per-lane HISS gate (policy, LEDGER.md)
	bool controlScale10 = false;      // 0-8 V (reference) or 0-10 V for envelopes and gains
	float routeMorph = 0.f;           // 0 = route A, 1 = route B
	uint32_t seed = 8149;
};

struct InstrumentIn {
	float program = 0.f;
	float a = 0.f; bool aConnected = false;
	float voct = 0.f, pwm = 0.f, lfoRate = 0.f, shift = 0.f;
	float trig = 0.f, holdGate = 0.f;
	float vcaCv = 0.f; bool vcaCvConnected = false;
	float bandCv[kBands] = {}; bool bandCvConnected[kBands] = {};
	bool holdButton = false, trigButton = false;
};

struct InstrumentOut {
	float main = 0.f, vco = 0.f, noise = 0.f, lfo = 0.f, eg = 0.f;
	float programOut = 0.f, progEnv = 0.f, progTrig = 0.f;
	float env[kBands] = {};
};

class Instrument {
public:
	Analyzer analyzer;
	SynthBank synth;
	RoutePair routes;          // call routes.prepare() after editing
	float routed[kBands] = {};
	float gain[kBands] = {};   // GAIN POLY: final band gains
	float stem[kBands] = {};   // STEM POLY: after each band VCA
	float sum = 0.f;
	bool gateOpen[kBands] = {};

	void setSampleRate(float fs) {
		fs_ = fs;
		analyzer.setSampleRate(fs);
		synth.setSampleRate(fs);
		setParams(p_);
		reset();
	}
	void setParams(const InstrumentParams& p) {
		p_ = p;
		analyzer.setParams(p.analysis);
		synth.setParams(p.synth);
	}
	const InstrumentParams& params() const { return p_; }
	void reset() {
		analyzer.reset();
		synth.reset();
		vco_.reset();
		noise_.seed(p_.seed);
		eg_ = {};
		trigIn_ = {}; holdIn_ = {};
		trigBtnPrev_ = false; holdPrev_ = false;
		releaseRamp_ = 1.f;
		pulse_ = 0;
		for (int i = 0; i < kBands; i++) { hissGate_[i] = {}; hissGain_[i] = 0.f; gateOpen[i] = false; }
		routes.prepare();
	}

	InstrumentOut process(const InstrumentIn& inRaw) {
		InstrumentIn in = sanitize(inRaw);
		InstrumentOut o;
		const float scale = p_.controlScale10 ? 10.f : 8.f;

		// 1. Program path: post-gain audio feeds PROGRAM OUT, the band analysis and the wideband detector.
		float prog = in.program / 5.f * std::pow(10.f, std::min(std::max(p_.gainDb, -24.f), 36.f) / 20.f);
		o.programOut = 5.f * prog;

		// 2. Sources. VCO OUT always carries a wave (saw when the internal source is OFF).
		Wave outWave = p_.wave == Wave::OFF ? Wave::SAW : p_.wave;
		float osc = vco_.process(std::min(std::max(p_.vcoHz, 0.1f), 2000.f), in.voct, p_.pulseWidth, in.pwm, outWave, fs_);
		float white = noise_.process();
		o.vco = 5.f * osc;
		o.noise = 5.f * white;

		// 3. Analysis, HOLD (panel OR gate high >= 2.5 V, low < 2.0 V).
		holdIn_.process(in.holdGate, 2.0f, 2.5f);
		bool hold = in.holdButton || holdIn_.high;
		if (holdPrev_ && !hold) {  // the audible path blends back from the held frame over 2 ms
			for (int i = 0; i < kBands; i++) released_[i] = analyzer.env[i];
			releaseRamp_ = 0.f;
		}
		holdPrev_ = hold;
		analyzer.process(prog, hold);
		float source[kBands];
		releaseRamp_ = std::min(1.f, releaseRamp_ + 1.f / (0.002f * fs_));
		for (int i = 0; i < kBands; i++) {
			source[i] = releaseRamp_ < 1.f ? released_[i] + releaseRamp_ * (analyzer.env[i] - released_[i]) : analyzer.env[i];
			o.env[i] = scale * analyzer.env[i];  // ENV F: continuous (9/10 too), held under HOLD
		}
		o.progEnv = scale * analyzer.wide;

		// 4. Routing, normals, HISS gate, CV replacement.
		routes.apply(source, std::min(std::max(p_.routeMorph, 0.f), 1.f), routed);
		const bool hiss = p_.synth.hiss;
		const float gateStep = 1.f / (0.0005f * fs_);
		for (int j = 0; j < kBands; j++) {
			float normal = p_.vocoder ? routed[j] : 1.f;   // FILTER BANK disconnects the analysis controls
			bool gated = p_.vocoder && hiss && j >= kBands - 2;
			if (gated) {
				hissGate_[j].process(routed[j], p_.hissLow, p_.hissHigh);
				gateOpen[j] = hissGate_[j].high;
				float target = gateOpen[j] ? 1.f : 0.f;
				hissGain_[j] += std::min(std::max(target - hissGain_[j], -gateStep), gateStep);  // 0.5 ms ramp
				normal = hissGain_[j];
			} else {
				hissGain_[j] = normal;
				gateOpen[j] = false;
			}
			float ctrl = in.bandCvConnected[j] ? in.bandCv[j] / scale : normal;  // a patched 0 V wins
			gain[j] = p_.level[j] * std::min(std::max(ctrl, 0.f), 1.f);
		}

		// EG: one edge per sample from the union of TRIGGER button, TRIG input, program trigger.
		bool trigEdge = trigIn_.process(in.trig, 0.1f, 1.f);
		bool btnEdge = in.trigButton && !trigBtnPrev_;
		trigBtnPrev_ = in.trigButton;
		bool progEdge = analyzer.trigger;
		float eg = eg_.process(trigEdge || btnEdge || (p_.progTrigToEg && progEdge), p_.decay, fs_);
		o.eg = scale * eg;
		if (progEdge) pulse_ = std::max(1, (int)std::lround(0.001f * fs_));
		o.progTrig = pulse_ > 0 ? 10.f : 0.f;
		if (pulse_ > 0) pulse_--;

		// 5. Excitation and synthesis. A replaces the oscillator side only; HISS feeds 9-10 pure noise.
		float oscSide = in.aConnected ? in.a / 5.f : (p_.wave == Wave::OFF ? 0.f : osc);
		float mix = std::min(std::max(p_.carrierMix, 0.f), 1.f);
		float carrier = (1.f - mix) * oscSide + mix * white;
		float excite[kBands], band[kBands];
		for (int j = 0; j < kBands; j++) excite[j] = hiss && j >= kBands - 2 ? white : carrier;
		synth.process(excite, in.shift, in.lfoRate, band);
		o.lfo = 5.f * synth.lfo;

		sum = 0.f;
		for (int j = 0; j < kBands; j++) {
			stem[j] = band[j] * gain[j];
			sum += stem[j];
		}
		float master = p_.volume * (p_.egMode ? eg : 1.f) * (in.vcaCvConnected ? std::min(std::max(in.vcaCv / scale, 0.f), 1.f) : 1.f);
		o.main = 5.f * p_.sumTrim * master * sum;
		if (!std::isfinite(o.main)) o.main = 0.f;
		return o;
	}

private:
	static InstrumentIn sanitize(InstrumentIn in) {
		auto f = [](float& v) { if (!std::isfinite(v)) v = 0.f; };
		f(in.program); f(in.a); f(in.voct); f(in.pwm); f(in.lfoRate); f(in.shift);
		f(in.trig); f(in.holdGate); f(in.vcaCv);
		for (float& v : in.bandCv) f(v);
		return in;
	}

	float fs_ = 48000.f;
	InstrumentParams p_;
	Vco vco_;
	Noise noise_;
	DecayEg eg_;
	GateIn trigIn_, holdIn_;
	Schmitt hissGate_[kBands];
	float hissGain_[kBands] = {};
	float released_[kBands] = {};
	float releaseRamp_ = 1.f;
	bool trigBtnPrev_ = false, holdPrev_ = false;
	int pulse_ = 0;
};

}  // namespace racktravox
