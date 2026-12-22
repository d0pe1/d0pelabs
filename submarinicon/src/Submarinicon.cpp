// SUBMARINICON module: the headless instrument (submarinicon/dsp/include/submarinicon) behind a
// 60 HP Rack panel.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Knobs are read into Params every 16 samples (panel.hpp maps them), jacks every sample. Menu
// settings live in the patch JSON. The slot editor shows one slot's controls at a time, but each
// slot keeps its own stable parameters (never one "currently edited" target). Param, input,
// output and light IDs are append-only: never reorder them.
#include "plugin.hpp"

#include <submarinicon/panel.hpp>
#include <submarinicon/scenes.hpp>

#include <atomic>
#include <memory>

using namespace submarinicon;
namespace P = submarinicon::panel;

namespace {

const NVGcolor kRose = nvgRGB(0xe0, 0x5a, 0x7a);
const NVGcolor kAmber = nvgRGB(0xff, 0x9a, 0x4a);
const NVGcolor kTeal = nvgRGB(0x2f, 0xb8, 0xa6);
const NVGcolor kDim = nvgRGB(0x9a, 0xa0, 0xa8);
const NVGcolor kWhite = nvgRGB(0xff, 0xff, 0xff);

const char* const kNoteNames[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
std::string noteName(double hz) {
	if (!(hz > 0.0)) return "-";
	const double m = 69.0 + 12.0 * std::log2(hz / 440.0);
	const int n = int(std::lround(m));
	const int cents = int(std::lround(100.0 * (m - n)));
	std::string s = string::f("%s%d", kNoteNames[((n % 12) + 12) % 12], n / 12 - 1);
	if (cents) s += string::f("%+d", cents);
	return s;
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

// A denominator knob: shows "/ d" for the integer it selects.
struct DenQuantity : ParamQuantity {
	std::string getDisplayValueString() override { return string::f("/ %d", DivisorSelect::raw(getValue())); }
	void setDisplayValueString(std::string s) override {
		int d = 0;
		for (char c : s)
			if (c >= '0' && c <= '9') d = d * 10 + (c - '0');
		if (d >= 1 && d <= 16) setValue((16.f - float(d)) / 16.f + 1.f / 32.f);
	}
};

const char* const kDestNames[3] = {"Classic", "Bass", "Stab"};

}  // namespace

struct Submarinicon : Module {
	enum InputId {
		VCO1_INPUT, VCO1_SUB_INPUT, VCO1_PWM_INPUT, VCA_INPUT,
		VCO2_INPUT, VCO2_SUB_INPUT, VCO2_PWM_INPUT, CUTOFF_INPUT,
		PLAY_INPUT, RESET_INPUT, TRIGGER_INPUT,
		RHYTHM1_INPUT, RHYTHM2_INPUT, RHYTHM3_INPUT, RHYTHM4_INPUT,
		CLOCK_INPUT,
		EXT_A_INPUT, EXT_B_INPUT, SHAPE_A_INPUT, SHAPE_B_INPUT, STRIKE_A_INPUT, STRIKE_B_INPUT,
		THROW_INPUT, CUT_INPUT, RETURN_L_INPUT, RETURN_R_INPUT,
		NUM_INPUTS
	};
	enum OutputId {
		VCA_OUTPUT, VCO1_OUTPUT, VCO1_SUB1_OUTPUT, VCO1_SUB2_OUTPUT, VCA_EG_OUTPUT,
		VCO2_OUTPUT, VCO2_SUB1_OUTPUT, VCO2_SUB2_OUTPUT, VCF_EG_OUTPUT,
		SEQ1_OUTPUT, SEQ1_CLK_OUTPUT, SEQ2_OUTPUT, SEQ2_CLK_OUTPUT, CLOCK_OUTPUT, TRIGGER_OUTPUT,
		MAIN_L_OUTPUT, MAIN_R_OUTPUT, BASS_OUTPUT, STAB_L_OUTPUT, STAB_R_OUTPUT, ECHO_L_OUTPUT, ECHO_R_OUTPUT,
		SEND_L_OUTPUT, SEND_R_OUTPUT, MEET_OUTPUT, DIVISIONS_OUTPUT, PITCH_A_OUTPUT, GATE_A_OUTPUT,
		PITCH_B_OUTPUT, GATE_B_OUTPUT,
		NUM_OUTPUTS
	};
	enum LightId {
		RUN_LIGHT, WAIT_LIGHT, MEET_LIGHT, THROW_LIGHT, SEND_LIGHT,
		ENUMS(STEP_LIGHT, 8), ENUMS(RHYTHM_LIGHT, 4), ENUMS(ROUTE_LIGHT, 8), ENUMS(ASSIGN_LIGHT, 6),
		CUT_LIGHT,
		NUM_LIGHTS
	};

	std::unique_ptr<Instrument> inst;
	float values[P::NUM_PARAMS] = {};
	int ctl = 0;
	std::atomic<bool> pendingClear{true};
	bool clearLast = false;

	// Menu settings (patch JSON).
	int selected = 4;
	bool pair = false;
	int meetMask = 6;
	int accentRhythm = 3;
	int ppqn = 4;
	bool convert = false;
	bool delaySync = true;
	float delayFreeMs = 310.f;
	int capacity = kDefaultCapacity;
	bool liveEdit = false;
	bool trig10V = true;
	bool seqForce5 = false, seqQuantize = false;
	int phase[kRhythms] = {2, 0, 0, 0};
	int polySlot[kGroups] = {1, 4};

	// Display snapshot, written at the control rate by the audio thread.
	struct Snap {
		double parentHz[kGroups] = {660.0, 660.0};
		int den[kSlots] = {1, 12, 5, 1, 6, 4};
		int rate[kRhythms] = {4, 3, 5, 8};
		int pos[kLanes] = {};
		int tones[kSlots] = {};
		double toneHz[kSlots][kMaxTones] = {};
		int copies[kSlots] = {};
		int shape[kSlots] = {};
		bool waiting = false, running = true, armed = false, sending = false, external = false;
		long long meetIn = -2;
		double delayMs = 0.0, quarterS = 0.5;
	} snap;
	float rhythmGlow[kRhythms] = {}, meetGlow = 0.f;

	Submarinicon() {
		config(P::NUM_PARAMS, NUM_INPUTS, NUM_OUTPUTS, NUM_LIGHTS);
		float d[P::NUM_PARAMS] = {};
		const Params dub = dubScene(5);
		P::fromParams(dub, d);
		const char* gname[kGroups] = {"A", "B"};
		for (int g = 0; g < kGroups; ++g) {
			const int o = g * (P::B_FREQ - P::A_FREQ);
			configParam(P::A_FREQ + o, 0.f, 1.f, d[P::A_FREQ + o], string::f("Parent %s frequency", gname[g]), " Hz", 16.f, float(kC4));
			configParam<DenQuantity>(P::A_SUB1 + o, 0.f, 1.f, d[P::A_SUB1 + o], string::f("%s1 divisor", gname[g]));
			configParam<DenQuantity>(P::A_SUB2 + o, 0.f, 1.f, d[P::A_SUB2 + o], string::f("%s2 divisor", gname[g]));
			configSwitch(P::A_WAVE + o, 0.f, 2.f, d[P::A_WAVE + o], string::f("Wave %s", gname[g]),
			             {"Square (all)", "Middle (parent pulse, subs saw)", "Saw (all)"});
			configSwitch(P::A_ASSIGN_P + o, 0.f, 1.f, d[P::A_ASSIGN_P + o], string::f("SEQ %s to parent", gname[g]), {"Off", "On"});
			configSwitch(P::A_ASSIGN_S1 + o, 0.f, 1.f, d[P::A_ASSIGN_S1 + o], string::f("SEQ %s to %s1 divisor", gname[g], gname[g]), {"Off", "On"});
			configSwitch(P::A_ASSIGN_S2 + o, 0.f, 1.f, d[P::A_ASSIGN_S2 + o], string::f("SEQ %s to %s2 divisor", gname[g], gname[g]), {"Off", "On"});
			for (int i = 0; i < kMaxSteps; ++i)
				configParam(P::A_STEP1 + o + i, -1.f, 1.f, d[P::A_STEP1 + o + i], string::f("SEQ %s step %d", gname[g], i + 1), " x range");
		}
		std::vector<std::string> engines, chords, answers;
		for (int e = 0; e < kEngines; ++e) engines.push_back(engineName(e));
		for (int c = 0; c < kShapes; ++c) chords.push_back(shapeName(c));
		answers.push_back("None");
		for (int c = 0; c < kShapes; ++c) answers.push_back(shapeName(c));
		for (int s = 0; s < kSlots; ++s) {
			configParam(P::LEVEL_A0 + s, 0.f, 1.f, d[P::LEVEL_A0 + s], string::f("%s level", slotName(s)), "%", 0.f, 100.f);
			auto sp = [&](int f) { return P::slotParam(s, f); };
			const std::string n = slotName(s);
			configSwitch(sp(P::FLD_ENGINE), 0.f, float(kEngines - 1), d[sp(P::FLD_ENGINE)], n + " engine", engines);
			configSwitch(sp(P::FLD_DEST), 0.f, 2.f, d[sp(P::FLD_DEST)], n + " destination", {"Classic", "Bass", "Stab"});
			configSwitch(sp(P::FLD_CHORD), 0.f, float(kShapes - 1), d[sp(P::FLD_CHORD)], n + " chord", chords);
			configSwitch(sp(P::FLD_ANSWER), -1.f, float(kShapes - 1), d[sp(P::FLD_ANSWER)], n + " answer chord", answers);
			configSwitch(sp(P::FLD_ANSWER_ON), 0.f, 3.f, d[sp(P::FLD_ANSWER_ON)], n + " answer on", {"R1", "R2", "R3", "R4"});
			configSwitch(sp(P::FLD_STRIKE), 0.f, float(kStrikeSrcs - 1), d[sp(P::FLD_STRIKE)], n + " strike source",
			             {"Lane A", "Lane B", "R1", "R2", "R3", "R4", "Trigger", "Silent"});
			configParam(sp(P::FLD_LIFT), 0.f, 3.f, d[sp(P::FLD_LIFT)], n + " lift")->snapEnabled = true;
			configParam(sp(P::FLD_INVERT), -3.f, 3.f, d[sp(P::FLD_INVERT)], n + " inversion")->snapEnabled = true;
			configSwitch(sp(P::FLD_COPIES), 0.f, 3.f, d[sp(P::FLD_COPIES)], n + " unison copies", {"1", "3", "5", "7"})->snapEnabled = true;
			configParam(sp(P::FLD_DETUNE), 0.f, 50.f, d[sp(P::FLD_DETUNE)], n + " detune", " cents");
			configParam(sp(P::FLD_WIDTH), 0.f, 1.f, d[sp(P::FLD_WIDTH)], n + " width", "%", 0.f, 100.f);
			configParam(sp(P::FLD_SPREAD), -1.f, 1.f, d[sp(P::FLD_SPREAD)], n + " table spread across the chord");
			configParam(sp(P::FLD_POSITION), 0.f, 1.f, d[sp(P::FLD_POSITION)], n + " table position", "%", 0.f, 100.f);
			configParam(sp(P::FLD_SCAN), -1.f, 1.f, d[sp(P::FLD_SCAN)], n + " envelope scan");
			configParam(sp(P::FLD_TRANSPOSE), -36.f, 36.f, d[sp(P::FLD_TRANSPOSE)], n + " transpose", " st")->snapEnabled = true;
			configParam(sp(P::FLD_DECAY), 0.f, 1.f, d[sp(P::FLD_DECAY)], n + " strike decay", " s", 200.f, 0.02f);
		}
		for (int j = 0; j < kRhythms; ++j) {
			configParam<DenQuantity>(P::RATE1 + j, 0.f, 1.f, d[P::RATE1 + j], string::f("Rhythm %d divisor", j + 1));
			configSwitch(P::ROUTE_A1 + j, 0.f, 1.f, d[P::ROUTE_A1 + j], string::f("Rhythm %d to lane A", j + 1), {"Off", "On"});
			configSwitch(P::ROUTE_B1 + j, 0.f, 1.f, d[P::ROUTE_B1 + j], string::f("Rhythm %d to lane B", j + 1), {"Off", "On"});
		}
		for (int l = 0; l < kLanes; ++l) {
			configSwitch(P::LOGIC_A + l, 0.f, 3.f, d[P::LOGIC_A + l], string::f("Lane %c logic", 'A' + l), {"ANY", "ONE", "ALL", "PARITY"});
			configParam(P::LENGTH_A + l, 1.f, 4.f, d[P::LENGTH_A + l], string::f("Lane %c length", 'A' + l), " steps")->snapEnabled = true;
		}
		configParam(P::TEMPO, 20.f, 300.f, d[P::TEMPO], "Tempo (4 ticks per quarter)", " BPM");
		configButton(P::PLAY, "Play / stop");
		configButton(P::RESET, "Reset (hold: hold the steps)");
		configButton(P::NEXT, "Next step");
		configButton(P::TRIGGER, "Trigger");
		configSwitch(P::RANGE, 0.f, 2.f, d[P::RANGE], "SEQ range", {"1 OCT", "2 OCT", "5 OCT"});
		configSwitch(P::QUANTIZE, 0.f, 4.f, d[P::QUANTIZE], "Quantize", {"FREE", "12-ET", "8-ET", "8-JI", "12-JI"});
		configParam(P::FINE, -50.f, 50.f, d[P::FINE], "Fine tune", " cents");
		configParam(P::CUTOFF, 0.f, 1.f, d[P::CUTOFF], "Cutoff", " Hz", 1000.f, 20.f);
		configParam(P::RESONANCE, 0.f, 1.f, d[P::RESONANCE], "Resonance", "%", 0.f, 100.f);
		configParam(P::DRIVE, 0.25f, 4.f, d[P::DRIVE], "Mixer drive", "x");
		configParam(P::VOLUME, 0.f, 1.f, d[P::VOLUME], "Classic VCA volume", "%", 0.f, 100.f);
		configParam(P::F_ATTACK, 0.f, 1.f, d[P::F_ATTACK], "Filter attack", " s", 10000.f, 0.001f);
		configParam(P::F_DECAY, 0.f, 1.f, d[P::F_DECAY], "Filter decay", " s", 2000.f, 0.005f);
		configParam(P::F_DEPTH, -1.f, 1.f, d[P::F_DEPTH], "Filter EG depth", " oct", 0.f, 5.f);
		configSwitch(P::EG_MODE, 0.f, 2.f, d[P::EG_MODE], "EG mode", {"ON", "OFF", "HELD"});
		configParam(P::A_ATTACK, 0.f, 1.f, d[P::A_ATTACK], "VCA attack", " s", 10000.f, 0.001f);
		configParam(P::A_DECAY, 0.f, 1.f, d[P::A_DECAY], "VCA decay", " s", 2000.f, 0.005f);
		configParam(P::STAB_CUTOFF, 0.f, 1.f, d[P::STAB_CUTOFF], "Stab cutoff at rest", " Hz", 100.f, 50.f);
		configParam(P::STAB_RES, 0.f, 1.f, d[P::STAB_RES], "Stab resonance", "%", 0.f, 100.f);
		configParam(P::STAB_ENV, 0.f, 5.f, d[P::STAB_ENV], "Stab filter gesture", " oct");
		configParam(P::TIME, 1.f, 8.f, d[P::TIME], "Echo time (synced: sixteenths; free: x 50 ms)")->snapEnabled = true;
		configParam(P::FEEDBACK, 0.f, 0.88f, d[P::FEEDBACK], "Feedback", "%", 0.f, 100.f);
		configParam(P::CROSS, 0.f, 1.f, d[P::CROSS], "Crossfeed (ping-pong)", "%", 0.f, 100.f);
		configParam(P::LOW_CUT, 80.f, 600.f, d[P::LOW_CUT], "Echo low cut", " Hz");
		configParam(P::HIGH_CUT, 800.f, 12000.f, d[P::HIGH_CUT], "Echo high cut", " Hz");
		configParam(P::DRY, 0.f, 1.f, d[P::DRY], "Dry stab", "%", 0.f, 100.f);
		configParam(P::RETURN, 0.f, 1.f, d[P::RETURN], "Echo return", "%", 0.f, 100.f);
		configButton(P::THROW, "Throw (tap: next stab, tap again: cancel; hold: every stab)");
		configButton(P::CUT, "Cut the dry stab");
		configSwitch(P::AUTO, 0.f, 4.f, d[P::AUTO], "Auto send", {"OFF", "R1", "R2", "R3", "R4"});
		configParam(P::MAIN, 0.f, 1.f, d[P::MAIN], "Main level", "%", 0.f, 100.f);
		configButton(P::CLEAR, "Clear the echo");

		const char* inNames[NUM_INPUTS] = {"VCO 1 (1 V/oct)", "VCO 1 SUB", "VCO 1 PWM", "VCA", "VCO 2 (1 V/oct, normalled to VCO 1)",
		                                   "VCO 2 SUB", "VCO 2 PWM", "Cutoff (1 V/oct)", "Play (gate)", "Reset", "Trigger",
		                                   "Rhythm 1", "Rhythm 2", "Rhythm 3", "Rhythm 4", "Clock (one tick per edge)",
		                                   "External A (audio)", "External B (audio)", "Shape A (0-10 V, 8 bins)", "Shape B (0-10 V, 8 bins)",
		                                   "Strike A", "Strike B", "Throw", "Cut (gate)", "Return L", "Return R (normalled to L)"};
		for (int i = 0; i < NUM_INPUTS; ++i) configInput(i, inNames[i]);
		const char* outNames[NUM_OUTPUTS] = {"Classic VCA", "VCO 1 (A0)", "VCO 1 SUB 1 (A1)", "VCO 1 SUB 2 (A2)", "VCA EG",
		                                     "VCO 2 (B0)", "VCO 2 SUB 1 (B1)", "VCO 2 SUB 2 (B2)", "VCF EG",
		                                     "SEQ 1", "SEQ 1 clock", "SEQ 2", "SEQ 2 clock", "Clock", "Trigger",
		                                     "Main L", "Main R (unpatched: L carries the mono blend)", "Bass", "Stab L", "Stab R",
		                                     "Echo L", "Echo R", "Send L", "Send R", "Meet", "Divisions (4 channels)",
		                                     "Pitch A (poly)", "Gate A (poly)", "Pitch B (poly)", "Gate B (poly)"};
		for (int i = 0; i < NUM_OUTPUTS; ++i) configOutput(i, outNames[i]);

		inst = std::make_unique<Instrument>();
		inst->p = dub;
		inst->setSampleRate(APP->engine->getSampleRate());
		pullValues();
		applySettings();
	}

	void pullValues() {
		for (int i = 0; i < P::NUM_PARAMS; ++i) values[i] = params[i].getValue();
	}
	void applySettings() {
		Params& p = inst->p;
		p.pair = pair;
		p.meetMask = unsigned(meetMask) & 15u;
		p.accentRhythm = accentRhythm;
		p.ppqn = ppqn;
		p.convert = convert;
		p.delaySync = delaySync;
		p.delayFreeMs = 50.f * values[P::TIME];
		p.capacity = capacity;
		p.liveEdit = liveEdit;
		p.trig10V = trig10V;
		p.seqForce5 = seqForce5;
		p.seqQuantize = seqQuantize;
		for (int j = 0; j < kRhythms; ++j) p.rhythmPhase[j] = phase[j];
		for (int g = 0; g < kGroups; ++g) inst->polySlot[g] = std::clamp(polySlot[g], g * 3, g * 3 + 2);
	}
	void defaultSettings() {
		selected = 4;
		pair = false;
		meetMask = 6;
		accentRhythm = 3;
		ppqn = 4;
		convert = false;
		delaySync = true;
		capacity = kDefaultCapacity;
		liveEdit = false;
		trig10V = true;
		seqForce5 = seqQuantize = false;
		const int ph[kRhythms] = {2, 0, 0, 0};
		for (int j = 0; j < kRhythms; ++j) phase[j] = ph[j];
		polySlot[0] = 1;
		polySlot[1] = 4;
	}

	// UI thread: put a scene on the panel (params + its timing settings).
	void applyScene(const Params& s) {
		float v[P::NUM_PARAMS] = {};
		P::fromParams(s, v);
		for (int i = 0; i < P::NUM_PARAMS; ++i) params[i].setValue(v[i]);
		for (int j = 0; j < kRhythms; ++j) phase[j] = s.rhythmPhase[j];
		accentRhythm = s.accentRhythm;
		meetMask = int(s.meetMask);
		pendingClear = true;
	}

	void onReset() override {
		defaultSettings();
		pendingClear = true;
	}
	void onSampleRateChange(const SampleRateChangeEvent& e) override {
		inst->setSampleRate(e.sampleRate);  // reserves the echo memory, outside process()
		pendingClear = true;
	}

	json_t* dataToJson() override {
		json_t* r = json_object();
		json_object_set_new(r, "version", json_integer(1));
		json_object_set_new(r, "selected", json_integer(selected));
		json_object_set_new(r, "pair", json_boolean(pair));
		json_object_set_new(r, "meetMask", json_integer(meetMask));
		json_object_set_new(r, "accentRhythm", json_integer(accentRhythm));
		json_object_set_new(r, "ppqn", json_integer(ppqn));
		json_object_set_new(r, "convert", json_boolean(convert));
		json_object_set_new(r, "delaySync", json_boolean(delaySync));
		json_object_set_new(r, "capacity", json_integer(capacity));
		json_object_set_new(r, "liveEdit", json_boolean(liveEdit));
		json_object_set_new(r, "trig10V", json_boolean(trig10V));
		json_object_set_new(r, "seqForce5", json_boolean(seqForce5));
		json_object_set_new(r, "seqQuantize", json_boolean(seqQuantize));
		json_t* ph = json_array();
		for (int j = 0; j < kRhythms; ++j) json_array_append_new(ph, json_integer(phase[j]));
		json_object_set_new(r, "phase", ph);
		json_t* ps = json_array();
		for (int g = 0; g < kGroups; ++g) json_array_append_new(ps, json_integer(polySlot[g]));
		json_object_set_new(r, "polySlot", ps);
		return r;
	}
	void dataFromJson(json_t* r) override {
		defaultSettings();
		auto gi = [&](const char* k, int& v, int lo, int hi) {
			if (json_t* j = json_object_get(r, k))
				if (json_is_integer(j)) v = std::clamp(int(json_integer_value(j)), lo, hi);
		};
		auto gb = [&](const char* k, bool& v) {
			if (json_t* j = json_object_get(r, k))
				if (json_is_boolean(j)) v = json_boolean_value(j);
		};
		gi("selected", selected, 0, kSlots - 1);
		gb("pair", pair);
		gi("meetMask", meetMask, 0, 15);
		gi("accentRhythm", accentRhythm, -1, 3);
		gi("ppqn", ppqn, 1, 96);
		gb("convert", convert);
		gb("delaySync", delaySync);
		gi("capacity", capacity, 48, 192);
		gb("liveEdit", liveEdit);
		gb("trig10V", trig10V);
		gb("seqForce5", seqForce5);
		gb("seqQuantize", seqQuantize);
		if (json_t* a = json_object_get(r, "phase"))
			for (int j = 0; j < kRhythms && j < int(json_array_size(a)); ++j)
				phase[j] = std::clamp(int(json_integer_value(json_array_get(a, size_t(j)))), 0, 15);
		if (json_t* a = json_object_get(r, "polySlot"))
			for (int g = 0; g < kGroups && g < int(json_array_size(a)); ++g)
				polySlot[g] = std::clamp(int(json_integer_value(json_array_get(a, size_t(g)))), g * 3, g * 3 + 2);
		// Never restore a sounding note, a queued throw or echo audio (§11.2).
		pendingClear = true;
	}

	void process(const ProcessArgs& args) override {
		if ((ctl++ & 15) == 0) {
			pullValues();
			P::toParams(values, inst->p);
			applySettings();
		}
		if (pendingClear.exchange(false)) inst->clearLive();

		Inputs in;
		for (int g = 0; g < kGroups; ++g) {
			const int o = g * (VCO2_INPUT - VCO1_INPUT);
			in.vco[g] = inputs[VCO1_INPUT + o].getVoltage();
			in.vcoConnected[g] = inputs[VCO1_INPUT + o].isConnected();
			in.sub[g] = inputs[VCO1_SUB_INPUT + o].getVoltage();
			in.pwm[g] = inputs[VCO1_PWM_INPUT + o].getVoltage();
			in.pwmConnected[g] = inputs[VCO1_PWM_INPUT + o].isConnected();
			in.ext[g] = inputs[EXT_A_INPUT + g].getVoltageSum();
			in.shape[g] = inputs[SHAPE_A_INPUT + g].getVoltage();
			in.shapeConnected[g] = inputs[SHAPE_A_INPUT + g].isConnected();
			in.strike[g] = inputs[STRIKE_A_INPUT + g].getVoltage();
			in.strikeConnected[g] = inputs[STRIKE_A_INPUT + g].isConnected();
		}
		in.vca = inputs[VCA_INPUT].getVoltage();
		in.cutoff = inputs[CUTOFF_INPUT].getVoltage();
		in.play = inputs[PLAY_INPUT].getVoltage();
		in.playConnected = inputs[PLAY_INPUT].isConnected();
		in.playButton = params[P::PLAY].getValue() > 0.5f;
		in.reset = inputs[RESET_INPUT].getVoltage() + (params[P::RESET].getValue() > 0.5f ? 10.f : 0.f);
		in.nextButton = params[P::NEXT].getValue() > 0.5f;
		in.trigger = inputs[TRIGGER_INPUT].getVoltage();
		in.triggerButton = params[P::TRIGGER].getValue() > 0.5f;
		for (int j = 0; j < kRhythms; ++j) in.rhythmCv[j] = inputs[RHYTHM1_INPUT + j].getVoltage();
		in.clock = inputs[CLOCK_INPUT].getVoltage();
		in.clockConnected = inputs[CLOCK_INPUT].isConnected();
		in.throwV = inputs[THROW_INPUT].getVoltage() + (params[P::THROW].getValue() > 0.5f ? 10.f : 0.f);
		in.cut = inputs[CUT_INPUT].getVoltage() + (params[P::CUT].getValue() > 0.5f ? 10.f : 0.f);
		const bool clr = params[P::CLEAR].getValue() > 0.5f;
		in.clear = clr && !clearLast;
		clearLast = clr;
		in.returnL = inputs[RETURN_L_INPUT].getVoltage();
		in.returnLConnected = inputs[RETURN_L_INPUT].isConnected();
		in.returnR = inputs[RETURN_R_INPUT].getVoltage();
		in.returnRConnected = inputs[RETURN_R_INPUT].isConnected();

		const Outputs o = inst->process(in);

		outputs[VCA_OUTPUT].setVoltage(o.classic);
		const int raw[kSlots] = {VCO1_OUTPUT, VCO1_SUB1_OUTPUT, VCO1_SUB2_OUTPUT, VCO2_OUTPUT, VCO2_SUB1_OUTPUT, VCO2_SUB2_OUTPUT};
		for (int s = 0; s < kSlots; ++s) outputs[raw[s]].setVoltage(o.raw[s]);
		outputs[VCA_EG_OUTPUT].setVoltage(o.vcaEg);
		outputs[VCF_EG_OUTPUT].setVoltage(o.vcfEg);
		outputs[SEQ1_OUTPUT].setVoltage(o.seq[0]);
		outputs[SEQ1_CLK_OUTPUT].setVoltage(o.seqClk[0]);
		outputs[SEQ2_OUTPUT].setVoltage(o.seq[1]);
		outputs[SEQ2_CLK_OUTPUT].setVoltage(o.seqClk[1]);
		outputs[CLOCK_OUTPUT].setVoltage(o.clock);
		outputs[TRIGGER_OUTPUT].setVoltage(o.trigger);
		if (outputs[MAIN_R_OUTPUT].isConnected()) {
			outputs[MAIN_L_OUTPUT].setVoltage(o.mainL);
			outputs[MAIN_R_OUTPUT].setVoltage(o.mainR);
		} else {
			outputs[MAIN_L_OUTPUT].setVoltage(0.5f * (o.mainL + o.mainR));
		}
		outputs[BASS_OUTPUT].setVoltage(o.bass);
		outputs[STAB_L_OUTPUT].setVoltage(o.stabL);
		outputs[STAB_R_OUTPUT].setVoltage(o.stabR);
		outputs[ECHO_L_OUTPUT].setVoltage(o.echoL);
		outputs[ECHO_R_OUTPUT].setVoltage(o.echoR);
		outputs[SEND_L_OUTPUT].setVoltage(o.sendL);
		outputs[SEND_R_OUTPUT].setVoltage(o.sendR);
		outputs[MEET_OUTPUT].setVoltage(o.meet);
		outputs[DIVISIONS_OUTPUT].channels = kRhythms;
		for (int j = 0; j < kRhythms; ++j) outputs[DIVISIONS_OUTPUT].setVoltage(o.divisions[j], j);
		for (int g = 0; g < kGroups; ++g) {
			const int n = std::clamp(o.pitchChannels[g], 1, kMaxTones);
			const int pid = g ? PITCH_B_OUTPUT : PITCH_A_OUTPUT, gid = g ? GATE_B_OUTPUT : GATE_A_OUTPUT;
			outputs[pid].channels = uint8_t(n);
			outputs[gid].channels = uint8_t(n);
			for (int i = 0; i < n; ++i) {
				outputs[pid].setVoltage(o.pitch[g][i], i);
				outputs[gid].setVoltage(o.gate[g][i], i);
			}
		}

		// Lights at the control rate, the display snapshot at about 47 Hz.
		for (int j = 0; j < kRhythms; ++j)
			if (o.divisions[j] > 0.f) rhythmGlow[j] = 1.f;
		if (o.meet > 0.f) meetGlow = 1.f;
		if ((ctl & 15) == 1) {
			const float dt = 16.f * args.sampleTime;
			for (int j = 0; j < kRhythms; ++j) {
				lights[RHYTHM_LIGHT + j].setBrightness(rhythmGlow[j]);
				rhythmGlow[j] = std::max(0.f, rhythmGlow[j] - dt * 12.f);
				lights[ROUTE_LIGHT + j].setBrightness(values[P::ROUTE_A1 + j]);
				lights[ROUTE_LIGHT + 4 + j].setBrightness(values[P::ROUTE_B1 + j]);
			}
			lights[MEET_LIGHT].setBrightness(meetGlow);
			meetGlow = std::max(0.f, meetGlow - dt * 8.f);
			for (int l = 0; l < kLanes; ++l)
				for (int i = 0; i < kMaxSteps; ++i)
					lights[STEP_LIGHT + l * 4 + i].setBrightness(o.pos[l] == i ? 1.f : (i < inst->p.length[l] ? 0.08f : 0.f));
			for (int g = 0; g < kGroups; ++g) {
				const int a = g * (P::B_FREQ - P::A_FREQ);
				lights[ASSIGN_LIGHT + g * 3 + 0].setBrightness(values[P::A_ASSIGN_P + a]);
				lights[ASSIGN_LIGHT + g * 3 + 1].setBrightness(values[P::A_ASSIGN_S1 + a]);
				lights[ASSIGN_LIGHT + g * 3 + 2].setBrightness(values[P::A_ASSIGN_S2 + a]);
			}
			lights[RUN_LIGHT].setBrightness(o.running ? 1.f : 0.f);
			lights[WAIT_LIGHT].setBrightness(o.waiting ? 1.f : 0.f);
			lights[THROW_LIGHT].setBrightness(o.armed ? 1.f : 0.f);
			lights[SEND_LIGHT].setBrightness(o.sending ? 1.f : 0.f);
			lights[CUT_LIGHT].setBrightness(in.cut >= 1.f ? 1.f : 0.f);
			if ((ctl & 1023) == 1) updateSnap(o);
		}
	}

	void updateSnap(const Outputs& o) {
		for (int g = 0; g < kGroups; ++g) snap.parentHz[g] = inst->pitch[g].parentHz;
		for (int s = 0; s < kSlots; ++s) {
			snap.den[s] = o.den[s];
			const SlotState& st = inst->slot[s];
			snap.tones[s] = st.tones;
			for (int i = 0; i < st.tones && i < kMaxTones; ++i) snap.toneHz[s][i] = o.anchorHz[s] * std::exp2(st.toneSemi[i] / 12.0);
			snap.copies[s] = o.effectiveCopies[s];
			snap.shape[s] = o.lastShape[s];
		}
		for (int j = 0; j < kRhythms; ++j) snap.rate[j] = inst->pattern.div[j];
		snap.pos[0] = o.pos[0];
		snap.pos[1] = o.pos[1];
		snap.waiting = o.waiting;
		snap.running = o.running;
		snap.armed = o.armed;
		snap.sending = o.sending;
		snap.external = inst->transport.clock.source == ClockSource::External;
		snap.meetIn = (long long)o.meetIn;
		snap.quarterS = inst->lastQuarter;
		snap.delayMs = 1000.0 * delaySeconds(inst->p.delaySync, inst->p.delaySixteenths, inst->lastQuarter, inst->p.delayFreeMs);
	}
};

namespace {

// The slot name above a level knob and in the editor's tab row: click selects the slot.
struct SlotTab : widget::OpaqueWidget {
	Submarinicon* module = nullptr;
	int slot = 0;
	void draw(const DrawArgs& args) override {
		const bool on = module ? module->selected == slot : slot == 4;
		nvgBeginPath(args.vg);
		nvgRoundedRect(args.vg, 0, 0, box.size.x, box.size.y, 2.f);
		nvgFillColor(args.vg, on ? kRose : nvgRGB(0x2a, 0x2d, 0x33));
		nvgFill(args.vg);
		std::shared_ptr<window::Font> font = APP->window->loadFont(asset::system("res/fonts/DejaVuSans.ttf"));
		if (!font) return;
		nvgFontFaceId(args.vg, font->handle);
		nvgFontSize(args.vg, 9.f);
		nvgFillColor(args.vg, on ? kWhite : kDim);
		nvgTextAlign(args.vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
		nvgText(args.vg, box.size.x / 2, box.size.y / 2 + 0.5f, slotName(slot), nullptr);
	}
	void onButton(const ButtonEvent& e) override {
		if (e.action == GLFW_PRESS && e.button == GLFW_MOUSE_BUTTON_LEFT && module) {
			module->selected = slot;
			e.consume(this);
		}
	}
};

// The selected slot: engine, destination, chord and the notes it plays.
struct EditorDisplay : widget::Widget {
	Submarinicon* module = nullptr;
	void draw(const DrawArgs& args) override {
		nvgBeginPath(args.vg);
		nvgRoundedRect(args.vg, 0, 0, box.size.x, box.size.y, 2.f);
		nvgFillColor(args.vg, nvgRGB(0x0e, 0x10, 0x12));
		nvgFill(args.vg);
		std::shared_ptr<window::Font> font = APP->window->loadFont(asset::system("res/fonts/DejaVuSans.ttf"));
		if (!font) return;
		nvgFontFaceId(args.vg, font->handle);
		nvgTextAlign(args.vg, NVG_ALIGN_LEFT | NVG_ALIGN_TOP);
		const int s = module ? module->selected : 4;
		const float w = box.size.x;
		std::string l1, l2, l3, l4;
		if (!module) {
			l1 = "B1  Wavetable  Stab";
			l2 = "Minor 9";
			l3 = "anchor 110.00 Hz (A2) = parent / 6";
			l4 = "C3 G3 B3 E4   x5";
		} else {
			auto v = [&](int f) { return int(std::lround(module->params[P::slotParam(s, f)].getValue())); };
			const auto& sn = module->snap;
			l1 = string::f("%s  %s  %s", slotName(s), engineName(v(P::FLD_ENGINE)), kDestNames[std::clamp(v(P::FLD_DEST), 0, 2)]);
			const int ans = v(P::FLD_ANSWER);
			l2 = shapeName(v(P::FLD_CHORD));
			if (ans >= 0) l2 += string::f("  /  %s on R%d", shapeName(ans), v(P::FLD_ANSWER_ON) + 1);
			const double anchor = s % 3 == 0 ? sn.parentHz[s / 3] : sn.parentHz[s / 3] / std::max(1, sn.den[s]);
			l3 = string::f("anchor %.2f Hz (%s)", anchor, noteName(anchor).c_str());
			if (s % 3) l3 += string::f(" = parent / %d", sn.den[s]);
			const int eng = v(P::FLD_ENGINE);
			if (eng == int(submarinicon::Engine::Divide)) l4 = "the divided reference wave";
			else if (eng == int(submarinicon::Engine::Off)) l4 = "off: pitch and rhythm continue";
			else if (eng == int(submarinicon::Engine::External)) l4 = "external audio from EXT";
			else {
				for (int i = 0; i < sn.tones[s] && i < kMaxTones; ++i) {
					if (i) l4 += " ";
					l4 += noteName(sn.toneHz[s][i]);
				}
				l4 += string::f("   x%d", sn.copies[s]);
			}
		}
		nvgFontSize(args.vg, 10.f);
		nvgFillColor(args.vg, kRose);
		nvgText(args.vg, 4.f, 3.f, l1.c_str(), nullptr);
		nvgFontSize(args.vg, 9.f);
		nvgFillColor(args.vg, kWhite);
		nvgText(args.vg, 4.f, 16.f, l2.c_str(), nullptr);
		nvgFillColor(args.vg, kDim);
		nvgFontSize(args.vg, 8.f);
		nvgText(args.vg, 4.f, 28.f, l3.c_str(), nullptr);
		nvgFillColor(args.vg, kTeal);
		nvgFontSize(args.vg, 9.f);
		nvgTextBox(args.vg, 4.f, 40.f, w - 8.f, l4.c_str(), nullptr);
	}
};

}  // namespace

struct SubmariniconWidget : ModuleWidget {
	std::vector<widget::Widget*> slotWidgets[kSlots];

	SubmariniconWidget(Submarinicon* module) {
		using M = Submarinicon;
		setModule(module);
		setPanel(createPanel(asset::plugin(pluginInstance, "submarinicon/res/Submarinicon.svg")));
		addLabel(this, Vec(24.f, 4.4f), "SUBMARINICON", 10.f, kWhite);
		addLabel(this, Vec(287.f, 4.4f), "d0pe.labs", 6.5f, kRose);
		addLabel(this, Vec(150.f, 4.4f), "two parents, their undertones, four rhythms, a dub return", 5.f, kDim);

		auto knob = [&](float x, float y, int id, const char* label) {
			addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(x, y)), module, id));
			if (label) addLabel(this, Vec(x, y + 7.2f), label, 5.2f);
		};
		auto small = [&](float x, float y, int id, const char* label) {
			addParam(createParamCentered<RoundSmallBlackKnob>(mm2px(Vec(x, y)), module, id));
			if (label) addLabel(this, Vec(x, y + 5.9f), label, 4.6f, kDim);
		};
		auto trim = [&](float x, float y, int id, const char* label) {
			addParam(createParamCentered<Trimpot>(mm2px(Vec(x, y)), module, id));
			if (label) addLabel(this, Vec(x, y + 4.6f), label, 4.4f, kDim);
		};
		auto header = [&](float x, float y, const char* t) { addLabel(this, Vec(x, y), t, 5.4f, kRose); };

		// ---- Groups A and B ----
		for (int g = 0; g < kGroups; ++g) {
			const float gy = g ? 55.5f : 10.f;
			const int o = g * (P::B_FREQ - P::A_FREQ);
			header(6.f, gy + 3.f, g ? "B" : "A");
			knob(13.f, gy + 11.f, P::A_FREQ + o, "FREQ");
			knob(31.f, gy + 11.f, P::A_SUB1 + o, g ? "B1 DIV" : "A1 DIV");
			knob(49.f, gy + 11.f, P::A_SUB2 + o, g ? "B2 DIV" : "A2 DIV");
			addParam(createParamCentered<CKSSThree>(mm2px(Vec(64.f, gy + 11.f)), module, P::A_WAVE + o));
			addLabel(this, Vec(71.f, gy + 6.8f), "SQR", 4.f, kDim);
			addLabel(this, Vec(71.f, gy + 11.f), "MID", 4.f, kDim);
			addLabel(this, Vec(71.f, gy + 15.2f), "SAW", 4.f, kDim);
			addDyn(this, Vec(13.f, gy + 21.6f), 16.f, [=]() {
				return module ? string::f("%.1f Hz", module->snap.parentHz[g]) : std::string("660.0 Hz");
			}, 4.6f, kAmber);
			for (int k = 0; k < 2; ++k)
				addDyn(this, Vec(31.f + 18.f * k, gy + 21.6f), 17.f, [=]() {
					const int s = g * 3 + 1 + k;
					if (!module) return std::string(g ? (k ? "/4 165.0" : "/6 110.0") : (k ? "/5 132.0" : "/12 55.0"));
					const int d = std::max(1, module->snap.den[s]);
					return string::f("/%d  %.1f Hz", d, module->snap.parentHz[g] / d);
				}, 4.6f, kAmber);
			for (int k = 0; k < 3; ++k) {
				const int s = g * 3 + k;
				const float x = 13.f + 18.f * k;
				SlotTab* t = new SlotTab;
				t->module = module;
				t->slot = s;
				t->box.size = mm2px(Vec(8.f, 4.f));
				t->box.pos = mm2px(Vec(x - 4.f, gy + 24.6f));
				addChild(t);
				small(x, gy + 33.f, P::LEVEL_A0 + s, nullptr);
				addParam(createLightParamCentered<VCVLightLatch<SmallSimpleLight<GreenLight>>>(
					mm2px(Vec(x + 7.f, gy + 39.8f)), module, (k == 0 ? P::A_ASSIGN_P : k == 1 ? P::A_ASSIGN_S1 : P::A_ASSIGN_S2) + o,
					M::ASSIGN_LIGHT + g * 3 + k));
			}
			addLabel(this, Vec(66.f, gy + 33.f), "LEVELS", 4.4f, kDim);
			addLabel(this, Vec(66.f, gy + 39.8f), g ? "SEQ B to" : "SEQ A to", 4.4f, kDim);
		}

		// ---- Timing ----
		header(114.5f, 13.f, "RHYTHM");
		for (int j = 0; j < kRhythms; ++j) {
			const float x = 89.f + 17.f * j;
			small(x, 20.5f, P::RATE1 + j, nullptr);
			addChild(createLightCentered<SmallLight<YellowLight>>(mm2px(Vec(x + 5.8f, 16.f)), module, M::RHYTHM_LIGHT + j));
			addLabel(this, Vec(x - 5.8f, 16.f), string::f("R%d", j + 1), 4.6f, kDim);
			addDyn(this, Vec(x, 26.8f), 12.f, [=]() {
				if (!module) return std::string(j == 0 ? "/4" : j == 1 ? "/3" : j == 2 ? "/5" : "/8");
				return string::f("/%d", module->snap.rate[j]);
			}, 4.6f, kAmber);
			for (int l = 0; l < kLanes; ++l)
				addParam(createLightParamCentered<VCVLightLatch<MediumSimpleLight<YellowLight>>>(
					mm2px(Vec(x, 32.f + 6.f * l)), module, (l ? P::ROUTE_B1 : P::ROUTE_A1) + j, M::ROUTE_LIGHT + l * 4 + j));
		}
		addLabel(this, Vec(81.5f, 32.f), "A", 4.6f, kDim);
		addLabel(this, Vec(81.5f, 38.f), "B", 4.6f, kDim);
		for (int l = 0; l < kLanes; ++l) {
			const float y = 52.f + 17.f * l;
			const int o = l * (P::B_FREQ - P::A_FREQ);
			addLabel(this, Vec(86.f, y - 6.4f), l ? "SEQ B" : "SEQ A", 4.8f, kRose);
			for (int i = 0; i < kMaxSteps; ++i) {
				const float x = 92.f + 12.f * i;
				small(x, y + 1.f, P::A_STEP1 + o + i, nullptr);
				addChild(createLightCentered<SmallLight<RedLight>>(mm2px(Vec(x + 5.f, y - 4.f)), module, M::STEP_LIGHT + l * 4 + i));
			}
			addTextSwitch(this, Vec(143.5f, y - 3.f), Vec(12.f, 4.f), module, P::LOGIC_A + l, nullptr, 6.f);
			trim(143.5f, y + 3.f, P::LENGTH_A + l, nullptr);
			addLabel(this, Vec(143.5f, y + 7.4f), "LEN", 4.f, kDim);
		}
		// Transport
		small(87.f, 85.f, P::TEMPO, "TEMPO");
		addParam(createLightParamCentered<VCVLightButton<MediumSimpleLight<GreenLight>>>(mm2px(Vec(99.f, 85.f)), module, P::PLAY, M::RUN_LIGHT));
		addLabel(this, Vec(99.f, 90.f), "PLAY", 4.4f, kDim);
		addParam(createParamCentered<VCVButton>(mm2px(Vec(109.f, 85.f)), module, P::RESET));
		addLabel(this, Vec(109.f, 90.f), "RESET", 4.4f, kDim);
		addParam(createParamCentered<VCVButton>(mm2px(Vec(119.f, 85.f)), module, P::NEXT));
		addLabel(this, Vec(119.f, 90.f), "NEXT", 4.4f, kDim);
		addParam(createParamCentered<VCVButton>(mm2px(Vec(129.f, 85.f)), module, P::TRIGGER));
		addLabel(this, Vec(129.f, 90.f), "TRIG", 4.4f, kDim);
		addChild(createLightCentered<SmallLight<YellowLight>>(mm2px(Vec(138.f, 83.f)), module, M::WAIT_LIGHT));
		addLabel(this, Vec(138.f, 87.f), "WAIT", 4.f, kDim);
		addChild(createLightCentered<SmallLight<BlueLight>>(mm2px(Vec(145.f, 83.f)), module, M::MEET_LIGHT));
		addLabel(this, Vec(145.f, 87.f), "MEET", 4.f, kDim);
		addTextSwitch(this, Vec(89.f, 95.5f), Vec(13.f, 4.f), module, P::RANGE, nullptr, 6.f);
		addTextSwitch(this, Vec(103.f, 95.5f), Vec(13.f, 4.f), module, P::QUANTIZE, nullptr, 6.f);
		trim(114.5f, 95.f, P::FINE, nullptr);
		addLabel(this, Vec(114.5f, 91.2f), "FINE", 4.f, kDim);
		addDyn(this, Vec(134.f, 95.5f), 30.f, [=]() {
			if (!module) return std::string("145 BPM  meet 15");
			const auto& s = module->snap;
			std::string t = s.external ? (s.waiting ? std::string("EXT wait") : string::f("EXT %.1f BPM", 60.0 / std::max(1e-3, s.quarterS)))
			                           : string::f("%.1f BPM", module->params[P::TEMPO].getValue());
			if (s.meetIn > 0) t += string::f("  meet %lld", s.meetIn);
			else if (s.meetIn == -1) t += "  meet >256";
			else if (module->meetMask) t += "  meet never";
			return t;
		}, 4.4f, kAmber);

		// ---- Slot editor ----
		header(182.f, 13.f, "SLOT");
		EditorDisplay* ed = new EditorDisplay;
		ed->module = module;
		ed->box.pos = mm2px(Vec(154.f, 15.f));
		ed->box.size = mm2px(Vec(56.f, 19.f));
		addChild(ed);
		for (int s = 0; s < kSlots; ++s) {
			SlotTab* t = new SlotTab;
			t->module = module;
			t->slot = s;
			t->box.size = mm2px(Vec(8.4f, 4.f));
			t->box.pos = mm2px(Vec(154.f + 9.5f * s, 35.4f));
			addChild(t);
		}
		static const char* const fieldLabels[P::SLOT_FIELDS] = {"ENGINE", "DEST", "CHORD", "ANSWER", "ANS ON", "STRIKE", "LIFT", "INVERT",
		                                                        "COPIES", "DETUNE", "WIDTH", "SPREAD", "POSITION", "SCAN", "TRANSP", "DECAY"};
		for (int f = 0; f < P::SLOT_FIELDS; ++f) {
			const bool text = f < 6;
			// Text fields: ENGINE..ANSWER on one row, ANS ON and STRIKE below; the ten
			// knobs continue that grid (LIFT and INVERT beside STRIKE).
			const int k = f - 6 + 2;
			const float y = text ? 44.f + 8.f * (f / 4) : 54.f + 14.f * (k / 4);
			const float xx = 160.f + 14.f * (text ? f % 4 : k % 4);
			addLabel(this, Vec(xx, y + (text ? 3.6f : 5.9f)), fieldLabels[f], 4.3f, kDim);
			for (int s = 0; s < kSlots; ++s) {
				const int id = P::slotParam(s, f);
				widget::Widget* w = nullptr;
				if (text) {
					w = addTextSwitch(this, Vec(xx, y - 0.6f), Vec(13.4f, 4.6f), module, id, nullptr, 5.6f);
				} else {
					app::ParamWidget* k = createParamCentered<RoundSmallBlackKnob>(mm2px(Vec(xx, y)), module, id);
					addParam(k);
					w = k;
				}
				slotWidgets[s].push_back(w);
			}
		}

		// ---- Classic path, stab, dub ----
		header(237.5f, 13.f, "VOICE + DUB");
		const float cx[4] = {219.5f, 231.f, 242.5f, 254.f};
		trim(cx[0], 19.f, P::CUTOFF, "CUTOFF");
		trim(cx[1], 19.f, P::RESONANCE, "RES");
		trim(cx[2], 19.f, P::DRIVE, "DRIVE");
		trim(cx[3], 19.f, P::VOLUME, "VOLUME");
		trim(cx[0], 29.f, P::F_ATTACK, "F ATK");
		trim(cx[1], 29.f, P::F_DECAY, "F DEC");
		trim(cx[2], 29.f, P::F_DEPTH, "F DEPTH");
		addTextSwitch(this, Vec(cx[3], 29.f), Vec(10.f, 4.f), module, P::EG_MODE, nullptr, 6.f);
		addLabel(this, Vec(cx[3], 33.6f), "EG", 4.4f, kDim);
		trim(cx[0], 39.f, P::A_ATTACK, "A ATK");
		trim(cx[1], 39.f, P::A_DECAY, "A DEC");
		small(cx[2], 40.f, P::STAB_CUTOFF, "STAB CUT");
		trim(cx[3], 40.f, P::STAB_RES, "STAB RES");
		trim(cx[0], 51.f, P::STAB_ENV, "GESTURE");
		small(cx[1], 52.f, P::TIME, "TIME");
		small(cx[2], 52.f, P::FEEDBACK, "FEEDBK");
		trim(cx[3], 51.f, P::CROSS, "CROSS");
		trim(cx[0], 63.f, P::LOW_CUT, "LOW CUT");
		trim(cx[1], 63.f, P::HIGH_CUT, "HI CUT");
		knob(cx[2] + 0.5f, 66.f, P::DRY, "DRY");
		knob(cx[3] + 1.f, 66.f, P::RETURN, "RETURN");
		addParam(createLightParamCentered<VCVLightButton<LargeSimpleLight<RedLight>>>(mm2px(Vec(222.f, 83.f)), module, P::THROW, M::THROW_LIGHT));
		addLabel(this, Vec(222.f, 89.6f), "THROW", 5.f, kWhite);
		addChild(createLightCentered<SmallLight<GreenLight>>(mm2px(Vec(229.f, 78.f)), module, M::SEND_LIGHT));
		addParam(createLightParamCentered<VCVLightButton<MediumSimpleLight<WhiteLight>>>(mm2px(Vec(235.f, 83.f)), module, P::CUT, M::CUT_LIGHT));
		addLabel(this, Vec(235.f, 88.4f), "CUT", 4.6f, kDim);
		addTextSwitch(this, Vec(246.f, 80.6f), Vec(10.f, 4.f), module, P::AUTO, nullptr, 6.f);
		addLabel(this, Vec(246.f, 84.8f), "AUTO", 4.2f, kDim);
		knob(256.f, 83.f, P::MAIN, nullptr);
		addLabel(this, Vec(256.f, 90.f), "MAIN", 5.f);
		addParam(createParamCentered<VCVButton>(mm2px(Vec(235.f, 95.f)), module, P::CLEAR));
		addLabel(this, Vec(227.f, 95.f), "CLEAR", 4.2f, kDim);
		addDyn(this, Vec(249.f, 95.5f), 20.f, [=]() {
			return module ? string::f("%.0f ms", module->snap.delayMs) : std::string("310 ms");
		}, 4.4f, kAmber);

		// ---- Patch field: the original 4 x 8 matrix ----
		struct J {
			int id;
			const char* label;
			bool out;
		};
		const J field[8][4] = {
			{{M::VCO1_INPUT, "VCO1", false}, {M::VCO1_SUB_INPUT, "SUB1", false}, {M::VCO1_PWM_INPUT, "PWM1", false}, {M::VCA_OUTPUT, "VCA", true}},
			{{M::VCO1_OUTPUT, "A0", true}, {M::VCO1_SUB1_OUTPUT, "A1", true}, {M::VCO1_SUB2_OUTPUT, "A2", true}, {M::VCA_INPUT, "VCA", false}},
			{{M::VCO2_INPUT, "VCO2", false}, {M::VCO2_SUB_INPUT, "SUB2", false}, {M::VCO2_PWM_INPUT, "PWM2", false}, {M::VCA_EG_OUTPUT, "VCA EG", true}},
			{{M::VCO2_OUTPUT, "B0", true}, {M::VCO2_SUB1_OUTPUT, "B1", true}, {M::VCO2_SUB2_OUTPUT, "B2", true}, {M::CUTOFF_INPUT, "CUTOFF", false}},
			{{M::PLAY_INPUT, "PLAY", false}, {M::RESET_INPUT, "RESET", false}, {M::TRIGGER_INPUT, "TRIG", false}, {M::VCF_EG_OUTPUT, "VCF EG", true}},
			{{M::RHYTHM1_INPUT, "RHY1", false}, {M::RHYTHM2_INPUT, "RHY2", false}, {M::RHYTHM3_INPUT, "RHY3", false}, {M::RHYTHM4_INPUT, "RHY4", false}},
			{{M::SEQ1_OUTPUT, "SEQ1", true}, {M::SEQ1_CLK_OUTPUT, "CLK1", true}, {M::SEQ2_OUTPUT, "SEQ2", true}, {M::SEQ2_CLK_OUTPUT, "CLK2", true}},
			{{-1, "", false}, {M::CLOCK_INPUT, "CLOCK", false}, {M::CLOCK_OUTPUT, "CLOCK", true}, {M::TRIGGER_OUTPUT, "TRIG", true}},
		};
		for (int r = 0; r < 8; ++r)
			for (int c = 0; c < 4; ++c) {
				const J& j = field[r][c];
				if (j.id < 0) continue;
				const Vec pos(268.5f + 9.5f * c, 18.f + 14.f * r);
				if (j.out) addOutput(createOutputCentered<PJ301MPort>(mm2px(pos), module, j.id));
				else addInput(createInputCentered<PJ301MPort>(mm2px(pos), module, j.id));
				addLabel(this, Vec(pos.x, pos.y - 5.5f), j.label, 4.f, j.out ? kWhite : kDim);
			}

		// ---- Added buses ----
		const J extra[25] = {
			{M::EXT_A_INPUT, "EXT A", false}, {M::EXT_B_INPUT, "EXT B", false}, {M::SHAPE_A_INPUT, "SHAPE A", false},
			{M::SHAPE_B_INPUT, "SHAPE B", false}, {M::STRIKE_A_INPUT, "STRK A", false}, {M::STRIKE_B_INPUT, "STRK B", false},
			{M::THROW_INPUT, "THROW", false}, {M::CUT_INPUT, "CUT", false}, {M::RETURN_L_INPUT, "RET L", false},
			{M::RETURN_R_INPUT, "RET R", false},
			{M::MAIN_L_OUTPUT, "MAIN L", true}, {M::MAIN_R_OUTPUT, "MAIN R", true}, {M::BASS_OUTPUT, "BASS", true},
			{M::STAB_L_OUTPUT, "STAB L", true}, {M::STAB_R_OUTPUT, "STAB R", true}, {M::ECHO_L_OUTPUT, "ECHO L", true},
			{M::ECHO_R_OUTPUT, "ECHO R", true}, {M::SEND_L_OUTPUT, "SEND L", true}, {M::SEND_R_OUTPUT, "SEND R", true},
			{M::MEET_OUTPUT, "MEET", true}, {M::DIVISIONS_OUTPUT, "DIVS", true}, {M::PITCH_A_OUTPUT, "PITCH A", true},
			{M::GATE_A_OUTPUT, "GATE A", true}, {M::PITCH_B_OUTPUT, "PITCH B", true}, {M::GATE_B_OUTPUT, "GATE B", true},
		};
		for (int i = 0; i < 25; ++i) {
			const Vec pos(8.f + 10.f * i + (i >= 10 ? 4.f : 0.f), 117.f);
			const J& j = extra[i];
			if (j.out) addOutput(createOutputCentered<PJ301MPort>(mm2px(pos), module, j.id));
			else addInput(createInputCentered<PJ301MPort>(mm2px(pos), module, j.id));
			addLabel(this, Vec(pos.x, pos.y - 5.6f), j.label, 3.9f, j.out ? kWhite : kDim);
		}
	}

	void step() override {
		Submarinicon* m = dynamic_cast<Submarinicon*>(module);
		const int sel = m ? m->selected : 4;
		for (int s = 0; s < kSlots; ++s)
			for (widget::Widget* w : slotWidgets[s]) w->visible = s == sel;
		ModuleWidget::step();
	}

	void appendContextMenu(Menu* menu) override {
		Submarinicon* m = dynamic_cast<Submarinicon*>(module);
		if (!m) return;
		menu->addChild(new MenuSeparator);
		menu->addChild(createMenuLabel("Scenes (undoable)"));
		auto scene = [=](const std::string& name, std::function<Params()> make) {
			return createMenuItem(name, "", [=]() {
				history::ModuleChange* h = new history::ModuleChange;
				h->name = "SUBMARINICON " + name;
				h->moduleId = m->id;
				h->oldModuleJ = m->toJson();
				m->applyScene(make());
				h->newModuleJ = m->toJson();
				APP->history->push(h);
			});
		};
		menu->addChild(scene("DUB: bass, minor 9 stab, R3 throws", [] { return dubScene(5); }));
		menu->addChild(scene("DIVIDE: dry reference (six dividers, ladder, VCA)", [] { return divideScene(); }));
		menu->addChild(createSubmenuItem("Study passes (145 BPM)", "", [=](Menu* sub) {
			sub->addChild(scene("2 Minor 9 on saws", [] { return dubScene(2); }));
			sub->addChild(scene("3 Wavetable", [] { return dubScene(3); }));
			sub->addChild(scene("4 Unison", [] { return dubScene(4); }));
			sub->addChild(scene("5 Dub sends", [] { return dubScene(5); }));
		}));

		menu->addChild(new MenuSeparator);
		menu->addChild(createMenuLabel("Time"));
		menu->addChild(createBoolPtrMenuItem("PAIR: rhythms follow the divisors (A1 R1, A2 R2, B1 R3, B2 R4)", "", &m->pair));
		menu->addChild(createSubmenuItem("MEET members", "", [=](Menu* sub) {
			for (int j = 0; j < kRhythms; ++j)
				sub->addChild(createCheckMenuItem(string::f("R%d", j + 1), "", [=]() { return bool((m->meetMask >> j) & 1); },
				                                  [=]() { m->meetMask ^= 1 << j; }));
		}));
		menu->addChild(createIndexSubmenuItem("Accent rhythm", {"None", "R1", "R2", "R3", "R4"},
		                                      [=]() { return size_t(m->accentRhythm + 1); },
		                                      [=](size_t i) { m->accentRhythm = int(i) - 1; }));
		menu->addChild(createSubmenuItem("Rhythm phases", "", [=](Menu* sub) {
			std::vector<std::string> names;
			for (int k = 0; k < 16; ++k) names.push_back(string::f("%d", k));
			for (int j = 0; j < kRhythms; ++j)
				sub->addChild(createIndexSubmenuItem(string::f("R%d", j + 1), names, [=]() { return size_t(m->phase[j]); },
				                                     [=](size_t i) { m->phase[j] = int(i); }));
		}));
		static const int kPpqn[8] = {1, 2, 4, 8, 12, 24, 48, 96};
		menu->addChild(createIndexSubmenuItem("CLOCK input pulses per quarter", {"1", "2", "4", "8", "12", "24", "48", "96"},
		                                      [=]() {
			                                      for (size_t i = 0; i < 8; ++i)
				                                      if (kPpqn[i] == m->ppqn) return i;
			                                      return size_t(2);
		                                      },
		                                      [=](size_t i) { m->ppqn = kPpqn[i]; }));
		menu->addChild(createBoolPtrMenuItem("CLOCK: divide to 4 ticks per quarter (instead of one tick per edge)", "", &m->convert));

		menu->addChild(new MenuSeparator);
		menu->addChild(createMenuLabel("Voices"));
		menu->addChild(createBoolPtrMenuItem("Live edit: chord changes sound at once (instead of at the next strike)", "", &m->liveEdit));
		menu->addChild(createIndexSubmenuItem("Oscillator capacity", {"48", "96", "192"},
		                                      [=]() { return size_t(m->capacity <= 48 ? 0 : m->capacity <= 96 ? 1 : 2); },
		                                      [=](size_t i) { m->capacity = i == 0 ? 48 : i == 1 ? 96 : 192; }));
		menu->addChild(createIndexSubmenuItem("PITCH / GATE A follow", {"A0", "A1", "A2"}, [=]() { return size_t(m->polySlot[0]); },
		                                      [=](size_t i) { m->polySlot[0] = int(i); }));
		menu->addChild(createIndexSubmenuItem("PITCH / GATE B follow", {"B0", "B1", "B2"}, [=]() { return size_t(m->polySlot[1] - 3); },
		                                      [=](size_t i) { m->polySlot[1] = 3 + int(i); }));

		menu->addChild(new MenuSeparator);
		menu->addChild(createMenuLabel("Echo and jacks"));
		menu->addChild(createBoolPtrMenuItem("Echo time synced (off: free, TIME x 50 ms)", "", &m->delaySync));
		menu->addChild(createBoolPtrMenuItem("Clock, trigger and SEQ clocks at 10 V (off: 5 V)", "", &m->trig10V));
		menu->addChild(createBoolPtrMenuItem("SEQ outs at full +-5 V", "", &m->seqForce5));
		menu->addChild(createBoolPtrMenuItem("SEQ outs quantized", "", &m->seqQuantize));
	}
};

Model* modelSubmarinicon = createModel<Submarinicon, SubmariniconWidget>("SUBMARINICON");
