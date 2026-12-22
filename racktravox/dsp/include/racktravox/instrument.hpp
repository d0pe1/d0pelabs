// RACKTRAVOX instrument (DESIGN.md §3, §9, §11.1). Stage 3: program gain, VCO + noise carrier,
// fixed analysis with HOLD, routing, HISS, band CV overrides, movable synthesis bank, band VCAs,
// decay EG and final VCA. Stage 4: envelope MEMORY, ROUTE morph, per-lane control delays (TIME)
// with clock sync, per-lane sources (A mix / B / noise), stereo placement, CTRL and EXCITE buses.
// Volts in, volts out.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "analysis.hpp"
#include "delay.hpp"
#include "memory.hpp"
#include "routes.hpp"
#include "source.hpp"
#include "synth.hpp"

namespace racktravox {

struct Lane {
	float delay16 = 0.f;   // sync mode: 0..4 sixteenths
	float delayMs = 0.f;   // free mode: 0..500 ms
	bool lock = false;     // excluded from the TIME macro
	float pan = 0.f;       // -1..1
	float a = 1.f, b = 0.f, n = 0.f;  // excitation weights: A mix, B, white noise (sum <= 1)
};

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
	// Stage 4
	Lane lane[kBands];
	bool timeSync = true;             // sixteenths of the clock (120 BPM before lock) or free ms
	int ppqn = 1;                     // 1, 4 or 24 clock pulses per quarter note
	float time = 1.f;                 // TIME macro: scales unlocked lane delays 0..100%
	float memMix = 0.f;               // live/held -> addressed frame
	float memAddress = 0.f;           // panel, volts 0..10
	bool memScan = false;             // false = stepped
	bool capMask[kBands] = {true, true, true, true, true, true, true, true, true, true};
};

struct InstrumentIn {
	float program = 0.f;
	float a = 0.f; bool aConnected = false;
	float b = 0.f; bool bConnected = false;
	float voct = 0.f, pwm = 0.f, lfoRate = 0.f, shift = 0.f;
	float trig = 0.f, holdGate = 0.f;
	float vcaCv = 0.f; bool vcaCvConnected = false;
	float bandCv[kBands] = {}; bool bandCvConnected[kBands] = {};
	bool holdButton = false, trigButton = false;
	// Stage 4
	float capture = 0.f; bool captureButton = false;
	float address = 0.f, memCv = 0.f, routeCv = 0.f, timeCv = 0.f, spreadCv = 0.f;
	float clock = 0.f, reset = 0.f;
	float ctrlPoly[kMaxLanes] = {}; int ctrlChannels = 0;     // CTRL POLY: band VCA replacement
	float excitePoly[kMaxLanes] = {}; int exciteChannels = 0; // EXCITE POLY: per-lane audio source
	bool rConnected = false;          // R unpatched: L carries the half-sum of both buses
};

struct InstrumentOut {
	float main = 0.f, right = 0.f, vco = 0.f, noise = 0.f, lfo = 0.f, eg = 0.f;
	float programOut = 0.f, progEnv = 0.f, progTrig = 0.f;
	float env[kBands] = {};
};

class Instrument {
public:
	Analyzer analyzer;
	SynthBank synth;
	RoutePair routes;          // call routes.prepare() after editing
	Memory memory;             // plain data, persisted by the adapter
	ClockTracker clock;
	float source[kBands] = {}; // after HOLD and MEMORY
	float routed[kBands] = {};
	float timed[kBands] = {};  // after the control delays
	float gain[kBands] = {};   // GAIN POLY: final band gains
	float stem[kBands] = {};   // STEM POLY: after each band VCA, before panning
	float sum = 0.f;
	bool gateOpen[kBands] = {};
	int lastCaptureSlot = -1;

	void setSampleRate(float fs) {
		fs_ = fs;
		analyzer.setSampleRate(fs);
		synth.setSampleRate(fs);
		clock.setSampleRate(fs);
		for (auto& d : delay_) d.setSampleRate(fs);  // allocation happens here, never in process
		setParams(p_);
		reset();
	}
	void setParams(const InstrumentParams& p) {
		p_ = p;
		for (auto& l : p_.lane) {  // excitation weights: nonnegative, sum <= 1
			l.a = std::max(l.a, 0.f); l.b = std::max(l.b, 0.f); l.n = std::max(l.n, 0.f);
			float s = l.a + l.b + l.n;
			if (s > 1.f) { l.a /= s; l.b /= s; l.n /= s; }
			l.pan = std::min(std::max(l.pan, -1.f), 1.f);
		}
		analyzer.setParams(p_.analysis);
		synth.setParams(p_.synth);
	}
	const InstrumentParams& params() const { return p_; }
	// The slot knob, read every sample so a CAPTURE pressed with the knob lands in the slot shown.
	void setMemAddress(float volts) { p_.memAddress = volts; }
	// Ordinary load / sample-rate change: clears live state. Memory and routes are kept.
	void reset() {
		analyzer.reset();
		synth.reset();
		vco_.reset();
		noise_.seed(p_.seed);
		eg_ = {};
		trigIn_ = {}; holdIn_ = {}; capIn_ = {}; clockIn_ = {}; resetIn_ = {};
		trigBtnPrev_ = false; holdPrev_ = false; capBtnPrev_ = false;
		releaseRamp_ = 1.f;
		pulse_ = 0;
		for (int i = 0; i < kBands; i++) { hissGate_[i] = {}; hissGain_[i] = 0.f; gateOpen[i] = false; }
		for (auto& d : delay_) d.reset();
		clock.reset();
		routes.prepare();
		for (int i = 0; i < kBands; i++) { source[i] = routed[i] = timed[i] = gain[i] = stem[i] = released_[i] = 0.f; }
		sum = 0.f;
		lastCaptureSlot = -1;
	}

	// Restores a saved HOLD latch (call after reset, with HOLD still asserted on the first sample).
	void restoreHold(const float* frame) {
		analyzer.restoreHold(frame);
		holdPrev_ = true;
	}

	InstrumentOut process(const InstrumentIn& inRaw) {
		InstrumentIn in = sanitize(inRaw);
		InstrumentOut o;
		const float scale = p_.controlScale10 ? 10.f : 8.f;
		auto unit = [](float x) { return std::min(std::max(x, 0.f), 1.f); };

		// 1. Inputs. RESET flushes control history and restarts the LFO; it wins over a clock edge.
		if (resetIn_.process(in.reset, 0.1f, 1.f)) {
			for (auto& d : delay_) d.reset();
			synth.restartLfo();
			clock.rearm();
		}
		clock.process(clockIn_.process(in.clock, 0.1f, 1.f), p_.ppqn);
		float prog = in.program / 5.f * std::pow(10.f, std::min(std::max(p_.gainDb, -24.f), 36.f) / 20.f);
		o.programOut = 5.f * prog;

		// 2. Sources. VCO OUT always carries a wave (saw when the internal source is OFF).
		Wave outWave = p_.wave == Wave::OFF ? Wave::SAW : p_.wave;
		float osc = vco_.process(std::min(std::max(p_.vcoHz, 0.1f), 2000.f), in.voct, p_.pulseWidth, in.pwm, outWave, fs_);
		float white = noise_.process();
		o.vco = 5.f * osc;
		o.noise = 5.f * white;

		// Analysis, HOLD (panel OR gate high >= 2.5 V, low < 2.0 V).
		holdIn_.process(in.holdGate, 2.0f, 2.5f);
		bool hold = in.holdButton || holdIn_.high;
		if (holdPrev_ && !hold) {  // the audible path blends back from the held frame over 2 ms
			for (int i = 0; i < kBands; i++) released_[i] = analyzer.env[i];
			releaseRamp_ = 0.f;
		}
		holdPrev_ = hold;
		analyzer.process(prog, hold);
		o.progEnv = scale * analyzer.wide;

		// 3. CAPTURE samples LIVE (even under HOLD) into the addressed slot, before the read,
		// so a simultaneous capture and read sees the new frame. Then MEMORY and ROUTE.
		float addr = std::min(std::max(p_.memAddress + in.address, 0.f), 10.f);
		bool capEdge = capIn_.process(in.capture, 0.1f, 1.f) | (in.captureButton && !capBtnPrev_);
		capBtnPrev_ = in.captureButton;
		if (capEdge) { lastCaptureSlot = Memory::slotAt(addr); memory.capture(lastCaptureSlot, analyzer.live, p_.capMask); }
		float memMix = unit(p_.memMix + in.memCv / 10.f);
		float frame[kBands];
		if (memMix > 0.f) memory.read(addr, p_.memScan, frame);
		releaseRamp_ = std::min(1.f, releaseRamp_ + 1.f / (0.002f * fs_));
		for (int i = 0; i < kBands; i++) {
			float s = releaseRamp_ < 1.f ? released_[i] + releaseRamp_ * (analyzer.env[i] - released_[i]) : analyzer.env[i];
			source[i] = memMix > 0.f ? s + memMix * (frame[i] - s) : s;
			o.env[i] = scale * analyzer.env[i];  // ENV F: continuous (9/10 too), held under HOLD, before memory
		}
		routes.apply(source, unit(p_.routeMorph + in.routeCv / 10.f), routed);

		// 4. Control delays (TIME), HISS gate, mode and replacement controls.
		float time = unit(p_.time + in.timeCv / 10.f);
		const float maxTap = kMaxDelaySec * fs_;
		const bool hiss = p_.synth.hiss;
		const float gateStep = 1.f / (0.0005f * fs_);
		for (int j = 0; j < kBands; j++) {
			const Lane& L = p_.lane[j];
			float base = p_.timeSync ? (float)(std::min(std::max(L.delay16, 0.f), 4.f) * clock.sixteenth())
			                         : std::min(std::max(L.delayMs, 0.f), 500.f) * 0.001f * fs_;
			float tap = std::min(L.lock ? base : base * time, maxTap);
			timed[j] = delay_[j].process(routed[j], tap);

			float normal = p_.vocoder ? timed[j] : 1.f;   // FILTER BANK disconnects the analysis controls
			if (p_.vocoder && hiss && j >= kBands - 2) {
				hissGate_[j].process(timed[j], p_.hissLow, p_.hissHigh);
				gateOpen[j] = hissGate_[j].high;
				float target = gateOpen[j] ? 1.f : 0.f;
				hissGain_[j] += std::min(std::max(target - hissGain_[j], -gateStep), gateStep);  // 0.5 ms ramp
				normal = hissGain_[j];
			} else {
				hissGain_[j] = normal;
				gateOpen[j] = false;
			}
			// Individual cable, else the CTRL POLY lane, else the normal. A patched 0 V wins.
			float ctrl = in.bandCvConnected[j] ? in.bandCv[j] / scale : j < in.ctrlChannels ? in.ctrlPoly[j] / scale : normal;
			gain[j] = p_.level[j] * unit(ctrl);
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

		// 5. Excitation: A replaces the oscillator side of CARRIER MIX; each lane mixes A mix, B and
		// noise (HISS: 9-10 pure noise); an EXCITE POLY lane replaces the lane's sum.
		float oscSide = in.aConnected ? in.a / 5.f : (p_.wave == Wave::OFF ? 0.f : osc);
		float mix = unit(p_.carrierMix);
		float carrier = (1.f - mix) * oscSide + mix * white;
		float bIn = in.bConnected ? in.b / 5.f : 0.f;
		float excite[kBands], band[kBands];
		for (int j = 0; j < kBands; j++) {
			const Lane& L = p_.lane[j];
			if (j < in.exciteChannels) excite[j] = in.excitePoly[j] / 5.f;
			else if (hiss && j >= kBands - 2) excite[j] = white;
			else excite[j] = L.a * carrier + L.b * bIn + L.n * white;
		}
		synth.setSpread(std::min(std::max(p_.synth.spread + in.spreadCv / 5.f, 0.25f), 2.f));
		synth.process(excite, in.shift, in.lfoRate, band);
		o.lfo = 5.f * synth.lfo;

		// Sum after per-band control; pan sqrt(1-p) / sqrt(1+p), unity at centre on each side.
		float l = 0.f, r = 0.f;
		sum = 0.f;
		for (int j = 0; j < kBands; j++) {
			stem[j] = band[j] * gain[j];
			sum += stem[j];
			float p = p_.lane[j].pan;
			if (p == 0.f) { l += stem[j]; r += stem[j]; }
			else { l += stem[j] * std::sqrt(1.f - p); r += stem[j] * std::sqrt(1.f + p); }
		}
		if (!in.rConnected) { l = 0.5f * (l + r); r = l; }
		float master = p_.volume * (p_.egMode ? eg : 1.f) * (in.vcaCvConnected ? unit(in.vcaCv / scale) : 1.f);
		o.main = 5.f * p_.sumTrim * master * l;
		o.right = 5.f * p_.sumTrim * master * r;
		if (!std::isfinite(o.main)) o.main = 0.f;
		if (!std::isfinite(o.right)) o.right = 0.f;
		return o;
	}

private:
	static InstrumentIn sanitize(InstrumentIn in) {
		auto f = [](float& v) { if (!std::isfinite(v)) v = 0.f; };
		f(in.program); f(in.a); f(in.b); f(in.voct); f(in.pwm); f(in.lfoRate); f(in.shift);
		f(in.trig); f(in.holdGate); f(in.vcaCv); f(in.capture); f(in.address); f(in.memCv);
		f(in.routeCv); f(in.timeCv); f(in.spreadCv); f(in.clock); f(in.reset);
		for (float& v : in.bandCv) f(v);
		for (float& v : in.ctrlPoly) f(v);
		for (float& v : in.excitePoly) f(v);
		in.ctrlChannels = std::min(std::max(in.ctrlChannels, 0), (int)kBands);
		in.exciteChannels = std::min(std::max(in.exciteChannels, 0), (int)kBands);
		return in;
	}

	float fs_ = 48000.f;
	InstrumentParams p_;
	Vco vco_;
	Noise noise_;
	DecayEg eg_;
	GateIn trigIn_, holdIn_, capIn_, clockIn_, resetIn_;
	Schmitt hissGate_[kBands];
	ControlDelay delay_[kBands];
	float hissGain_[kBands] = {};
	float released_[kBands] = {};
	float releaseRamp_ = 1.f;
	bool trigBtnPrev_ = false, holdPrev_ = false, capBtnPrev_ = false;
	int pulse_ = 0;
};

}  // namespace racktravox
