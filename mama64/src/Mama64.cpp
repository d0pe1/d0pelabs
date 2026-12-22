// MAMA64 module: the headless instrument (mama64/dsp/include/mama64) behind a Rack panel.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Knobs are read into Params every 16 samples, jacks every sample. Pattern edits from the step
// editor travel to the audio thread as bounded commands through a single-producer queue; a
// loaded patch hands its whole bank over once (the audio thread only try-locks for it). The
// editor only reads. Param, input and output IDs are append-only: never reorder them.
#include "plugin.hpp"

#include <mama64/instrument.hpp>

#include <atomic>
#include <memory>
#include <mutex>

using namespace mama64;

namespace {

const NVGcolor kRose = nvgRGB(0xe0, 0x5a, 0x7a);
const NVGcolor kAmber = nvgRGB(0xff, 0x9a, 0x4a);
const NVGcolor kTeal = nvgRGB(0x2f, 0xb8, 0xa6);
const NVGcolor kDim = nvgRGB(0x9a, 0xa0, 0xa8);
const NVGcolor kWhite = nvgRGB(0xff, 0xff, 0xff);
const NVGcolor kLaneColour[kLanes] = {nvgRGB(0xff, 0xff, 0xff), nvgRGB(0xff, 0x9a, 0x4a), nvgRGB(0xe0, 0x5a, 0x7a),
                                      nvgRGB(0x2f, 0xb8, 0xa6)};
const char* const kLaneName[kLanes] = {"PITCH", "ART", "ACC", "TONE"};

std::string patternName(int i) {
	if (i < 0) return "SELF";
	return string::f("%c%d", 'A' + i / 8, i % 8 + 1);
}
std::vector<std::string> divisionNames() {
	static const char* const base[8] = {"2/1", "1/1", "1/2", "1/4", "1/8", "1/16", "1/32", "1/64"};
	std::vector<std::string> n;
	for (int f = 0; f < 3; f++)
		for (int i = 0; i < 8; i++) n.push_back(std::string(base[i]) + (f == 1 ? "." : (f == 2 ? "T" : "")));
	return n;
}
const int kPpqnChoices[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 24, 48};
const int kRateNum[9] = {1, 1, 2, 3, 2, 1, 3, 3, 4};
const int kRateDen[9] = {1, 2, 1, 2, 3, 3, 1, 4, 3};
const char* const kAssignNames[16] = {"ACCENT", "CLOCK", "CLK/2", "CLK/4", "RAMP UP", "RAMP DN", "TRIANGLE", "RANDOM",
                                      "STEP 1", "VEL", "PRESS", "BEND", "CC1", "CC2", "CC4", "CC7"};
const char* const kNoteNames[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
std::string noteName(int n) { return string::f("%s%d", kNoteNames[((n % 12) + 12) % 12], n / 12 - 1); }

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

using Bank = std::array<Pattern, kPatterns>;

// The default bank: the design study's bassline in A1 and its three donors, so the
// module plays on its own and "borrowed hands" is one SOURCE click away.
void seedBank(Bank& b, std::array<bool, kPatterns>& used) {
	for (auto& p : b) p = Pattern{};
	used.fill(false);
	constexpr int notes[16] = {33, 33, 45, 36, 33, 43, 33, 40, 33, 33, 36, 43, 33, 45, 40, 36};
	constexpr int widths[16] = {3, 2, 8, 4, 2, 3, 2, 4, 3, 3, 8, 4, 2, 2, 3, 4};
	constexpr int art[7] = {3, 8, 5, 2, 4, 8, 3};
	constexpr float colour[8] = {0, .6f, -.2f, .25f, -.1f, 1.05f, .28f, .8f};
	Pattern& m = b[0];
	m.length = 16;
	for (int p = 0; p < 16; p++) {
		Cell& c = m.cells[p];
		c.note = notes[p]; c.gate = widths[p] / 8.f; c.tie = widths[p] == 8; c.hits = p == 14 ? 2 : 1;
		c.rest = p == 1 || p == 6 || p == 9 || p == 12; c.glide = p == 3 || p == 11;
		c.accent = (p == 0 || p == 5 || p == 10) ? 1.f : 0.f;
	}
	b[1].length = 7;
	for (int i = 0; i < 7; i++) {
		Cell& c = b[1].cells[i];
		c.note = 45; c.gate = art[i] / 8.f; c.tie = art[i] == 8; c.glide = i == 2 || i == 6; c.hits = i == 3 ? 2 : 1;
	}
	b[2].length = 5;
	for (int i = 0; i < 5; i++) { b[2].cells[i].note = 45; b[2].cells[i].accent = (i == 0 || i == 3) ? 1.f : 0.f; }
	b[3].length = 8;
	for (int j = 0; j < 8; j++) {
		b[3].cells[j].note = 45;
		b[3].cells[j].locks[0] = {LockCutoff, colour[j]};
		b[3].cells[j].locks[1] = {LockWave, .10f + .8f * j / 7};
	}
	for (int i = 0; i < 4; i++) used[i] = true;
}

const char* lockName(int t) {
	static const char* const n[kLockTargets] = {"", "Cutoff (+oct)", "Resonance", "Wave (saw→pulse)", "Pulse width",
	                                            "Mix (→noise)", "Decay", "Glide", "Filter mode"};
	return (t > 0 && t < kLockTargets) ? n[t] : "?";
}

} // namespace

struct Mama64 : Module {
	enum ParamId {
		TUNE_PARAM, WAVE_PARAM, PW_PARAM, VCOMOD_SRC_PARAM, VCOMOD_AMT_PARAM, VCOMOD_DEST_PARAM,
		LFO_RATE_PARAM, LFO_WAVE_PARAM, MIX_PARAM,
		CUTOFF_PARAM, RES_PARAM, VCF_MODE_PARAM, VCFMOD_SRC_PARAM, VCFMOD_AMT_PARAM, VCFMOD_POL_PARAM,
		ATTACK_PARAM, DECAY_PARAM, SUSTAIN_PARAM, VCA_MODE_PARAM, VOLUME_PARAM, GLIDE_PARAM, VCMIX_PARAM,
		ACC_VCF_PARAM, ACC_VCA_PARAM, DRIVE_PARAM, HP_RETURN_PARAM,
		TEMPO_PARAM, STEP_DIV_PARAM, SWING_PARAM, SWING_DIV_PARAM, ORDER_PARAM, CLOCK_KIND_PARAM, PPQN_IN_PARAM,
		PPQN_OUT_PARAM, TEMPO_ROLE_PARAM, CLOCK_SWING_PARAM,
		RUN_PARAM, RESET_PARAM, HOLD_PARAM, MUTE_PARAM, TRANSPOSE_PARAM, TEMPLATE_PARAM, PATTERN_PARAM, QUEUE_PARAM,
		ENUMS(LANE_SRC_PARAM, kLanes), ENUMS(LANE_MODE_PARAM, kLanes), ENUMS(LANE_LEN_PARAM, kLanes),
		ENUMS(LANE_ROT_PARAM, kLanes), ENUMS(LANE_RATE_PARAM, kLanes), ENUMS(LANE_FREEZE_PARAM, kLanes),
		KEEP_RESTS_PARAM,
		PRINT_PARAM, PRINT_LEN_PARAM, AUDITION_PARAM, STORE_SLOT_PARAM, STORE_PARAM, UNDO_PARAM,
		FIELD_PARAM, ENUMS(ASSIGN_PARAM, 4),
		PARAMS_LEN
	};
	enum InputId {
		EXT_INPUT, MIX_CV_INPUT, VCA_CV_INPUT, CUTOFF_INPUT, RES_INPUT, VOCT_INPUT, LINFM_INPUT, VCOMOD_INPUT,
		LFO_RATE_INPUT, MIX1_INPUT, MIX2_INPUT, VCMIX_CTRL_INPUT, MULT_INPUT, GATE_INPUT, TEMPO_INPUT, RUN_INPUT,
		RESET_INPUT, HOLD_INPUT,
		CLOCK_INPUT, ADDRESS_INPUT, PRINT_INPUT, ENUMS(LANE_INPUT, kLanes),
		INPUTS_LEN
	};
	enum OutputId {
		VCA_OUTPUT, NOISE_OUTPUT, VCF_OUTPUT, SAW_OUTPUT, PULSE_OUTPUT, LFO_TRI_OUTPUT, LFO_SQ_OUTPUT, VCMIX_OUTPUT,
		MULT1_OUTPUT, MULT2_OUTPUT, ASSIGN_OUTPUT, EG_OUTPUT, KB_OUTPUT, GATE_OUTPUT,
		STEP_OUTPUT, END_OUTPUT, CLOCK_OUTPUT, ASSIGN2_OUTPUT, ASSIGN3_OUTPUT, ASSIGN4_OUTPUT, BUS_OUTPUT,
		OUTPUTS_LEN
	};
	enum LightId {
		RUN_LIGHT, HOLD_LIGHT, MUTE_LIGHT, WAIT_LIGHT, AUDITION_LIGHT, PRINT_LIGHT, STORE_LIGHT,
		ENUMS(FREEZE_LIGHT, kLanes),
		LIGHTS_LEN
	};

	std::unique_ptr<Instrument> inst{new Instrument};
	dsp::ClockDivider paramDiv, uiDiv;
	dsp::BooleanTrigger printBtn, storeBtn, undoBtn;
	dsp::PulseGenerator printFlash;
	int lastStepDiv = -1;
	float storeArmed = 0.f;  // seconds left to confirm a replacement
	int lastStored = -1;

	// Edits from the UI: a bounded single-producer / single-consumer queue.
	struct Edit {
		int kind = 0;  // 0 cell, 1 length
		int pattern = 0, cell = 0, length = 16;
		Cell value;
	};
	static constexpr int kQueue = 256;
	std::array<Edit, kQueue> queue;
	std::atomic<int> qHead{0}, qTail{0};
	bool push(const Edit& e) {
		const int h = qHead.load(std::memory_order_relaxed), n = (h + 1) % kQueue;
		if (n == qTail.load(std::memory_order_acquire)) return false;
		queue[h] = e;
		qHead.store(n, std::memory_order_release);
		return true;
	}

	// A loaded patch: the whole bank, handed over once. The UI holds the mutex while it writes
	// the hand-off; the audio thread only try-locks.
	std::mutex handOff;
	std::unique_ptr<Bank> pendingBank{new Bank};
	std::array<bool, kPatterns> pendingUsed{};
	Pattern pendingPrint;
	int pendingPrintLength = 0;
	std::atomic<bool> pendingLoad{false};

	// UI snapshot (audio thread writes, UI reads).
	int dCell = 0, dActive = 0;
	std::array<int, kLanes> dLaneCell{}, dLanePattern{};
	bool dRunning = false, dWaiting = false, dHavePrint = false, dTimingChanged = false;
	int dPrintLength = 0;
	float dBpm = 120.f;

	struct MappedQuantity : ParamQuantity {
		std::function<float(float)> f;
		float getDisplayValue() override { return f ? f(getValue()) : getValue(); }
		void setDisplayValue(float) override {}
	};
	template <class F>
	void configMapped(int id, float def, const char* name, const char* unit, F f) {
		MappedQuantity* q = configParam<MappedQuantity>(id, 0.f, 1.f, def, name, unit);
		q->f = f;
	}

	Mama64() {
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, LIGHTS_LEN);
		configParam(TUNE_PARAM, -1.f, 1.f, 0.f, "VCO frequency", " oct");
		configSwitch(WAVE_PARAM, 0.f, 1.f, 0.f, "VCO wave", {"SAW", "PULSE"});
		configParam(PW_PARAM, 0.f, 1.f, 0.5f, "Pulse width", "%", 0.f, 96.f, 2.f);
		configSwitch(VCOMOD_SRC_PARAM, 0.f, 1.f, 0.f, "VCO mod source", {"EG", "LFO"});
		configParam(VCOMOD_AMT_PARAM, 0.f, 1.f, 0.f, "VCO mod amount", "%", 0.f, 100.f);
		configSwitch(VCOMOD_DEST_PARAM, 0.f, 1.f, 0.f, "VCO mod destination", {"FREQ", "PW"});
		configMapped(LFO_RATE_PARAM, 0.5f, "LFO rate", " Hz", [](float v) { return float(0.1 * std::pow(3500.0, double(v))); });
		configSwitch(LFO_WAVE_PARAM, 0.f, 1.f, 0.f, "LFO wave (both mod selectors)", {"TRI", "SQ"});
		configParam(MIX_PARAM, 0.f, 1.f, 0.f, "Mix (VCO → noise / EXT AUDIO)", "%", 0.f, 100.f);
		configMapped(CUTOFF_PARAM, 0.36f, "Cutoff", " Hz", [](float v) { return float(20.0 * std::pow(1000.0, double(v))); });
		configParam(RES_PARAM, 0.f, 1.f, 0.42f, "Resonance", "%", 0.f, 100.f);
		configSwitch(VCF_MODE_PARAM, 0.f, 2.f, 0.f, "Filter mode", {"LP", "CLASSIC HP", "CLEAN HP"});
		configSwitch(VCFMOD_SRC_PARAM, 0.f, 1.f, 0.f, "VCF mod source", {"EG", "LFO"});
		configParam(VCFMOD_AMT_PARAM, 0.f, 1.f, 0.22f, "VCF mod amount", "%", 0.f, 100.f);
		configSwitch(VCFMOD_POL_PARAM, 0.f, 1.f, 1.f, "VCF mod polarity", {"−", "+"});
		configMapped(ATTACK_PARAM, 0.f, "Attack", " ms", [](float v) { return 1000.f * timeFromKnob(v); });
		configMapped(DECAY_PARAM, 0.42f, "Decay", " ms", [](float v) { return 1000.f * timeFromKnob(v); });
		configSwitch(SUSTAIN_PARAM, 0.f, 1.f, 1.f, "Sustain", {"OFF", "ON"});
		configSwitch(VCA_MODE_PARAM, 0.f, 1.f, 0.f, "VCA", {"EG", "ON"});
		configParam(VOLUME_PARAM, 0.f, 1.f, 0.8f, "Volume", "%", 0.f, 100.f);
		configMapped(GLIDE_PARAM, 0.11f, "Glide time", " ms", [](float v) { return 1000.f * glideFromKnob(v); });
		configParam(VCMIX_PARAM, 0.f, 1.f, 0.5f, "VC MIX (MIX 1 → MIX 2)", "%", 0.f, 100.f);
		configParam(ACC_VCF_PARAM, 0.f, 1.f, 0.16f, "Accent → cutoff", "%", 0.f, 100.f);
		configParam(ACC_VCA_PARAM, 0.f, 1.f, 0.3f, "Accent → level", "%", 0.f, 100.f);
		configParam(DRIVE_PARAM, 0.f, 1.f, 0.14f, "Ladder drive", "%", 0.f, 100.f);
		configParam(HP_RETURN_PARAM, 0.f, 1.f, 0.5f, "Classic HP: bass return with resonance (provisional)", "%", 0.f, 100.f);
		configParam(TEMPO_PARAM, 20.f, 300.f, 120.f, "Tempo", " BPM");
		const std::vector<std::string> dn = divisionNames();
		configSwitch(STEP_DIV_PARAM, 0.f, kDivisions - 1, kSixteenth, "Step length", dn);
		configParam(SWING_PARAM, 0.05f, 0.95f, 0.5f, "Swing (share of the pair's first half)", "%", 0.f, 100.f);
		configSwitch(SWING_DIV_PARAM, 0.f, kDivisions - 1, kSixteenth, "Swing interval (half pair)", dn);
		configSwitch(ORDER_PARAM, 0.f, 3.f, 0.f, "Order", {"FWD", "REV", "PEND", "RND"});
		configSwitch(CLOCK_KIND_PARAM, 0.f, 1.f, 0.f, "CLOCK jack", {"PPQN", "ADVANCE"});
		std::vector<std::string> pq;
		for (int v : kPpqnChoices) pq.push_back(string::f("%d PPQN", v));
		configSwitch(PPQN_IN_PARAM, 0.f, 15.f, 3.f, "Clock in", pq);
		configSwitch(PPQN_OUT_PARAM, 0.f, 15.f, 3.f, "Clock out", pq);
		configSwitch(TEMPO_ROLE_PARAM, 0.f, 3.f, 0.f, "TEMPO jack role", {"TEMPO CV", "ADVANCE", "CLOCK", "ADDRESS"});
		configSwitch(CLOCK_SWING_PARAM, 0.f, 1.f, 1.f, "Clock out swing", {"STRAIGHT", "SWUNG"});
		configSwitch(RUN_PARAM, 0.f, 1.f, 1.f, "Run", {"Stopped", "Running"});
		configButton(RESET_PARAM, "Reset to step 1");
		configSwitch(HOLD_PARAM, 0.f, 1.f, 0.f, "Hold (repeat the current step)", {"Off", "Holding"});
		configSwitch(MUTE_PARAM, 0.f, 1.f, 0.f, "Mute (keeps advancing)", {"Off", "Muted"});
		configParam(TRANSPOSE_PARAM, -24.f, 24.f, 0.f, "Transpose", " st");
		paramQuantities[TRANSPOSE_PARAM]->snapEnabled = true;
		configSwitch(TEMPLATE_PARAM, 0.f, 1.f, 1.f, "Template", {"REFERENCE 32", "MAMA64"});
		std::vector<std::string> pn;
		for (int i = 0; i < kPatterns; i++) pn.push_back(patternName(i));
		configSwitch(PATTERN_PARAM, 0.f, kPatterns - 1, 0.f, "Pattern", pn);
		configSwitch(QUEUE_PARAM, 0.f, 1.f, 1.f, "Pattern change", {"AT ONCE", "AT END"});
		std::vector<std::string> sn = {"SELF"};
		for (int i = 0; i < kPatterns; i++) sn.push_back(patternName(i));
		std::vector<std::string> rn;
		for (int i = 0; i < 9; i++) rn.push_back(string::f("%d/%d", kRateNum[i], kRateDen[i]));
		for (int l = 0; l < kLanes; l++) {
			configSwitch(LANE_SRC_PARAM + l, 0.f, kPatterns, 0.f, string::f("%s lane: source pattern", kLaneName[l]), sn);
			configSwitch(LANE_MODE_PARAM + l, 0.f, 1.f, 0.f, string::f("%s lane: reader", kLaneName[l]), {"FOLLOW", "FREE"});
			configParam(LANE_LEN_PARAM + l, 0.f, 64.f, 0.f, string::f("%s lane: length (0 = the pattern's)", kLaneName[l]));
			paramQuantities[LANE_LEN_PARAM + l]->snapEnabled = true;
			configParam(LANE_ROT_PARAM + l, -63.f, 63.f, 0.f, string::f("%s lane: rotation", kLaneName[l]));
			paramQuantities[LANE_ROT_PARAM + l]->snapEnabled = true;
			configSwitch(LANE_RATE_PARAM + l, 0.f, 8.f, 0.f, string::f("%s lane: FREE rate", kLaneName[l]), rn);
			configSwitch(LANE_FREEZE_PARAM + l, 0.f, 1.f, 0.f, string::f("%s lane: freeze", kLaneName[l]), {"Off", "Frozen"});
		}
		configSwitch(KEEP_RESTS_PARAM, 0.f, 1.f, 1.f, "Rests", {"FROM ART", "KEEP RESTS"});
		configButton(PRINT_PARAM, "PRINT: keep the last steps as a pattern");
		configSwitch(PRINT_LEN_PARAM, 0.f, 3.f, 3.f, "Print length", {"8", "16", "32", "64"});
		configSwitch(AUDITION_PARAM, 0.f, 1.f, 0.f, "Audition the print", {"Off", "Auditioning"});
		configSwitch(STORE_SLOT_PARAM, 0.f, kPatterns - 1, 8.f, "Store into", pn);
		configButton(STORE_PARAM, "Store the print (twice to replace a used slot)");
		configButton(UNDO_PARAM, "Undo the last store");
		configSwitch(FIELD_PARAM, 0.f, 4.f, 0.f, "Step editor: drag changes", {"NOTE", "GATE", "HITS", "ACCENT", "PROB"});
		std::vector<std::string> an(kAssignNames, kAssignNames + 16);
		const float assignDefault[4] = {0.f, 1.f, 7.f, 4.f};
		for (int k = 0; k < 4; k++) configSwitch(ASSIGN_PARAM + k, 0.f, 15.f, assignDefault[k], string::f("ASSIGN %d source", k + 1), an);
		const char* ins[INPUTS_LEN] = {"EXT AUDIO (replaces noise in MIX)", "MIX CV", "VCA CV (adds)", "VCF cutoff",
		                               "VCF resonance", "VCO 1V/oct (adds to KB)", "VCO linear FM", "VCO MOD (replaces EG)",
		                               "LFO rate (1V/oct)", "MIX 1 (normal 0 V)", "MIX 2 (normal +5 V)", "VC MIX control",
		                               "MULT", "GATE (triggers the envelope)", "TEMPO (its role: TEMPO JACK switch)",
		                               "RUN/STOP (high runs)", "RESET", "HOLD", "CLOCK", "ADDRESS (step address, ±5 V)",
		                               "PRINT trigger", "PITCH lane address", "ART lane address", "ACC lane address",
		                               "TONE lane address"};
		for (int i = 0; i < INPUTS_LEN; i++) configInput(i, ins[i]);
		const char* outs[OUTPUTS_LEN] = {"VCA (main)", "Noise", "VCF (before the VCA)", "VCO saw", "VCO pulse", "LFO triangle",
		                                 "LFO square", "VC MIX", "MULT 1", "MULT 2", "ASSIGN 1", "EG (0-7.5 V)",
		                                 "KB (pitch with glide)", "GATE", "STEP (a visit)", "END (pattern end)", "CLOCK out",
		                                 "ASSIGN 2", "ASSIGN 3", "ASSIGN 4", "ASSIGN bus (16 channels, in the order of the list)"};
		for (int i = 0; i < OUTPUTS_LEN; i++) configOutput(i, outs[i]);
		paramDiv.setDivision(16);
		uiDiv.setDivision(256);
		seedBank(inst->bank, inst->store.used);
		inst->p.lanesFromParams = true;
		inst->setSampleRate(APP->engine->getSampleRate());
		readParams();
	}

	int sel(int id, int hi) { return clamp((int)std::lround(params[id].getValue()), 0, hi); }
	int activeParam() { return sel(PATTERN_PARAM, kPatterns - 1); }

	void readParams() {
		Params& p = inst->p;
		auto v = [&](int id) { return params[id].getValue(); };
		VoiceParams& vp = p.voice;
		vp.tune = v(TUNE_PARAM);
		vp.wave = float(sel(WAVE_PARAM, 1));
		vp.width = v(PW_PARAM);
		vp.vcoModSource = sel(VCOMOD_SRC_PARAM, 1);
		vp.vcoModAmount = v(VCOMOD_AMT_PARAM);
		vp.vcoModDest = sel(VCOMOD_DEST_PARAM, 1);
		vp.lfoRate = v(LFO_RATE_PARAM);
		vp.lfoWave = sel(LFO_WAVE_PARAM, 1);
		vp.mix = v(MIX_PARAM);
		vp.cutoff = v(CUTOFF_PARAM);
		vp.resonance = v(RES_PARAM);
		vp.filterMode = sel(VCF_MODE_PARAM, 2);
		vp.vcfModSource = sel(VCFMOD_SRC_PARAM, 1);
		vp.vcfModAmount = v(VCFMOD_AMT_PARAM);
		vp.vcfModPolarity = sel(VCFMOD_POL_PARAM, 1) ? 1 : -1;
		vp.sustain = sel(SUSTAIN_PARAM, 1);
		vp.vcaOn = sel(VCA_MODE_PARAM, 1);
		vp.volume = v(VOLUME_PARAM);
		vp.vcMix = v(VCMIX_PARAM);
		vp.accentVcf = v(ACC_VCF_PARAM);
		vp.accentVca = v(ACC_VCA_PARAM);
		vp.drive = v(DRIVE_PARAM);
		vp.hpReturn = v(HP_RETURN_PARAM);
		p.attackKnob = v(ATTACK_PARAM);
		p.decayKnob = v(DECAY_PARAM);
		p.glideKnob = v(GLIDE_PARAM);
		p.bpm = v(TEMPO_PARAM);
		// A new step length resets the swing interval to it (DESIGN.md §5.2); set it again afterwards.
		const int sd = sel(STEP_DIV_PARAM, kDivisions - 1);
		if (lastStepDiv >= 0 && sd != lastStepDiv) params[SWING_DIV_PARAM].setValue(float(sd));
		lastStepDiv = sd;
		p.stepDiv = sd;
		p.swingDiv = sel(SWING_DIV_PARAM, kDivisions - 1);
		p.swing = v(SWING_PARAM);
		p.order = Order(sel(ORDER_PARAM, 3));
		p.clockKind = sel(CLOCK_KIND_PARAM, 1);
		p.ppqnIn = kPpqnChoices[sel(PPQN_IN_PARAM, 15)];
		p.ppqnOut = kPpqnChoices[sel(PPQN_OUT_PARAM, 15)];
		p.tempoRole = sel(TEMPO_ROLE_PARAM, 3);
		p.clockOutSwing = sel(CLOCK_SWING_PARAM, 1);
		p.runButton = sel(RUN_PARAM, 1);
		p.mute = sel(MUTE_PARAM, 1);
		p.transpose = (int)std::lround(v(TRANSPOSE_PARAM));
		p.reference = sel(TEMPLATE_PARAM, 1) == 0;
		p.pattern = activeParam();
		p.queueChange = sel(QUEUE_PARAM, 1);
		for (int l = 0; l < kLanes; l++) {
			Lane& ln = p.lanes[l];
			ln.source = sel(LANE_SRC_PARAM + l, kPatterns) - 1;
			ln.mode = sel(LANE_MODE_PARAM + l, 1) ? LaneMode::Free : LaneMode::Follow;
			ln.length = sel(LANE_LEN_PARAM + l, 64);
			ln.rotation = (int)std::lround(v(LANE_ROT_PARAM + l));
			const int r = sel(LANE_RATE_PARAM + l, 8);
			ln.num = kRateNum[r];
			ln.den = kRateDen[r];
			p.freeze[l] = sel(LANE_FREEZE_PARAM + l, 1);
		}
		p.keepRests = sel(KEEP_RESTS_PARAM, 1);
		static const int lens[4] = {8, 16, 32, 64};
		p.print.length = lens[sel(PRINT_LEN_PARAM, 3)];
		p.audition = sel(AUDITION_PARAM, 1);
		for (int k = 0; k < 4; k++) p.assign[k] = sel(ASSIGN_PARAM + k, 15) + 1;
	}

	void onSampleRateChange(const SampleRateChangeEvent& e) override { inst->setSampleRate(e.sampleRate); }

	void onReset(const ResetEvent& e) override {
		Module::onReset(e);
		auto b = std::make_unique<Bank>();  // banks are ~380 KB: never on the stack
		std::array<bool, kPatterns> used{};
		seedBank(*b, used);
		handOver(*b, used, nullptr, 0);
	}
	void handOver(const Bank& b, const std::array<bool, kPatterns>& used, const Pattern* print, int printLength) {
		std::lock_guard<std::mutex> lock(handOff);
		*pendingBank = b;
		pendingUsed = used;
		pendingPrintLength = print ? printLength : 0;
		if (print) pendingPrint = *print;
		pendingLoad = true;
	}

	void process(const ProcessArgs& args) override {
		Instrument& in = *inst;
		if (pendingLoad.load(std::memory_order_acquire)) {
			std::unique_lock<std::mutex> lock(handOff, std::try_to_lock);
			if (lock.owns_lock()) {
				in.bank = *pendingBank;
				in.store.used = pendingUsed;
				in.store.canUndo = false;
				in.havePending = pendingPrintLength > 0;
				if (in.havePending) {
					in.pending.pattern = pendingPrint;
					in.pending.length = pendingPrintLength;
				}
				pendingLoad = false;
			}
		}
		for (int t = qTail.load(std::memory_order_relaxed); t != qHead.load(std::memory_order_acquire); t = (t + 1) % kQueue) {
			const Edit& e = queue[t];
			const int pi = clamp(e.pattern, 0, kPatterns - 1);
			if (e.kind == 0) in.bank[pi].cells[clamp(e.cell, 0, kCells - 1)] = e.value;
			else in.bank[pi].length = clamp(e.length, 1, kCells);
			in.store.used[pi] = true;
			qTail.store((t + 1) % kQueue, std::memory_order_release);
		}
		if (paramDiv.process()) readParams();

		// Buttons.
		if (printBtn.process(params[PRINT_PARAM].getValue() > 0.5f)) {
			in.doPrint();
			printFlash.trigger(0.2f);
		}
		storeArmed = std::max(0.f, storeArmed - args.sampleTime);
		if (storeBtn.process(params[STORE_PARAM].getValue() > 0.5f) && in.havePending) {
			const int slot = sel(STORE_SLOT_PARAM, kPatterns - 1);
			if (in.store.used[slot] && storeArmed <= 0.f) storeArmed = 3.f;
			else if (in.storePrint(slot, true)) { storeArmed = 0.f; lastStored = slot; }
		}
		if (undoBtn.process(params[UNDO_PARAM].getValue() > 0.5f)) in.store.undoLast(in.bank);

		Jacks j;
		auto v = [&](int id) { return inputs[id].getVoltage(); };
		auto c = [&](int id) { return inputs[id].isConnected(); };
		j.tempo = v(TEMPO_INPUT); j.tempoConn = c(TEMPO_INPUT);
		j.run = v(RUN_INPUT); j.runConn = c(RUN_INPUT);
		j.reset = std::max(v(RESET_INPUT), params[RESET_PARAM].getValue() * 10.f);
		j.hold = std::max(v(HOLD_INPUT), params[HOLD_PARAM].getValue() * 10.f);
		j.gate = v(GATE_INPUT); j.gateConn = c(GATE_INPUT);
		j.clock = v(CLOCK_INPUT); j.clockConn = c(CLOCK_INPUT);
		j.address = v(ADDRESS_INPUT); j.addressConn = c(ADDRESS_INPUT);
		j.print = v(PRINT_INPUT);
		for (int l = 0; l < kLanes; l++) { j.lane[l] = v(LANE_INPUT + l); j.laneConn[l] = c(LANE_INPUT + l); }
		j.mult = v(MULT_INPUT);
		VoiceIn& vi = j.voice;
		vi.voct = v(VOCT_INPUT);
		vi.linFm = v(LINFM_INPUT);
		vi.vcoMod = v(VCOMOD_INPUT); vi.vcoModConnected = c(VCOMOD_INPUT);
		vi.lfoRateCv = v(LFO_RATE_INPUT);
		vi.ext = v(EXT_INPUT); vi.extConnected = c(EXT_INPUT);
		vi.mixCv = v(MIX_CV_INPUT);
		vi.cutoffCv = v(CUTOFF_INPUT);
		vi.resCv = v(RES_INPUT);
		vi.vcaCv = v(VCA_CV_INPUT);
		vi.mix1 = v(MIX1_INPUT); vi.mix1Connected = c(MIX1_INPUT);
		vi.mix2 = v(MIX2_INPUT); vi.mix2Connected = c(MIX2_INPUT);
		vi.vcMixCv = v(VCMIX_CTRL_INPUT);

		const int printsBefore = in.pending.length;
		const bool hadPrint = in.havePending;
		const Outs o = in.process(j);
		if (in.havePending && (!hadPrint || in.pending.length != printsBefore)) printFlash.trigger(0.2f);  // PRINT jack

		outputs[VCA_OUTPUT].setVoltage(o.v.vca);
		outputs[NOISE_OUTPUT].setVoltage(o.v.noise);
		outputs[VCF_OUTPUT].setVoltage(o.v.vcf);
		outputs[SAW_OUTPUT].setVoltage(o.v.saw);
		outputs[PULSE_OUTPUT].setVoltage(o.v.pulse);
		outputs[LFO_TRI_OUTPUT].setVoltage(o.v.lfoTri);
		outputs[LFO_SQ_OUTPUT].setVoltage(o.v.lfoSq);
		outputs[VCMIX_OUTPUT].setVoltage(o.v.vcMix);
		outputs[MULT1_OUTPUT].setVoltage(o.mult);
		outputs[MULT2_OUTPUT].setVoltage(o.mult);
		outputs[ASSIGN_OUTPUT].setVoltage(o.assign[0]);
		outputs[ASSIGN2_OUTPUT].setVoltage(o.assign[1]);
		outputs[ASSIGN3_OUTPUT].setVoltage(o.assign[2]);
		outputs[ASSIGN4_OUTPUT].setVoltage(o.assign[3]);
		outputs[EG_OUTPUT].setVoltage(o.v.eg);
		outputs[KB_OUTPUT].setVoltage(o.v.kb);
		outputs[GATE_OUTPUT].setVoltage(o.gate);
		outputs[STEP_OUTPUT].setVoltage(o.step);
		outputs[END_OUTPUT].setVoltage(o.end);
		outputs[CLOCK_OUTPUT].setVoltage(o.clock);
		outputs[BUS_OUTPUT].channels = 16;  // always 16 (setChannels(16) trips a GCC -Warray-bounds false positive)
		for (int k = 0; k < 16; k++) outputs[BUS_OUTPUT].setVoltage(o.bus[k], k);

		if (uiDiv.process()) {
			const float dt = args.sampleTime * uiDiv.getDivision();
			dCell = o.cell;
			dActive = in.res.audition ? Resolver::kAudition : in.res.active;
			dLaneCell = in.res.lastCell;
			dLanePattern = in.res.lastPattern;
			dRunning = in.tr.running();
			dWaiting = o.waiting;
			dHavePrint = in.havePending;
			dPrintLength = in.pending.length;
			dTimingChanged = in.pending.timingChanged;
			dBpm = float(in.tr.set.bpm);
			lights[RUN_LIGHT].setBrightness(dRunning ? 1.f : 0.f);
			lights[HOLD_LIGHT].setBrightness(in.holdT.high ? 1.f : 0.f);
			lights[MUTE_LIGHT].setBrightness(params[MUTE_PARAM].getValue() > 0.5f ? 1.f : 0.f);
			lights[WAIT_LIGHT].setBrightnessSmooth(o.waiting ? 1.f : 0.f, dt);
			lights[AUDITION_LIGHT].setBrightness(in.res.audition ? 1.f : 0.f);
			lights[PRINT_LIGHT].setBrightness(printFlash.process(dt) ? 1.f : (in.havePending ? 0.25f : 0.f));
			lights[STORE_LIGHT].setBrightness(storeArmed > 0.f ? (std::fmod(storeArmed, 0.5f) < 0.25f ? 1.f : 0.2f) : 0.f);
			for (int l = 0; l < kLanes; l++) lights[FREEZE_LIGHT + l].setBrightness(params[LANE_FREEZE_PARAM + l].getValue() > 0.5f ? 1.f : 0.f);
		}
	}

	// ---- persistence ----
	static json_t* patternToJson(const Pattern& p) {
		json_t* o = json_object();
		json_object_set_new(o, "length", json_integer(p.length));
		json_t* cells = json_array();
		for (const Cell& c : p.cells) {
			json_t* a = json_array();
			json_array_append_new(a, json_integer(c.note));
			json_array_append_new(a, json_real(c.fine));
			json_array_append_new(a, json_boolean(c.rest));
			json_array_append_new(a, json_real(c.gate));
			json_array_append_new(a, json_boolean(c.tie));
			json_array_append_new(a, json_boolean(c.glide));
			json_array_append_new(a, json_integer(c.hits));
			json_array_append_new(a, json_real(c.accent));
			json_array_append_new(a, json_integer(c.prob));
			json_array_append_new(a, json_integer(c.condA));
			json_array_append_new(a, json_integer(c.condB));
			json_t* locks = json_array();
			for (const Lock& l : c.locks) {
				if (!l.target) continue;
				json_array_append_new(locks, json_integer(l.target));
				json_array_append_new(locks, json_real(l.value));
			}
			json_array_append_new(a, locks);
			json_array_append_new(cells, a);
		}
		json_object_set_new(o, "cells", cells);
		return o;
	}
	static bool patternFromJson(json_t* o, Pattern& p) {
		if (!json_is_object(o)) return false;
		p = Pattern{};
		p.length = clamp((int)json_integer_value(json_object_get(o, "length")), 1, kCells);
		json_t* cells = json_object_get(o, "cells");
		for (int i = 0; i < kCells && i < (int)json_array_size(cells); i++) {
			json_t* a = json_array_get(cells, i);
			if (!json_is_array(a) || json_array_size(a) < 11) continue;
			auto num = [&](int k, double d) {
				json_t* x = json_array_get(a, k);
				const double r = json_number_value(x);
				return (json_is_number(x) && std::isfinite(r)) ? r : d;
			};
			Cell& c = p.cells[i];
			c.note = clamp((int)num(0, 48), 0, 127);
			c.fine = clamp((float)num(1, 0), -1.f, 1.f);
			c.rest = json_is_true(json_array_get(a, 2));
			c.gate = clamp((float)num(3, .5), 1e-3f, 1.f);
			c.tie = json_is_true(json_array_get(a, 4));
			c.glide = json_is_true(json_array_get(a, 5));
			c.hits = (uint8_t)clamp((int)num(6, 1), 1, 8);
			c.accent = clamp((float)num(7, 0), 0.f, 1.f);
			c.prob = (uint8_t)clamp((int)num(8, 100), 0, 100);
			c.condA = (uint8_t)clamp((int)num(9, 1), 1, 16);
			c.condB = (uint8_t)clamp((int)num(10, 0), 0, 16);
			json_t* locks = json_array_get(a, 11);
			int n = 0;
			for (size_t k = 0; k + 1 < json_array_size(locks) && n < kLocks; k += 2) {
				const int t = (int)json_integer_value(json_array_get(locks, k));
				const double val = json_number_value(json_array_get(locks, k + 1));
				if (t <= 0 || t >= kLockTargets || !std::isfinite(val)) continue;  // unknown targets are dropped
				c.locks[n++] = {(uint8_t)t, (float)val};
			}
		}
		return true;
	}

	json_t* dataToJson() override {
		std::lock_guard<std::mutex> lock(handOff);
		// A patch loaded while the engine has not run yet still holds its bank in the hand-off.
		const bool pending = pendingLoad.load();
		const Bank& bank = pending ? *pendingBank : inst->bank;
		const auto& used = pending ? pendingUsed : inst->store.used;
		json_t* root = json_object();
		json_object_set_new(root, "version", json_integer(1));
		json_t* pats = json_array();
		for (int i = 0; i < kPatterns; i++) {
			if (!used[i]) continue;
			json_t* o = patternToJson(bank[i]);
			json_object_set_new(o, "slot", json_integer(i));
			json_array_append_new(pats, o);
		}
		json_object_set_new(root, "patterns", pats);
		const int printed = pending ? pendingPrintLength : (inst->havePending ? inst->pending.length : 0);
		if (printed > 0) {
			json_t* o = patternToJson(pending ? pendingPrint : inst->pending.pattern);
			json_object_set_new(o, "printed", json_integer(printed));
			json_object_set_new(root, "print", o);
		}
		json_object_set_new(root, "rackGates", json_boolean(inst->p.rackGates));
		json_object_set_new(root, "wrapTie", json_boolean(inst->p.print.wrapTie));
		json_object_set_new(root, "pickup", json_boolean(inst->p.print.pickup));
		json_object_set_new(root, "cvOnlyAccent", json_boolean(inst->p.cvOnlyAccent));
		json_object_set_new(root, "addressRatchets", json_boolean(inst->p.addressRatchets));
		return root;
	}

	void dataFromJson(json_t* root) override {
		auto b = std::make_unique<Bank>();
		std::array<bool, kPatterns> used{};
		json_t* pats = json_object_get(root, "patterns");
		for (size_t k = 0; k < json_array_size(pats); k++) {
			json_t* o = json_array_get(pats, k);
			const int slot = (int)json_integer_value(json_object_get(o, "slot"));
			if (slot < 0 || slot >= kPatterns) continue;
			if (patternFromJson(o, (*b)[slot])) used[slot] = true;
		}
		Pattern print;
		int printed = 0;
		if (json_t* o = json_object_get(root, "print"))
			if (patternFromJson(o, print)) printed = clamp((int)json_integer_value(json_object_get(o, "printed")), 0, kCells);
		if (json_t* x = json_object_get(root, "rackGates")) inst->p.rackGates = json_is_true(x);
		if (json_t* x = json_object_get(root, "wrapTie")) inst->p.print.wrapTie = json_is_true(x);
		if (json_t* x = json_object_get(root, "pickup")) inst->p.print.pickup = json_is_true(x);
		if (json_t* x = json_object_get(root, "cvOnlyAccent")) inst->p.cvOnlyAccent = json_is_true(x);
		if (json_t* x = json_object_get(root, "addressRatchets")) inst->p.addressRatchets = json_is_true(x);
		handOver(*b, used, printed > 0 ? &print : nullptr, printed);
	}

	// The pattern as the UI should show it (the hand-off while a load is pending).
	const Pattern& viewPattern(int i) const {
		if (i == Resolver::kAudition) return inst->pending.pattern;
		if (pendingLoad.load()) return (*pendingBank)[i];
		return inst->bank[clamp(i, 0, kPatterns - 1)];
	}
	void editCell(int pattern, int cell, const Cell& c) {
		Edit e;
		e.kind = 0;
		e.pattern = pattern;
		e.cell = cell;
		e.value = c;
		push(e);
	}
	void editLength(int pattern, int length) {
		Edit e;
		e.kind = 1;
		e.pattern = pattern;
		e.length = length;
		push(e);
	}
};

// Undo for step edits (Rack's history): the cell before and after.
struct CellAction : history::ModuleAction {
	int pattern = 0, cell = 0;
	Cell before, after;
	void undo() override {
		if (Mama64* m = dynamic_cast<Mama64*>(APP->engine->getModule(moduleId))) m->editCell(pattern, cell, before);
	}
	void redo() override {
		if (Mama64* m = dynamic_cast<Mama64*>(APP->engine->getModule(moduleId))) m->editCell(pattern, cell, after);
	}
};

static void commitCell(Mama64* m, int pattern, int cell, const Cell& before, const Cell& after, const std::string& what) {
	m->editCell(pattern, cell, after);
	CellAction* a = new CellAction;
	a->moduleId = m->id;
	a->name = "MAMA64 " + what;
	a->pattern = pattern;
	a->cell = cell;
	a->before = before;
	a->after = after;
	APP->history->push(a);
}

// The 16 tactile steps of the page being edited. Drag: the DRAG EDITS value. Click: rest on/off.
// Shift-click: tie out. Ctrl-click: glide in. Alt-click: the pattern ends here. Right-click: all of it.
struct StepEditor : widget::OpaqueWidget {
	Mama64* module = nullptr;
	int* page = nullptr;
	int dragCell = -1;
	Cell dragStart;
	Cell dragNow;
	float dragAcc = 0.f;
	bool dragged = false;

	int activePattern() const { return module ? module->activeParam() : 0; }
	int cellAt(Vec p) const { return clamp(int(p.x / (box.size.x / 16.f)), 0, 15) + 16 * (page ? *page : 0); }

	void draw(const DrawArgs& args) override {
		const float cw = box.size.x / 16.f, h = box.size.y;
		std::shared_ptr<window::Font> font = APP->window->loadFont(asset::system("res/fonts/DejaVuSans.ttf"));
		Pattern demo;
		const Pattern* pat = &demo;
		int play = -1;
		const int pg = page ? *page : 0;
		if (module) pat = &module->viewPattern(activePattern());
		else
			for (int i = 0; i < 16; i++) { demo.cells[i].note = 33 + (i * 7) % 13; demo.cells[i].gate = (1 + i % 8) / 8.f; }
		if (module && module->dActive == activePattern()) play = module->dCell;
		for (int k = 0; k < 16; k++) {
			const int i = pg * 16 + k;
			const Cell& c = pat->cells[i];
			const float x = k * cw;
			const bool inside = i < pat->length;
			nvgBeginPath(args.vg);
			nvgRoundedRect(args.vg, x + 0.6f, 0, cw - 1.2f, h, 2.f);
			nvgFillColor(args.vg, i == play ? nvgRGB(0x4a, 0x2e, 0x38) : (inside ? nvgRGB(0x26, 0x29, 0x2e) : nvgRGB(0x18, 0x1a, 0x1d)));
			nvgFill(args.vg);
			if (k % 4 == 0) {
				nvgBeginPath(args.vg);
				nvgRect(args.vg, x + 0.6f, h - 1.2f, cw - 1.2f, 1.2f);
				nvgFillColor(args.vg, nvgRGB(0x44, 0x48, 0x4e));
				nvgFill(args.vg);
			}
			const NVGcolor ink = c.rest ? nvgRGB(0x55, 0x5a, 0x60) : (inside ? kWhite : kDim);
			if (font) {
				nvgFontFaceId(args.vg, font->handle);
				nvgTextAlign(args.vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
				nvgFontSize(args.vg, 10.f);
				nvgFillColor(args.vg, ink);
				nvgText(args.vg, x + cw / 2, h * 0.30f, c.rest ? "-" : noteName(c.note).c_str(), nullptr);
				nvgFontSize(args.vg, 7.f);
				nvgFillColor(args.vg, kDim);
				std::string sub = c.hits > 1 ? string::f("x%d", c.hits) : "";
				if (c.prob < 100) sub += string::f(" %d%%", c.prob);
				if (c.condB) sub += string::f(" %d:%d", c.condA, c.condB);
				nvgText(args.vg, x + cw / 2, h * 0.84f, sub.c_str(), nullptr);
				nvgFontSize(args.vg, 8.f);
				nvgFillColor(args.vg, kAmber);
				if (c.glide) nvgText(args.vg, x + 5.f, h * 0.30f, "/", nullptr);
				if (c.tie) nvgText(args.vg, x + cw - 5.f, h * 0.30f, ">", nullptr);
				nvgFontSize(args.vg, 6.f);
				nvgFillColor(args.vg, nvgRGB(0x60, 0x64, 0x6a));
				nvgText(args.vg, x + cw / 2, h * 0.06f + 4.f, string::f("%d", i + 1).c_str(), nullptr);
			}
			if (!c.rest) {  // gate bar (amber when tied)
				nvgBeginPath(args.vg);
				nvgRect(args.vg, x + 2.f, h * 0.55f, (cw - 4.f) * c.gate, h * 0.10f);
				nvgFillColor(args.vg, c.tie ? kAmber : nvgRGB(0xc8, 0xc8, 0xc8));
				nvgFill(args.vg);
			}
			if (c.accent > 0.f) {  // accent along the top edge
				nvgBeginPath(args.vg);
				nvgRect(args.vg, x + 2.f, 0.6f, (cw - 4.f) * c.accent, 2.2f);
				nvgFillColor(args.vg, kRose);
				nvgFill(args.vg);
			}
			int nl = 0;
			for (const Lock& l : c.locks) nl += l.target != 0;
			for (int d = 0; d < nl; d++) {  // one teal dot per lock
				nvgBeginPath(args.vg);
				nvgCircle(args.vg, x + cw - 3.5f - 2.8f * d, h * 0.72f, 1.0f);
				nvgFillColor(args.vg, kTeal);
				nvgFill(args.vg);
			}
			if (module)  // where each lane read on the latest visit, in this pattern
				for (int l = 0; l < kLanes; l++) {
					if (module->dLanePattern[l] == activePattern() && module->dLaneCell[l] == i) {
						nvgBeginPath(args.vg);
						nvgRect(args.vg, x + 1.f + l * (cw - 2.f) / 4.f, h - 3.6f, (cw - 2.f) / 4.f - 0.6f, 2.f);
						nvgFillColor(args.vg, kLaneColour[l]);
						nvgFill(args.vg);
					}
				}
		}
	}

	void onButton(const ButtonEvent& e) override {
		if (!module) return;
		const int i = cellAt(e.pos);
		const int pat = activePattern();
		if (e.action == GLFW_PRESS && e.button == GLFW_MOUSE_BUTTON_RIGHT) {
			e.consume(this);
			openMenu(pat, i);
			return;
		}
		if (e.button != GLFW_MOUSE_BUTTON_LEFT) return;
		if (e.action == GLFW_PRESS) {
			e.consume(this);
			dragCell = i;
			dragStart = dragNow = module->viewPattern(pat).cells[i];
			dragAcc = 0.f;
			dragged = false;
			const int mods = e.mods & RACK_MOD_MASK;
			if (mods == GLFW_MOD_ALT) {
				module->editLength(pat, i + 1);
				dragCell = -1;
			}
			else if (mods == GLFW_MOD_SHIFT || mods == RACK_MOD_CTRL) {
				Cell c = dragStart;
				if (mods == GLFW_MOD_SHIFT) c.tie = !c.tie;
				else c.glide = !c.glide;
				commitCell(module, pat, i, dragStart, c, mods == GLFW_MOD_SHIFT ? "tie" : "glide");
				dragCell = -1;
			}
		}
		else if (e.action == GLFW_RELEASE && dragCell >= 0) {
			if (!dragged) {
				Cell c = dragStart;
				c.rest = !c.rest;
				commitCell(module, pat, dragCell, dragStart, c, "rest");
			}
			else {
				commitCell(module, pat, dragCell, dragStart, dragNow, "step");
			}
			dragCell = -1;
		}
	}
	void onDragStart(const DragStartEvent& e) override {
		if (e.button == GLFW_MOUSE_BUTTON_LEFT) e.consume(this);
	}
	void onDragMove(const DragMoveEvent& e) override {
		if (!module || dragCell < 0) return;
		dragAcc -= e.mouseDelta.y;
		const int field = clamp((int)std::lround(module->params[Mama64::FIELD_PARAM].getValue()), 0, 4);
		static const float pxPerUnit[5] = {6.f, 10.f, 14.f, 1.5f, 1.5f};
		const int steps = int(dragAcc / pxPerUnit[field]);
		if (steps == 0 && !dragged) return;
		dragged = true;
		Cell c = dragStart;
		switch (field) {
			case 0: c.note = clamp(dragStart.note + steps, 0, 127); c.rest = false; break;
			case 1: c.gate = clamp(std::round(dragStart.gate * 8.f + steps) / 8.f, 0.125f, 1.f); break;
			case 2: c.hits = (uint8_t)clamp(int(dragStart.hits) + steps, 1, 8); break;
			case 3: c.accent = clamp(dragStart.accent + steps * 0.01f, 0.f, 1.f); break;
			default: c.prob = (uint8_t)clamp(int(dragStart.prob) + steps, 0, 100); break;
		}
		dragNow = c;
		module->editCell(activePattern(), dragCell, c);
	}

	void openMenu(int pat, int i) {
		Mama64* m = module;
		const Cell c0 = m->viewPattern(pat).cells[i];
		ui::Menu* menu = createMenu();
		menu->addChild(createMenuLabel(string::f("%s step %d", patternName(pat).c_str(), i + 1)));
		auto edit = [m, pat, i](const std::string& what, std::function<void(Cell&)> f) {
			Cell c = m->viewPattern(pat).cells[i];
			const Cell b = c;
			f(c);
			commitCell(m, pat, i, b, c, what);
		};
		menu->addChild(createCheckMenuItem("Rest", "", [=]() { return m->viewPattern(pat).cells[i].rest; },
		                                   [=]() { edit("rest", [](Cell& c) { c.rest = !c.rest; }); }));
		menu->addChild(createCheckMenuItem("Tie into the next step", "", [=]() { return m->viewPattern(pat).cells[i].tie; },
		                                   [=]() { edit("tie", [](Cell& c) { c.tie = !c.tie; }); }));
		menu->addChild(createCheckMenuItem("Glide into this step", "", [=]() { return m->viewPattern(pat).cells[i].glide; },
		                                   [=]() { edit("glide", [](Cell& c) { c.glide = !c.glide; }); }));
		menu->addChild(createSubmenuItem("Hits", string::f("%d", c0.hits), [=](ui::Menu* sub) {
			for (int h = 1; h <= 8; h++)
				sub->addChild(createCheckMenuItem(string::f("%d", h), "", [=]() { return m->viewPattern(pat).cells[i].hits == h; },
				                                  [=]() { edit("hits", [h](Cell& c) { c.hits = (uint8_t)h; }); }));
		}));
		menu->addChild(createSubmenuItem("Gate", string::f("%d/8", (int)std::lround(c0.gate * 8)), [=](ui::Menu* sub) {
			for (int g = 1; g <= 8; g++)
				sub->addChild(createCheckMenuItem(string::f("%d/8", g), "",
				                                  [=]() { return (int)std::lround(m->viewPattern(pat).cells[i].gate * 8) == g; },
				                                  [=]() { edit("gate", [g](Cell& c) { c.gate = g / 8.f; }); }));
		}));
		menu->addChild(createSubmenuItem("Condition", c0.condB ? string::f("%d:%d", c0.condA, c0.condB) : "always", [=](ui::Menu* sub) {
			const int opts[10][2] = {{1, 0}, {1, 2}, {2, 2}, {1, 3}, {2, 3}, {3, 3}, {1, 4}, {2, 4}, {3, 4}, {4, 4}};
			for (auto& o : opts) {
				const int a = o[0], bb = o[1];
				sub->addChild(createCheckMenuItem(bb ? string::f("%d:%d (loop %d of every %d)", a, bb, a, bb) : std::string("Always"), "",
				                                  [=]() { const Cell& c = m->viewPattern(pat).cells[i]; return c.condB == bb && (bb == 0 || c.condA == a); },
				                                  [=]() { edit("condition", [a, bb](Cell& c) { c.condA = (uint8_t)a; c.condB = (uint8_t)bb; }); }));
			}
		}));
		menu->addChild(new MenuSeparator);
		menu->addChild(createMenuLabel("Locks: this step only, the live knob elsewhere"));
		for (int t = 1; t < kLockTargets; t++) {
			int slot = -1;
			for (int k = 0; k < kLocks; k++) if (c0.locks[k].target == t) slot = k;
			if (slot >= 0) {
				menu->addChild(createMenuItem(string::f("Remove the %s lock", lockName(t)), string::f("%.2f", c0.locks[slot].value),
				                              [=]() { edit("lock", [t](Cell& c) { for (Lock& l : c.locks) if (l.target == t) l = Lock{}; }); }));
			}
			else {
				// Locks the knob as it is now (cutoff: +0 octaves; set the offset below).
				const float val = t == LockCutoff ? 0.f : m->inst->knobOf(t);
				menu->addChild(createMenuItem(string::f("Lock %s here", lockName(t)), "", [=]() {
					edit("lock", [t, val](Cell& c) {
						for (Lock& l : c.locks)
							if (!l.target) { l = {(uint8_t)t, val}; break; }
					});
				}));
			}
		}
		menu->addChild(createSubmenuItem("Cutoff lock offset", "", [=](ui::Menu* sub) {
			for (float o : {-2.f, -1.f, -0.5f, 0.f, 0.5f, 1.f, 2.f})
				sub->addChild(createMenuItem(string::f("%+.1f oct", o), "", [=]() {
					edit("lock", [o](Cell& c) {
						bool done = false;
						for (Lock& l : c.locks) if (l.target == LockCutoff) { l.value = o; done = true; }
						for (Lock& l : c.locks) if (!done && !l.target) { l = {LockCutoff, o}; done = true; }
					});
				}));
		}));
		menu->addChild(new MenuSeparator);
		menu->addChild(createMenuItem("The pattern ends here", string::f("now %d", m->viewPattern(pat).length), [=]() { m->editLength(pat, i + 1); }));
		menu->addChild(createMenuItem("Clear this step", "", [=]() { edit("clear", [](Cell& c) { c = Cell{}; }); }));
	}
};

// All 64 cells of the active pattern; click a row to edit that page.
struct Overview : widget::OpaqueWidget {
	Mama64* module = nullptr;
	int* page = nullptr;
	void draw(const DrawArgs& args) override {
		const float cw = box.size.x / 16.f, rh = box.size.y / 4.f;
		const int pat = module ? module->activeParam() : 0;
		Pattern demo;
		const Pattern& p = module ? module->viewPattern(pat) : demo;
		const int play = (module && module->dActive == pat) ? module->dCell : -1;
		for (int i = 0; i < kCells; i++) {
			const int r = i / 16, k = i % 16;
			const Cell& c = p.cells[i];
			nvgBeginPath(args.vg);
			nvgRect(args.vg, k * cw + 0.3f, r * rh + 0.3f, cw - 0.6f, rh - 0.6f);
			NVGcolor col = i >= p.length ? nvgRGB(0x1a, 0x1c, 0x1f) : (c.rest ? nvgRGB(0x30, 0x33, 0x38) : nvgRGB(0x8a, 0x8e, 0x94));
			if (i == play) col = kRose;
			nvgFillColor(args.vg, col);
			nvgFill(args.vg);
		}
		if (page) {
			nvgBeginPath(args.vg);
			nvgRect(args.vg, 0.2f, *page * rh + 0.2f, box.size.x - 0.4f, rh - 0.4f);
			nvgStrokeColor(args.vg, kAmber);
			nvgStrokeWidth(args.vg, 0.8f);
			nvgStroke(args.vg);
		}
	}
	void onButton(const ButtonEvent& e) override {
		if (e.action == GLFW_PRESS && e.button == GLFW_MOUSE_BUTTON_LEFT && page) {
			*page = clamp(int(e.pos.y / (box.size.y / 4.f)), 0, 3);
			e.consume(this);
		}
	}
};

struct Mama64Widget : ModuleWidget {
	int page = 0;

	explicit Mama64Widget(Mama64* module) {
		using M = Mama64;
		setModule(module);
		setPanel(createPanel(asset::plugin(pluginInstance, "mama64/res/Mama64.svg")));
		addLabel(this, Vec(16.f, 4.4f), "MAMA64", 10.f, kWhite);
		addLabel(this, Vec(268.f, 4.4f), "d0pe.labs", 6.5f, kRose);

		auto knob = [&](float x, float y, int id, const char* label) {
			addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(x, y)), module, id));
			addLabel(this, Vec(x, y + 7.4f), label, 5.6f);
		};
		auto small = [&](float x, float y, int id, const char* label) {
			addParam(createParamCentered<RoundSmallBlackKnob>(mm2px(Vec(x, y)), module, id));
			if (label[0]) addLabel(this, Vec(x, y + 6.f), label, 5.f, kDim);
		};
		auto trim = [&](float x, float y, int id, const char* label = nullptr) {
			addParam(createParamCentered<Trimpot>(mm2px(Vec(x, y)), module, id));
			if (label) addLabel(this, Vec(x, y + 4.6f), label, 4.6f, kDim);
		};
		auto text = [&](float x, float y, float w, int id, float fs = 3.8f) {
			addTextSwitch(this, Vec(x, y), Vec(w, 4.6f), module, id, nullptr, fs + 1.2f);  // as RACKTRAVOX: legible at 100 %
		};
		auto caption = [&](float x, float y, const char* t) { addLabel(this, Vec(x, y), t, 4.6f, kDim); };
		auto header = [&](float x, float y, const char* t) { addLabel(this, Vec(x, y), t, 5.2f, kRose); };

		// ---- Row 1: the voice ----
		header(32.f, 12.6f, "VCO");
		knob(9.f, 20.f, M::TUNE_PARAM, "FREQ");
		text(21.f, 18.f, 11.f, M::WAVE_PARAM); caption(21.f, 22.6f, "WAVE");
		small(32.f, 19.f, M::PW_PARAM, "PW");
		text(44.f, 16.4f, 9.f, M::VCOMOD_SRC_PARAM); text(44.f, 21.6f, 9.f, M::VCOMOD_DEST_PARAM); caption(44.f, 26.f, "MOD");
		small(55.f, 19.f, M::VCOMOD_AMT_PARAM, "AMT");
		header(73.5f, 12.6f, "LFO");
		small(68.f, 19.f, M::LFO_RATE_PARAM, "RATE");
		text(79.f, 19.f, 8.f, M::LFO_WAVE_PARAM); caption(79.f, 23.6f, "WAVE");
		header(94.f, 12.6f, "MIX");
		knob(94.f, 20.f, M::MIX_PARAM, "VCO↔NOISE");
		header(140.f, 12.6f, "VCF");
		knob(113.f, 20.f, M::CUTOFF_PARAM, "CUTOFF");
		knob(128.f, 20.f, M::RES_PARAM, "RES");
		text(144.f, 18.f, 19.f, M::VCF_MODE_PARAM); caption(144.f, 22.6f, "MODE");
		text(160.f, 16.4f, 9.f, M::VCFMOD_SRC_PARAM); text(160.f, 21.6f, 9.f, M::VCFMOD_POL_PARAM, 4.4f); caption(160.f, 26.f, "MOD");
		small(171.f, 19.f, M::VCFMOD_AMT_PARAM, "AMT");
		header(197.f, 12.6f, "EG");
		small(185.f, 19.f, M::ATTACK_PARAM, "ATTACK");
		small(197.f, 19.f, M::DECAY_PARAM, "DECAY");
		text(209.f, 18.f, 10.f, M::SUSTAIN_PARAM); caption(209.f, 22.6f, "SUSTAIN");
		header(250.f, 12.6f, "OUTPUT");
		text(224.f, 18.f, 9.f, M::VCA_MODE_PARAM); caption(224.f, 22.6f, "VCA");
		knob(238.f, 20.f, M::VOLUME_PARAM, "VOLUME");
		small(252.f, 19.f, M::GLIDE_PARAM, "GLIDE");
		small(264.f, 19.f, M::VCMIX_PARAM, "VC MIX");
		small(276.f, 19.f, M::DRIVE_PARAM, "DRIVE");

		// ---- Row 2: accent, timing, transport, pattern ----
		header(19.f, 31.6f, "ACCENT");
		trim(8.f, 37.f, M::ACC_VCF_PARAM, "→VCF");
		trim(19.f, 37.f, M::ACC_VCA_PARAM, "→VCA");
		trim(30.f, 37.f, M::HP_RETURN_PARAM, "HP RET");
		header(90.f, 31.6f, "TIME");
		small(45.f, 37.f, M::TEMPO_PARAM, "BPM");
		text(58.f, 35.5f, 10.f, M::STEP_DIV_PARAM); caption(58.f, 40.f, "STEP");
		small(70.f, 37.f, M::SWING_PARAM, "SWING");
		text(82.f, 35.5f, 10.f, M::SWING_DIV_PARAM); caption(82.f, 40.f, "PAIR");
		text(94.f, 35.5f, 10.f, M::ORDER_PARAM); caption(94.f, 40.f, "ORDER");
		text(108.f, 35.5f, 15.f, M::TEMPO_ROLE_PARAM, 3.4f); caption(108.f, 40.f, "TEMPO JACK");
		text(123.f, 33.4f, 14.f, M::CLOCK_KIND_PARAM, 3.4f); text(123.f, 38.f, 14.f, M::PPQN_IN_PARAM, 3.4f); caption(123.f, 42.2f, "CLOCK IN");
		text(138.f, 33.4f, 14.f, M::PPQN_OUT_PARAM, 3.4f); text(138.f, 38.f, 14.f, M::CLOCK_SWING_PARAM, 3.4f); caption(138.f, 42.2f, "CLOCK OUT");
		addChild(createLightCentered<SmallLight<YellowLight>>(mm2px(Vec(115.5f, 33.4f)), module, M::WAIT_LIGHT));
		header(173.f, 31.6f, "TRANSPORT");
		addParam(createLightParamCentered<VCVLightLatch<MediumSimpleLight<GreenLight>>>(mm2px(Vec(153.f, 36.5f)), module, M::RUN_PARAM, M::RUN_LIGHT));
		caption(153.f, 41.f, "RUN");
		addParam(createParamCentered<VCVButton>(mm2px(Vec(163.f, 36.5f)), module, M::RESET_PARAM));
		caption(163.f, 41.f, "RESET");
		addParam(createLightParamCentered<VCVLightLatch<MediumSimpleLight<WhiteLight>>>(mm2px(Vec(173.f, 36.5f)), module, M::HOLD_PARAM, M::HOLD_LIGHT));
		caption(173.f, 41.f, "HOLD");
		addParam(createLightParamCentered<VCVLightLatch<MediumSimpleLight<RedLight>>>(mm2px(Vec(183.f, 36.5f)), module, M::MUTE_PARAM, M::MUTE_LIGHT));
		caption(183.f, 41.f, "MUTE");
		small(195.f, 37.f, M::TRANSPOSE_PARAM, "TRANSP");
		text(212.f, 36.5f, 22.f, M::TEMPLATE_PARAM, 3.6f); caption(212.f, 41.f, "TEMPLATE");
		header(254.f, 31.6f, "PATTERN");
		small(234.f, 37.f, M::PATTERN_PARAM, "");
		addDyn(this, Vec(248.f, 36.f), 14.f, [module]() {
			return module ? patternName(module->activeParam()) : std::string("A1");
		}, 9.f, kWhite);
		addDyn(this, Vec(248.f, 41.f), 22.f, [module]() {
			if (!module) return std::string("16 steps");
			const int p = module->activeParam();
			if (module->dActive == Resolver::kAudition) return std::string("auditioning the print");
			if (module->dActive != p) return string::f("next · now %s", patternName(module->dActive).c_str());
			return string::f("%d steps", module->viewPattern(p).length);
		}, 4.2f, kDim);
		text(270.f, 36.5f, 14.f, M::QUEUE_PARAM, 3.4f); caption(270.f, 41.f, "CHANGE");

		// ---- Lanes ----
		header(56.f, 46.4f, "LANES");
		caption(30.f, 50.4f, "SOURCE"); caption(46.f, 50.4f, "READER"); caption(60.f, 50.4f, "LEN");
		caption(71.f, 50.4f, "ROT"); caption(84.f, 50.4f, "RATE"); caption(97.f, 50.4f, "FREEZE");
		for (int l = 0; l < kLanes; l++) {
			const float y = 55.f + 6.2f * l;
			addLabel(this, Vec(12.f, y), kLaneName[l], 5.2f, kLaneColour[l]);
			text(30.f, y, 13.f, M::LANE_SRC_PARAM + l, 3.8f);
			text(46.f, y, 13.f, M::LANE_MODE_PARAM + l, 3.6f);
			trim(60.f, y, M::LANE_LEN_PARAM + l);
			trim(71.f, y, M::LANE_ROT_PARAM + l);
			text(84.f, y, 10.f, M::LANE_RATE_PARAM + l, 3.6f);
			addParam(createLightParamCentered<VCVLightLatch<SmallSimpleLight<YellowLight>>>(mm2px(Vec(97.f, y)), module, M::LANE_FREEZE_PARAM + l, M::FREEZE_LIGHT + l));
		}
		text(122.f, 56.f, 24.f, M::KEEP_RESTS_PARAM, 3.6f);
		caption(122.f, 60.4f, "RESTS");
		addDyn(this, Vec(122.f, 66.f), 40.f, [module]() {
			if (!module) return std::string("A1/1 · A1/1 · A1/1 · A1/1");
			std::string s;
			for (int l = 0; l < kLanes; l++) {
				const int p = module->dLanePattern[l];
				s += (l ? " · " : "") + (p == Resolver::kAudition ? std::string("PR") : patternName(p)) + string::f("/%d", module->dLaneCell[l] % 64 + 1);
			}
			return s;
		}, 3.9f, kWhite);
		caption(122.f, 70.f, "where each lane read");

		// ---- PRINT ----
		header(196.f, 46.4f, "PRINT 64");
		addParam(createLightParamCentered<VCVLightButton<LargeSimpleLight<RedLight>>>(mm2px(Vec(152.f, 57.f)), module, M::PRINT_PARAM, M::PRINT_LIGHT));
		caption(152.f, 63.4f, "PRINT");
		text(166.f, 55.4f, 9.f, M::PRINT_LEN_PARAM, 4.2f); caption(166.f, 60.f, "LAST");
		addParam(createLightParamCentered<VCVLightLatch<MediumSimpleLight<GreenLight>>>(mm2px(Vec(180.f, 56.f)), module, M::AUDITION_PARAM, M::AUDITION_LIGHT));
		caption(180.f, 60.6f, "AUDITION");
		small(195.f, 56.f, M::STORE_SLOT_PARAM, "");
		addDyn(this, Vec(206.f, 55.6f), 12.f, [module]() {
			return module ? patternName(clamp((int)std::lround(module->params[M::STORE_SLOT_PARAM].getValue()), 0, kPatterns - 1)) : std::string("B1");
		}, 7.f, kWhite);
		caption(200.f, 61.4f, "INTO");
		addParam(createLightParamCentered<VCVLightButton<MediumSimpleLight<YellowLight>>>(mm2px(Vec(220.f, 56.f)), module, M::STORE_PARAM, M::STORE_LIGHT));
		caption(220.f, 60.6f, "STORE");
		addParam(createParamCentered<VCVButton>(mm2px(Vec(232.f, 56.f)), module, M::UNDO_PARAM));
		caption(232.f, 60.6f, "UNDO");
		addDyn(this, Vec(212.f, 67.f), 124.f, [module]() {
			if (!module) return std::string("hear it, PRINT, audition, store");
			if (module->storeArmed > 0.f)
				return string::f("%s holds a pattern: STORE again to replace it",
				                 patternName(clamp((int)std::lround(module->params[M::STORE_SLOT_PARAM].getValue()), 0, kPatterns - 1)).c_str());
			if (!module->dHavePrint) return std::string("nothing printed yet: hear a phrase you like, press PRINT");
			std::string s = string::f("printed %d steps", module->dPrintLength);
			if (module->dTimingChanged) s += " · the timing changed inside";
			if (module->lastStored >= 0) s += " · last stored in " + patternName(module->lastStored);
			return s;
		}, 4.4f, kAmber);
		caption(212.f, 71.4f, "PRINT keeps what you just heard as an ordinary pattern");

		// ---- Step editor ----
		text(14.f, 79.6f, 18.f, M::FIELD_PARAM, 4.2f);
		caption(14.f, 83.6f, "DRAG EDITS");
		Overview* ov = new Overview;
		ov->module = module;
		ov->page = &page;
		ov->box.pos = mm2px(Vec(4.f, 86.f));
		ov->box.size = mm2px(Vec(20.f, 7.f));
		addChild(ov);
		StepEditor* ed = new StepEditor;
		ed->module = module;
		ed->page = &page;
		ed->box.pos = mm2px(Vec(27.f, 76.5f));
		ed->box.size = mm2px(Vec(254.f, 17.f));
		addChild(ed);

		// ---- Patchbay: three rows of 16 ----
		auto jx = [](int c) { return 10.f + 17.6f * float(c); };
		struct J { int id; const char* label; bool out; int assign; };
		const J rowA[16] = {{M::EXT_INPUT, "EXT AUDIO", false, -1}, {M::MIX_CV_INPUT, "MIX CV", false, -1}, {M::VCA_CV_INPUT, "VCA CV", false, -1},
		                    {M::CUTOFF_INPUT, "CUTOFF", false, -1}, {M::RES_INPUT, "RES", false, -1}, {M::VOCT_INPUT, "1V/OCT", false, -1},
		                    {M::LINFM_INPUT, "LIN FM", false, -1}, {M::VCOMOD_INPUT, "VCO MOD", false, -1}, {M::LFO_RATE_INPUT, "LFO RATE", false, -1},
		                    {M::MIX1_INPUT, "MIX 1", false, -1}, {M::MIX2_INPUT, "MIX 2", false, -1}, {M::VCMIX_CTRL_INPUT, "VC MIX CTRL", false, -1},
		                    {M::MULT_INPUT, "MULT", false, -1}, {M::GATE_INPUT, "GATE", false, -1}, {M::LANE_INPUT + 0, "PITCH ADR", false, -1},
		                    {M::LANE_INPUT + 1, "ART ADR", false, -1}};
		const J rowB[16] = {{M::LANE_INPUT + 2, "ACC ADR", false, -1}, {M::LANE_INPUT + 3, "TONE ADR", false, -1}, {M::TEMPO_INPUT, "TEMPO", false, -1},
		                    {M::RUN_INPUT, "RUN/STOP", false, -1}, {M::RESET_INPUT, "RESET", false, -1}, {M::HOLD_INPUT, "HOLD", false, -1},
		                    {M::CLOCK_INPUT, "CLOCK", false, -1}, {M::ADDRESS_INPUT, "ADDRESS", false, -1}, {M::PRINT_INPUT, "PRINT", false, -1},
		                    {M::STEP_OUTPUT, "STEP", true, -1}, {M::END_OUTPUT, "END", true, -1}, {M::CLOCK_OUTPUT, "CLOCK", true, -1},
		                    {M::ASSIGN_OUTPUT, "", true, 0}, {M::ASSIGN2_OUTPUT, "", true, 1}, {M::ASSIGN3_OUTPUT, "", true, 2},
		                    {M::ASSIGN4_OUTPUT, "", true, 3}};
		const J rowC[16] = {{M::NOISE_OUTPUT, "NOISE", true, -1}, {M::SAW_OUTPUT, "SAW", true, -1}, {M::PULSE_OUTPUT, "PULSE", true, -1},
		                    {M::LFO_TRI_OUTPUT, "LFO TRI", true, -1}, {M::LFO_SQ_OUTPUT, "LFO SQ", true, -1}, {M::VCMIX_OUTPUT, "VC MIX", true, -1},
		                    {M::MULT1_OUTPUT, "MULT 1", true, -1}, {M::MULT2_OUTPUT, "MULT 2", true, -1}, {M::EG_OUTPUT, "EG", true, -1},
		                    {M::KB_OUTPUT, "KB", true, -1}, {M::GATE_OUTPUT, "GATE", true, -1}, {M::BUS_OUTPUT, "ASSIGN▪", true, -1},
		                    {-1, "", true, -1}, {-1, "", true, -1}, {M::VCF_OUTPUT, "VCF", true, -1}, {M::VCA_OUTPUT, "VCA", true, -1}};
		auto place = [&](const J& j, int c, float y) {
			if (j.id < 0) return;
			if (j.out) addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(jx(c), y)), module, j.id));
			else addInput(createInputCentered<PJ301MPort>(mm2px(Vec(jx(c), y)), module, j.id));
			if (j.assign >= 0) addTextSwitch(this, Vec(jx(c), y - 5.6f), Vec(16.f, 4.4f), module, M::ASSIGN_PARAM + j.assign, nullptr, 4.8f);
			else addLabel(this, Vec(jx(c), y - 5.4f), j.label, 4.4f, j.out ? kWhite : kDim);
		};
		for (int c = 0; c < 16; c++) place(rowA[c], c, 103.f);
		for (int c = 0; c < 16; c++) place(rowB[c], c, 114.5f);
		for (int c = 0; c < 16; c++) place(rowC[c], c, 126.f);
		addLabel(this, Vec(230.4f, 123.6f), "a bassline,", 4.2f, kDim);
		addLabel(this, Vec(230.4f, 127.f), "many ways to play it", 4.2f, kDim);
	}

	void appendContextMenu(Menu* menu) override {
		Mama64* m = getModule<Mama64>();
		if (!m) return;
		menu->addChild(new MenuSeparator);
		menu->addChild(createMenuLabel("MAMA64"));
		menu->addChild(createBoolPtrMenuItem("GATE and CLOCK outs at 10 V (instead of 5 V)", "", &m->inst->p.rackGates));
		menu->addChild(createBoolPtrMenuItem("Accent: CV only while ASSIGN 1 is ACCENT", "", &m->inst->p.cvOnlyAccent));
		menu->addChild(createBoolPtrMenuItem("Ratchets in ADDRESS mode", "", &m->inst->p.addressRatchets));
		menu->addChild(createMenuLabel("PRINT"));
		menu->addChild(createBoolPtrMenuItem("Keep a tie from the last step into the first", "", &m->inst->p.print.wrapTie));
		menu->addChild(createBoolPtrMenuItem("Keep the first step's slide (pickup)", "", &m->inst->p.print.pickup));
		menu->addChild(new MenuSeparator);
		menu->addChild(createMenuItem("Restore the demo patterns (A1-A4)", "", [=]() {
			// One hand-off (four patterns would overflow the edit queue).
			auto seeded = std::make_unique<Bank>();
			std::array<bool, kPatterns> su{};
			seedBank(*seeded, su);
			auto b = std::make_unique<Bank>(m->inst->bank);
			std::array<bool, kPatterns> used = m->inst->store.used;
			for (int p = 0; p < 4; p++) { (*b)[p] = (*seeded)[p]; used[p] = true; }
			m->handOver(*b, used, m->inst->havePending ? &m->inst->pending.pattern : nullptr, m->inst->pending.length);
		}));
		menu->addChild(createMenuItem("Clear the current pattern", "", [=]() {
			const int p = m->activeParam();
			for (int i = 0; i < kCells; i++) m->editCell(p, i, Cell{});
			m->editLength(p, 16);
		}));
	}
};

Model* modelMama64 = createModel<Mama64, Mama64Widget>("MAMA64");
