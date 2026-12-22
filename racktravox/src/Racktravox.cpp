// RACKTRAVOX module: the headless instrument (racktravox/dsp/include/racktravox) behind a Rack panel.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Knobs are read into InstrumentParams every 16 samples; jacks every sample. Envelope memory and a
// held frame are saved with the patch and handed to the audio thread through a pending flag.
// Param, input and output IDs are append-only: never reorder them.
#include "plugin.hpp"

#include <racktravox/instrument.hpp>

#include <atomic>

using namespace racktravox;

namespace {

const NVGcolor kTeal = nvgRGB(0x2f, 0xb8, 0xa6);
const NVGcolor kAmber = nvgRGB(0xff, 0x9a, 0x4a);
const NVGcolor kDim = nvgRGB(0x9a, 0xa0, 0xa8);
const NVGcolor kWhite = nvgRGB(0xff, 0xff, 0xff);

// Route presets for ROUTE A / ROUTE B (saved by index: keep the order).
constexpr int kRoutePresets = 12;
const char* const kRouteNames[kRoutePresets] = {"DIRECT", "MIRROR", "ROT +1", "ROT +2", "ROT +3", "ROT +4",
                                               "ROT +5", "ROT +6", "ROT +7", "ROT +8", "ROT +9", "LOW→ALL"};
Route routePreset(int k) {
	if (k == 1) return Route::mirror(kBands);
	if (k >= 2 && k <= 10) return Route::rotate(kBands, k - 1);
	if (k == 11) {  // band 1's envelope opens every band: the kick plays the whole chord
		Route r;
		r.n = kBands;
		for (int j = 0; j < kBands; j++) r.m[j][0] = 1.f;
		return r;
	}
	return Route::identity(kBands);
}

// Lane sources (saved by index: keep the order): weights of A mix, B, noise.
constexpr int kSources = 6;
const char* const kSourceLong[kSources] = {"Carrier mix (A / VCO)", "B input", "White noise", "Carrier mix + noise",
                                          "B + noise", "Carrier mix + B"};
void sourceWeights(int k, Lane& l) {
	static const float w[kSources][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {.5f, 0, .5f}, {0, .5f, .5f}, {.5f, .5f, 0}};
	k = clamp(k, 0, kSources - 1);
	l.a = w[k][0];
	l.b = w[k][1];
	l.n = w[k][2];
}

struct DynLabel : widget::Widget {
	std::function<std::string()> get;
	float fontSize = 5.f;
	NVGcolor color = kDim;
	void draw(const DrawArgs& args) override {
		if (!get) return;
		std::shared_ptr<window::Font> font = APP->window->loadFont(asset::system("res/fonts/DejaVuSans.ttf"));
		if (!font) return;
		nvgFontFaceId(args.vg, font->handle);
		nvgFontSize(args.vg, fontSize);
		nvgFillColor(args.vg, color);
		nvgTextAlign(args.vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
		nvgText(args.vg, box.size.x / 2, box.size.y / 2, get().c_str(), nullptr);
	}
};

DynLabel* addDyn(app::ModuleWidget* w, math::Vec centerMm, float widthMm, std::function<std::string()> get,
                 float fontSize = 5.f, NVGcolor color = kDim) {
	DynLabel* l = new DynLabel;
	l->get = get;
	l->fontSize = fontSize;
	l->color = color;
	l->box.size = mm2px(math::Vec(widthMm, 4.f));
	l->box.pos = mm2px(centerMm).minus(l->box.size.div(2));
	w->addChild(l);
	return l;
}

} // namespace

struct Racktravox : Module {
	enum ParamId {
		GAIN_PARAM, HOLD_PARAM, PROGTRIG_PARAM,
		VCO_FREQ_PARAM, WAVE_PARAM, PW_PARAM, MIX_PARAM,
		MODE_PARAM, HISS_PARAM,
		SHIFT_PARAM, SHIFT_ATT_PARAM, RES_PARAM, LFO_RATE_PARAM, LFO_AMT_PARAM, SPREAD_PARAM,
		TRIG_PARAM, DECAY_PARAM, VCA_PARAM, VOLUME_PARAM,
		ROUTE_A_PARAM, ROUTE_B_PARAM, ROUTE_PARAM,
		TIME_PARAM, SYNC_PARAM, PPQN_PARAM,
		MEM_PARAM, ADDR_PARAM, CAPTURE_PARAM, SCAN_PARAM,
		ROUTE_ATT_PARAM, TIME_ATT_PARAM, MEM_ATT_PARAM, SPREAD_ATT_PARAM,
		ENUMS(LEVEL_PARAM, kBands),
		ENUMS(DELAY_PARAM, kBands),
		ENUMS(PAN_PARAM, kBands),
		ENUMS(LOCK_PARAM, kBands),
		ENUMS(SRC_PARAM, kBands),
		PARAMS_LEN
	};
	enum InputId {
		PROGRAM_INPUT, A_INPUT, B_INPUT, VOCT_INPUT, PWM_INPUT, LFO_RATE_INPUT, SHIFT_INPUT, TRIG_INPUT, HOLD_INPUT,
		VCA_INPUT, CLOCK_INPUT, RESET_INPUT, CAPTURE_INPUT, ADDR_INPUT, MEM_INPUT, ROUTE_INPUT, TIME_INPUT,
		SPREAD_INPUT, CTRL_INPUT, EXCITE_INPUT,
		ENUMS(CV_INPUT, kBands),
		INPUTS_LEN
	};
	enum OutputId {
		L_OUTPUT, R_OUTPUT, VCO_OUTPUT, NOISE_OUTPUT, LFO_OUTPUT, EG_OUTPUT, PROG_OUTPUT, PROG_ENV_OUTPUT,
		PROG_TRIG_OUTPUT, ENV_POLY_OUTPUT, GAIN_POLY_OUTPUT, STEM_POLY_OUTPUT,
		ENUMS(ENV_OUTPUT, kBands),
		OUTPUTS_LEN
	};
	enum LightId {
		PROG_LIGHT, HOLD_LIGHT, CAPTURE_LIGHT, CLOCK_LIGHT,
		ENUMS(LOCK_LIGHT, kBands),
		LIGHTS_LEN
	};

	Instrument inst;
	InstrumentParams ip;
	int routeA = -1, routeB = -1;
	dsp::ClockDivider paramDiv, uiDiv;
	dsp::PulseGenerator capPulse;
	bool controlScale10 = false;
	bool capMask[kBands] = {true, true, true, true, true, true, true, true, true, true};
	float fadeIn = 1.f, fadeStep = 0.f;

	// UI snapshot (written by the audio thread, read for drawing only).
	float dEnv[kBands] = {}, dGain[kBands] = {}, dStem[kBands] = {}, dHz[kBands] = {};
	bool dGate[kBands] = {};
	float dBpm = 120.f;
	bool dLocked = false;
	int dSlot = 0;
	bool dValid[kSlots] = {};

	// From the UI / patch load to the audio thread.
	std::atomic<bool> pendingLoad{false};
	Memory pendingMem;
	bool pendingHold = false;
	float pendingHeld[kBands] = {};
	std::atomic<int> clearSlot{-1};
	std::atomic<bool> clearAll{false};

	struct FreqQuantity : ParamQuantity {  // log2(Hz) internally
		float getDisplayValue() override { return std::exp2(getValue()); }
		void setDisplayValue(float hz) override { setValue(std::log2(std::max(hz, 1e-6f))); }
		int getDisplayPrecision() override { return 4; }
	};
	struct DutyQuantity : ParamQuantity {
		float getDisplayValue() override { return 100.f * (0.01f + 0.49f * getValue()); }
		void setDisplayValue(float d) override { setValue(clamp((d / 100.f - 0.01f) / 0.49f, 0.f, 1.f)); }
	};
	struct SlotQuantity : ParamQuantity {
		std::string getDisplayValueString() override {
			float pos = Memory::position(getValue());
			return std::fabs(pos - std::round(pos)) < 0.05f ? string::f("%d", (int)std::lround(pos) + 1) : string::f("%.2f", pos + 1);
		}
		void setDisplayValue(float s) override { setValue(clamp((s - 1.f) / (kSlots - 1) * 10.f, 0.f, 10.f)); }
	};
	struct DelayQuantity : ParamQuantity {
		std::string getDisplayValueString() override {
			Racktravox* m = static_cast<Racktravox*>(module);
			bool sync = !m || m->params[SYNC_PARAM].getValue() > 0.5f;
			return sync ? string::f("%.2f sixteenths", getValue()) : string::f("%.0f ms", getValue() * 125.f);
		}
	};

	Racktravox() {
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, LIGHTS_LEN);
		configParam(GAIN_PARAM, -24.f, 36.f, 0.f, "Program gain", " dB");
		configSwitch(HOLD_PARAM, 0.f, 1.f, 0.f, "Hold", {"Off", "Holding the ten envelopes"});
		configSwitch(PROGTRIG_PARAM, 0.f, 1.f, 0.f, "Program trigger -> EG", {"OFF", "ON"});
		configParam<FreqQuantity>(VCO_FREQ_PARAM, std::log2(0.1f), std::log2(2000.f), std::log2(261.6256f), "VCO frequency", " Hz");
		configSwitch(WAVE_PARAM, 0.f, 2.f, 0.f, "VCO wave", {"SAW", "PULSE", "OFF"});
		configParam<DutyQuantity>(PW_PARAM, 0.f, 1.f, 1.f, "Pulse width", "%");
		configParam(MIX_PARAM, 0.f, 1.f, 0.f, "Carrier mix (oscillator / A -> noise)", "%", 0.f, 100.f);
		configSwitch(MODE_PARAM, 0.f, 1.f, 0.f, "Mode", {"FILTER BANK", "VOCODER"});
		configSwitch(HISS_PARAM, 0.f, 1.f, 0.f, "Bands 9 & 10", {"9&10 BUZZ", "9&10 HISS"});
		configParam(SHIFT_PARAM, -2.f, 2.f, 0.f, "Spectral shift", " oct");
		configParam(SHIFT_ATT_PARAM, -1.f, 1.f, 1.f, "Shift CV depth", " oct/V", 0.f, 0.4f);
		configParam(RES_PARAM, 0.f, 1.f, 0.f, "Resonance", "%", 0.f, 100.f);
		configParam<FreqQuantity>(LFO_RATE_PARAM, std::log2(0.05f), std::log2(500.f), 0.f, "Shift LFO rate", " Hz");
		configParam(LFO_AMT_PARAM, 0.f, 2.f, 0.f, "Shift LFO depth", " oct");
		configParam(SPREAD_PARAM, 0.25f, 2.f, 1.f, "Spread around 1200 Hz", "x");
		configButton(TRIG_PARAM, "Trigger the EG");
		configParam(DECAY_PARAM, std::log2(0.001f), std::log2(8.f), -1.f, "Decay", " s", 2.f);
		configSwitch(VCA_PARAM, 0.f, 1.f, 0.f, "Final VCA", {"ON", "EG"});
		configParam(VOLUME_PARAM, 0.f, 1.f, 1.f, "Volume", "%", 0.f, 100.f);
		std::vector<std::string> rn(kRouteNames, kRouteNames + kRoutePresets);
		configSwitch(ROUTE_A_PARAM, 0.f, kRoutePresets - 1, 0.f, "Route A", rn);
		configSwitch(ROUTE_B_PARAM, 0.f, kRoutePresets - 1, 4.f, "Route B", rn);
		configParam(ROUTE_PARAM, 0.f, 1.f, 0.f, "Route A -> B", "%", 0.f, 100.f);
		configParam(TIME_PARAM, 0.f, 1.f, 1.f, "Time (scales unlocked band delays)", "%", 0.f, 100.f);
		configSwitch(SYNC_PARAM, 0.f, 1.f, 1.f, "Delay units", {"FREE", "SYNC"});
		configSwitch(PPQN_PARAM, 0.f, 2.f, 0.f, "Clock pulses per quarter note", {"1 PPQN", "4 PPQN", "24 PPQN"});
		configParam(MEM_PARAM, 0.f, 1.f, 0.f, "Memory mix (live -> stored)", "%", 0.f, 100.f);
		configParam<SlotQuantity>(ADDR_PARAM, 0.f, 10.f, 0.f, "Memory slot");
		configButton(CAPTURE_PARAM, "Capture the live envelopes into the slot");
		configSwitch(SCAN_PARAM, 0.f, 1.f, 0.f, "Memory address", {"STEP", "SCAN"});
		configParam(ROUTE_ATT_PARAM, -1.f, 1.f, 1.f, "Route CV", "%", 0.f, 100.f);
		configParam(TIME_ATT_PARAM, -1.f, 1.f, 1.f, "Time CV", "%", 0.f, 100.f);
		configParam(MEM_ATT_PARAM, -1.f, 1.f, 1.f, "Memory CV", "%", 0.f, 100.f);
		configParam(SPREAD_ATT_PARAM, -1.f, 1.f, 1.f, "Spread CV", "%", 0.f, 100.f);
		const std::vector<std::string> sn = {"A", "B", "NOISE", "A+N", "B+N", "A+B"};
		for (int i = 0; i < kBands; i++) {
			configParam(LEVEL_PARAM + i, 0.f, 1.f, 0.7f, string::f("Band %d level", i + 1), "%", 0.f, 100.f);
			configParam<DelayQuantity>(DELAY_PARAM + i, 0.f, 4.f, 0.f, string::f("Band %d delay", i + 1));
			configParam(PAN_PARAM + i, -1.f, 1.f, 0.f, string::f("Band %d pan", i + 1), "%", 0.f, 100.f);
			configSwitch(LOCK_PARAM + i, 0.f, 1.f, 0.f, string::f("Band %d lock (TIME leaves it alone)", i + 1), {"Off", "Locked"});
			configSwitch(SRC_PARAM + i, 0.f, kSources - 1, 0.f, string::f("Band %d source", i + 1), sn);
			if (ParamQuantity* q = paramQuantities[SRC_PARAM + i]) q->description = "A = carrier mix (A jack or VCO), B = B jack, N = white noise";
		}
		configInput(PROGRAM_INPUT, "Program (what moves)");
		configInput(A_INPUT, "Carrier A (replaces the VCO side of CARRIER MIX)");
		configInput(B_INPUT, "Carrier B");
		configInput(VOCT_INPUT, "VCO 1V/oct");
		configInput(PWM_INPUT, "Pulse width modulation");
		configInput(LFO_RATE_INPUT, "LFO rate (1V/oct)");
		configInput(SHIFT_INPUT, "Spectral shift");
		configInput(TRIG_INPUT, "EG trigger");
		configInput(HOLD_INPUT, "Hold gate");
		configInput(VCA_INPUT, "Final VCA (0-8 V)");
		configInput(CLOCK_INPUT, "Clock (band delays in sync)");
		configInput(RESET_INPUT, "Reset (clears delay history, restarts the LFO)");
		configInput(CAPTURE_INPUT, "Capture trigger");
		configInput(ADDR_INPUT, "Memory slot (0-10 V = slots 1-16)");
		configInput(MEM_INPUT, "Memory mix");
		configInput(ROUTE_INPUT, "Route A -> B");
		configInput(TIME_INPUT, "Time");
		configInput(SPREAD_INPUT, "Spread");
		configInput(CTRL_INPUT, "Band gains (poly, one channel per band; replaces the envelopes)");
		configInput(EXCITE_INPUT, "Band sources (poly, one channel per band)");
		configOutput(L_OUTPUT, "Left / mono");
		configOutput(R_OUTPUT, "Right");
		configOutput(VCO_OUTPUT, "VCO");
		configOutput(NOISE_OUTPUT, "Noise");
		configOutput(LFO_OUTPUT, "Shift LFO");
		configOutput(EG_OUTPUT, "EG");
		configOutput(PROG_OUTPUT, "Program (after gain)");
		configOutput(PROG_ENV_OUTPUT, "Program envelope (wideband)");
		configOutput(PROG_TRIG_OUTPUT, "Program trigger");
		configOutput(ENV_POLY_OUTPUT, "Band envelopes (poly, 10 channels)");
		configOutput(GAIN_POLY_OUTPUT, "Band gains (poly, 10 channels)");
		configOutput(STEM_POLY_OUTPUT, "Band audio stems (poly, 10 channels)");
		for (int i = 0; i < kBands; i++) {
			configInput(CV_INPUT + i, string::f("Band %d gain CV (replaces its envelope)", i + 1));
			configOutput(ENV_OUTPUT + i, string::f("Band %d envelope", i + 1));
		}
		paramDiv.setDivision(16);
		uiDiv.setDivision(512);
		inst.setSampleRate(APP->engine->getSampleRate());
		readParams();
	}

	void readParams() {
		auto p = [&](int id) { return params[id].getValue(); };
		ip.gainDb = p(GAIN_PARAM);
		ip.progTrigToEg = p(PROGTRIG_PARAM) > 0.5f;
		ip.vcoHz = std::exp2(p(VCO_FREQ_PARAM));
		ip.wave = (Wave)clamp((int)std::lround(p(WAVE_PARAM)), 0, 2);
		ip.pulseWidth = p(PW_PARAM);
		ip.carrierMix = p(MIX_PARAM);
		ip.vocoder = p(MODE_PARAM) > 0.5f;
		ip.synth.hiss = p(HISS_PARAM) > 0.5f;
		ip.synth.shift = p(SHIFT_PARAM);
		ip.synth.shiftCvDepth = 0.4f * p(SHIFT_ATT_PARAM);
		ip.synth.resonance = p(RES_PARAM);
		ip.synth.lfoRate = std::exp2(p(LFO_RATE_PARAM));
		ip.synth.lfoAmount = p(LFO_AMT_PARAM);
		ip.synth.spread = p(SPREAD_PARAM);
		ip.decay = std::exp2(p(DECAY_PARAM));
		ip.egMode = p(VCA_PARAM) > 0.5f;
		ip.volume = p(VOLUME_PARAM);
		ip.routeMorph = p(ROUTE_PARAM);
		ip.time = p(TIME_PARAM);
		ip.timeSync = p(SYNC_PARAM) > 0.5f;
		static const int ppqn[3] = {1, 4, 24};
		ip.ppqn = ppqn[clamp((int)std::lround(p(PPQN_PARAM)), 0, 2)];
		ip.memMix = p(MEM_PARAM);
		ip.memAddress = p(ADDR_PARAM);
		ip.memScan = p(SCAN_PARAM) > 0.5f;
		ip.controlScale10 = controlScale10;
		for (int i = 0; i < kBands; i++) {
			ip.level[i] = p(LEVEL_PARAM + i);
			ip.lane[i].delay16 = p(DELAY_PARAM + i);
			ip.lane[i].delayMs = p(DELAY_PARAM + i) * 125.f;
			ip.lane[i].pan = p(PAN_PARAM + i);
			ip.lane[i].lock = p(LOCK_PARAM + i) > 0.5f;
			sourceWeights((int)std::lround(p(SRC_PARAM + i)), ip.lane[i]);
			ip.capMask[i] = capMask[i];
		}
		inst.setParams(ip);
		int ra = clamp((int)std::lround(p(ROUTE_A_PARAM)), 0, kRoutePresets - 1);
		int rb = clamp((int)std::lround(p(ROUTE_B_PARAM)), 0, kRoutePresets - 1);
		if (ra != routeA || rb != routeB) {
			routeA = ra;
			routeB = rb;
			inst.routes.a = routePreset(ra);
			inst.routes.b = routePreset(rb);
			inst.routes.prepare();
		}
	}

	void onSampleRateChange(const SampleRateChangeEvent& e) override {
		// Keeps memory, routes and settings; clears live state; fades back in over 5 ms (§11.2).
		bool holding = inst.analyzer.holding;
		float held[kBands];
		for (int i = 0; i < kBands; i++) held[i] = inst.analyzer.held(i);
		inst.setSampleRate(e.sampleRate);
		if (holding) inst.restoreHold(held);
		fadeIn = 0.f;
		fadeStep = 1.f / (0.005f * e.sampleRate);
	}

	void onReset(const ResetEvent& e) override {
		Module::onReset(e);
		controlScale10 = false;
		for (bool& b : capMask) b = true;
		clearAll = true;
	}

	void process(const ProcessArgs& args) override {
		if (pendingLoad.exchange(false)) {
			inst.reset();
			inst.memory = pendingMem;
			if (pendingHold) inst.restoreHold(pendingHeld);
			readParams();
		}
		if (clearAll.exchange(false))
			for (int s = 0; s < kSlots; s++) inst.memory.clear(s);
		int cs = clearSlot.exchange(-1);
		if (cs >= 0) inst.memory.clear(cs);
		if (paramDiv.process()) readParams();
		ip.memAddress = params[ADDR_PARAM].getValue();  // every sample: CAPTURE follows the knob at once
		inst.setMemAddress(ip.memAddress);

		InstrumentIn in;
		auto v = [&](int id) { return inputs[id].getVoltage(); };
		in.program = v(PROGRAM_INPUT);
		in.aConnected = inputs[A_INPUT].isConnected();
		in.a = v(A_INPUT);
		in.bConnected = inputs[B_INPUT].isConnected();
		in.b = v(B_INPUT);
		in.voct = v(VOCT_INPUT);
		in.pwm = v(PWM_INPUT);
		in.lfoRate = v(LFO_RATE_INPUT);
		in.shift = v(SHIFT_INPUT);
		in.trig = v(TRIG_INPUT);
		in.holdGate = v(HOLD_INPUT);
		in.vcaCvConnected = inputs[VCA_INPUT].isConnected();
		in.vcaCv = v(VCA_INPUT);
		in.clock = v(CLOCK_INPUT);
		in.reset = v(RESET_INPUT);
		in.capture = v(CAPTURE_INPUT);
		in.address = v(ADDR_INPUT);
		in.memCv = v(MEM_INPUT) * params[MEM_ATT_PARAM].getValue();
		in.routeCv = v(ROUTE_INPUT) * params[ROUTE_ATT_PARAM].getValue();
		in.timeCv = v(TIME_INPUT) * params[TIME_ATT_PARAM].getValue();
		in.spreadCv = v(SPREAD_INPUT) * params[SPREAD_ATT_PARAM].getValue();
		in.holdButton = params[HOLD_PARAM].getValue() > 0.5f;
		in.trigButton = params[TRIG_PARAM].getValue() > 0.5f;
		in.captureButton = params[CAPTURE_PARAM].getValue() > 0.5f;
		in.rConnected = outputs[R_OUTPUT].isConnected();
		in.ctrlChannels = std::min(inputs[CTRL_INPUT].getChannels(), (int)kBands);
		for (int c = 0; c < in.ctrlChannels; c++) in.ctrlPoly[c] = inputs[CTRL_INPUT].getVoltage(c);
		in.exciteChannels = std::min(inputs[EXCITE_INPUT].getChannels(), (int)kBands);
		for (int c = 0; c < in.exciteChannels; c++) in.excitePoly[c] = inputs[EXCITE_INPUT].getVoltage(c);
		for (int i = 0; i < kBands; i++) {
			in.bandCvConnected[i] = inputs[CV_INPUT + i].isConnected();
			in.bandCv[i] = v(CV_INPUT + i);
		}

		const int lastSlot = inst.lastCaptureSlot;
		InstrumentOut o = inst.process(in);
		if (inst.lastCaptureSlot != lastSlot || in.captureButton) capPulse.trigger(0.15f);

		float g = 1.f;
		if (fadeIn < 1.f) {
			fadeIn = std::min(1.f, fadeIn + fadeStep);
			g = fadeIn;
		}
		outputs[L_OUTPUT].setVoltage(o.main * g);
		outputs[R_OUTPUT].setVoltage(o.right * g);
		outputs[VCO_OUTPUT].setVoltage(o.vco);
		outputs[NOISE_OUTPUT].setVoltage(o.noise);
		outputs[LFO_OUTPUT].setVoltage(o.lfo);
		outputs[EG_OUTPUT].setVoltage(o.eg);
		outputs[PROG_OUTPUT].setVoltage(o.programOut);
		outputs[PROG_ENV_OUTPUT].setVoltage(o.progEnv);
		outputs[PROG_TRIG_OUTPUT].setVoltage(o.progTrig);
		const float scale = controlScale10 ? 10.f : 8.f;
		outputs[ENV_POLY_OUTPUT].setChannels(kBands);
		outputs[GAIN_POLY_OUTPUT].setChannels(kBands);
		outputs[STEM_POLY_OUTPUT].setChannels(kBands);
		for (int i = 0; i < kBands; i++) {
			outputs[ENV_OUTPUT + i].setVoltage(o.env[i]);
			outputs[ENV_POLY_OUTPUT].setVoltage(o.env[i], i);
			outputs[GAIN_POLY_OUTPUT].setVoltage(scale * inst.gain[i], i);
			outputs[STEM_POLY_OUTPUT].setVoltage(5.f * inst.stem[i] * g, i);
		}

		if (uiDiv.process()) {
			const float dt = args.sampleTime * uiDiv.getDivision();
			lights[PROG_LIGHT].setBrightnessSmooth(inst.analyzer.wide, dt);
			lights[HOLD_LIGHT].setBrightness(inst.analyzer.holding ? 1.f : 0.f);
			lights[CAPTURE_LIGHT].setBrightness(capPulse.process(dt) ? 1.f : 0.f);
			lights[CLOCK_LIGHT].setBrightness(inst.clock.locked ? 1.f : 0.f);
			for (int i = 0; i < kBands; i++) {
				lights[LOCK_LIGHT + i].setBrightness(params[LOCK_PARAM + i].getValue() > 0.5f ? 1.f : 0.f);
				dEnv[i] = inst.analyzer.env[i];
				dGain[i] = inst.gain[i];
				dStem[i] = std::max(std::fabs(inst.stem[i]) * 2.f, dStem[i] * 0.85f);
				dHz[i] = inst.synth.hz[i];
				dGate[i] = inst.gateOpen[i];
			}
			dBpm = inst.clock.bpm;
			dLocked = inst.clock.locked;
			dSlot = Memory::slotAt(clamp(ip.memAddress + in.address, 0.f, 10.f));
			for (int s = 0; s < kSlots; s++) dValid[s] = inst.memory.valid[s];
		}
	}

	json_t* dataToJson() override {
		// A patch loaded while the engine has not run a block yet (stopped audio device, saved right
		// after opening) still holds its memory in the hand-off: save that, not the empty live state.
		const bool pending = pendingLoad.load();
		const Memory& memory = pending ? pendingMem : inst.memory;
		json_t* root = json_object();
		json_object_set_new(root, "version", json_integer(1));
		json_object_set_new(root, "controlScale10", json_boolean(controlScale10));
		json_t* mask = json_array();
		for (bool b : capMask) json_array_append_new(mask, json_boolean(b));
		json_object_set_new(root, "captureMask", mask);
		json_t* mem = json_array();
		for (int s = 0; s < kSlots; s++) {
			if (!memory.valid[s]) {
				json_array_append_new(mem, json_null());
				continue;
			}
			json_t* f = json_array();
			for (int i = 0; i < kBands; i++) json_array_append_new(f, json_real(memory.frame[s][i]));
			json_array_append_new(mem, f);
		}
		json_object_set_new(root, "memory", mem);
		if (pending ? pendingHold : inst.analyzer.holding) {
			json_t* h = json_array();
			for (int i = 0; i < kBands; i++) json_array_append_new(h, json_real(pending ? pendingHeld[i] : inst.analyzer.held(i)));
			json_object_set_new(root, "held", h);
		}
		return root;
	}

	void dataFromJson(json_t* root) override {
		if (json_t* c = json_object_get(root, "controlScale10")) controlScale10 = json_is_true(c);
		if (json_t* m = json_object_get(root, "captureMask"))
			for (int i = 0; i < kBands && i < (int)json_array_size(m); i++) capMask[i] = json_is_true(json_array_get(m, i));
		Memory mem;
		if (json_t* a = json_object_get(root, "memory")) {
			for (int s = 0; s < kSlots && s < (int)json_array_size(a); s++) {
				json_t* f = json_array_get(a, s);
				if (!json_is_array(f) || json_array_size(f) != (size_t)kBands) continue;  // empty or malformed: stays empty
				bool ok = true;
				float v[kBands];
				for (int i = 0; i < kBands; i++) {
					json_t* x = json_array_get(f, i);
					v[i] = (float)json_number_value(x);
					ok &= json_is_number(x) && std::isfinite(v[i]);
				}
				if (ok) mem.capture(s, v, nullptr);
			}
		}
		pendingHold = false;
		if (json_t* h = json_object_get(root, "held")) {
			if (json_array_size(h) == (size_t)kBands) {
				pendingHold = true;
				for (int i = 0; i < kBands; i++) {
					float x = (float)json_number_value(json_array_get(h, i));
					pendingHeld[i] = std::isfinite(x) ? x : 0.f;
				}
			}
		}
		pendingMem = mem;
		pendingLoad = true;
	}
};

// Per band: detector bar (teal), final gain bar (amber; white while a HISS gate is open), and a dot
// after the band VCA.
struct StripMeter : widget::Widget {
	Racktravox* module = nullptr;
	int band = 0;
	void draw(const DrawArgs& args) override {
		float env = 0.f, gain = 0.f, act = 0.f;
		bool gate = false;
		if (module) {
			env = module->dEnv[band];
			gain = module->dGain[band];
			act = module->dStem[band];
			gate = module->dGate[band];
		} else {  // browser preview
			env = 0.2f + 0.06f * float(band);
			gain = 0.7f * env;
			act = env;
		}
		const float w = box.size.x, h = box.size.y, bw = w * 0.32f, dotR = w * 0.12f;
		const float top = 2.6f * dotR, meterH = h - top;
		auto bar = [&](float x, float v, NVGcolor c) {
			v = clamp(v, 0.f, 1.f);
			nvgBeginPath(args.vg);
			nvgRect(args.vg, x, top + meterH * (1.f - v), bw, meterH * v);
			nvgFillColor(args.vg, c);
			nvgFill(args.vg);
		};
		bar(w * 0.12f, env, kTeal);
		bar(w * 0.56f, gain, gate ? kWhite : kAmber);
		nvgBeginPath(args.vg);
		nvgCircle(args.vg, w / 2, dotR * 1.2f, dotR);
		nvgFillColor(args.vg, nvgTransRGBAf(kAmber, clamp(act, 0.08f, 1.f)));
		nvgFill(args.vg);
	}
};

struct RacktravoxWidget : ModuleWidget {
	static float stripX(int i) { return 149.025f + 14.05f * float(i); }

	explicit RacktravoxWidget(Racktravox* module) {
		using R = Racktravox;
		setModule(module);
		setPanel(createPanel(asset::plugin(pluginInstance, "racktravox/res/Racktravox.svg")));
		addLabel(this, Vec(24.f, 4.4f), "RACKTRAVOX", 10.f, kWhite);
		addLabel(this, Vec(268.f, 4.4f), "d0pe.labs", 6.5f, kTeal);

		auto knob = [&](float x, float y, int id, const char* label) {
			addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(x, y)), module, id));
			addLabel(this, Vec(x, y + 7.6f), label, 6.f);
		};
		auto small = [&](float x, float y, int id, const char* label) {
			addParam(createParamCentered<RoundSmallBlackKnob>(mm2px(Vec(x, y)), module, id));
			addLabel(this, Vec(x, y + 6.2f), label, 5.4f, kDim);
		};
		auto trim = [&](float x, float y, int id, const char* label) {
			addParam(createParamCentered<Trimpot>(mm2px(Vec(x, y)), module, id));
			if (label) addLabel(this, Vec(x, y + 4.8f), label, 4.8f, kDim);
		};
		auto text = [&](float x, float y, float w, int id, float fs) {
			addTextSwitch(this, Vec(x, y), Vec(w, 5.f), module, id, nullptr, fs + 1.f);
		};
		auto header = [&](float x, float y, const char* t) { addLabel(this, Vec(x, y), t, 5.6f, kTeal); };

		// Row 1: PROGRAM | CARRIER | MODE
		header(23.f, 13.2f, "PROGRAM");
		knob(10.f, 21.f, R::GAIN_PARAM, "GAIN");
		addChild(createLightCentered<SmallLight<GreenLight>>(mm2px(Vec(16.5f, 15.5f)), module, R::PROG_LIGHT));
		addParam(createLightParamCentered<VCVLightLatch<MediumSimpleLight<WhiteLight>>>(mm2px(Vec(24.f, 20.f)), module,
		                                                                                 R::HOLD_PARAM, R::HOLD_LIGHT));
		addLabel(this, Vec(24.f, 26.f), "HOLD", 5.6f);
		text(36.f, 20.f, 10.f, R::PROGTRIG_PARAM, 3.6f);
		addLabel(this, Vec(36.f, 26.f), "TRIG→EG", 5.f, kDim);
		header(70.f, 13.2f, "CARRIER");
		knob(52.f, 21.f, R::VCO_FREQ_PARAM, "FREQ");
		text(64.f, 20.f, 10.f, R::WAVE_PARAM, 3.8f);
		addLabel(this, Vec(64.f, 26.f), "WAVE", 5.4f, kDim);
		small(76.f, 20.f, R::PW_PARAM, "PW");
		knob(90.f, 21.f, R::MIX_PARAM, "MIX→NOISE");
		header(124.f, 13.2f, "MODE");
		text(124.f, 19.f, 26.f, R::MODE_PARAM, 4.2f);
		text(124.f, 26.f, 26.f, R::HISS_PARAM, 4.2f);

		// Row 2: MOTION | OUTPUT
		header(10.f, 34.6f, "MOTION");
		knob(10.f, 41.5f, R::SHIFT_PARAM, "SHIFT");
		trim(21.f, 41.5f, R::SHIFT_ATT_PARAM, "CV");
		knob(32.f, 41.5f, R::RES_PARAM, "RES");
		small(45.f, 41.f, R::LFO_RATE_PARAM, "LFO");
		small(56.f, 41.f, R::LFO_AMT_PARAM, "DEPTH");
		small(67.f, 41.f, R::SPREAD_PARAM, "SPREAD");
		header(104.f, 34.6f, "OUTPUT");
		addParam(createParamCentered<VCVButton>(mm2px(Vec(84.5f, 41.f)), module, R::TRIG_PARAM));
		addLabel(this, Vec(84.5f, 47.2f), "TRIG", 5.4f, kDim);
		small(94.f, 41.f, R::DECAY_PARAM, "DECAY");
		text(106.f, 41.f, 9.f, R::VCA_PARAM, 4.f);
		addLabel(this, Vec(106.f, 47.2f), "VCA", 5.4f, kDim);
		knob(124.f, 41.5f, R::VOLUME_PARAM, "VOLUME");

		// Row 3: ROUTE | TIME | MEMORY, CV depth trimpots below
		header(22.f, 55.f, "ROUTE");
		addLabel(this, Vec(8.f, 60.8f), "A", 5.4f, kDim);
		text(19.f, 60.8f, 16.f, R::ROUTE_A_PARAM, 3.8f);
		addLabel(this, Vec(8.f, 67.f), "B", 5.4f, kDim);
		text(19.f, 67.f, 16.f, R::ROUTE_B_PARAM, 3.8f);
		knob(35.f, 64.f, R::ROUTE_PARAM, "A→B");
		trim(35.f, 79.f, R::ROUTE_ATT_PARAM, "CV");
		header(59.5f, 55.f, "TIME");
		knob(52.f, 64.f, R::TIME_PARAM, "TIME");
		trim(52.f, 79.f, R::TIME_ATT_PARAM, "CV");
		text(67.f, 60.8f, 13.f, R::SYNC_PARAM, 3.8f);
		text(67.f, 67.f, 13.f, R::PPQN_PARAM, 3.8f);
		addChild(createLightCentered<SmallLight<GreenLight>>(mm2px(Vec(61.f, 74.f)), module, R::CLOCK_LIGHT));
		addDyn(this, Vec(68.5f, 74.f), 12.f, [module]() {
			if (!module) return std::string("120 BPM");
			return string::f("%.1f", module->dBpm) + (module->dLocked ? " BPM" : " int");
		}, 5.f);
		trim(75.5f, 41.5f, R::SPREAD_ATT_PARAM, "CV");
		header(107.f, 55.f, "MEMORY");
		knob(84.f, 64.f, R::MEM_PARAM, "MEM");
		trim(84.f, 79.f, R::MEM_ATT_PARAM, "CV");
		small(98.f, 63.5f, R::ADDR_PARAM, "SLOT");
		addParam(createLightParamCentered<VCVLightButton<MediumSimpleLight<RedLight>>>(mm2px(Vec(110.f, 63.5f)), module,
		                                                                                R::CAPTURE_PARAM, R::CAPTURE_LIGHT));
		addLabel(this, Vec(110.f, 69.7f), "CAPTURE", 5.2f);
		text(127.f, 60.8f, 13.f, R::SCAN_PARAM, 3.8f);
		addDyn(this, Vec(127.f, 67.f), 18.f, [module]() {
			if (!module) return std::string("SLOT 1");
			const int s = module->dSlot;
			return string::f("SLOT %d%s", s + 1, module->dValid[s] ? " ●" : "");
		}, 5.6f, kAmber);
		addDyn(this, Vec(112.f, 77.5f), 52.f, [module]() {  // the sixteen slots, filled ones solid
			std::string s;
			for (int i = 0; i < kSlots; i++) s += (module && module->dValid[i]) ? "■" : "□";
			return s;
		}, 5.5f, kDim);

		// Strips
		for (int i = 0; i < kBands; i++) {
			const float x = stripX(i);
			addLabel(this, Vec(x, 13.5f), string::f("%d", i + 1), 6.6f, kWhite);
			addDyn(this, Vec(x, 17.6f), 13.f, [module, i]() {
				const float hz = module ? module->dHz[i] : kNominal[i];
				return hz >= 1000.f ? string::f("%.1fk", hz / 1000.f) : string::f("%.0f", hz);
			}, 4.8f, kDim);
			text(x, 23.f, 12.5f, R::SRC_PARAM + i, 3.4f);
			trim(x, 30.f, R::DELAY_PARAM + i, "DLY");
			trim(x, 39.5f, R::PAN_PARAM + i, "PAN");
			addParam(createLightParamCentered<VCVLightLatch<SmallSimpleLight<YellowLight>>>(mm2px(Vec(x, 48.f)), module,
			                                                                                R::LOCK_PARAM + i, R::LOCK_LIGHT + i));
			addLabel(this, Vec(x, 51.8f), "LOCK", 4.4f, kDim);
			StripMeter* m = new StripMeter;
			m->module = module;
			m->band = i;
			m->box.pos = mm2px(Vec(x - 3.5f, 54.5f));
			m->box.size = mm2px(Vec(7.f, 25.f));
			addChild(m);
			addParam(createParamCentered<RoundSmallBlackKnob>(mm2px(Vec(x, 86.f)), module, R::LEVEL_PARAM + i));
			addLabel(this, Vec(x, 92.f), "LEVEL", 4.6f, kDim);
			addInput(createInputCentered<PJ301MPort>(mm2px(Vec(x, 103.f)), module, R::CV_INPUT + i));
			addLabel(this, Vec(x, 97.6f), "CV", 5.f, kDim);
			addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(x, 119.5f)), module, R::ENV_OUTPUT + i));
			addLabel(this, Vec(x, 114.f), "ENV", 5.f, kWhite);
		}

		// Patchbay: 13 columns, rows at y 98 / 110 / 122.
		auto jx = [](int c) { return 8.5f + 10.6f * float(c); };
		struct J {
			int id;
			const char* label;
			bool out;
		};
		const J rowA[13] = {{R::PROGRAM_INPUT, "PROGRAM", false}, {R::A_INPUT, "A", false}, {R::B_INPUT, "B", false},
		                    {R::VOCT_INPUT, "V/OCT", false}, {R::PWM_INPUT, "PWM", false}, {R::LFO_RATE_INPUT, "LFO", false},
		                    {R::SHIFT_INPUT, "SHIFT", false}, {R::TRIG_INPUT, "TRIG", false}, {R::HOLD_INPUT, "HOLD", false},
		                    {R::VCA_INPUT, "VCA", false}, {R::CLOCK_INPUT, "CLOCK", false}, {R::RESET_INPUT, "RESET", false},
		                    {R::CAPTURE_INPUT, "CAPT", false}};
		const J rowB[13] = {{R::ADDR_INPUT, "SLOT", false}, {R::MEM_INPUT, "MEM", false}, {R::ROUTE_INPUT, "ROUTE", false},
		                    {R::TIME_INPUT, "TIME", false}, {R::SPREAD_INPUT, "SPREAD", false}, {R::CTRL_INPUT, "CTRL▪", false},
		                    {R::EXCITE_INPUT, "EXCITE▪", false}, {R::VCO_OUTPUT, "VCO", true}, {R::NOISE_OUTPUT, "NOISE", true},
		                    {R::LFO_OUTPUT, "LFO", true}, {R::EG_OUTPUT, "EG", true}, {R::PROG_OUTPUT, "PROG", true},
		                    {R::PROG_ENV_OUTPUT, "P.ENV", true}};
		const J rowC[6] = {{R::PROG_TRIG_OUTPUT, "P.TRIG", true}, {R::ENV_POLY_OUTPUT, "ENV▪", true},
		                   {R::GAIN_POLY_OUTPUT, "GAIN▪", true}, {R::STEM_POLY_OUTPUT, "STEM▪", true},
		                   {R::L_OUTPUT, "L/MONO", true}, {R::R_OUTPUT, "R", true}};
		auto place = [&](const J& j, int c, float y) {
			if (j.out) addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(jx(c), y)), module, j.id));
			else addInput(createInputCentered<PJ301MPort>(mm2px(Vec(jx(c), y)), module, j.id));
			addLabel(this, Vec(jx(c), y - 5.4f), j.label, 4.8f, j.out ? kWhite : kDim);
		};
		for (int c = 0; c < 13; c++) place(rowA[c], c, 98.f);
		for (int c = 0; c < 13; c++) place(rowB[c], c, 110.f);
		for (int c = 0; c < 6; c++) place(rowC[c], 7 + c, 122.f);
		addLabel(this, Vec(36.f, 118.5f), "▪ = poly, one channel per band", 4.8f, kDim);
		addLabel(this, Vec(36.f, 123.f), "ten bands · route · time · memory", 4.4f, kDim);
	}

	void appendContextMenu(Menu* menu) override {
		Racktravox* m = getModule<Racktravox>();
		if (!m) return;
		menu->addChild(new MenuSeparator);
		menu->addChild(createMenuLabel("RACKTRAVOX"));
		menu->addChild(createBoolPtrMenuItem("Envelopes and gains 0-10 V (instead of 0-8 V)", "", &m->controlScale10));
		menu->addChild(createSubmenuItem("Capture mask", "", [=](Menu* sub) {
			for (int i = 0; i < kBands; i++) sub->addChild(createBoolPtrMenuItem(string::f("Band %d", i + 1), "", &m->capMask[i]));
		}));
		menu->addChild(createMenuItem("Clear the current slot", "", [=]() { m->clearSlot = m->dSlot; }));
		menu->addChild(createMenuItem("Clear all sixteen slots", "", [=]() { m->clearAll = true; }));
		menu->addChild(new MenuSeparator);
		menu->addChild(createMenuLabel("Starting points (knobs only; memory stays)"));
		menu->addChild(createMenuItem("Reference 10: filter bank, as the hardware", "", [=]() { applyPreset(m, 0); }));
		menu->addChild(createMenuItem("Studio 10: vocoder, saw + 10% noise", "", [=]() { applyPreset(m, 1); }));
		menu->addChild(createMenuItem("Late Metal: bands 3-10 answer late, panned", "", [=]() { applyPreset(m, 2); }));
	}

	// Sets parameters only. One undo step per menu action.
	static void applyPreset(Racktravox* m, int which) {
		using R = Racktravox;
		auto* h = new history::ComplexAction;
		h->name = "RACKTRAVOX starting point";
		auto set = [&](int id, float v) {
			auto* a = new history::ParamChange;
			a->moduleId = m->id;
			a->paramId = id;
			a->oldValue = m->params[id].getValue();
			a->newValue = v;
			h->push(a);
			m->params[id].setValue(v);
		};
		for (int id = 0; id < R::PARAMS_LEN; id++) {
			ParamQuantity* q = m->paramQuantities[id];
			if (q && id != R::HOLD_PARAM) set(id, q->getDefaultValue());
		}
		if (which >= 1) {
			set(R::MODE_PARAM, 1.f);
			set(R::MIX_PARAM, 0.1f);
		}
		if (which == 2) {
			const float d16[kBands] = {0, 0, 1, 2, 3, 1, 2, 3, 1, 2};
			const float pan[kBands] = {0, 0, -.6f, .6f, -.7f, .7f, -.5f, .5f, -.4f, .4f};
			for (int i = 0; i < kBands; i++) {
				set(R::DELAY_PARAM + i, d16[i]);
				set(R::PAN_PARAM + i, pan[i]);
				if (i >= 7) set(R::SRC_PARAM + i, 3.f);  // carrier + noise
			}
			set(R::LOCK_PARAM + 0, 1.f);
			set(R::LOCK_PARAM + 1, 1.f);
		}
		APP->history->push(h);
	}
};

Model* modelRacktravox = createModel<Racktravox, RacktravoxWidget>("RACKTRAVOX");
