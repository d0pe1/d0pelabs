// SUBMARINICON module: the headless instrument (submarinicon/dsp/include/submarinicon) behind a
// 60 HP Rack panel.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Knobs are read into Params every 16 samples (panel.hpp maps them), jacks every sample. Menu
// settings live in the patch JSON. The slot editor shows the selected slot's controls, and only
// those its engine and output use; every slot and engine keeps its own stable parameters, so a
// mapping never changes meaning. Param, input, output and light IDs are append-only.
#include "plugin.hpp"

#include <submarinicon/panel.hpp>
#include <submarinicon/scenes.hpp>

#include <osdialog.h>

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

// A parent frequency knob: shows the note (with cents) and the frequency.
struct FreqQuantity : ParamQuantity {
	std::string getDisplayValueString() override {
		const double hz = kC4 * std::pow(16.0, double(getValue()));
		return noteName(hz) + string::f("  (%.1f Hz)", hz);
	}
	void setDisplayValueString(std::string s) override {
		const double hz = std::atof(s.c_str());
		if (hz > 0.0) setValue(parentKnobFor(hz));
	}
};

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
const char* const kEngineShort[kEngines] = {"DIVIDE", "SINE", "TRI", "SAW", "PULSE", "TABLE", "EXT", "OFF", "PM", "MODAL"};
const char* const kDestShort[3] = {"CLASSIC", "BASS", "STAB"};
const char* const kStrikeShort[kStrikeSrcs] = {"LANE A", "LANE B", "R1", "R2", "R3", "R4", "TRIG", "SILENT"};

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
		LEARN_PITCH_INPUT, LEARN_TRIG_INPUT,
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
	bool learnLowest = false;
	int echoMode = 0;
	bool restrikeInvert = false;

	// Step memory (UI thread edits it with undo; copied to the instrument at the control rate).
	Step steps[kLanes][kMaxSteps];

	// MIDI in.
	midi::InputQueue midiIn;
	int midiClockAge = 1 << 30;  // samples since the last timing clock

	// User wavetables per slot. The audio thread reads tablePtr; the UI thread
	// keeps the bank it replaced until the next swap (the instrument crossfades).
	std::shared_ptr<const fdam::WavetableBank> table[kSlots], retired[kSlots];
	std::atomic<const fdam::WavetableBank*> tablePtr[kSlots];
	std::string tablePath[kSlots], tableError[kSlots];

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
		const Params dub = dubTechnoScene();
		P::fromParams(dub, d);
		const char* gname[kGroups] = {"A", "B"};
		for (int g = 0; g < kGroups; ++g) {
			const int o = g * (P::B_FREQ - P::A_FREQ);
			configParam<FreqQuantity>(P::A_FREQ + o, 0.f, 1.f, d[P::A_FREQ + o], string::f("Parent %s", gname[g]));
			configParam<DenQuantity>(P::A_SUB1 + o, 0.f, 1.f, d[P::A_SUB1 + o], string::f("%s1 divisor", gname[g]));
			configParam<DenQuantity>(P::A_SUB2 + o, 0.f, 1.f, d[P::A_SUB2 + o], string::f("%s2 divisor", gname[g]));
			configSwitch(P::A_WAVE + o, 0.f, 2.f, d[P::A_WAVE + o], string::f("Wave %s", gname[g]),
			             {"Square (all)", "Middle (parent pulse, subs saw)", "Saw (all)"});
			configSwitch(P::A_ASSIGN_P + o, 0.f, 1.f, d[P::A_ASSIGN_P + o], string::f("SEQ %s to parent", gname[g]), {"Off", "On"});
			configSwitch(P::A_ASSIGN_S1 + o, 0.f, 1.f, d[P::A_ASSIGN_S1 + o], string::f("SEQ %s to %s1 divisor", gname[g], gname[g]), {"Off", "On"});
			configSwitch(P::A_ASSIGN_S2 + o, 0.f, 1.f, d[P::A_ASSIGN_S2 + o], string::f("SEQ %s to %s2 divisor", gname[g], gname[g]), {"Off", "On"});
			for (int i = 0; i < kMaxSteps; ++i)
				configParam(P::stepParam(g, i), -1.f, 1.f, d[P::stepParam(g, i)], string::f("SEQ %s step %d", gname[g], i + 1), " x range");
			configSwitch(P::PAGE_A + g, 0.f, 3.f, 0.f, string::f("SEQ %s page", gname[g]), {"1-4", "5-8", "9-12", "13-16"});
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
			configSwitch(sp(P::FLD_DEST), 0.f, 2.f, d[sp(P::FLD_DEST)], n + " output",
			             {"Classic (filter + VCA)", "Bass (mono)", "Stab (stereo, echo)"});
			configSwitch(sp(P::FLD_CHORD), 0.f, float(kShapes - 1), d[sp(P::FLD_CHORD)], n + " chord", chords);
			configSwitch(sp(P::FLD_ANSWER), -1.f, float(kShapes - 1), d[sp(P::FLD_ANSWER)], n + " answer chord", answers);
			configSwitch(sp(P::FLD_ANSWER_ON), 0.f, 3.f, d[sp(P::FLD_ANSWER_ON)], n + " answer on", {"R1", "R2", "R3", "R4"});
			configSwitch(sp(P::FLD_STRIKE), 0.f, float(kStrikeSrcs - 1), d[sp(P::FLD_STRIKE)], n + " played by",
			             {"Lane A", "Lane B", "R1", "R2", "R3", "R4", "Trigger", "Silent"});
			configParam(sp(P::FLD_LIFT), 0.f, 3.f, d[sp(P::FLD_LIFT)], n + " lift")->snapEnabled = true;
			configParam(sp(P::FLD_INVERT), -3.f, 3.f, d[sp(P::FLD_INVERT)], n + " chord inversion")->snapEnabled = true;
			configParam(P::answerInvertParam(s), -3.f, 3.f, d[P::answerInvertParam(s)], n + " answer chord inversion")->snapEnabled = true;
			configSwitch(sp(P::FLD_COPIES), 0.f, 3.f, d[sp(P::FLD_COPIES)], n + " unison voices per note", {"1", "3", "5", "7"});
			configParam(sp(P::FLD_DETUNE), 0.f, 50.f, d[sp(P::FLD_DETUNE)], n + " detune", " cents");
			configParam(sp(P::FLD_WIDTH), 0.f, 1.f, d[sp(P::FLD_WIDTH)], n + " width", "%", 0.f, 100.f);
			configParam(sp(P::FLD_SPREAD), -1.f, 1.f, d[sp(P::FLD_SPREAD)], n + " table spread across the chord");
			configParam(sp(P::FLD_POSITION), 0.f, 1.f, d[sp(P::FLD_POSITION)], n + " table position", "%", 0.f, 100.f);
			configParam(sp(P::FLD_SCAN), -1.f, 1.f, d[sp(P::FLD_SCAN)], n + " envelope scan");
			configParam(sp(P::FLD_TRANSPOSE), -36.f, 36.f, d[sp(P::FLD_TRANSPOSE)], n + " transpose", " st")->snapEnabled = true;
			configParam(sp(P::FLD_DECAY), 0.f, 1.f, d[sp(P::FLD_DECAY)], n + " decay", " s", 200.f, 0.02f);
			auto sp2 = [&](int f) { return P::slot2Param(s, f); };
			configSwitch(sp2(P::FLD2_CHANGE), 0.f, 1.f, d[sp2(P::FLD2_CHANGE)], n + " chord change",
			             {"HIT", "LEAD"});
			configParam(sp2(P::FLD2_LEAD_GLIDE), 0.f, 0.25f, d[sp2(P::FLD2_LEAD_GLIDE)], n + " lead glide", " ms", 0.f, 1000.f);
			configParam(sp2(P::FLD2_STRUM), 0.f, 32.f, d[sp2(P::FLD2_STRUM)], n + " strum", " ms");
			configSwitch(sp2(P::FLD2_STRUM_DIR), 0.f, 2.f, d[sp2(P::FLD2_STRUM_DIR)], n + " strum direction", {"UP", "DOWN", "OUT-IN"});
			auto sp3 = [&](int f) { return P::slot3Param(s, f); };
			configParam(sp3(P::FLD3_PM_RATIO), 0.f, 1.f, d[sp3(P::FLD3_PM_RATIO)], n + " PM ratio", ":1", 128.f, 0.125f);
			configParam(sp3(P::FLD3_PM_INDEX), 0.f, 8.f, d[sp3(P::FLD3_PM_INDEX)], n + " PM index", " rad");
			configParam(sp3(P::FLD3_PM_DECAY), 0.005f, 2.f, d[sp3(P::FLD3_PM_DECAY)], n + " PM index decay", " ms", 0.f, 1000.f);
			configParam(sp3(P::FLD3_PM_FEEDBACK), 0.f, 0.8f, d[sp3(P::FLD3_PM_FEEDBACK)], n + " PM feedback");
			configParam(sp3(P::FLD3_MATERIAL), 0.f, 1.f, d[sp3(P::FLD3_MATERIAL)], n + " material (string .. bar)", "%", 0.f, 100.f);
			configParam(sp3(P::FLD3_STRIKE_POS), 0.f, 1.f, d[sp3(P::FLD3_STRIKE_POS)], n + " strike point", "%", 0.f, 100.f);
			configParam(sp3(P::FLD3_DAMPING), 0.f, 1.f, d[sp3(P::FLD3_DAMPING)], n + " damping of the upper modes", "%", 0.f, 100.f);
		}
		configParam(P::GLIDE, 0.f, 2.f, d[P::GLIDE], "Step glide time", " ms", 0.f, 1000.f);
		configButton(P::LEARN, "Learn the LEARN cable's chord into the selected slot");
		for (int j = 0; j < kRhythms; ++j) {
			configParam<DenQuantity>(P::RATE1 + j, 0.f, 1.f, d[P::RATE1 + j], string::f("Rhythm %d divisor", j + 1));
			configSwitch(P::ROUTE_A1 + j, 0.f, 1.f, d[P::ROUTE_A1 + j], string::f("Rhythm %d to lane A", j + 1), {"Off", "On"});
			configSwitch(P::ROUTE_B1 + j, 0.f, 1.f, d[P::ROUTE_B1 + j], string::f("Rhythm %d to lane B", j + 1), {"Off", "On"});
		}
		for (int l = 0; l < kLanes; ++l) {
			configSwitch(P::LOGIC_A + l, 0.f, 3.f, d[P::LOGIC_A + l], string::f("Lane %c logic", 'A' + l), {"ANY", "ONE", "ALL", "PARITY"});
			configParam(P::LENGTH_A + l, 1.f, 16.f, d[P::LENGTH_A + l], string::f("Lane %c length", 'A' + l), " steps")->snapEnabled = true;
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
		                                   "Strike A", "Strike B", "Throw", "Cut (gate)", "Return L", "Return R (normalled to L)",
		                                   "Learn pitch (poly 1 V/oct)", "Learn (trigger)"};
		for (int i = 0; i < NUM_INPUTS; ++i) configInput(i, inNames[i]);
		const char* outNames[NUM_OUTPUTS] = {"Classic VCA", "VCO 1 (A0)", "VCO 1 SUB 1 (A1)", "VCO 1 SUB 2 (A2)", "VCA EG",
		                                     "VCO 2 (B0)", "VCO 2 SUB 1 (B1)", "VCO 2 SUB 2 (B2)", "VCF EG",
		                                     "SEQ 1", "SEQ 1 clock", "SEQ 2", "SEQ 2 clock", "Clock", "Trigger",
		                                     "Main L", "Main R (unpatched: L carries the mono blend)", "Bass", "Stab L", "Stab R",
		                                     "Echo L", "Echo R", "Send L", "Send R", "Meet", "Divisions (4 channels)",
		                                     "Pitch A (poly)", "Gate A (poly)", "Pitch B (poly)", "Gate B (poly)"};
		for (int i = 0; i < NUM_OUTPUTS; ++i) configOutput(i, outNames[i]);

		for (auto& t : tablePtr) t.store(nullptr);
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
		p.learnSlot = selected;
		p.learnLowest = learnLowest;
		p.echoMode = EchoMode(std::clamp(echoMode, 0, 2));
		p.restrikeInvert = restrikeInvert;
		for (int l = 0; l < kLanes; ++l)
			for (int i = 0; i < kMaxSteps; ++i) p.stepData[l][i] = steps[l][i];
		for (int s = 0; s < kSlots; ++s) inst->table[s] = tablePtr[s].load();
	}

	// UI thread. "" selects the built-in bank.
	bool setTable(int s, const std::string& path) {
		std::shared_ptr<const fdam::WavetableBank> b;
		if (!path.empty()) {
			std::string err;
			b = fdam::loadWavetable(path, &err);
			if (!b) {
				tableError[s] = err.empty() ? "cannot read the file" : err;
				tablePath[s] = path;  // kept, so the patch still names it
				return false;
			}
		}
		retired[s] = table[s];
		table[s] = b;
		tablePtr[s].store(b.get());
		tablePath[s] = path;
		tableError[s].clear();
		return true;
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
		learnLowest = false;
		echoMode = 0;
		restrikeInvert = false;
		for (auto& lane : steps)
			for (auto& st : lane) st = Step{};
		const int ph[kRhythms] = {2, 0, 0, 0};
		for (int j = 0; j < kRhythms; ++j) phase[j] = ph[j];
		polySlot[0] = 1;
		polySlot[1] = 4;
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
		json_object_set_new(r, "learnLowest", json_boolean(learnLowest));
		json_object_set_new(r, "echoMode", json_integer(echoMode));
		json_object_set_new(r, "restrikeInvert", json_boolean(restrikeInvert));
		// Steps: only those that differ from the default.
		json_t* sa = json_array();
		for (int l = 0; l < kLanes; ++l)
			for (int i = 0; i < kMaxSteps; ++i) {
				const Step& st = steps[l][i];
				if (st.isDefault()) continue;
				json_t* o = json_object();
				json_object_set_new(o, "lane", json_integer(l));
				json_object_set_new(o, "step", json_integer(i));
				json_object_set_new(o, "gate", json_boolean(st.gate));
				json_object_set_new(o, "prob", json_real(st.prob));
				json_object_set_new(o, "tie", json_boolean(st.tie));
				json_object_set_new(o, "hits", json_integer(st.hits));
				json_object_set_new(o, "glide", json_boolean(st.glide));
				json_object_set_new(o, "shape", json_integer(st.shape));
				json_object_set_new(o, "invert", json_integer(st.invert));
				json_object_set_new(o, "velocity", json_real(st.velocity));
				json_t* lk = json_array();
				for (const Lock& k : st.locks) {
					json_t* e = json_array();
					json_array_append_new(e, json_integer(k.type));
					json_array_append_new(e, json_real(k.value));
					json_array_append_new(lk, e);
				}
				json_object_set_new(o, "locks", lk);
				json_array_append_new(sa, o);
			}
		json_object_set_new(r, "steps", sa);
		// Learned chords (semitones from the anchor) and user wavetables.
		json_t* la = json_array();
		for (int s = 0; s < kSlots; ++s) {
			json_t* v = json_array();
			const Voicing& lv = inst->learned[s];
			for (int i = 0; i < lv.count && i < kMaxTones; ++i) json_array_append_new(v, json_real(lv.semi[i]));
			json_array_append_new(la, v);
		}
		json_object_set_new(r, "learned", la);
		json_t* ta = json_array();
		for (int s = 0; s < kSlots; ++s) json_array_append_new(ta, json_string(tablePath[s].c_str()));
		json_object_set_new(r, "tables", ta);
		json_object_set_new(r, "midi", midiIn.toJson());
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
		gb("learnLowest", learnLowest);
		gi("echoMode", echoMode, 0, 2);
		gb("restrikeInvert", restrikeInvert);
		if (json_t* sa = json_object_get(r, "steps")) {
			size_t k;
			json_t* o;
			json_array_foreach(sa, k, o) {
				const int l = int(json_integer_value(json_object_get(o, "lane")));
				const int i = int(json_integer_value(json_object_get(o, "step")));
				if (l < 0 || l >= kLanes || i < 0 || i >= kMaxSteps) continue;
				Step st;
				if (json_t* x = json_object_get(o, "gate")) st.gate = json_boolean_value(x);
				if (json_t* x = json_object_get(o, "prob")) st.prob = std::clamp(float(json_number_value(x)), 0.f, 1.f);
				if (json_t* x = json_object_get(o, "tie")) st.tie = json_boolean_value(x);
				if (json_t* x = json_object_get(o, "hits")) st.hits = std::clamp(int(json_integer_value(x)), 1, kMaxHits);
				if (json_t* x = json_object_get(o, "glide")) st.glide = json_boolean_value(x);
				if (json_t* x = json_object_get(o, "shape")) st.shape = std::clamp(int(json_integer_value(x)), -1, kShapes - 1);
				if (json_t* x = json_object_get(o, "invert")) st.invert = std::clamp(int(json_integer_value(x)), -3, 3);
				if (json_t* x = json_object_get(o, "velocity")) st.velocity = std::clamp(float(json_number_value(x)), 0.f, 1.f);
				if (json_t* lk = json_object_get(o, "locks"))
					for (int m = 0; m < kLocks && m < int(json_array_size(lk)); ++m) {
						json_t* e = json_array_get(lk, size_t(m));
						st.locks[m].type = std::clamp(int(json_integer_value(json_array_get(e, 0))), 0, kLockTypes - 1);
						st.locks[m].value = float(json_number_value(json_array_get(e, 1)));
					}
				steps[l][i] = st;
			}
		}
		if (json_t* la = json_object_get(r, "learned"))
			for (int s = 0; s < kSlots && s < int(json_array_size(la)); ++s) {
				json_t* v = json_array_get(la, size_t(s));
				Voicing lv;
				for (int i = 0; i < int(json_array_size(v)) && i < kMaxTones; ++i) {
					lv.id[lv.count] = lv.count;
					lv.semi[lv.count++] = json_number_value(json_array_get(v, size_t(i)));
				}
				inst->learned[s] = lv;
				++inst->learnedGen[s];
			}
		if (json_t* ta = json_object_get(r, "tables"))
			for (int s = 0; s < kSlots && s < int(json_array_size(ta)); ++s) {
				const char* path = json_string_value(json_array_get(ta, size_t(s)));
				setTable(s, path ? path : "");  // a missing file keeps the built-in bank, with a warning
			}
		if (json_t* m = json_object_get(r, "midi")) midiIn.fromJson(m);
		// Never restore a sounding note, a queued throw or echo audio (§11.2).
		pendingClear = true;
	}

	// MIDI for this sample: notes, bend and CCs go to the instrument; the
	// realtime messages into `in`.
	void readMidi(Inputs& in, int64_t frame) {
		midi::Message msg;
		while (midiIn.tryPop(&msg, frame)) {
			switch (msg.getStatus()) {
				case 0x9: inst->midi.noteOn(msg.getNote(), msg.getValue()); break;
				case 0x8: inst->midi.noteOff(msg.getNote()); break;
				case 0xb: inst->midi.cc(msg.getNote(), msg.getValue()); break;
				case 0xe: inst->midi.bend((int(msg.getValue()) << 7) | int(msg.getNote())); break;
				case 0xf:
					switch (msg.getChannel()) {
						case 0x8: in.midiPulse = true; midiClockAge = 0; break;
						case 0xa: in.midiStart = true; break;
						case 0xb: in.midiContinue = true; break;
						case 0xc: in.midiStop = true; break;
						default: break;
					}
					break;
				default: break;
			}
		}
	}

	void process(const ProcessArgs& args) override {
		if ((ctl++ & 15) == 0) {
			pullValues();
			P::toParams(values, inst->p);
			applySettings();
		}
		if (pendingClear.exchange(false)) inst->clearLive();

		Inputs in;
		readMidi(in, args.frame);
		if (midiClockAge < (1 << 30)) ++midiClockAge;
		// A timing clock within the last half second selects MIDI as the source.
		in.midiClockPresent = midiClockAge < int(0.5 * args.sampleRate);
		for (int g = 0; g < kGroups; ++g) {
			const int o = g * (VCO2_INPUT - VCO1_INPUT);
			in.vco[g] = inputs[VCO1_INPUT + o].getVoltage();
			in.vcoConnected[g] = inputs[VCO1_INPUT + o].isConnected();
			in.sub[g] = inputs[VCO1_SUB_INPUT + o].getVoltage();
			in.pwm[g] = inputs[VCO1_PWM_INPUT + o].getVoltage();
			in.pwmConnected[g] = inputs[VCO1_PWM_INPUT + o].isConnected();
			in.ext[g] = inputs[EXT_A_INPUT + g].getVoltageSum();
			in.extChannels[g] = inputs[EXT_A_INPUT + g].getChannels();
			for (int c = 0; c < std::min(in.extChannels[g], kMaxTones); ++c) in.extPoly[g][c] = inputs[EXT_A_INPUT + g].getVoltage(c);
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
		in.learnChannels = inputs[LEARN_PITCH_INPUT].getChannels();
		for (int c = 0; c < std::min(in.learnChannels, 16); ++c) in.learnPitch[c] = inputs[LEARN_PITCH_INPUT].getVoltage(c);
		in.learnTrig = inputs[LEARN_TRIG_INPUT].getVoltage() + (params[P::LEARN].getValue() > 0.5f ? 10.f : 0.f);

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
			for (int l = 0; l < kLanes; ++l) {
				const int page = std::clamp(int(values[P::PAGE_A + l] + 0.5f), 0, 3);
				for (int i = 0; i < 4; ++i) {
					const int k = page * 4 + i;
					lights[STEP_LIGHT + l * 4 + i].setBrightness(o.pos[l] == k ? 1.f : (k < inst->p.length[l] ? 0.08f : 0.f));
				}
			}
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

// Step edits are one undo step each.
void editStep(Submarinicon* m, int lane, int step, std::function<void(Step&)> fn) {
	history::ModuleChange* h = new history::ModuleChange;
	h->name = string::f("SUBMARINICON step %c%d", 'A' + lane, step + 1);
	h->moduleId = m->id;
	h->oldModuleJ = m->toJson();
	fn(m->steps[lane][step]);
	h->newModuleJ = m->toJson();
	APP->history->push(h);
}

std::string stepFlags(const Step& st) {
	std::string f;
	auto add = [&](const std::string& x) {
		if (!f.empty()) f += " ";
		f += x;
	};
	if (!st.gate) add("rest");
	if (st.prob < 1.f) add(string::f("%d%%", int(std::lround(st.prob * 100.f))));
	if (st.hits > 1) add(string::f("x%d", st.hits));
	if (st.tie) add("tie");
	if (st.glide) add("gl");
	if (st.shape >= 0) add("ch");
	if (st.invert) add(string::f("inv%+d", st.invert));
	if (st.velocity < 1.f) add(string::f("v%d", int(std::lround(st.velocity * 100.f))));
	int locks = 0;
	for (const Lock& l : st.locks) locks += l.type != LockNone;
	if (locks) add(string::f("L%d", locks));
	return f;
}

// A step knob: its value is the step's pitch; right-click edits the step.
struct StepKnob : RoundSmallBlackKnob {
	Submarinicon* sub = nullptr;
	int lane = 0, step = 0;
	void appendContextMenu(ui::Menu* menu) override {
		if (!sub) return;
		Submarinicon* m = sub;
		const int l = lane, k = step;
		const Step st = m->steps[l][k];
		menu->addChild(new MenuSeparator);
		menu->addChild(createMenuLabel(string::f("SEQ %c step %d", 'A' + l, k + 1)));
		menu->addChild(createCheckMenuItem("Gate (off: a rest)", "", [=]() { return m->steps[l][k].gate; },
		                                   [=]() { editStep(m, l, k, [](Step& s) { s.gate = !s.gate; }); }));
		menu->addChild(createCheckMenuItem("Tie (no new attack after a sounding step)", "", [=]() { return m->steps[l][k].tie; },
		                                   [=]() { editStep(m, l, k, [](Step& s) { s.tie = !s.tie; }); }));
		menu->addChild(createCheckMenuItem("Glide into this step", "", [=]() { return m->steps[l][k].glide; },
		                                   [=]() { editStep(m, l, k, [](Step& s) { s.glide = !s.glide; }); }));
		static const int probs[7] = {100, 90, 75, 50, 25, 10, 0};
		menu->addChild(createSubmenuItem("Probability", string::f("%d%%", int(std::lround(st.prob * 100))), [=](Menu* sm) {
			for (int pr : probs)
				sm->addChild(createCheckMenuItem(string::f("%d%%", pr), "", [=]() { return std::lround(m->steps[l][k].prob * 100) == pr; },
				                                 [=]() { editStep(m, l, k, [=](Step& s) { s.prob = pr / 100.f; }); }));
		}));
		menu->addChild(createSubmenuItem("Hits (ratchets)", string::f("%d", st.hits), [=](Menu* sm) {
			for (int h = 1; h <= kMaxHits; ++h)
				sm->addChild(createCheckMenuItem(string::f("%d", h), "", [=]() { return m->steps[l][k].hits == h; },
				                                 [=]() { editStep(m, l, k, [=](Step& s) { s.hits = h; }); }));
		}));
		static const int vels[5] = {100, 85, 70, 50, 25};
		menu->addChild(createSubmenuItem("Velocity", string::f("%d%%", int(std::lround(st.velocity * 100))), [=](Menu* sm) {
			for (int v : vels)
				sm->addChild(createCheckMenuItem(string::f("%d%%", v), "", [=]() { return std::lround(m->steps[l][k].velocity * 100) == v; },
				                                 [=]() { editStep(m, l, k, [=](Step& s) { s.velocity = v / 100.f; }); }));
		}));
		menu->addChild(createSubmenuItem("Chord for this step's strikes", st.shape >= 0 ? shapeName(st.shape) : "slot's", [=](Menu* sm) {
			sm->addChild(createCheckMenuItem("The slot's (no override)", "", [=]() { return m->steps[l][k].shape < 0; },
			                                 [=]() { editStep(m, l, k, [](Step& s) { s.shape = -1; }); }));
			for (int c = 0; c < kShapes; ++c)
				sm->addChild(createCheckMenuItem(shapeName(c), "", [=]() { return m->steps[l][k].shape == c; },
				                                 [=]() { editStep(m, l, k, [=](Step& s) { s.shape = c; }); }));
		}));
		menu->addChild(createSubmenuItem("Inversion on this step", st.invert ? string::f("%+d", st.invert) : "the chord's", [=](Menu* sm) {
			for (int i = -3; i <= 3; ++i)
				sm->addChild(createCheckMenuItem(i ? string::f("%+d", i) : "The chord's own", "", [=]() { return m->steps[l][k].invert == i; },
				                                 [=]() { editStep(m, l, k, [=](Step& s) { s.invert = i; }); }));
		}));
		for (int n = 0; n < kLocks; ++n) {
			const Lock lk = st.locks[n];
			std::string right = lk.type == LockNone ? "" : string::f("%s %g", lockName(lk.type), lk.value);
			menu->addChild(createSubmenuItem(string::f("Lock %d", n + 1), right, [=](Menu* sm) {
				sm->addChild(createCheckMenuItem("None", "", [=]() { return m->steps[l][k].locks[n].type == LockNone; },
				                                 [=]() { editStep(m, l, k, [=](Step& s) { s.locks[n] = Lock{}; }); }));
				auto values = [=](int type, std::vector<float> vs, const char* fmt) {
					sm->addChild(createSubmenuItem(lockName(type), "", [=](Menu* vm) {
						for (float v : vs)
							vm->addChild(createCheckMenuItem(string::f(fmt, v), "", [=]() {
								const Lock& c = m->steps[l][k].locks[n];
								return c.type == type && c.value == v;
							}, [=]() { editStep(m, l, k, [=](Step& s) { s.locks[n] = Lock{type, v}; }); }));
					}));
				};
				std::vector<float> dens;
				for (int d = 1; d <= 16; ++d) dens.push_back(float(d));
				values(LockDen1, dens, "/ %.0f");
				values(LockDen2, dens, "/ %.0f");
				values(LockCutoff, {-3.f, -2.f, -1.f, -0.5f, 0.5f, 1.f, 2.f, 3.f}, "%+.1f oct");
				values(LockDecay, {-2.f, -1.f, 1.f, 2.f}, "x 2^%+.0f");
				values(LockPosition, {0.f, 0.25f, 0.5f, 0.75f, 1.f}, "%.2f");
				values(LockWidth, {0.f, 0.25f, 0.5f, 0.75f, 1.f}, "%.2f");
				values(LockSend, {0.f, 1.f}, "%.0f (1: send, 0: never)");
			}));
		}
		menu->addChild(createMenuItem("Reset this step", "", [=]() { editStep(m, l, k, [](Step& s) { s = Step{}; }); }));
	}
};

// The selected slot's wavetable: its name; a click opens the shared browser.
struct TableButton : widget::OpaqueWidget {
	Submarinicon* module = nullptr;
	int slot = 0;
	void draw(const DrawArgs& args) override {
		nvgBeginPath(args.vg);
		nvgRoundedRect(args.vg, 0, 0, box.size.x, box.size.y, 2.f);
		nvgFillColor(args.vg, nvgRGB(0x2a, 0x2d, 0x33));
		nvgFill(args.vg);
		std::shared_ptr<window::Font> font = APP->window->loadFont(asset::system("res/fonts/DejaVuSans.ttf"));
		if (!font) return;
		std::string t = "BUILT-IN";
		NVGcolor c = kAmber;
		if (module && !module->tablePath[slot].empty()) {
			t = system::getStem(module->tablePath[slot]);
			if (!module->tableError[slot].empty()) {
				t = "MISSING";
				c = kRose;
			}
		}
		if (t.size() > 11) t = t.substr(0, 10) + "~";
		nvgFontFaceId(args.vg, font->handle);
		nvgFontSize(args.vg, 7.5f);
		nvgFillColor(args.vg, c);
		nvgTextAlign(args.vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
		nvgText(args.vg, box.size.x / 2, box.size.y / 2 + 0.5f, t.c_str(), nullptr);
	}
	void onButton(const ButtonEvent& e) override {
		if (e.action != GLFW_PRESS || e.button != GLFW_MOUSE_BUTTON_LEFT || !module) return;
		Submarinicon* m = module;
		const int s = slot;
		ui::Menu* menu = createMenu();
		menu->addChild(createMenuLabel(string::f("%s wavetable", slotName(s))));
		menu->addChild(createCheckMenuItem("Built-in (six frames)", "", [=]() { return m->tablePath[s].empty(); },
		                                   [=]() { m->setTable(s, ""); }));
		if (!m->tableError[s].empty()) menu->addChild(createMenuLabel("Missing: " + m->tablePath[s]));
		menu->addChild(new MenuSeparator);
		appendWavetableBrowser(menu, [=](const std::string& p) { return m->tablePath[s] == p; },
		                       [=](const std::string& p) { m->setTable(s, p); });
		menu->addChild(new MenuSeparator);
		menu->addChild(createSubmenuItem("Wavetable folders", "", [=](Menu* sub) { appendWavetableFolders(sub); }));
		e.consume(this);
	}
};

// Shades a panel area whose controls nothing uses right now (they still work).
struct Dimmer : widget::TransparentWidget {
	std::function<bool()> idle;
	std::string why;
	void draw(const DrawArgs& args) override {
		if (!idle || !idle()) return;
		nvgBeginPath(args.vg);
		nvgRoundedRect(args.vg, 0, 0, box.size.x, box.size.y, 2.f);
		nvgFillColor(args.vg, nvgRGBA(0x16, 0x18, 0x1b, 0xb8));
		nvgFill(args.vg);
		std::shared_ptr<window::Font> font = APP->window->loadFont(asset::system("res/fonts/DejaVuSans.ttf"));
		if (!font || why.empty()) return;
		nvgFontFaceId(args.vg, font->handle);
		nvgFontSize(args.vg, 8.f);
		nvgFillColor(args.vg, kDim);
		nvgTextAlign(args.vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
		nvgText(args.vg, box.size.x / 2, box.size.y / 2, why.c_str(), nullptr);
	}
};

// The MIDI input: shows the device, a click opens the device menu.
struct SubMidiButton : widget::OpaqueWidget {
	Submarinicon* module = nullptr;
	void draw(const DrawArgs& args) override {
		const bool on = module && module->midiIn.getDeviceId() >= 0;
		nvgBeginPath(args.vg);
		nvgRoundedRect(args.vg, 0, 0, box.size.x, box.size.y, 2.f);
		nvgFillColor(args.vg, on ? kTeal : nvgRGB(0x2a, 0x2d, 0x33));
		nvgFill(args.vg);
		std::shared_ptr<window::Font> font = APP->window->loadFont(asset::system("res/fonts/DejaVuSans.ttf"));
		if (!font) return;
		nvgFontFaceId(args.vg, font->handle);
		nvgFontSize(args.vg, 8.f);
		nvgFillColor(args.vg, on ? nvgRGB(0, 0, 0) : kDim);
		nvgTextAlign(args.vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
		nvgText(args.vg, box.size.x / 2, box.size.y / 2 + 0.5f, "MIDI", nullptr);
	}
	void onButton(const ButtonEvent& e) override {
		if (e.action == GLFW_PRESS && e.button == GLFW_MOUSE_BUTTON_LEFT && module) {
			ui::Menu* menu = createMenu();
			menu->addChild(createMenuLabel("SUBMARINICON MIDI in"));
			appendMidiMenu(menu, &module->midiIn);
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
			l1 = "B1  Wavetable  ->  Stab";
			l2 = "Minor 7";
			l3 = "root A2  =  parent B (E5) / 6";
			l4 = "A2 C3 E3 G3   x3";
		} else {
			auto v = [&](int f) { return int(std::lround(module->params[P::slotParam(s, f)].getValue())); };
			const auto& sn = module->snap;
			const int eng = v(P::FLD_ENGINE);
			l1 = string::f("%s  %s", slotName(s), engineName(eng));
			if (eng != int(submarinicon::Engine::Off)) l1 += string::f("  ->  %s", kDestNames[std::clamp(v(P::FLD_DEST), 0, 2)]);
			const int ans = v(P::FLD_ANSWER);
			const bool tones = eng != int(submarinicon::Engine::Divide) && eng != int(submarinicon::Engine::Off);
			l2 = tones ? shapeName(v(P::FLD_CHORD)) : "";
			if (tones && ans >= 0) l2 += string::f(",  %s on R%d", shapeName(ans), v(P::FLD_ANSWER_ON) + 1);
			const double parent = sn.parentHz[s / 3];
			const double anchor = s % 3 == 0 ? parent : parent / std::max(1, sn.den[s]);
			if (s % 3) l3 = string::f("root %s  =  parent %c (%s) / %d", noteName(anchor).c_str(), 'A' + s / 3, noteName(parent).c_str(), sn.den[s]);
			else l3 = string::f("root %s  =  parent %c", noteName(anchor).c_str(), 'A' + s / 3);
			if (eng == int(submarinicon::Engine::Divide)) l4 = "the divided wave (the group's WAVE switch)";
			else if (eng == int(submarinicon::Engine::Off)) l4 = "off: its pitch still feeds the rhythms and taps";
			else if (eng == int(submarinicon::Engine::External)) l4 = "plays the EXT input (poly: one channel per note)";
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

// The slot editor's fields. Which ones show depends on the slot's engine and output.
enum EField {
	E_ENGINE, E_DEST, E_STRIKE, E_DECAY, E_CHORD, E_ANSWER, E_ANSON, E_CHANGE, E_GLIDE, E_LIFT, E_INVERT, E_TRANSP,
	E_VOICES, E_DETUNE, E_WIDTH, E_STRUM, E_STRUMDIR, E_TABLE, E_POSITION, E_SCAN, E_SPREAD, E_RATIO, E_INDEX,
	E_IDXDEC, E_FEEDBACK, E_MATERIAL, E_STRIKEPT, E_DAMPING, E_LEARN, E_ANSINV, E_COUNT
};
enum EKind { K_TEXT, K_KNOB, K_TABLE, K_LEARN };
struct EDef {
	const char* label;
	EKind kind;
};
const EDef kEDefs[E_COUNT] = {
	{"ENGINE", K_TEXT},   {"OUTPUT", K_TEXT},   {"PLAYED BY", K_TEXT}, {"DECAY", K_KNOB},  {"CHORD", K_TEXT},
	{"ANSWER", K_TEXT},   {"ANSWER ON", K_TEXT}, {"CHANGE", K_TEXT},   {"GLIDE", K_KNOB},  {"LIFT", K_TEXT},
	{"CHORD INV", K_TEXT}, {"TRANSPOSE", K_KNOB}, {"VOICES", K_TEXT},   {"DETUNE", K_KNOB}, {"WIDTH", K_KNOB},
	{"STRUM", K_KNOB},    {"STRUM DIR", K_TEXT}, {"TABLE", K_TABLE},   {"POSITION", K_KNOB}, {"SCAN", K_KNOB},
	{"SPREAD", K_KNOB},   {"RATIO", K_KNOB},     {"INDEX", K_KNOB},    {"INDEX DEC", K_KNOB}, {"FEEDBACK", K_KNOB},
	{"MATERIAL", K_KNOB}, {"STRIKE", K_KNOB},    {"DAMPING", K_KNOB},  {"LEARN", K_LEARN},
	{"ANSWER INV", K_TEXT},
};

int fieldParam(int s, int f) {
	switch (f) {
		case E_ENGINE: return P::slotParam(s, P::FLD_ENGINE);
		case E_DEST: return P::slotParam(s, P::FLD_DEST);
		case E_STRIKE: return P::slotParam(s, P::FLD_STRIKE);
		case E_DECAY: return P::slotParam(s, P::FLD_DECAY);
		case E_CHORD: return P::slotParam(s, P::FLD_CHORD);
		case E_ANSWER: return P::slotParam(s, P::FLD_ANSWER);
		case E_ANSON: return P::slotParam(s, P::FLD_ANSWER_ON);
		case E_CHANGE: return P::slot2Param(s, P::FLD2_CHANGE);
		case E_GLIDE: return P::slot2Param(s, P::FLD2_LEAD_GLIDE);
		case E_LIFT: return P::slotParam(s, P::FLD_LIFT);
		case E_INVERT: return P::slotParam(s, P::FLD_INVERT);
		case E_TRANSP: return P::slotParam(s, P::FLD_TRANSPOSE);
		case E_VOICES: return P::slotParam(s, P::FLD_COPIES);
		case E_DETUNE: return P::slotParam(s, P::FLD_DETUNE);
		case E_WIDTH: return P::slotParam(s, P::FLD_WIDTH);
		case E_STRUM: return P::slot2Param(s, P::FLD2_STRUM);
		case E_STRUMDIR: return P::slot2Param(s, P::FLD2_STRUM_DIR);
		case E_POSITION: return P::slotParam(s, P::FLD_POSITION);
		case E_SCAN: return P::slotParam(s, P::FLD_SCAN);
		case E_SPREAD: return P::slotParam(s, P::FLD_SPREAD);
		case E_RATIO: return P::slot3Param(s, P::FLD3_PM_RATIO);
		case E_INDEX: return P::slot3Param(s, P::FLD3_PM_INDEX);
		case E_IDXDEC: return P::slot3Param(s, P::FLD3_PM_DECAY);
		case E_FEEDBACK: return P::slot3Param(s, P::FLD3_PM_FEEDBACK);
		case E_MATERIAL: return P::slot3Param(s, P::FLD3_MATERIAL);
		case E_STRIKEPT: return P::slot3Param(s, P::FLD3_STRIKE_POS);
		case E_DAMPING: return P::slot3Param(s, P::FLD3_DAMPING);
		case E_LEARN: return P::LEARN;
		case E_ANSINV: return P::answerInvertParam(s);
		default: return -1;
	}
}

// What a text field shows.
std::string fieldText(Submarinicon* m, int s, int f) {
	const int id = fieldParam(s, f);
	const int v = m ? int(std::lround(m->params[id].getValue())) : 0;
	switch (f) {
		case E_ENGINE: return kEngineShort[std::clamp(v, 0, kEngines - 1)];
		case E_DEST: return kDestShort[std::clamp(v, 0, 2)];
		case E_STRIKE: return kStrikeShort[std::clamp(v, 0, kStrikeSrcs - 1)];
		case E_CHORD: return shapeShort(v);
		case E_ANSWER: return v < 0 ? "NONE" : shapeShort(v);
		case E_ANSON: return string::f("R%d", v + 1);
		case E_CHANGE: return v ? "LEAD" : "HIT";
		case E_LIFT: return v ? string::f("+%d", v) : "0";
		case E_INVERT: case E_ANSINV: return v ? string::f("%+d", v) : "0";
		case E_VOICES: return string::f("%d", 2 * std::clamp(v, 0, 3) + 1);
		case E_STRUMDIR: return v == 0 ? "UP" : v == 1 ? "DOWN" : "OUT-IN";
		default: return "";
	}
}

// The fields the slot's engine and output use, in editor order.
void editorFields(Submarinicon* m, int s, std::vector<int>& out) {
	out.clear();
	auto val = [&](int f) { return m ? m->params[fieldParam(s, f)].getValue() : 0.f; };
	const auto eng = submarinicon::Engine(m ? int(std::lround(val(E_ENGINE))) : int(submarinicon::Engine::Table));
	const auto dest = Dest(m ? int(std::lround(val(E_DEST))) : int(Dest::Stab));
	out.push_back(E_ENGINE);
	if (eng == submarinicon::Engine::Off) return;
	out.push_back(E_DEST);
	if (dest != Dest::Classic) {
		out.push_back(E_STRIKE);
		out.push_back(E_DECAY);
	}
	const bool tone = eng != submarinicon::Engine::Divide && eng != submarinicon::Engine::External;
	if (tone) {
		out.push_back(E_CHORD);
		out.push_back(E_INVERT);
		out.push_back(E_ANSWER);
		if (val(E_ANSWER) >= -0.5f) {
			out.push_back(E_ANSON);
			out.push_back(E_ANSINV);
		}
		out.push_back(E_CHANGE);
		if (val(E_CHANGE) > 0.5f) out.push_back(E_GLIDE);
		out.push_back(E_LIFT);
		out.push_back(E_TRANSP);
		out.push_back(E_VOICES);
		if (val(E_VOICES) > 0.5f) {
			out.push_back(E_DETUNE);
			out.push_back(E_WIDTH);
		}
		out.push_back(E_STRUM);
		if (val(E_STRUM) > 0.05f) out.push_back(E_STRUMDIR);
	} else if (eng == submarinicon::Engine::External) {
		out.push_back(E_CHORD);
	}
	switch (eng) {
		case submarinicon::Engine::Table:
			for (int f : {E_TABLE, E_POSITION, E_SCAN, E_SPREAD}) out.push_back(f);
			break;
		case submarinicon::Engine::Pm:
			for (int f : {E_RATIO, E_INDEX, E_IDXDEC, E_FEEDBACK}) out.push_back(f);
			break;
		case submarinicon::Engine::Modal:
			for (int f : {E_MATERIAL, E_STRIKEPT, E_DAMPING}) out.push_back(f);
			break;
		default: break;
	}
	if (tone) out.push_back(E_LEARN);
}

bool anySlot(Submarinicon* m, std::function<bool(int eng, int dest, int s)> pred) {
	if (!m) return true;
	for (int s = 0; s < kSlots; ++s) {
		const int eng = int(std::lround(m->params[P::slotParam(s, P::FLD_ENGINE)].getValue()));
		const int dest = int(std::lround(m->params[P::slotParam(s, P::FLD_DEST)].getValue()));
		if (pred(eng, dest, s)) return true;
	}
	return false;
}

void centerAt(widget::Widget* w, math::Vec mm) { w->box.pos = mm2px(mm).minus(w->box.size.div(2)); }

}  // namespace

// What a field's readout shows: the choice's name, or the knob's value and unit.
std::string fieldReadout(Submarinicon* m, int s, int f) {
	if (!m) return "";
	if (kEDefs[f].kind == K_TEXT) return fieldText(m, s, f);
	if (kEDefs[f].kind != K_KNOB) return "";
	ParamQuantity* q = m->paramQuantities[fieldParam(s, f)];
	return q ? q->getDisplayValueString() + q->getUnit() : "";
}

struct SubmariniconWidget : ModuleWidget {
	widget::Widget* fieldWidget[kSlots][E_COUNT] = {};
	widget::Widget* fieldLabel[E_COUNT] = {};
	widget::Widget* fieldValue[E_COUNT] = {};
	std::vector<int> shownFields;
	int shownSlot = -1;
	std::vector<widget::Widget*> stepWidgets[kLanes][kMaxSteps];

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
		auto dimmer = [&](float x, float y, float w, float h, const char* why, std::function<bool()> idle) {
			Dimmer* d = new Dimmer;
			d->box.pos = mm2px(Vec(x, y));
			d->box.size = mm2px(Vec(w, h));
			d->why = why;
			d->idle = idle;
			addChild(d);
		};

		// ---- Groups A and B ----
		for (int g = 0; g < kGroups; ++g) {
			const float gy = g ? 55.5f : 10.f;
			const int o = g * (P::B_FREQ - P::A_FREQ);
			header(6.f, gy + 3.f, g ? "B" : "A");
			knob(13.f, gy + 11.f, P::A_FREQ + o, "PARENT");
			knob(31.f, gy + 11.f, P::A_SUB1 + o, g ? "B1 DIV" : "A1 DIV");
			knob(49.f, gy + 11.f, P::A_SUB2 + o, g ? "B2 DIV" : "A2 DIV");
			addParam(createParamCentered<CKSSThree>(mm2px(Vec(64.f, gy + 11.f)), module, P::A_WAVE + o));
			addLabel(this, Vec(71.f, gy + 6.8f), "SQR", 4.f, kDim);
			addLabel(this, Vec(71.f, gy + 11.f), "MID", 4.f, kDim);
			addLabel(this, Vec(71.f, gy + 15.2f), "SAW", 4.f, kDim);
			addDyn(this, Vec(13.f, gy + 21.6f), 16.f, [=]() {
				return module ? noteName(module->snap.parentHz[g]) : std::string("E5 +2");
			}, 5.f, kAmber);
			for (int k = 0; k < 2; ++k)
				addDyn(this, Vec(31.f + 18.f * k, gy + 21.6f), 17.f, [=]() {
					const int s = g * 3 + 1 + k;
					if (!module) return std::string(g ? (k ? "/4  E3" : "/6  A2") : (k ? "/5  C3 +16" : "/12  A1"));
					const int d = std::max(1, module->snap.den[s]);
					return string::f("/%d  ", d) + noteName(module->snap.parentHz[g] / d);
				}, 5.f, kAmber);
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
			// The WAVE switch shapes only slots that play the divided wave.
			dimmer(57.5f, gy + 3.6f, 19.f, 15.f, "", [=]() {
				return !anySlot(module, [=](int eng, int, int s) { return s / 3 == g && eng == int(submarinicon::Engine::Divide); });
			});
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
			addLabel(this, Vec(86.f, y - 6.4f), l ? "SEQ B" : "SEQ A", 4.8f, kRose);
			addTextSwitch(this, Vec(113.f, y - 7.6f), Vec(13.f, 3.6f), module, P::PAGE_A + l, nullptr, 5.2f);
			for (int k = 0; k < kMaxSteps; ++k) {
				const float x = 92.f + 12.f * (k % 4);
				StepKnob* w = createParamCentered<StepKnob>(mm2px(Vec(x, y + 1.f)), module, P::stepParam(l, k));
				w->sub = module;
				w->lane = l;
				w->step = k;
				addParam(w);
				stepWidgets[l][k].push_back(w);
				DynLabel* f = addDyn(this, Vec(x, y + 6.7f), 11.5f, [=]() {
					return module ? stepFlags(module->steps[l][k]) : std::string();
				}, 3.7f, kTeal);
				stepWidgets[l][k].push_back(f);
			}
			for (int i = 0; i < 4; ++i)
				addChild(createLightCentered<SmallLight<RedLight>>(mm2px(Vec(92.f + 12.f * i + 5.f, y - 4.f)), module, M::STEP_LIGHT + l * 4 + i));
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
		trim(124.f, 95.f, P::GLIDE, nullptr);
		addLabel(this, Vec(124.f, 91.2f), "GLIDE", 4.f, kDim);
		addDyn(this, Vec(139.f, 95.5f), 22.f, [=]() {
			if (!module) return std::string("122.0 BPM");
			const auto& s = module->snap;
			if (s.external) return s.waiting ? std::string("WAIT") : string::f("ext %.1f", 60.0 / std::max(1e-3, s.quarterS));
			return string::f("%.1f BPM", module->params[P::TEMPO].getValue());
		}, 4.4f, kAmber);
		addDyn(this, Vec(145.f, 90.6f), 10.f, [=]() {
			if (!module) return std::string("15");
			const auto& s = module->snap;
			if (s.meetIn > 0) return string::f("%lld", s.meetIn);
			if (s.meetIn == -1) return std::string(">256");
			return std::string(module->meetMask ? "never" : "");
		}, 4.f, kAmber);

		// ---- Slot editor: only what the selected slot's engine and output use ----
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
		for (int f = 0; f < E_COUNT; ++f) {
			fieldLabel[f] = addLabel(this, Vec(0.f, 0.f), kEDefs[f].label, 3.7f, kDim);
			fieldLabel[f]->visible = false;
			fieldValue[f] = addDyn(this, Vec(0.f, 0.f), 11.f, [=]() {
				return module ? fieldReadout(module, module->selected, f) : std::string();
			}, 4.4f, kAmber);
			fieldValue[f]->visible = false;
			for (int s = 0; s < kSlots; ++s) {
				widget::Widget* w = nullptr;
				switch (kEDefs[f].kind) {
					case K_TEXT:  // a choice: a snapping knob, its name in the readout
					case K_KNOB: {
						app::ParamWidget* k = createParamCentered<Trimpot>(mm2px(Vec(0.f, 0.f)), module, fieldParam(s, f));
						addParam(k);
						w = k;
						break;
					}
					case K_TABLE: {
						TableButton* b = new TableButton;
						b->module = module;
						b->slot = s;
						b->box.size = mm2px(Vec(10.6f, 4.4f));
						addChild(b);
						w = b;
						break;
					}
					case K_LEARN:
						if (s == 0) {
							app::ParamWidget* b = createParamCentered<VCVButton>(mm2px(Vec(0.f, 0.f)), module, P::LEARN);
							addParam(b);
							w = b;
						}
						break;
				}
				fieldWidget[s][f] = w;
				if (w) w->visible = false;
			}
		}

		// ---- Classic path, stab, echo ----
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
			return module ? string::f("%.0f ms", module->snap.delayMs) : std::string("369 ms");
		}, 4.4f, kAmber);
		// The classic filter / VCA only matters when a slot plays into it; the stab
		// filter and the echo only when a slot plays stabs.
		auto noClassic = [=]() {
			return !anySlot(module, [](int eng, int dest, int) { return dest == int(Dest::Classic) && eng != int(submarinicon::Engine::Off); });
		};
		auto noStab = [=]() {
			return !anySlot(module, [](int eng, int dest, int) { return dest == int(Dest::Stab) && eng != int(submarinicon::Engine::Off); });
		};
		dimmer(214.5f, 14.8f, 46.f, 20.4f, "no slot plays the classic path", noClassic);
		dimmer(214.5f, 35.4f, 23.f, 10.f, "", noClassic);
		dimmer(237.5f, 35.4f, 23.f, 10.f, "", noStab);
		dimmer(214.5f, 45.6f, 46.f, 53.f, "no slot plays stabs", noStab);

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
		{
			SubMidiButton* mb = new SubMidiButton;
			mb->module = module;
			mb->box.size = mm2px(Vec(8.f, 5.f));
			mb->box.pos = mm2px(Vec(268.5f - 4.f, 18.f + 14.f * 7 - 2.5f));
			addChild(mb);
			addLabel(this, Vec(268.5f, 18.f + 14.f * 7 - 5.5f), "MIDI IN", 4.f, kDim);
		}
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
		const J extra[27] = {
			{M::EXT_A_INPUT, "EXT A", false}, {M::EXT_B_INPUT, "EXT B", false}, {M::SHAPE_A_INPUT, "SHAPE A", false},
			{M::SHAPE_B_INPUT, "SHAPE B", false}, {M::STRIKE_A_INPUT, "STRK A", false}, {M::STRIKE_B_INPUT, "STRK B", false},
			{M::THROW_INPUT, "THROW", false}, {M::CUT_INPUT, "CUT", false}, {M::RETURN_L_INPUT, "RET L", false},
			{M::RETURN_R_INPUT, "RET R", false}, {M::LEARN_PITCH_INPUT, "LEARN V", false}, {M::LEARN_TRIG_INPUT, "LEARN", false},
			{M::MAIN_L_OUTPUT, "MAIN L", true}, {M::MAIN_R_OUTPUT, "MAIN R", true}, {M::BASS_OUTPUT, "BASS", true},
			{M::STAB_L_OUTPUT, "STAB L", true}, {M::STAB_R_OUTPUT, "STAB R", true}, {M::ECHO_L_OUTPUT, "ECHO L", true},
			{M::ECHO_R_OUTPUT, "ECHO R", true}, {M::SEND_L_OUTPUT, "SEND L", true}, {M::SEND_R_OUTPUT, "SEND R", true},
			{M::MEET_OUTPUT, "MEET", true}, {M::DIVISIONS_OUTPUT, "DIVS", true}, {M::PITCH_A_OUTPUT, "PITCH A", true},
			{M::GATE_A_OUTPUT, "GATE A", true}, {M::PITCH_B_OUTPUT, "PITCH B", true}, {M::GATE_B_OUTPUT, "GATE B", true},
		};
		for (int i = 0; i < 27; ++i) {
			const Vec pos(7.f + 9.4f * i + (i >= 12 ? 4.f : 0.f), 117.f);
			const J& j = extra[i];
			if (j.out) addOutput(createOutputCentered<PJ301MPort>(mm2px(pos), module, j.id));
			else addInput(createInputCentered<PJ301MPort>(mm2px(pos), module, j.id));
			addLabel(this, Vec(pos.x, pos.y - 5.6f), j.label, 3.9f, j.out ? kWhite : kDim);
		}
	}

	// Lays the selected slot's fields out on a 5 x 5 grid: knob, value, name.
	void layoutEditor(Submarinicon* m, int sel) {
		std::vector<int> fields;
		editorFields(m, sel, fields);
		if (sel == shownSlot && fields == shownFields) return;
		shownSlot = sel;
		shownFields = fields;
		for (int f = 0; f < E_COUNT; ++f) {
			fieldLabel[f]->visible = false;
			fieldValue[f]->visible = false;
			for (int s = 0; s < kSlots; ++s)
				if (fieldWidget[s][f]) fieldWidget[s][f]->visible = false;
		}
		for (size_t i = 0; i < fields.size() && i < 25; ++i) {
			const int f = fields[i];
			const float x = 157.6f + 11.1f * float(i % 5), y = 44.f + 11.f * float(i / 5);
			widget::Widget* w = kEDefs[f].kind == K_LEARN ? fieldWidget[0][f] : fieldWidget[sel][f];
			if (!w) continue;
			centerAt(w, Vec(x, y));
			w->visible = true;
			centerAt(fieldValue[f], Vec(x, y + 4.6f));
			fieldValue[f]->visible = kEDefs[f].kind == K_TEXT || kEDefs[f].kind == K_KNOB;
			centerAt(fieldLabel[f], Vec(x, y + 7.3f));
			fieldLabel[f]->visible = true;
		}
	}

	void step() override {
		Submarinicon* m = dynamic_cast<Submarinicon*>(module);
		layoutEditor(m, m ? m->selected : 4);
		for (int l = 0; l < kLanes; ++l) {
			const int lp = m ? std::clamp(int(m->params[P::PAGE_A + l].getValue() + 0.5f), 0, 3) : 0;
			for (int k = 0; k < kMaxSteps; ++k)
				for (widget::Widget* w : stepWidgets[l][k]) w->visible = k / 4 == lp;
		}
		ModuleWidget::step();
	}

	void appendContextMenu(Menu* menu) override {
		Submarinicon* m = dynamic_cast<Submarinicon*>(module);
		if (!m) return;
		static const int kPpqn[8] = {1, 2, 4, 8, 12, 24, 48, 96};
		menu->addChild(new MenuSeparator);
		menu->addChild(createMenuLabel("Clock"));
		menu->addChild(createIndexSubmenuItem("CLOCK input: pulses per quarter note", {"1", "2", "4", "8", "12", "24", "48", "96"},
		                                      [=]() {
			                                      for (size_t i = 0; i < 8; ++i)
				                                      if (kPpqn[i] == m->ppqn) return i;
			                                      return size_t(2);
		                                      },
		                                      [=](size_t i) { m->ppqn = kPpqn[i]; }));
		menu->addChild(createBoolPtrMenuItem("CLOCK input: step in sixteenths (divide a faster clock)", "", &m->convert));

		menu->addChild(new MenuSeparator);
		menu->addChild(createMenuLabel("Rhythm"));
		menu->addChild(createIndexSubmenuItem("Accent on", {"Nothing", "R1", "R2", "R3", "R4"},
		                                      [=]() { return size_t(m->accentRhythm + 1); },
		                                      [=](size_t i) { m->accentRhythm = int(i) - 1; }));
		menu->addChild(createSubmenuItem("MEET: when these rhythms land together", "", [=](Menu* sub) {
			for (int j = 0; j < kRhythms; ++j)
				sub->addChild(createCheckMenuItem(string::f("R%d", j + 1), "", [=]() { return bool((m->meetMask >> j) & 1); },
				                                  [=]() { m->meetMask ^= 1 << j; }));
		}));
		menu->addChild(createSubmenuItem("Rhythm offsets (ticks)", "", [=](Menu* sub) {
			std::vector<std::string> names;
			for (int k = 0; k < 16; ++k) names.push_back(string::f("%d", k));
			for (int j = 0; j < kRhythms; ++j)
				sub->addChild(createIndexSubmenuItem(string::f("R%d", j + 1), names, [=]() { return size_t(m->phase[j]); },
				                                     [=](size_t i) { m->phase[j] = int(i); }));
		}));
		menu->addChild(createBoolPtrMenuItem("Rhythms follow the divisors (R1 = A1, R2 = A2, R3 = B1, R4 = B2)", "", &m->pair));

		menu->addChild(new MenuSeparator);
		menu->addChild(createMenuLabel("Chords"));
		menu->addChild(createBoolPtrMenuItem("Chord edits sound immediately (instead of at the next hit)", "", &m->liveEdit));
		menu->addChild(createBoolPtrMenuItem("LEARN measures from the lowest note (instead of the slot's root)", "", &m->learnLowest));
		menu->addChild(createIndexSubmenuItem("PITCH / GATE A outputs follow", {"A0", "A1", "A2"}, [=]() { return size_t(m->polySlot[0]); },
		                                      [=](size_t i) { m->polySlot[0] = int(i); }));
		menu->addChild(createIndexSubmenuItem("PITCH / GATE B outputs follow", {"B0", "B1", "B2"}, [=]() { return size_t(m->polySlot[1] - 3); },
		                                      [=](size_t i) { m->polySlot[1] = 3 + int(i); }));

		menu->addChild(new MenuSeparator);
		menu->addChild(createMenuLabel("Echo"));
		menu->addChild(createIndexPtrSubmenuItem("Echo returns", {"Audio", "Re-played chords", "Both"}, &m->echoMode));
		menu->addChild(createBoolPtrMenuItem("Re-played chords climb an inversion each time", "", &m->restrikeInvert));
		menu->addChild(createBoolPtrMenuItem("Echo time follows the clock (off: TIME x 50 ms)", "", &m->delaySync));

		menu->addChild(new MenuSeparator);
		menu->addChild(createMenuLabel("Outputs"));
		menu->addChild(createBoolPtrMenuItem("CLOCK, TRIG and SEQ clock outputs at 10 V (off: 5 V)", "", &m->trig10V));
		menu->addChild(createBoolPtrMenuItem("SEQ outputs always span +-5 V", "", &m->seqForce5));
		menu->addChild(createBoolPtrMenuItem("SEQ outputs quantized", "", &m->seqQuantize));

		menu->addChild(new MenuSeparator);
		menu->addChild(createMenuLabel("MIDI in"));
		appendMidiMenu(menu, &m->midiIn);
	}
};

Model* modelSubmarinicon = createModel<Submarinicon, SubmariniconWidget>("SUBMARINICON");
