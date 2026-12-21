// MINOTAUR module: the headless instrument (dsp/include/minotaur) behind a Rack panel.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Threads: knobs and buttons are read in process() (audio thread). The step grid and the
// right-click actions that change sequencer structure go through a small lock-free command
// queue and are applied at a sample boundary (spec §12.1). Plain menu flags are read per
// sample. Param, input and output IDs are append-only: never reorder them.
#include "param_map.hpp"
#include "plugin.hpp"
#include "state_json.hpp"

#include <atomic>
#include <osdialog.h>
#include <cstring>
#include <memory>

using namespace minotaur;

namespace {


struct ScaleQuantity : ParamQuantity {
	std::string getDisplayValueString() override {
		int i = int(std::round(getValue()));
		return (i >= 0 && i < kScaleCount) ? kScales[i].name : "?";
	}
};

// MOD frequency: the Hz shown and typed follow the right-click MOD range.
struct ModFreqQuantity : ParamQuantity {
	const ModRange* range = nullptr;
	ModRange r() const { return range ? *range : ModRange::Audio; }
	float getDisplayValue() override { return modKnobHz(getValue(), r()); }
	void setDisplayValue(float hz) override { setValue(modKnobFromHz(hz, r())); }
};
// CV RANGE: shown as the ± volts it reaches (±2 V, or ±5 V with "full CV range").
struct CvRangeQuantity : ParamQuantity {
	const bool* full = nullptr;
	float scale() const { return (full && *full) ? 5.f : 2.f; }
	float getDisplayValue() override { return getValue() * scale(); }
	void setDisplayValue(float v) override { setValue(clamp(v / scale(), 0.f, 1.f)); }
};

// Source kinds by SourceKind value (saved as such: keep the order).
const std::vector<std::string>& sourceNames(int slot) {
	static const std::vector<std::string> n[2] = {
	    {"Off (nothing computed)", "Internal oscillator (sine)", "External (EXT jack)", "VA oscillator", "FM, 4 operators",
	     "Modal resonator (struck; EXT jack excites)", "Wavetable"},
	    {"Off (nothing computed)", "Internal oscillator (triangle)", "External (EXT jack)", "VA oscillator", "FM, 4 operators",
	     "Modal resonator (struck; EXT jack excites)", "Wavetable"}};
	return n[slot ? 1 : 0];
}
const char* const kSourceShort[7] = {"OFF", "INTERNAL", "EXT", "VA", "FM", "MODAL", "WAVETABLE"};

// A source's MACRO A / B: what it moves follows the source's engine (param_map.hpp).
struct MacroQuantity : ParamQuantity {
	int slot = 0, macro = 0;
	std::string getLabel() override {
		const int k = int(std::lround(module->params[engParam(slot, eng::KIND)].getValue()));
		const char* what = engineMacroName(SourceKind(clamp(k, 0, 6)), macro);
		return string::f("Source %d macro %c (%s)", slot + 1, 'A' + macro, *what ? what : "no effect on this engine");
	}
};

enum class Op : uint8_t {
	Toggle, SetMode, Clear, Reseed, Reset, BufferSave, BufferRecall, RotateReset, WriteReset, ChainSnap,
	// M5
	SetStep,    // a bank, b step, v = packStep()
	Reverse,    // a head
	Invert,     // a head
	Drift,      // a head, v = millivolts
	MutateOnce, // a head, v = strength in 1/1000
	Freeze,     // a = on
	SnapSave,   // a slot
	SnapRecall, // a slot
	SetContent, // a = mailbox slot (undo / redo; records no undo itself)
	SetLock,    // a bank, b step, v = param << 16 | value
	ClearLock,  // a bank, b step, v = param (kNoLock = all)
	SnapSchedule, // a slot, b = RecallAt (Next step / Next bar; records no undo)
};
struct Cmd {
	Op op;
	uint8_t a = 0, b = 0;
	uint64_t v = 0;
};
// Which commands change the stored music, and so get an undo step.
inline bool undoable(Op o) {
	switch (o) {
		case Op::Toggle: case Op::Clear: case Op::BufferRecall: case Op::RotateReset: case Op::WriteReset:
		case Op::SetStep: case Op::Reverse: case Op::Invert: case Op::Drift: case Op::MutateOnce:
		case Op::Freeze: case Op::SnapSave: case Op::SnapRecall: case Op::SetLock: case Op::ClearLock: return true;
		default: return false;
	}
}
inline const char* opName(Op o) {
	switch (o) {
		case Op::Toggle: return "MINOTAUR step";
		case Op::SetStep: return "MINOTAUR step edit";
		case Op::Clear: return "MINOTAUR clear";
		case Op::BufferRecall: return "MINOTAUR buffer recall";
		case Op::Reverse: return "MINOTAUR reverse";
		case Op::Invert: return "MINOTAUR invert";
		case Op::Drift: return "MINOTAUR drift";
		case Op::MutateOnce: return "MINOTAUR mutate";
		case Op::Freeze: return "MINOTAUR freeze";
		case Op::SnapSave: return "MINOTAUR snapshot save";
		case Op::SnapRecall: return "MINOTAUR snapshot recall";
		case Op::SetLock: return "MINOTAUR lock";
		case Op::ClearLock: return "MINOTAUR remove lock";
		default: return "MINOTAUR edit";
	}
}
// A Step in one command word: bit 0 gate, 1 glide, 2-4 ratchet, 8-14 probability, 16-19
// condition, 32-63 the
// voltage's float bits.
inline uint64_t packStep(const Step& s) {
	uint32_t f;
	std::memcpy(&f, &s.cv, 4);
	return uint64_t(s.gate) | uint64_t(s.glide) << 1 | uint64_t(s.ratchet & 7) << 2 | uint64_t(s.prob & 127) << 8 |
	       uint64_t(s.cond & 15) << 16 | uint64_t(f) << 32;
}
inline Step unpackStep(uint64_t v) {
	Step s;
	s.gate = v & 1;
	s.glide = (v >> 1) & 1;
	s.ratchet = uint8_t((v >> 2) & 7);
	s.prob = uint8_t((v >> 8) & 127);
	s.cond = uint8_t((v >> 16) & 15);
	const uint32_t f = uint32_t(v >> 32);
	std::memcpy(&s.cv, &f, 4);
	return s;
}

} // namespace

struct Minotaur : Module {
	enum ParamId {
		VCO_FREQ_PARAM, VCO_EG_PARAM, VCO_SEQ_PARAM, MOD_FREQ_PARAM, MOD_EG_PARAM, MOD_SEQ_PARAM, FM_PARAM,
		VCO_LVL_PARAM, MOD_LVL_PARAM, RING_LVL_PARAM, NOISE_LVL_PARAM, NOISE_TONE_PARAM,
		FOLD_PARAM, FOLD_EG_PARAM, FOLD_SEQ_PARAM, BIAS_PARAM,
		CUTOFF_PARAM, CUTOFF_EG_PARAM, CUTOFF_SEQ_PARAM, RES_PARAM, FILTER_MODE_PARAM,
		ORDER_PARAM, BLEND_PARAM, VOLUME_PARAM, UMIX_LVL_PARAM, EG1_DECAY_PARAM, EG2_DECAY_PARAM, EG_MIX_PARAM,
		CORRUPT1_PARAM, CORRUPT2_PARAM, RANGE1_PARAM, RANGE2_PARAM, LENGTH1_PARAM, LENGTH2_PARAM, WOFS1_PARAM, WOFS2_PARAM,
		FLIP1_PARAM, FLIP2_PARAM, SHIFT1_PARAM, SHIFT2_PARAM,
		TEMPO_PARAM, RUN_PARAM, RESET_PARAM, ADVANCE_PARAM, CHAIN_PARAM, SAVE_PARAM, RECALL_PARAM, TRIGGER_PARAM,
		SCALE_PARAM, ROOT_PARAM,
		// 2.1: each source's engine settings and two macros (offsets: param_map.hpp eng::), then
		// CHARACTER. They were right-click settings; the patch JSON still carries them too.
		ENUMS(ENG1_PARAM, eng::STRIDE), ENUMS(ENG2_PARAM, eng::STRIDE), CHARACTER_PARAM,
		PARAMS_LEN
	};
	enum InputId {
		CLOCK1_INPUT, CLOCK2_INPUT, RESET_INPUT, RUN_INPUT, FLIP1_INPUT, FLIP2_INPUT, CORRUPT1_INPUT, CORRUPT2_INPUT,
		ROOT_INPUT, TRIGGER_INPUT, EG2_TRIG_INPUT, VCO_VOCT_INPUT, MOD_VOCT_INPUT, SYNC_INPUT, EXT1_INPUT, EXT2_INPUT,
		BLEND_INPUT, FOLD_INPUT, CUTOFF_INPUT, VCW_VCA_INPUT, VCF_VCA_INPUT, VCW_IN_INPUT, VCF_IN_INPUT, UMIX1_INPUT,
		UMIX2_INPUT,
		MACRO1A_INPUT, MACRO1B_INPUT, MACRO2A_INPUT, MACRO2B_INPUT, // 2.1: 5 V = full swing, added to the knob
		INPUTS_LEN
	};
	enum OutputId {
		SEQ1_CV_OUTPUT, SEQ1_TRIG_OUTPUT, SEQ2_CV_OUTPUT, SEQ2_TRIG_OUTPUT, CLOCK_OUTPUT, EG1_OUTPUT, EG2_OUTPUT,
		VCO_OUTPUT, MOD_OUTPUT, NOISE_OUTPUT, MIXER_OUTPUT, VCW_OUTPUT, VCF_OUTPUT, UMIX_OUTPUT, MAIN_OUTPUT,
		OUTPUTS_LEN
	};
	enum LightId { RUN_LIGHT, CHAIN_LIGHT, LIGHTS_LEN };

	Instrument inst;
	MenuSettings menu;
	json_t* extraJson = nullptr; // unknown keys from a newer version, written back unchanged
	std::string loadWarning;

	// What the panel draws, refreshed every 64 samples. A torn read costs one frame.
	struct Display {
		bool gate[2][kBankSteps] = {};
		float cv[2][kBankSteps] = {};
		uint8_t prob[2][kBankSteps] = {}, ratchet[2][kBankSteps] = {};
		bool glide[2][kBankSteps] = {};
		uint8_t cond[2][kBankSteps] = {};
		uint8_t lockParam[2][kBankSteps][kLocks];
		Display() { // a plain step, also in the browser preview: no locks, 100 %, one trigger
			std::memset(lockParam, kNoLock, sizeof lockParam);
			std::memset(prob, 100, sizeof prob);
			std::memset(ratchet, 1, sizeof ratchet);
		}
		uint16_t lockVal[2][kBankSteps][kLocks] = {};
		bool frozen = false, snapValid[kSnapshots] = {};
		int len[2] = {8, 8};
		int play[2] = {0, 0}, write[2] = {0, 0}; // addresses in each head's space
		bool chained = false, running = false, classic = false;
		bool trig[2] = {false, false};
	} disp;

	Minotaur() : inst(random::u64(), 48000.f) {
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, LIGHTS_LEN);
		configParam(VCO_FREQ_PARAM, 0.f, 1.f, 0.5f, "VCO frequency", " Hz", 256.f, 6.875f); // = vcoKnobHz()
		configParam(VCO_EG_PARAM, -1.f, 1.f, 0.f, "VCO EG1 amount", " %", 0.f, 100.f);
		configParam(VCO_SEQ_PARAM, 0.f, 1.f, 0.f, "VCO SEQ1 amount (full = 1 V/oct, quantized)", " %", 0.f, 100.f);
		configParam<ModFreqQuantity>(MOD_FREQ_PARAM, 0.f, 1.f, 0.5f, "MOD frequency", " Hz")->range = &menu.modRange;
		configParam(MOD_EG_PARAM, -1.f, 1.f, 0.f, "MOD EG1 amount", " %", 0.f, 100.f);
		configParam(MOD_SEQ_PARAM, 0.f, 1.f, 0.f, "MOD SEQ2 amount (full = 1 V/oct, quantized)", " %", 0.f, 100.f);
		configParam(FM_PARAM, 0.f, 1.f, 0.f, "MOD -> VCO thru-zero FM", " %", 0.f, 100.f);
		configParam(VCO_LVL_PARAM, 0.f, 1.f, 0.5f, "VCO level (overdrives above noon)", " %", 0.f, 100.f);
		configParam(MOD_LVL_PARAM, 0.f, 1.f, 0.f, "MOD level (overdrives above noon)", " %", 0.f, 100.f);
		configParam(RING_LVL_PARAM, 0.f, 1.f, 0.f, "Ring level (never overdrives)", " %", 0.f, 100.f);
		configParam(NOISE_LVL_PARAM, 0.f, 1.f, 0.f, "Noise level (overdrives above noon)", " %", 0.f, 100.f);
		configParam(NOISE_TONE_PARAM, 0.f, 1.f, 0.5f, "Noise tone (dark / bright)", " %", 0.f, 100.f);
		configParam(FOLD_PARAM, 0.f, 1.f, 0.f, "VCW fold", " %", 0.f, 100.f);
		configParam(FOLD_EG_PARAM, -1.f, 1.f, 0.f, "VCW EG1 / FOLD CV amount", " %", 0.f, 100.f);
		configParam(FOLD_SEQ_PARAM, 0.f, 1.f, 0.f, "VCW SEQ1 amount", " %", 0.f, 100.f);
		configParam(BIAS_PARAM, -1.f, 1.f, 0.f, "VCW bias", " %", 0.f, 100.f);
		configParam(CUTOFF_PARAM, 0.f, 1.f, 1.f, "VCF cutoff", " Hz", 1000.f, 20.f);
		configParam(CUTOFF_EG_PARAM, -1.f, 1.f, 0.f, "VCF EG1 / CUTOFF CV amount", " %", 0.f, 100.f);
		configParam(CUTOFF_SEQ_PARAM, 0.f, 1.f, 0.f, "VCF SEQ2 amount (full = 1 oct/V)", " %", 0.f, 100.f);
		configParam(RES_PARAM, 0.f, 1.f, 0.f, "Resonance", " %", 0.f, 100.f);
		configParam(FILTER_MODE_PARAM, 0.f, 1.f, 0.f, "Filter mode (LP / BP, or LP / BP / HP: right-click)", " %", 0.f, 100.f);
		configSwitch(ORDER_PARAM, 0.f, 2.f, 1.f, "Order", {"VCW > VCF", "Parallel", "VCF > VCW"});
		configParam(BLEND_PARAM, 0.f, 1.f, 0.5f, "Blend (VCW path / VCF path)", " %", 0.f, 100.f);
		configParam(VOLUME_PARAM, 0.f, 1.f, 0.8f, "Volume", " %", 0.f, 100.f);
		configParam(UMIX_LVL_PARAM, 0.f, 1.f, 0.5f, "U MIX 1 level", " %", 0.f, 100.f);
		configParam(EG1_DECAY_PARAM, 0.f, 1.f, 0.3f, "EG1 decay", " s", 800.f, 0.01f);
		configParam(EG2_DECAY_PARAM, 0.f, 1.f, 0.4f, "EG2 (VCA) decay", " s", 800.f, 0.01f);
		configParam(EG_MIX_PARAM, 0.f, 1.f, 0.5f, "EG trigger mix (SEQ1 / SEQ2)", " %", 0.f, 100.f);
		for (int h = 0; h < 2; h++) {
			configParam(CORRUPT1_PARAM + h, 0.f, 1.f, 0.f, string::f("SEQ%d corrupt", h + 1), " %", 0.f, 100.f);
			configParam<CvRangeQuantity>(RANGE1_PARAM + h, 0.f, 1.f, 0.f, string::f("SEQ%d CV range (±)", h + 1), " V")->full = &menu.fullCvRange;
			configParam(LENGTH1_PARAM + h, 1.f, 16.f, 8.f, string::f("SEQ%d length", h + 1), " steps")->snapEnabled = true;
			configParam(WOFS1_PARAM + h, 0.f, 15.f, 0.f, string::f("SEQ%d write head offset", h + 1), " steps")->snapEnabled = true;
			configButton(FLIP1_PARAM + h, string::f("SEQ%d bit flip (at the write head)", h + 1));
			configButton(SHIFT1_PARAM + h, h == 0 ? "SEQ1 bit shift (rotate)" : "SEQ2 bit shift (rotate; chained: move SEQ2's play head)");
		}
		configParam(TEMPO_PARAM, 0.f, 1.f, kTempoDefault, "Tempo (16ths)", " BPM", kTempoRatio, kTempoMinHz * 15.f);
		configSwitch(RUN_PARAM, 0.f, 1.f, 0.f, "Run", {"Stopped", "Running"});
		configButton(RESET_PARAM, "Reset (play heads to step 1)");
		configButton(ADVANCE_PARAM, "Advance (while stopped)");
		configSwitch(CHAIN_PARAM, 0.f, 1.f, 0.f, "Chain (both heads share one memory)", {"Off", "On"});
		configButton(SAVE_PARAM, "Buffer save");
		configButton(RECALL_PARAM, "Buffer recall");
		configButton(TRIGGER_PARAM, "Trigger both envelopes");
		configParam<ScaleQuantity>(SCALE_PARAM, 0.f, float(kScaleCount - 1), float(kScaleMajor), "Quantizer")->snapEnabled = true;
		configParam(ROOT_PARAM, -12.f, 12.f, 0.f, "Root transpose", " semitones")->snapEnabled = true;
		// 2.1: engines as parameters. Defaults = a fresh MenuSettings (paramDefault). Randomize
		// leaves them alone: it rolls the knobs and the pattern, as before.
		{
			std::vector<std::string> algos, ratios, mats;
			for (int i = 0; i < kFmAlgoCount; i++) algos.push_back(kFmAlgos[i].name);
			for (int i = 0; i < kFmRatioCount; i++) ratios.push_back(string::f("x%g", kFmRatios[i]));
			for (int i = 0; i < kModalMaterials; i++) mats.push_back(modalMaterialName(i));
			for (int s = 0; s < 2; s++) {
				const int b = engParam(s, 0);
				const std::string src = string::f("Source %d ", s + 1);
				auto d = [&](int f) { return paramDefault(b + f); };
				configSwitch(b + eng::KIND, 0.f, 6.f, d(eng::KIND), src + "engine", sourceNames(s));
				for (int mc = 0; mc < 2; mc++) {
					MacroQuantity* q = configParam<MacroQuantity>(b + eng::MACRO_A + mc, -1.f, 1.f, 0.f, src + (mc ? "macro B" : "macro A"), " %", 0.f, 100.f);
					q->slot = s;
					q->macro = mc;
				}
				configSwitch(b + eng::VA_WAVE, 0.f, 3.f, d(eng::VA_WAVE), src + "VA wave", {"Sine", "Triangle", "Saw", "Pulse"});
				configParam(b + eng::VA_PW, 0.05f, 0.95f, d(eng::VA_PW), src + "VA pulse width", " %", 0.f, 100.f);
				configSwitch(b + eng::FM_ALGO, 0.f, float(kFmAlgoCount - 1), d(eng::FM_ALGO), src + "FM algorithm", algos);
				configParam(b + eng::FM_FB, 0.f, 1.f, d(eng::FM_FB), src + "FM feedback (top operator)", " %", 0.f, 100.f);
				for (int o = 0; o < 4; o++) {
					const std::string op = src + "FM operator " + char('A' + o) + " ";
					configSwitch(b + eng::FM_RATIO + o, 0.f, float(kFmRatioCount - 1), d(eng::FM_RATIO + o), op + "ratio", ratios);
					configParam(b + eng::FM_LEVEL + o, 0.f, 1.f, d(eng::FM_LEVEL + o), op + "level (carrier) / index (modulator)", " %", 0.f, 100.f);
					configParam(b + eng::FM_DECAY + o, 0.f, 1.f, d(eng::FM_DECAY + o), op + "decay (100 % = held)", " %", 0.f, 100.f);
				}
				configSwitch(b + eng::MODAL_MAT, 0.f, float(kModalMaterials - 1), d(eng::MODAL_MAT), src + "modal material", mats);
				configParam(b + eng::MODAL_MODES, 8.f, 32.f, d(eng::MODAL_MODES), src + "modal modes")->snapEnabled = true;
				configParam(b + eng::MODAL_DECAY, 0.f, 1.f, d(eng::MODAL_DECAY), src + "modal decay (50 ms .. 10 s)", " %", 0.f, 100.f);
				configParam(b + eng::MODAL_DAMP, 0.f, 1.f, d(eng::MODAL_DAMP), src + "modal damping of the high modes", " %", 0.f, 100.f);
				configParam(b + eng::MODAL_BRIGHT, 0.f, 1.f, d(eng::MODAL_BRIGHT), src + "modal brightness", " %", 0.f, 100.f);
				configParam(b + eng::MODAL_STRETCH, 0.f, 1.f, d(eng::MODAL_STRETCH), src + "modal inharmonicity", " %", 0.f, 100.f);
				configParam(b + eng::WT_POS, 0.f, 1.f, d(eng::WT_POS), src + "wavetable position", " %", 0.f, 100.f);
				for (int f = 0; f < eng::STRIDE; f++) paramQuantities[b + f]->randomizeEnabled = false;
			}
			configSwitch(CHARACTER_PARAM, 0.f, 2.f, paramDefault(pid::CHARACTER), "Character", {"Clean (exact)", "Analog", "Worn"});
			paramQuantities[CHARACTER_PARAM]->randomizeEnabled = false;
		}

		configInput(CLOCK1_INPUT, "SEQ1 clock");
		configInput(CLOCK2_INPUT, "SEQ2 clock (normalled to SEQ1's)");
		configInput(RESET_INPUT, "Reset");
		configInput(RUN_INPUT, "Run gate (overrides the RUN button)");
		configInput(FLIP1_INPUT, "SEQ1 bit flip (high at a step = flip)");
		configInput(FLIP2_INPUT, "SEQ2 bit flip (high at a step = flip)");
		configInput(CORRUPT1_INPUT, "SEQ1 corrupt CV (10 V = full)");
		configInput(CORRUPT2_INPUT, "SEQ2 corrupt CV (10 V = full)");
		configInput(ROOT_INPUT, "Root transpose 1 V/oct (rounded to semitones)");
		configInput(TRIGGER_INPUT, "Trigger both envelopes");
		configInput(EG2_TRIG_INPUT, "EG2 trigger (takes EG2 off the common triggers)");
		configInput(VCO_VOCT_INPUT, "VCO 1 V/oct");
		configInput(MOD_VOCT_INPUT, "MOD 1 V/oct");
		configInput(SYNC_INPUT, "MOD sync");
		configInput(EXT1_INPUT, "Source 1 external audio (right-click: source 1 External)");
		configInput(EXT2_INPUT, "Source 2 external audio (right-click: source 2 External)");
		configInput(BLEND_INPUT, "Blend CV (5 V = full swing)");
		configInput(FOLD_INPUT, "Fold CV (replaces EG1 on the EG1/CV knob)");
		configInput(CUTOFF_INPUT, "Cutoff CV (replaces EG1 on the EG1/CV knob)");
		configInput(VCW_VCA_INPUT, "VCW VCA CV 0-8 V (replaces EG2)");
		configInput(VCF_VCA_INPUT, "VCF VCA CV 0-8 V (replaces EG2)");
		configInput(VCW_IN_INPUT, "VCW audio in (replaces what ORDER feeds it)");
		configInput(VCF_IN_INPUT, "VCF audio in (replaces what ORDER feeds it)");
		configInput(UMIX1_INPUT, "U MIX 1 (replaces the ring modulator)");
		configInput(UMIX2_INPUT, "U MIX 2 (unity)");
		for (int s = 0; s < 2; s++)
			for (int mc = 0; mc < 2; mc++)
				configInput(MACRO1A_INPUT + 2 * s + mc, string::f("Source %d macro %c CV (5 V = full swing, added)", s + 1, 'A' + mc));

		configOutput(SEQ1_CV_OUTPUT, "SEQ1 CV");
		configOutput(SEQ1_TRIG_OUTPUT, "SEQ1 trigger");
		configOutput(SEQ2_CV_OUTPUT, "SEQ2 CV");
		configOutput(SEQ2_TRIG_OUTPUT, "SEQ2 trigger");
		configOutput(CLOCK_OUTPUT, "Clock");
		configOutput(EG1_OUTPUT, "EG1 (0-8 V)");
		configOutput(EG2_OUTPUT, "EG2 (0-8 V)");
		configOutput(VCO_OUTPUT, "VCO");
		configOutput(MOD_OUTPUT, "MOD");
		configOutput(NOISE_OUTPUT, "Noise");
		configOutput(MIXER_OUTPUT, "Mixer");
		configOutput(VCW_OUTPUT, "VCW (before its VCA)");
		configOutput(VCF_OUTPUT, "VCF (before its VCA)");
		configOutput(UMIX_OUTPUT, "U MIX 1+2");
		configOutput(MAIN_OUTPUT, "Main");
		configBypass(EXT1_INPUT, MAIN_OUTPUT);
		menu.unitSeed = uint32_t(random::u32() & 0x7fffffff);
		lastLen[0] = lastLen[1] = 8;
		inst.engine.seq.randomizePattern(random::u64()); // a new module plays at once
		wavetables(); // build the built-in bank here, never on the audio thread
		for (auto& c : wtCur) c.store(nullptr);
		for (int i = 0; i < PARAMS_LEN; i++) { // locks and presets use param_map.hpp's ranges and defaults
			if (paramQuantities[i]->defaultValue != paramDefault(i)) WARN("MINOTAUR: param %d default differs from param_map.hpp", i);
			if (!isLockable(i)) continue;
			float lo, hi;
			paramRange(i, lo, hi);
			if (paramQuantities[i]->minValue != lo || paramQuantities[i]->maxValue != hi)
				WARN("MINOTAUR: param %d range differs from param_map.hpp", i);
		}
	}
	// ---- wavetables: every bank loaded this session stays alive (a few MB at most), so the
	// audio thread's raw pointer can never dangle when another file is picked.
	midi::InputQueue midiIn; // MIDI clock, transport and root notes (right-click: MIDI input)

	std::vector<std::shared_ptr<const WavetableBank>> wtKeep;
	std::atomic<const WavetableBank*> wtCur[2];
	std::string wtError[2];
	// UI thread (menu, patch load). An empty path or a file that won't load plays the built-in
	// table; a missing file keeps its path, so the patch still names it (spec §7.2).
	void setWavetable(int s, const std::string& path) {
		menu.wtPath[s] = path;
		wtError[s].clear();
		if (path.empty()) {
			wtCur[s].store(nullptr, std::memory_order_release);
			return;
		}
		std::shared_ptr<const WavetableBank> b = loadWavetable(path, &wtError[s]);
		if (!b) {
			WARN("MINOTAUR: wavetable %s: %s (playing the built-in table)", path.c_str(), wtError[s].c_str());
			wtCur[s].store(nullptr, std::memory_order_release);
			return;
		}
		wtKeep.push_back(b);
		wtCur[s].store(b.get(), std::memory_order_release);
	}

	~Minotaur() override {
		if (extraJson) json_decref(extraJson);
	}

	// ---- UI -> audio commands (single producer: the UI thread) ----------------------
	void push(Cmd c) {
		uint32_t h = qHead.load(std::memory_order_relaxed);
		if (h - qTail.load(std::memory_order_acquire) >= kQueue) return; // full: drop the click
		queue[h % kQueue] = c;
		qHead.store(h + 1, std::memory_order_release);
	}

	void onSampleRateChange(const SampleRateChangeEvent& e) override { inst.setSampleRate(e.sampleRate); }

	void onReset(const ResetEvent& e) override {
		Module::onReset(e);
		Sequencer& q = inst.engine.seq;
		q = Sequencer(random::u64());
		q.setMode(SeqMode::Minotaur16);
		q.randomizePattern(random::u64());
		menu = MenuSettings();
		for (int i = 0; i < 2; i++) setWavetable(i, "");
		midiIn.reset();
		menu.unitSeed = uint32_t(random::u32() & 0x7fffffff);
		lastLen[0] = lastLen[1] = 8;
	}

	// Rack's Randomize: the knobs (Rack's part), then a new pattern and a new future.
	void onRandomize(const RandomizeEvent& e) override {
		Module::onRandomize(e);
		Sequencer& q = inst.engine.seq;
		q.reseed(random::u64());
		q.randomizePattern(random::u64());
	}

	void process(const ProcessArgs& args) override {
		Sequencer& q = inst.engine.seq;
		applyCommands();

		// Buttons.
		for (int h = 0; h < 2; h++) {
			if (flipBtn[h].process(params[FLIP1_PARAM + h].getValue() > 0.f)) q.bitFlipButton(h);
			if (shiftBtn[h].process(params[SHIFT1_PARAM + h].getValue() > 0.f)) q.bitShift(h);
		}
		if (resetBtn.process(params[RESET_PARAM].getValue() > 0.f)) q.reset();
		if (advanceBtn.process(params[ADVANCE_PARAM].getValue() > 0.f)) q.advance();
		if (saveBtn.process(params[SAVE_PARAM].getValue() > 0.f)) q.bufferSave();
		if (recallBtn.process(params[RECALL_PARAM].getValue() > 0.f)) q.bufferRecall();
		const bool chainWanted = params[CHAIN_PARAM].getValue() > 0.5f;
		if (chainWanted != isChained(q.s.mode)) q.setChain(chainWanted);
		// RUN: a patched RUN jack holds the state (it overrides everything, as on the hardware).
		// The button acts when pressed; MIDI Start / Stop / Continue (in the engine) can change
		// the state in between, and the button then follows it. (Writing the button into the
		// state every sample undid MIDI Start on the next sample: found testing MIDI in Rack.)
		const bool runButton = params[RUN_PARAM].getValue() > 0.5f;
		if (inputs[RUN_INPUT].isConnected()) {
			runIn.process(inputs[RUN_INPUT].getVoltage());
			q.setRunning(runIn.high);
		} else if (runButton != lastRunButton) {
			q.setRunning(runButton);
			lastRunButton = runButton;
		} else if (q.s.running != runButton) {
			params[RUN_PARAM].setValue(q.s.running ? 1.f : 0.f);
			lastRunButton = q.s.running;
		}

		// Knobs that are also sequencer state: a turned knob wins; a change from the
		// sequencer (BUFFER recall, a loaded patch) moves the knob.
		for (int h = 0; h < 2; h++) {
			int L = int(std::round(params[LENGTH1_PARAM + h].getValue()));
			if (L != lastLen[h]) {
				q.setLength(h, L);
				lastLen[h] = L;
			} else if (q.s.banks[h].length != L) {
				params[LENGTH1_PARAM + h].setValue(q.s.banks[h].length);
				lastLen[h] = q.s.banks[h].length;
			}
			int W = int(std::round(params[WOFS1_PARAM + h].getValue()));
			if (W != lastWofs[h]) {
				q.s.heads[h].writeOffset = uint8_t(W % q.activeLen(h));
				lastWofs[h] = W;
			} else if (q.s.heads[h].writeOffset != W % q.activeLen(h)) {
				params[WOFS1_PARAM + h].setValue(q.s.heads[h].writeOffset);
				lastWofs[h] = q.s.heads[h].writeOffset;
			}
		}
		int sc = int(std::round(params[SCALE_PARAM].getValue()));
		if (sc != lastScale) {
			q.s.scale = uint8_t(sc);
			lastScale = sc;
		} else if (q.s.scale != sc) {
			params[SCALE_PARAM].setValue(q.s.scale);
			lastScale = q.s.scale;
		}
		int root = 60 + int(std::round(params[ROOT_PARAM].getValue())) + int(std::round(inputs[ROOT_INPUT].getVoltage() * 12.f));
		q.s.rootMidi = uint8_t(clamp(root, 0, 127));

		// Sequencer engine parameters.
		{
			float k[PARAMS_LEN];
			for (int i = 0; i < PARAMS_LEN; i++) k[i] = params[i].getValue();
			const float cc[2] = {inputs[CORRUPT1_INPUT].getVoltage(), inputs[CORRUPT2_INPUT].getVoltage()};
			seqParamsFromKnobs(k, cc, menu, inst.seqParams);
		}

		// Voice parameters, after this sample's steps (their locks apply on the same sample).
		auto fillVoice = [&]() {
			float k[PARAMS_LEN];
			for (int i = 0; i < PARAMS_LEN; i++) k[i] = pv(i);
			// Macro CV: 5 V = the whole swing, added to the knob (or its lock).
			for (int s = 0; s < 2; s++)
				for (int mc = 0; mc < 2; mc++) {
					Input& cv = inputs[MACRO1A_INPUT + 2 * s + mc];
					float& v = k[engParam(s, eng::MACRO_A + mc)];
					if (cv.isConnected()) v = clamp(v + cv.getVoltage() / 5.f, -1.f, 1.f);
				}
			voiceParamsFromKnobs(k, menu, inst.voiceParams);
			for (int s = 0; s < 2; s++) inst.voiceParams.wtBank[s] = wtCur[s].load(std::memory_order_acquire);
		};

		// Jacks.
		InstrumentIn in;
		// MIDI in (manual p. 47): clock, start / continue / stop, song position 0, and note-on as
		// the quantizer root. The engine applies the Labyrinth's precedence (CLOCK jack > MIDI > TEMPO).
		midi::Message msg;
		while (midiIn.tryPop(&msg, args.frame)) {
			switch (msg.bytes[0]) {
				case 0xF8: in.seq.midiClock = true; break;
				case 0xFA: in.seq.midiStart = true; break;
				case 0xFB: in.seq.midiContinue = true; break;
				case 0xFC: in.seq.midiStop = true; break;
				case 0xF2:
					if (msg.getSize() >= 3 && msg.bytes[1] == 0 && msg.bytes[2] == 0) in.seq.midiSongPosZero = true;
					break;
				default:
					if (msg.getStatus() == 0x9 && msg.getValue() > 0) in.seq.midiNote = msg.getNote();
			}
		}
		for (int h = 0; h < 2; h++) {
			in.seq.clockPatched[h] = inputs[CLOCK1_INPUT + h].isConnected();
			in.seq.clock[h] = inputs[CLOCK1_INPUT + h].getVoltage();
			in.seq.flip[h] = inputs[FLIP1_INPUT + h].getVoltage();
		}
		in.seq.reset = inputs[RESET_INPUT].getVoltage();
		in.trigger = inputs[TRIGGER_INPUT].getVoltage();
		in.triggerButton = trigBtn.process(params[TRIGGER_PARAM].getValue() > 0.f);
		in.eg2TrigPatched = inputs[EG2_TRIG_INPUT].isConnected();
		in.eg2Trig = inputs[EG2_TRIG_INPUT].getVoltage();
		VoiceIn& vi = in.voice;
		vi.vcoPitch = inputs[VCO_VOCT_INPUT].getVoltage();
		vi.modPitch = inputs[MOD_VOCT_INPUT].getVoltage();
		vi.syncGate = inputs[SYNC_INPUT].getVoltage();
		vi.ext1 = inputs[EXT1_INPUT].getVoltage();
		vi.ext2 = inputs[EXT2_INPUT].getVoltage();
		vi.vcwInPatched = inputs[VCW_IN_INPUT].isConnected();
		vi.vcwIn = inputs[VCW_IN_INPUT].getVoltage();
		vi.vcfInPatched = inputs[VCF_IN_INPUT].isConnected();
		vi.vcfIn = inputs[VCF_IN_INPUT].getVoltage();
		vi.foldPatched = inputs[FOLD_INPUT].isConnected();
		vi.foldCv = inputs[FOLD_INPUT].getVoltage();
		vi.cutoffPatched = inputs[CUTOFF_INPUT].isConnected();
		vi.cutoffCv = inputs[CUTOFF_INPUT].getVoltage();
		vi.vcwVcaPatched = inputs[VCW_VCA_INPUT].isConnected();
		vi.vcwVcaCv = inputs[VCW_VCA_INPUT].getVoltage();
		vi.vcfVcaPatched = inputs[VCF_VCA_INPUT].isConnected();
		vi.vcfVcaCv = inputs[VCF_VCA_INPUT].getVoltage();
		vi.blendCv = inputs[BLEND_INPUT].getVoltage();
		vi.uMix1Patched = inputs[UMIX1_INPUT].isConnected();
		vi.uMix1 = inputs[UMIX1_INPUT].getVoltage();
		vi.uMix2 = inputs[UMIX2_INPUT].getVoltage();

		InstrumentOut out;
		inst.processSeq(in, out);
		applyLocks(out.seq);
		fillVoice();
		inst.processVoice(in, out);

		outputs[SEQ1_CV_OUTPUT].setVoltage(out.seq.cv[0]);
		outputs[SEQ1_TRIG_OUTPUT].setVoltage(out.seq.trig[0]);
		outputs[SEQ2_CV_OUTPUT].setVoltage(out.seq.cv[1]);
		outputs[SEQ2_TRIG_OUTPUT].setVoltage(out.seq.trig[1]);
		outputs[CLOCK_OUTPUT].setVoltage(out.seq.clockOut);
		outputs[EG1_OUTPUT].setVoltage(out.voice.eg1);
		outputs[EG2_OUTPUT].setVoltage(out.voice.eg2);
		outputs[VCO_OUTPUT].setVoltage(out.voice.vco);
		outputs[MOD_OUTPUT].setVoltage(out.voice.mod);
		outputs[NOISE_OUTPUT].setVoltage(out.voice.noise);
		outputs[MIXER_OUTPUT].setVoltage(out.voice.mixer);
		outputs[VCW_OUTPUT].setVoltage(out.voice.vcw);
		outputs[VCF_OUTPUT].setVoltage(out.voice.vcf);
		outputs[UMIX_OUTPUT].setVoltage(out.voice.uMix);
		outputs[MAIN_OUTPUT].setVoltage(out.voice.main);
		fmInapplicable = !out.voice.fmApplicable;

		lights[RUN_LIGHT].setBrightness(q.s.running ? 1.f : 0.f);
		lights[CHAIN_LIGHT].setBrightness(isChained(q.s.mode) ? 1.f : 0.f);
		for (int h = 0; h < 2; h++)
			if (out.seq.tick[h].trigger) trigFlash[h] = int(0.05f * args.sampleRate);
		if (++dispCount >= 64) {
			dispCount = 0;
			refreshDisplay();
		}
		for (int h = 0; h < 2; h++)
			if (trigFlash[h] > 0) trigFlash[h] -= 1;
	}

	void refreshDisplay() {
		const Sequencer& q = inst.engine.seq;
		Display d;
		for (int b = 0; b < 2; b++) {
			for (int i = 0; i < kBankSteps; i++) {
				const Step& st = q.s.banks[b].steps[i];
				d.gate[b][i] = st.gate;
				d.cv[b][i] = st.cv;
				d.prob[b][i] = st.prob;
				d.ratchet[b][i] = st.ratchet;
				d.glide[b][i] = st.glide;
				d.cond[b][i] = st.cond;
				for (int k = 0; k < kLocks; k++) {
					d.lockParam[b][i][k] = st.lockParam[k];
					d.lockVal[b][i][k] = st.lockVal[k];
				}
			}
			d.len[b] = q.bankLen(b);
			d.play[b] = q.playPos(b);
			d.write[b] = q.writePos(b);
			d.trig[b] = trigFlash[b] > 0;
		}
		d.chained = isChained(q.s.mode);
		d.running = q.s.running;
		d.classic = isReference(q.s.mode);
		d.frozen = q.s.frozen;
		for (int i = 0; i < kSnapshots; i++) d.snapValid[i] = q.s.snaps[i].valid;
		disp = d;
	}

	json_t* dataToJson() override {
		// The engine parameters go into the settings as well (2.0 and the tools read them there).
		MenuSettings m = menu;
		float k[PARAMS_LEN];
		for (int i = 0; i < PARAMS_LEN; i++) k[i] = params[i].getValue();
		menuFromKnobs(k, m);
		json_t* root = patchToJson(inst.engine.seq.s, m, extraJson);
		json_object_set_new(root, "midi", midiIn.toJson());
		return root;
	}

	void dataFromJson(json_t* root) override {
		SeqState s = inst.engine.seq.s;
		MenuSettings m = menu;
		loadWarning.clear();
		json_t* extra = patchFromJson(root, s, m, &loadWarning);
		if (extraJson) json_decref(extraJson);
		extraJson = extra;
		if (json_t* mj = json_object_get(root, "midi")) midiIn.fromJson(mj);
		if (extraJson) { // "midi" is ours, not an unknown key to carry along
			json_object_del(extraJson, "midi");
			if (json_object_size(extraJson) == 0) {
				json_decref(extraJson);
				extraJson = nullptr;
			}
		}
		inst.engine.seq.s = s;
		menu = m;
		// The stored settings set the engine parameters (Rack restored the parameters before
		// this; a patch from 2.0 has only the settings, a 2.1 patch has both, the same).
		{
			float k[PARAMS_LEN];
			knobsFromMenu(menu, k);
			for (int i = ENG1_PARAM; i <= CHARACTER_PARAM; i++)
				if (i != ENG1_PARAM + eng::MACRO_A && i != ENG1_PARAM + eng::MACRO_B && i != ENG2_PARAM + eng::MACRO_A &&
				    i != ENG2_PARAM + eng::MACRO_B)
					params[i].setValue(k[i]);
		}
		for (int h = 0; h < 2; h++) {
			lastLen[h] = s.banks[h].length;
			lastWofs[h] = s.heads[h].writeOffset;
		}
		lastScale = s.scale;
		for (int i = 0; i < 2; i++) setWavetable(i, menu.wtPath[i]);
		if (!loadWarning.empty()) WARN("MINOTAUR: %s", loadWarning.c_str());
	}

	bool fmInapplicable = false;

	// ---- undo (audio thread records, UI thread turns records into Rack history) ----------
	struct UndoRec {
		Op op;
		uint8_t a, b;
		Sequencer::Content before, after;
	};
	// UI thread: the next finished edit, if any.
	bool popUndo(UndoRec& out) {
		const uint32_t t = uTail.load(std::memory_order_relaxed);
		if (t == uHead.load(std::memory_order_acquire)) return false;
		out = undoRing[t % kUndo];
		uTail.store(t + 1, std::memory_order_release);
		return true;
	}
	// UI thread: put a whole content back (undo / redo).
	void pushContent(const Sequencer::Content& c) {
		const uint32_t slot = mailNext++ % kMail;
		mail[slot] = c;
		push(Cmd{Op::SetContent, uint8_t(slot)});
	}

private:
	static constexpr uint32_t kQueue = 64;
	Cmd queue[kQueue];
	std::atomic<uint32_t> qHead{0}, qTail{0};
	static constexpr uint32_t kUndo = 8, kMail = 4;
	UndoRec undoRing[kUndo];
	std::atomic<uint32_t> uHead{0}, uTail{0};
	Sequencer::Content mail[kMail];
	uint32_t mailNext = 0; // UI thread only
	dsp::BooleanTrigger flipBtn[2], shiftBtn[2], resetBtn, advanceBtn, saveBtn, recallBtn, trigBtn;
	Schmitt runIn;
	int lastLen[2] = {8, 8}, lastWofs[2] = {0, 0}, lastScale = kScaleMajor;
	bool lastRunButton = false;
	int dispCount = 0, trigFlash[2] = {0, 0};

	// ---- parameter locks (spec §9): sound knobs only, REPLACE, held until the owning head's
	// next played step. The knob itself never moves.
	LockTable locks; // src/param_map.hpp: shared with the headless preset renderer

	float pv(int id) { return locks.get(id, params[id].getValue()); }
	void applyLocks(const SeqFrameOut& o) { locks.apply(inst.engine.seq, o); }

public:
	// UI: which knobs a step can lock, and the current knob as a lock value.
	static bool lockable(int id) { return isLockable(id); }
	SourceKind sourceKind(int s) { return SourceKind(knobIndex(params[engParam(s, eng::KIND)].getValue(), 0, 6)); }
	uint16_t knobAsLock(int id) {
		float lo, hi;
		paramRange(id, lo, hi);
		return uint16_t(clamp((params[id].getValue() - lo) / (hi - lo), 0.f, 1.f) * 65535.f + 0.5f);
	}

private:

	void applyCommands() {
		uint32_t t = qTail.load(std::memory_order_relaxed);
		const uint32_t h = qHead.load(std::memory_order_acquire);
		Sequencer& q = inst.engine.seq;
		for (; t != h; t++) {
			const Cmd& c = queue[t % kQueue];
			// An undoable edit is recorded with the content before and after it. If the UI has
			// not collected the last records yet, the edit still happens, unrecorded.
			const uint32_t uh = uHead.load(std::memory_order_relaxed);
			const bool record = undoable(c.op) && uh - uTail.load(std::memory_order_acquire) < kUndo;
			if (record) {
				UndoRec& r = undoRing[uh % kUndo];
				r.op = c.op;
				r.a = c.a;
				r.b = c.b;
				r.before = q.content();
			}
			switch (c.op) {
				case Op::SetStep: q.setStep(c.a, c.b, unpackStep(c.v)); break;
				case Op::Reverse: q.reverse(c.a); break;
				case Op::Invert: q.invertCv(c.a); break;
				case Op::Drift: q.driftCv(c.a, float(c.v) / 1000.f); break;
				case Op::MutateOnce: q.mutateOnce(c.a, float(c.v) / 1000.f); break;
				case Op::Freeze: q.setFrozen(c.a != 0); break;
				case Op::SnapSave: q.snapshotSave(c.a); break;
				case Op::SnapRecall: q.snapshotRecall(c.a); break;
				case Op::SetContent: q.setContent(mail[c.a % kMail]); break;
				case Op::SetLock: q.setLock(c.a, c.b, uint8_t(c.v >> 16), uint16_t(c.v & 0xffff)); break;
				case Op::ClearLock: q.clearLock(c.a, c.b, uint8_t(c.v)); break;
				case Op::SnapSchedule: q.scheduleRecall(c.a, RecallAt(c.b)); break;
				case Op::Toggle: q.toggleStep(c.a, c.b); break;
				case Op::SetMode: {
					const bool chained = isChained(q.s.mode);
					q.setMode(c.a ? (chained ? SeqMode::ReferenceChain16 : SeqMode::Reference8)
					              : (chained ? SeqMode::MinotaurChain32 : SeqMode::Minotaur16));
					break;
				}
				case Op::Clear: q.clear(); break;
				case Op::Reseed: q.reseed(c.v); break;
				case Op::Reset: q.reset(); break;
				case Op::BufferSave: q.bufferSave(); break;
				case Op::BufferRecall: q.bufferRecall(); break;
				case Op::RotateReset: q.rotateReset(c.a); break;
				case Op::WriteReset: q.writeOffsetReset(c.a); break;
				case Op::ChainSnap: q.rotateReset(1); break;
			}
			if (record) {
				undoRing[uh % kUndo].after = q.content();
				uHead.store(uh + 1, std::memory_order_release);
			}
		}
		qTail.store(t, std::memory_order_release);
	}
};

// ---- panel -------------------------------------------------------------------------------

namespace {

const NVGcolor kRed = nvgRGB(0xe0, 0x3a, 0x2e), kGreen = nvgRGB(0x3c, 0xe0, 0x6a), kCyan = nvgRGB(0x40, 0xc8, 0xf0),
               kAmber = nvgRGB(0xff, 0xa8, 0x3a), kDim = nvgRGB(0x9a, 0xa0, 0xa8), kBronze = nvgRGB(0xd0, 0x8a, 0x5a);

// ---- the step editor: the grid's right-click and the module menu's "Edit steps" (so
// RackMCP's menu tools reach every step field, spec §11.3) ----------------------------------

Step shownStep(const Minotaur* m, int b, int i) {
	const Minotaur::Display& d = m->disp;
	Step s;
	s.gate = d.gate[b][i];
	s.cv = d.cv[b][i];
	s.prob = d.prob[b][i];
	s.ratchet = d.ratchet[b][i];
	s.glide = d.glide[b][i];
	s.cond = d.cond[b][i];
	return s;
}
void sendStep(Minotaur* m, int b, int i, const Step& s) { m->push(Cmd{Op::SetStep, uint8_t(b), uint8_t(i), packStep(s)}); }

// Voltage (field 0) or probability (field 1) of one step, as a menu slider.
struct StepFieldQuantity : Quantity {
	Minotaur* m = nullptr;
	int b = 0, i = 0, field = 0;
	float v = 0.f; // what was last set: the module's display copy trails by a few samples
	void setValue(float x) override {
		v = clamp(x, getMinValue(), getMaxValue());
		Step s = shownStep(m, b, i);
		if (field == 0) s.cv = v;
		else s.prob = uint8_t(std::round(v));
		sendStep(m, b, i, s);
	}
	float getValue() override { return v; }
	float getMinValue() override { return field == 0 ? -5.f : 0.f; }
	float getMaxValue() override { return field == 0 ? 5.f : 100.f; }
	float getDefaultValue() override { return field == 0 ? 0.f : 100.f; }
	std::string getLabel() override { return field == 0 ? "Stored voltage" : "Probability"; }
	std::string getUnit() override { return field == 0 ? " V" : " %"; }
	int getDisplayPrecision() override { return 3; }
};
struct StepFieldSlider : ui::Slider {
	StepFieldSlider(Minotaur* m, int b, int i, int field) {
		auto* q = new StepFieldQuantity;
		q->m = m;
		q->b = b;
		q->i = i;
		q->field = field;
		const Step s = shownStep(m, b, i);
		q->v = field == 0 ? s.cv : float(s.prob);
		quantity = q;
		box.size.x = 220.f;
	}
	~StepFieldSlider() override { delete quantity; }
};

std::string stepSummary(const Minotaur* m, int b, int i) {
	const Step s = shownStep(m, b, i);
	std::string t = string::f("%s %+.2f V", s.gate ? "on " : "off", s.cv);
	if (!m->disp.classic) {
		if (s.prob < 100) t += string::f("  %d%%", s.prob);
		if (s.ratchet > 1) t += string::f("  x%d", s.ratchet);
		if (s.glide) t += "  glide";
		if (s.cond != CondAlways) t += std::string("  ") + condName(s.cond);
		int n = 0;
		for (int k = 0; k < kLocks; k++) n += m->disp.lockParam[b][i][k] != kNoLock;
		if (n) t += string::f("  %d lock%s", n, n > 1 ? "s" : "");
	}
	return t;
}

// One lock of one step as a slider over the parameter's whole range (0..100 %).
struct LockQuantity : Quantity {
	Minotaur* m = nullptr;
	int b = 0, i = 0, param = 0;
	float v = 0.f;
	void setValue(float x) override {
		v = clamp(x, 0.f, 1.f);
		m->push(Cmd{Op::SetLock, uint8_t(b), uint8_t(i), uint64_t(param) << 16 | uint64_t(v * 65535.f + 0.5f)});
	}
	float getValue() override { return v; }
	float getDefaultValue() override { return 0.5f; }
	std::string getLabel() override { return m->paramQuantities[param]->name; }
	std::string getDisplayValueString() override { return string::f("%.1f", v * 100.f); }
	std::string getUnit() override { return " %"; }
};
struct LockSlider : ui::Slider {
	LockSlider(Minotaur* m, int b, int i, int param, uint16_t value) {
		auto* q = new LockQuantity;
		q->m = m;
		q->b = b;
		q->i = i;
		q->param = param;
		q->v = float(value) / 65535.f;
		quantity = q;
		box.size.x = 260.f;
	}
	~LockSlider() override { delete quantity; }
};

void appendLockMenu(Menu* menu, Minotaur* m, int b, int i) {
	const Minotaur::Display& d = m->disp;
	int n = 0;
	for (int k = 0; k < kLocks; k++) {
		const int p = d.lockParam[b][i][k];
		if (p == kNoLock) continue;
		n++;
		menu->addChild(new LockSlider(m, b, i, p, d.lockVal[b][i][k]));
		menu->addChild(createMenuItem(std::string("Remove ") + m->paramQuantities[p]->name, "",
		                              [=]() { m->push(Cmd{Op::ClearLock, uint8_t(b), uint8_t(i), uint64_t(p)}); }));
	}
	if (n) {
		menu->addChild(createMenuItem("Remove all locks", "", [=]() { m->push(Cmd{Op::ClearLock, uint8_t(b), uint8_t(i), kNoLock}); }));
		menu->addChild(new MenuSeparator);
	}
	menu->addChild(createSubmenuItem("Add lock (at the knob's current value)", n >= kLocks ? "full" : "", [=](Menu* sm) {
		for (int p = 0; p < Minotaur::PARAMS_LEN; p++)
			if (Minotaur::lockable(p))
				sm->addChild(createMenuItem(m->paramQuantities[p]->name, "", [=]() {
					m->push(Cmd{Op::SetLock, uint8_t(b), uint8_t(i), uint64_t(p) << 16 | m->knobAsLock(p)});
				}));
	}));
}

void appendStepMenu(Menu* menu, Minotaur* m, int b, int i) {
	menu->addChild(createMenuLabel(string::f("SEQ%d step %d", b + 1, i + 1)));
	menu->addChild(createCheckMenuItem("Gate", "", [=]() { return m->disp.gate[b][i]; },
	                                   [=]() { m->push(Cmd{Op::Toggle, uint8_t(b), uint8_t(i)}); }));
	menu->addChild(new StepFieldSlider(m, b, i, 0));
	menu->addChild(new StepFieldSlider(m, b, i, 1));
	menu->addChild(createIndexSubmenuItem("Ratchets", {"1 (no repeat)", "2", "3", "4"},
	                                      [=]() { return clamp(int(m->disp.ratchet[b][i]) - 1, 0, kMaxRatchet - 1); },
	                                      [=](int k) {
		                                      Step s = shownStep(m, b, i);
		                                      s.ratchet = uint8_t(k + 1);
		                                      sendStep(m, b, i, s);
	                                      }));
	menu->addChild(createCheckMenuItem("Glide into this step", "", [=]() { return m->disp.glide[b][i]; }, [=]() {
		Step s = shownStep(m, b, i);
		s.glide = !s.glide;
		sendStep(m, b, i, s);
	}));
	std::vector<std::string> conds;
	for (int c = 0; c < kCondCount; c++) conds.push_back(condName(uint8_t(c)));
	menu->addChild(createIndexSubmenuItem("Condition", conds, [=]() { return int(m->disp.cond[b][i]); }, [=](int c) {
		Step s = shownStep(m, b, i);
		s.cond = uint8_t(c);
		sendStep(m, b, i, s);
	}));
	int n = 0;
	for (int k = 0; k < kLocks; k++) n += m->disp.lockParam[b][i][k] != kNoLock;
	menu->addChild(createSubmenuItem("Locks", n ? string::f("%d", n) : "", [=](Menu* sm) { appendLockMenu(sm, m, b, i); }));
	if (m->disp.classic) menu->addChild(createMenuLabel("Probability, ratchets, glide, conditions and locks play in MINOTAUR mode"));
}

// Two rows of 16 steps. Row = bank. Filled red = gate on; the bar = stored voltage (centre
// = 0 V); green frame = SEQ1's play head, cyan = SEQ2's; the small triangle = a write head.
// Dimmed steps are beyond the length. Click a step to toggle it.
struct StepGrid : widget::OpaqueWidget {
	Minotaur* module = nullptr;
	static constexpr float kCellsX = 16.f;

	void cellRect(int b, int i, float& x, float& y, float& w, float& h) const {
		w = box.size.x / kCellsX;
		h = box.size.y / 2.f - 2.f;
		x = w * float(i);
		y = b == 0 ? 0.f : box.size.y / 2.f + 2.f;
	}
	// A head's address -> (bank, step).
	static void locate(const Minotaur::Display& d, int head, int addr, int& b, int& i) {
		if (d.chained) {
			b = addr < d.len[0] ? 0 : 1;
			i = b == 0 ? addr : addr - d.len[0];
		} else {
			b = head;
			i = addr;
		}
	}
	void drawLayer(const DrawArgs& args, int layer) override {
		if (layer != 1) return;
		Minotaur::Display d;
		if (module) d = module->disp;
		else {
			for (int i = 0; i < 16; i += 3) d.gate[0][i] = true;
			for (int i = 1; i < 16; i += 5) d.gate[1][i] = true;
		}
		const int maxLen = d.classic ? 8 : 16;
		for (int b = 0; b < 2; b++)
			for (int i = 0; i < kBankSteps; i++) {
				float x, y, w, h;
				cellRect(b, i, x, y, w, h);
				const bool active = i < std::min(d.len[b], maxLen);
				nvgBeginPath(args.vg);
				nvgRoundedRect(args.vg, x + 1.f, y, w - 2.f, h, 1.5f);
				NVGcolor fill = d.gate[b][i] ? kRed : nvgRGB(0x2a, 0x2d, 0x33);
				if (!active) fill = nvgTransRGBA(fill, 60);
				nvgFillColor(args.vg, fill);
				nvgFill(args.vg);
				// Stored voltage bar.
				const float v = d.cv[b][i] / 5.f;
				const float cy = y + h / 2.f;
				nvgBeginPath(args.vg);
				nvgRect(args.vg, x + w * 0.42f, v > 0 ? cy - v * h * 0.45f : cy, w * 0.16f, std::fabs(v) * h * 0.45f);
				nvgFillColor(args.vg, nvgTransRGBA(kAmber, active ? 220 : 70));
				nvgFill(args.vg);
				if (d.classic) continue; // Classic ignores the extras: don't show them
				const unsigned char a = active ? 230 : 70;
				// Probability below 100 %: a white bar along the bottom, as long as the chance.
				if (d.prob[b][i] < 100) {
					nvgBeginPath(args.vg);
					nvgRect(args.vg, x + 2.f, y + h - 2.f, (w - 4.f) * d.prob[b][i] / 100.f, 1.4f);
					nvgFillColor(args.vg, nvgRGBA(0xf0, 0xf0, 0xf0, a));
					nvgFill(args.vg);
				}
				// Ratchets: one dot per repeat along the top.
				for (int k = 0; k < d.ratchet[b][i] && d.ratchet[b][i] > 1; k++) {
					nvgBeginPath(args.vg);
					nvgCircle(args.vg, x + 3.5f + k * 2.6f, y + 2.6f, 0.9f);
					nvgFillColor(args.vg, nvgRGBA(0xf0, 0xf0, 0xf0, a));
					nvgFill(args.vg);
				}
				// Locks: a bronze square in the top right corner. A condition: a cyan one beside it.
			bool locked = false;
			for (int k = 0; k < kLocks; k++) locked |= d.lockParam[b][i][k] != kNoLock;
			if (locked) {
				nvgBeginPath(args.vg);
				nvgRect(args.vg, x + w - 4.6f, y + 1.6f, 2.4f, 2.4f);
				nvgFillColor(args.vg, nvgTransRGBA(kBronze, a));
				nvgFill(args.vg);
			}
			if (d.cond[b][i] != CondAlways) {
				nvgBeginPath(args.vg);
				nvgRect(args.vg, x + w - 7.6f, y + 1.6f, 2.4f, 2.4f);
				nvgFillColor(args.vg, nvgTransRGBA(kCyan, a));
				nvgFill(args.vg);
			}
			// Glide: a slope in the lower left corner.
				if (d.glide[b][i]) {
					nvgBeginPath(args.vg);
					nvgMoveTo(args.vg, x + 2.f, y + h - 4.f);
					nvgLineTo(args.vg, x + w * 0.35f, y + h * 0.55f);
					nvgStrokeColor(args.vg, nvgRGBA(0xf0, 0xf0, 0xf0, a));
					nvgStrokeWidth(args.vg, 0.9f);
					nvgStroke(args.vg);
				}
			}
		for (int head = 0; head < 2; head++) {
			int b, i;
			float x, y, w, h;
			locate(d, head, d.play[head], b, i);
			cellRect(b, i, x, y, w, h);
			nvgBeginPath(args.vg);
			nvgRoundedRect(args.vg, x + 0.5f, y - 0.5f, w - 1.f, h + 1.f, 2.f);
			nvgStrokeColor(args.vg, head == 0 ? kGreen : kCyan);
			nvgStrokeWidth(args.vg, d.trig[head] ? 2.2f : 1.2f);
			nvgStroke(args.vg);
			locate(d, head, d.write[head], b, i);
			cellRect(b, i, x, y, w, h);
			nvgBeginPath(args.vg);
			const float ty = head == 0 ? y + 1.f : y + h - 1.f, dir = head == 0 ? 1.f : -1.f;
			nvgMoveTo(args.vg, x + w / 2.f - 3.f, ty);
			nvgLineTo(args.vg, x + w / 2.f + 3.f, ty);
			nvgLineTo(args.vg, x + w / 2.f, ty + dir * 4.f);
			nvgClosePath(args.vg);
			nvgFillColor(args.vg, head == 0 ? kGreen : kCyan);
			nvgFill(args.vg);
		}
	}
	void onButton(const ButtonEvent& e) override {
		if (e.action == GLFW_PRESS && module &&
		    (e.button == GLFW_MOUSE_BUTTON_LEFT || e.button == GLFW_MOUSE_BUTTON_RIGHT)) {
			const int b = e.pos.y < box.size.y / 2.f ? 0 : 1;
			const int i = clamp(int(e.pos.x / (box.size.x / kCellsX)), 0, kBankSteps - 1);
			if (e.button == GLFW_MOUSE_BUTTON_LEFT) module->push(Cmd{Op::Toggle, uint8_t(b), uint8_t(i)});
			else appendStepMenu(createMenu(), module, b, i);
			e.consume(this);
		}
		OpaqueWidget::onButton(e);
	}
};

// Text that follows the module (status line, scale name).
struct DynLabel : PanelLabel {
	std::function<std::string()> get;
	void step() override {
		if (get) text = get();
		PanelLabel::step();
	}
};

} // namespace

// A float right-click setting as a slider (read by the audio thread per sample), shown in %.
struct SettingQuantity : Quantity {
	float* v = nullptr;
	float lo = 0.f, hi = 1.f, def = 0.5f;
	std::string label;
	void setValue(float x) override { *v = clamp(x, lo, hi); }
	float getValue() override { return *v; }
	float getMinValue() override { return lo; }
	float getMaxValue() override { return hi; }
	float getDefaultValue() override { return def; }
	std::string getLabel() override { return label; }
	std::string getUnit() override { return " %"; }
	float getDisplayValue() override { return *v * 100.f; }
	void setDisplayValue(float x) override { setValue(x / 100.f); }
};
struct SettingSlider : ui::Slider {
	SettingSlider(float* v, const std::string& label, float lo, float hi, float def) {
		auto* q = new SettingQuantity;
		q->v = v;
		q->label = label;
		q->lo = lo;
		q->hi = hi;
		q->def = def;
		quantity = q;
		box.size.x = 220.f;
	}
	~SettingSlider() override { delete quantity; }
};

// A parameter as a menu slider (the module's own ParamQuantity: same name, unit and range).
struct ParamMenuSlider : ui::Slider {
	ParamMenuSlider(Module* m, int id) {
		quantity = m->paramQuantities[id];
		box.size.x = 260.f;
	}
};
// A switch parameter as an index submenu.
MenuItem* paramIndexItem(Module* m, const std::string& label, const std::vector<std::string>& names, int id) {
	return createIndexSubmenuItem(
	    label, names, [=]() { return clamp(int(std::lround(m->params[id].getValue())), 0, int(names.size()) - 1); },
	    [=](int i) { m->params[id].setValue(float(i)); });
}

// An FM slot's settings: algorithm, feedback, and per operator ratio, level and decay.
void appendFmMenu(Menu* sm, Module* m, int b) {
	std::vector<std::string> algos, ratios;
	for (int i = 0; i < kFmAlgoCount; i++) algos.push_back(kFmAlgos[i].name);
	for (int i = 0; i < kFmRatioCount; i++) ratios.push_back(string::f("x%g", kFmRatios[i]));
	sm->addChild(paramIndexItem(m, "Algorithm", algos, b + eng::FM_ALGO));
	sm->addChild(new ParamMenuSlider(m, b + eng::FM_FB));
	static const char* kOps[4] = {"A", "B", "C", "D"};
	for (int o = 0; o < 4; o++)
		sm->addChild(createSubmenuItem(string::f("Operator %s", kOps[o]), "", [=](Menu* om) {
			om->addChild(paramIndexItem(m, "Ratio", ratios, b + eng::FM_RATIO + o));
			om->addChild(new ParamMenuSlider(m, b + eng::FM_LEVEL + o));
			om->addChild(new ParamMenuSlider(m, b + eng::FM_DECAY + o));
		}));
}

// One edit in Rack's undo history: the sequence content before and after it.
struct ContentAction : history::ModuleAction {
	Op op = Op::SetStep;
	uint8_t a = 0, b = 0;
	double time = 0.0;
	std::unique_ptr<Sequencer::Content> before, after;
	Minotaur* target() const { return dynamic_cast<Minotaur*>(APP->engine->getModule(moduleId)); }
	void undo() override {
		if (Minotaur* m = target()) m->pushContent(*before);
	}
	void redo() override {
		if (Minotaur* m = target()) m->pushContent(*after);
	}
};

struct MinotaurWidget : ModuleWidget {
	std::unique_ptr<Minotaur::UndoRec> rec{new Minotaur::UndoRec};
	ContentAction* lastAction = nullptr; // compared, never dereferenced unless still on top

	// Finished edits become undo steps. A slider drag sends a stream of edits to one step:
	// they fold into one undo step while it stays on top of the history.
	void step() override {
		ModuleWidget::step();
		Minotaur* m = getModule<Minotaur>();
		if (!m) return;
		while (m->popUndo(*rec)) {
			const double now = system::getTime();
			history::State* hs = APP->history;
			const bool onTop = lastAction && !hs->actions.empty() && hs->actionIndex == int(hs->actions.size()) &&
			                   hs->actions.back() == lastAction;
			if (onTop && rec->op == Op::SetStep && lastAction->op == Op::SetStep && lastAction->a == rec->a &&
			    lastAction->b == rec->b && now - lastAction->time < 1.0) {
				*lastAction->after = rec->after;
				lastAction->time = now;
				continue;
			}
			auto* act = new ContentAction;
			act->moduleId = m->id;
			act->name = opName(rec->op);
			act->op = rec->op;
			act->a = rec->a;
			act->b = rec->b;
			act->time = now;
			act->before.reset(new Sequencer::Content(rec->before));
			act->after.reset(new Sequencer::Content(rec->after));
			hs->push(act);
			lastAction = act;
		}
	}

	explicit MinotaurWidget(Minotaur* module) {
		setModule(module);
		setPanel(createPanel(asset::plugin(pluginInstance, "minotaur/res/Minotaur.svg")));
		const NVGcolor white = nvgRGB(0xff, 0xff, 0xff);
		auto big = [&](float x, float y, int id, const char* label) {
			addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(x, y)), module, id));
			addLabel(this, Vec(x, y + 8.f), label, 6.f);
		};
		auto small = [&](float x, float y, int id, const char* label) {
			addParam(createParamCentered<RoundSmallBlackKnob>(mm2px(Vec(x, y)), module, id));
			addLabel(this, Vec(x, y + 6.5f), label, 5.5f);
		};
		auto button = [&](float x, float y, int id, const char* label) {
			addParam(createParamCentered<VCVButton>(mm2px(Vec(x, y)), module, id));
			addLabel(this, Vec(x, y - 5.f), label, 5.f, kDim);
		};

		addLabel(this, Vec(24.f, 4.2f), "MINOTAUR", 9.f, white);
		addLabel(this, Vec(244.f, 4.2f), "d0pe.labs", 6.f, kBronze);
		for (auto& s : std::vector<std::pair<float, const char*>>{{38.f, "SOURCES"}, {91.f, "MIXER"}, {132.f, "VCW"}, {175.f, "VCF"}, {230.f, "OUT"}})
			addLabel(this, Vec(s.first, 10.5f), s.second, 6.f, kBronze);

		// Sources.
		big(12.f, 21.f, Minotaur::VCO_FREQ_PARAM, "VCO");
		small(29.f, 19.f, Minotaur::VCO_EG_PARAM, "EG1");
		small(43.f, 19.f, Minotaur::VCO_SEQ_PARAM, "SEQ1");
		big(12.f, 43.f, Minotaur::MOD_FREQ_PARAM, "MOD");
		small(29.f, 41.f, Minotaur::MOD_EG_PARAM, "EG1");
		small(43.f, 41.f, Minotaur::MOD_SEQ_PARAM, "SEQ2");
		big(59.f, 31.f, Minotaur::FM_PARAM, "FM");
		// Mixer.
		small(79.f, 19.f, Minotaur::VCO_LVL_PARAM, "VCO");
		small(92.f, 19.f, Minotaur::MOD_LVL_PARAM, "MOD");
		small(105.f, 19.f, Minotaur::RING_LVL_PARAM, "RING");
		small(79.f, 38.f, Minotaur::NOISE_LVL_PARAM, "NOISE");
		small(92.f, 38.f, Minotaur::NOISE_TONE_PARAM, "TONE");
		small(105.f, 38.f, Minotaur::UMIX_LVL_PARAM, "U MIX");
		// VCW.
		big(123.f, 21.f, Minotaur::FOLD_PARAM, "FOLD");
		small(140.f, 19.f, Minotaur::FOLD_EG_PARAM, "EG1/CV");
		small(140.f, 38.f, Minotaur::FOLD_SEQ_PARAM, "SEQ1");
		small(123.f, 41.f, Minotaur::BIAS_PARAM, "BIAS");
		// VCF.
		big(162.f, 21.f, Minotaur::CUTOFF_PARAM, "CUTOFF");
		small(179.f, 19.f, Minotaur::CUTOFF_EG_PARAM, "EG1/CV");
		small(192.f, 19.f, Minotaur::CUTOFF_SEQ_PARAM, "SEQ2");
		small(166.f, 41.f, Minotaur::RES_PARAM, "RES");
		small(183.f, 41.f, Minotaur::FILTER_MODE_PARAM, "LP/BP");
		// Out.
		addParam(createParamCentered<CKSSThree>(mm2px(Vec(206.f, 21.f)), module, Minotaur::ORDER_PARAM));
		addLabel(this, Vec(206.f, 14.f), "W>F", 5.f, kDim);
		addLabel(this, Vec(212.5f, 21.f), "PAR", 5.f, kDim);
		addLabel(this, Vec(206.f, 28.f), "F>W", 5.f, kDim);
		big(226.f, 21.f, Minotaur::BLEND_PARAM, "BLEND");
		big(248.f, 21.f, Minotaur::VOLUME_PARAM, "VOLUME");
		small(210.f, 41.f, Minotaur::EG1_DECAY_PARAM, "EG1 DEC");
		small(228.f, 41.f, Minotaur::EG2_DECAY_PARAM, "EG2 DEC");
		small(248.f, 41.f, Minotaur::EG_MIX_PARAM, "TRIG MIX");

		// ENGINE column (2.1): per source, its engine (click to change) and MACRO A / B, whose
		// labels name what they move on that engine; their CV jacks sit below in the patchbay.
		addLabel(this, Vec(273.3f, 10.5f), "ENGINE", 6.f, kBronze);
		for (int s = 0; s < 2; s++) {
			const float y = s == 0 ? 16.f : 36.f;
			const int b = s == 0 ? Minotaur::ENG1_PARAM : Minotaur::ENG2_PARAM;
			addTextSwitch(this, Vec(273.3f, y), Vec(17.f, 4.6f), module, b + eng::KIND, [=]() {
				const int k = module ? int(module->sourceKind(s)) : 1;
				return string::f("%d %s", s + 1, kSourceShort[k]);
			}, 5.2f);
			for (int mc = 0; mc < 2; mc++) {
				const float x = mc == 0 ? 268.8f : 277.9f;
				addParam(createParamCentered<RoundSmallBlackKnob>(mm2px(Vec(x, y + 7.f)), module, b + eng::MACRO_A + mc));
				DynLabel* l = new DynLabel;
				l->fontSize = 4.8f;
				l->color = kDim;
				l->box.size = mm2px(Vec(10.f, 3.f));
				l->box.pos = mm2px(Vec(x, y + 12.6f)).minus(l->box.size.div(2));
				l->get = [=]() -> std::string {
					static const char* shortName[] = {"PW", "WAVE", "INDEX", "FEEDBK", "BRIGHT", "DECAY", "POS", "-"};
					const SourceKind k = module ? module->sourceKind(s) : SourceKind::Internal;
					switch (k) {
						case SourceKind::Va: return shortName[mc];
						case SourceKind::Fm: return shortName[2 + mc];
						case SourceKind::Modal: return shortName[4 + mc];
						case SourceKind::Wavetable: return mc ? "-" : shortName[6];
						default: return "-";
					}
				};
				addChild(l);
			}
		}

		// Sequencer rows.
		for (auto& s : std::vector<std::pair<float, const char*>>{{10.f, "CORRUPT"}, {24.f, "RANGE"}, {38.f, "LENGTH"}, {52.f, "WRITE"}})
			addLabel(this, Vec(s.first, 59.5f), s.second, 5.f, kDim);
		for (int h = 0; h < 2; h++) {
			const float y = h == 0 ? 66.f : 79.f;
			addParam(createParamCentered<RoundSmallBlackKnob>(mm2px(Vec(10.f, y)), module, Minotaur::CORRUPT1_PARAM + h));
			addParam(createParamCentered<RoundSmallBlackKnob>(mm2px(Vec(24.f, y)), module, Minotaur::RANGE1_PARAM + h));
			addParam(createParamCentered<RoundSmallBlackKnob>(mm2px(Vec(38.f, y)), module, Minotaur::LENGTH1_PARAM + h));
			addParam(createParamCentered<Trimpot>(mm2px(Vec(52.f, y)), module, Minotaur::WOFS1_PARAM + h));
			addLabel(this, Vec(61.f, y), h == 0 ? "1" : "2", 7.f, h == 0 ? kGreen : kCyan);
			addParam(createParamCentered<VCVButton>(mm2px(Vec(206.f, y)), module, Minotaur::FLIP1_PARAM + h));
			addParam(createParamCentered<VCVButton>(mm2px(Vec(217.f, y)), module, Minotaur::SHIFT1_PARAM + h));
		}
		addLabel(this, Vec(206.f, 59.5f), "FLIP", 5.f, kDim);
		addLabel(this, Vec(217.f, 59.5f), "SHIFT", 5.f, kDim);
		StepGrid* grid = createWidget<StepGrid>(mm2px(Vec(66.f, 60.5f)));
		grid->box.size = mm2px(Vec(132.f, 24.f));
		grid->module = module;
		addChild(grid);
		addParam(createParamCentered<RoundSmallBlackKnob>(mm2px(Vec(236.f, 66.f)), module, Minotaur::SCALE_PARAM));
		DynLabel* scale = new DynLabel;
		scale->fontSize = 5.f;
		scale->color = kAmber;
		scale->box.size = mm2px(Vec(36.f, 4.f));
		scale->box.pos = mm2px(Vec(236.f, 73.f)).minus(scale->box.size.div(2));
		scale->get = [module]() {
			if (!module) return std::string("Major");
			int i = int(std::round(module->params[Minotaur::SCALE_PARAM].getValue()));
			return std::string(kScales[clamp(i, 0, kScaleCount - 1)].name);
		};
		addChild(scale);
		addLabel(this, Vec(236.f, 59.5f), "SCALE", 5.f, kDim);
		addParam(createParamCentered<Trimpot>(mm2px(Vec(254.f, 66.f)), module, Minotaur::ROOT_PARAM));
		addLabel(this, Vec(254.f, 59.5f), "ROOT", 5.f, kDim);

		// Transport row.
		addParam(createParamCentered<RoundSmallBlackKnob>(mm2px(Vec(10.f, 91.f)), module, Minotaur::TEMPO_PARAM));
		addLabel(this, Vec(10.f, 85.5f), "TEMPO", 5.f, kDim);
		addParam(createLightParamCentered<VCVLightLatch<MediumSimpleLight<GreenLight>>>(mm2px(Vec(24.f, 91.f)), module,
		                                                                                Minotaur::RUN_PARAM, Minotaur::RUN_LIGHT));
		addLabel(this, Vec(24.f, 85.5f), "RUN", 5.f, kDim);
		button(35.f, 91.f, Minotaur::RESET_PARAM, "RESET");
		button(46.f, 91.f, Minotaur::ADVANCE_PARAM, "ADV");
		addParam(createLightParamCentered<VCVLightLatch<MediumSimpleLight<YellowLight>>>(mm2px(Vec(58.f, 91.f)), module,
		                                                                                 Minotaur::CHAIN_PARAM, Minotaur::CHAIN_LIGHT));
		addLabel(this, Vec(58.f, 85.5f), "CHAIN", 5.f, kDim);
		button(70.f, 91.f, Minotaur::SAVE_PARAM, "SAVE");
		button(81.f, 91.f, Minotaur::RECALL_PARAM, "RECALL");
		button(92.f, 91.f, Minotaur::TRIGGER_PARAM, "TRIG");
		DynLabel* status = new DynLabel;
		status->fontSize = 5.5f;
		status->color = kDim;
		status->box.size = mm2px(Vec(90.f, 4.f));
		status->box.pos = mm2px(Vec(150.f, 91.f)).minus(status->box.size.div(2));
		status->get = [module]() -> std::string {
			if (!module) return "MINOTAUR 16";
			const Minotaur::Display& d = module->disp;
			static const char* ch[] = {"Clean", "Analog", "Worn"};
			std::string s = d.classic ? (d.chained ? "CLASSIC CHAIN 16" : "CLASSIC 8") : (d.chained ? "MINOTAUR CHAIN 32" : "MINOTAUR 16");
			s += std::string("  ·  ") + ch[knobIndex(module->params[Minotaur::CHARACTER_PARAM].getValue(), 0, 2)];
			if (module->fmInapplicable) s += "  ·  FM n/a on an external source";
			return s;
		};
		addChild(status);

		// Jacks: row A inputs, row B five inputs then the outputs.
		struct J {
			int id;
			const char* label;
		};
		const J rowA[20] = {{Minotaur::CLOCK1_INPUT, "CLK 1"}, {Minotaur::CLOCK2_INPUT, "CLK 2"}, {Minotaur::RESET_INPUT, "RESET"},
		                    {Minotaur::RUN_INPUT, "RUN"}, {Minotaur::FLIP1_INPUT, "FLIP 1"}, {Minotaur::FLIP2_INPUT, "FLIP 2"},
		                    {Minotaur::CORRUPT1_INPUT, "CORR 1"}, {Minotaur::CORRUPT2_INPUT, "CORR 2"}, {Minotaur::ROOT_INPUT, "ROOT"},
		                    {Minotaur::TRIGGER_INPUT, "TRIG"}, {Minotaur::EG2_TRIG_INPUT, "EG2 TRG"}, {Minotaur::VCO_VOCT_INPUT, "VCO V/O"},
		                    {Minotaur::MOD_VOCT_INPUT, "MOD V/O"}, {Minotaur::SYNC_INPUT, "SYNC"}, {Minotaur::EXT1_INPUT, "EXT 1"},
		                    {Minotaur::EXT2_INPUT, "EXT 2"}, {Minotaur::BLEND_INPUT, "BLEND"}, {Minotaur::FOLD_INPUT, "FOLD"},
		                    {Minotaur::CUTOFF_INPUT, "CUTOFF"}, {Minotaur::VCW_VCA_INPUT, "VCW VCA"}};
		const J rowBIn[5] = {{Minotaur::VCF_VCA_INPUT, "VCF VCA"}, {Minotaur::VCW_IN_INPUT, "VCW IN"}, {Minotaur::VCF_IN_INPUT, "VCF IN"},
		                     {Minotaur::UMIX1_INPUT, "U MIX 1"}, {Minotaur::UMIX2_INPUT, "U MIX 2"}};
		const J rowBOut[15] = {{Minotaur::SEQ1_CV_OUTPUT, "SEQ1 CV"}, {Minotaur::SEQ1_TRIG_OUTPUT, "SEQ1 TRG"},
		                       {Minotaur::SEQ2_CV_OUTPUT, "SEQ2 CV"}, {Minotaur::SEQ2_TRIG_OUTPUT, "SEQ2 TRG"},
		                       {Minotaur::CLOCK_OUTPUT, "CLOCK"}, {Minotaur::EG1_OUTPUT, "EG1"}, {Minotaur::EG2_OUTPUT, "EG2"},
		                       {Minotaur::VCO_OUTPUT, "VCO"}, {Minotaur::MOD_OUTPUT, "MOD"}, {Minotaur::NOISE_OUTPUT, "NOISE"},
		                       {Minotaur::MIXER_OUTPUT, "MIXER"}, {Minotaur::VCW_OUTPUT, "VCW"}, {Minotaur::VCF_OUTPUT, "VCF"},
		                       {Minotaur::UMIX_OUTPUT, "U MIX"}, {Minotaur::MAIN_OUTPUT, "MAIN"}};
		// 20 columns spread evenly over the sections above (x 2-262.16, res/Minotaur.svg),
		// 7 mm in from both ends; the outputs' strip there spans slots 5-19 plus half a pitch.
		auto jx = [](int slot) { return 9.f + (262.16f - 2.f - 14.f) / 19.f * float(slot); };
		for (int i = 0; i < 20; i++) {
			addInput(createInputCentered<PJ301MPort>(mm2px(Vec(jx(i), 106.f)), module, rowA[i].id));
			addLabel(this, Vec(jx(i), 100.5f), rowA[i].label, 4.6f, kDim);
		}
		for (int i = 0; i < 5; i++) {
			addInput(createInputCentered<PJ301MPort>(mm2px(Vec(jx(i), 120.f)), module, rowBIn[i].id));
			addLabel(this, Vec(jx(i), 114.5f), rowBIn[i].label, 4.6f, kDim);
		}
		for (int i = 0; i < 15; i++) {
			addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(jx(5 + i), 120.f)), module, rowBOut[i].id));
			addLabel(this, Vec(jx(5 + i), 114.5f), rowBOut[i].label, 4.6f, white);
		}
		// Macro CV (2.1), under the ENGINE column: source 1 on row A, source 2 on row B.
		for (int s = 0; s < 2; s++)
			for (int mc = 0; mc < 2; mc++) {
				const Vec p(mc == 0 ? 268.8f : 277.9f, s == 0 ? 106.f : 120.f);
				addInput(createInputCentered<PJ301MPort>(mm2px(p), module, Minotaur::MACRO1A_INPUT + 2 * s + mc));
				addLabel(this, Vec(p.x, p.y - 5.5f), string::f("%d%c CV", s + 1, 'A' + mc), 4.6f, kDim);
			}
	}

	void appendContextMenu(Menu* menu) override {
		Minotaur* m = getModule<Minotaur>();
		if (!m) return;
		menu->addChild(new MenuSeparator);
		menu->addChild(createIndexSubmenuItem(
		    "Sequencer mode", {"MINOTAUR (16 steps, chain 32)", "Classic (8 steps, chain 16, Labyrinth-style)"},
		    [=]() { return isReference(m->inst.engine.seq.s.mode) ? 1 : 0; },
		    [=](int i) { m->push(Cmd{Op::SetMode, uint8_t(i)}); }));
		menu->addChild(createIndexSubmenuItem(
		    "BIT FLIP jacks", {"Level: flip every step while high", "Edge: one flip per rising edge"},
		    [=]() { return int(m->inst.engine.seq.s.flipMode); },
		    [=](int i) { m->inst.engine.seq.s.flipMode = FlipMode(i); }));
		menu->addChild(createBoolPtrMenuItem("Unipolar CV outputs (0..5 V)", "", &m->menu.unipolar));
		menu->addChild(createBoolPtrMenuItem("RESET jack also recalls the buffer", "", &m->menu.resetRecallsBuffer));
		menu->addChild(createMenuItem("Rotate SEQ1 back", "", [=]() { m->push(Cmd{Op::RotateReset, 0}); }));
		menu->addChild(createMenuItem("Rotate SEQ2 back / snap SEQ2 to SEQ1 (chained)", "", [=]() { m->push(Cmd{Op::RotateReset, 1}); }));
		menu->addChild(createMenuItem("Clear both sequences", "", [=]() { m->push(Cmd{Op::Clear}); }));
		menu->addChild(createMenuItem("New random future (reseed)", "", [=]() { m->push(Cmd{Op::Reseed, 0, 0, random::u64()}); }));
		menu->addChild(createSubmenuItem("MIDI input", "clock, transport, root notes", [=](Menu* sm) { appendMidiMenu(sm, &m->midiIn); }));

		// Workstation (MINOTAUR additions). Every edit here is undoable with Ctrl+Z.
		menu->addChild(new MenuSeparator);
		menu->addChild(createCheckMenuItem("Freeze (CORRUPT writes nothing)", "", [=]() { return m->disp.frozen; },
		                                   [=]() { m->push(Cmd{Op::Freeze, uint8_t(m->disp.frozen ? 0 : 1)}); }));
		menu->addChild(createSubmenuItem("Edit steps", "", [=](Menu* sm) {
			for (int b = 0; b < 2; b++)
				sm->addChild(createSubmenuItem(string::f("SEQ%d (%s row)", b + 1, b == 0 ? "top" : "bottom"), "", [=](Menu* sm2) {
					for (int i = 0; i < kBankSteps; i++)
						sm2->addChild(createSubmenuItem(string::f("Step %d", i + 1), stepSummary(m, b, i),
						                                [=](Menu* sm3) { appendStepMenu(sm3, m, b, i); }));
				}));
		}));
		// One submenu per sequencer, so every entry has a unique path (RackMCP addresses by text).
		menu->addChild(createSubmenuItem("Mutate", "", [=](Menu* sm) {
			for (int h = 0; h < 2; h++)
				sm->addChild(createSubmenuItem(string::f("SEQ%d", h + 1), "what its head plays", [=](Menu* sm2) {
					sm2->addChild(createMenuItem("Mutate once, gentle", "", [=]() { m->push(Cmd{Op::MutateOnce, uint8_t(h), 0, 400}); }));
					sm2->addChild(createMenuItem("Mutate once, strong", "", [=]() { m->push(Cmd{Op::MutateOnce, uint8_t(h), 0, 1000}); }));
					sm2->addChild(createMenuItem("Reverse", "", [=]() { m->push(Cmd{Op::Reverse, uint8_t(h)}); }));
					sm2->addChild(createMenuItem("Invert voltages", "", [=]() { m->push(Cmd{Op::Invert, uint8_t(h)}); }));
					sm2->addChild(createMenuItem("Drift voltages (up to ±0.25 V)", "", [=]() { m->push(Cmd{Op::Drift, uint8_t(h), 0, 250}); }));
				}));
		}));
		menu->addChild(createSubmenuItem("Snapshots", "", [=](Menu* sm) {
			for (int i = 0; i < kSnapshots; i++)
				sm->addChild(createMenuItem(string::f("Save to slot %d", i + 1), m->disp.snapValid[i] ? "overwrite" : "",
				                            [=]() { m->push(Cmd{Op::SnapSave, uint8_t(i)}); }));
			sm->addChild(new MenuSeparator);
			for (int i = 0; i < kSnapshots; i++)
				sm->addChild(createMenuItem(string::f("Recall slot %d", i + 1), m->disp.snapValid[i] ? "" : "empty",
				                            [=]() {
					                            // Now: undoable at once. Scheduled: lands on SEQ1's clock.
					                            if (m->menu.recallAt == 0) m->push(Cmd{Op::SnapRecall, uint8_t(i)});
					                            else m->push(Cmd{Op::SnapSchedule, uint8_t(i), m->menu.recallAt});
				                            },
				                            !m->disp.snapValid[i]));
			sm->addChild(new MenuSeparator);
			sm->addChild(createIndexSubmenuItem("Recall timing", {"Now", "On the next step", "On the next bar (SEQ1 back at step 1)"},
			                                    [=]() { return int(m->menu.recallAt); }, [=](int k) { m->menu.recallAt = uint8_t(k); }));
		}));
		menu->addChild(createIndexSubmenuItem("Glide time", {"A quarter of a step", "Half a step", "A whole step"},
		                                      [=]() { return int(m->menu.glideTime); }, [=](int i) { m->menu.glideTime = uint8_t(i); }));

		menu->addChild(new MenuSeparator);
		// The engines are parameters (2.1): these entries set them, as the panel and an agent do.
		static const std::vector<std::string> kWaves = {"Sine", "Triangle", "Saw", "Pulse"};
		for (int s = 0; s < 2; s++) {
			const int b = engParam(s, 0);
			menu->addChild(paramIndexItem(m, s == 0 ? "Source 1 (VCO)" : "Source 2 (MOD)", sourceNames(s), b + eng::KIND));
			auto shownIf = [=](SourceKind k) { return m->sourceKind(s) == k ? "" : "not selected"; };
			menu->addChild(createSubmenuItem(string::f("Source %d VA", s + 1), shownIf(SourceKind::Va), [=](Menu* sm) {
				sm->addChild(paramIndexItem(m, "Wave", kWaves, b + eng::VA_WAVE));
				sm->addChild(new ParamMenuSlider(m, b + eng::VA_PW));
			}));
			menu->addChild(createSubmenuItem(string::f("Source %d FM", s + 1), shownIf(SourceKind::Fm),
			                                 [=](Menu* sm) { appendFmMenu(sm, m, b); }));
			menu->addChild(createSubmenuItem(string::f("Source %d modal", s + 1), shownIf(SourceKind::Modal), [=](Menu* sm) {
				std::vector<std::string> mats;
				for (int i = 0; i < kModalMaterials; i++) mats.push_back(modalMaterialName(i));
				sm->addChild(paramIndexItem(m, "Material", mats, b + eng::MODAL_MAT));
				sm->addChild(createIndexSubmenuItem(
				    "Modes", {"8", "16", "24", "32"},
				    [=]() { return clamp(int(std::lround(m->params[b + eng::MODAL_MODES].getValue())) / 8 - 1, 0, 3); },
				    [=](int i) { m->params[b + eng::MODAL_MODES].setValue(float(8 * (i + 1))); }));
				for (int f : {eng::MODAL_DECAY, eng::MODAL_DAMP, eng::MODAL_BRIGHT, eng::MODAL_STRETCH})
					sm->addChild(new ParamMenuSlider(m, b + f));
			}));
			menu->addChild(createSubmenuItem(
			    string::f("Source %d wavetable", s + 1), shownIf(SourceKind::Wavetable), [=](Menu* sm) {
				    const std::string& path = m->menu.wtPath[s];
				    std::string shown = path.empty() ? "Built-in (8 frames)" : system::getFilename(path);
				    if (!m->wtError[s].empty()) shown += " (missing: built-in plays)";
				    sm->addChild(createMenuLabel("Table: " + shown));
				    sm->addChild(new ParamMenuSlider(m, b + eng::WT_POS));
				    sm->addChild(createMenuItem("Load WAV table...", "", [=]() {
					    // Serum tables, plain single cycles, or any WAV cut into 2048-sample frames.
					    osdialog_filters* filters = osdialog_filters_parse("WAV:wav");
					    char* p = osdialog_file(OSDIALOG_OPEN, nullptr, nullptr, filters);
					    osdialog_filters_free(filters);
					    if (p) {
						    m->setWavetable(s, p);
						    std::free(p);
					    }
				    }));
				    sm->addChild(createMenuItem("Use the built-in table", "", [=]() { m->setWavetable(s, ""); }, path.empty()));
			    }));
		}
		menu->addChild(paramIndexItem(m, "Character", {"Clean (exact)", "Analog", "Worn"}, Minotaur::CHARACTER_PARAM));
		menu->addChild(createMenuItem("New analog unit (other tolerances)", "", [=]() { m->menu.unitSeed = uint32_t(random::u32() & 0x7fffffff); }));
		menu->addChild(createIndexSubmenuItem("Oversampling", {"1x", "2x", "4x"},
		                                      [=]() { return m->menu.oversample == 4 ? 2 : (m->menu.oversample == 2 ? 1 : 0); },
		                                      [=](int i) { m->menu.oversample = i == 2 ? 4 : (i == 1 ? 2 : 1); }));
		menu->addChild(createIndexSubmenuItem("Mixer overdrive", {"Soft", "Hard", "Asymmetric", "None"}, [=]() { return int(m->menu.sat); },
		                                      [=](int i) { m->menu.sat = SatModel(i); }));
		menu->addChild(createIndexSubmenuItem("Wavefolder", {"Smooth", "Sharp (breakpoints)"}, [=]() { return int(m->menu.foldModel); },
		                                      [=](int i) { m->menu.foldModel = FoldModel(i); }));
		menu->addChild(createBoolPtrMenuItem("FM depth follows the VCO's pitch", "", &m->menu.fmTracks));
		menu->addChild(createIndexSubmenuItem("MOD range",
		                                      {"Audio (7 Hz - 1.8 kHz, like the VCO)", "LFO (0.05 Hz - 1.3 kHz, Labyrinth)", "Wide (0.05 Hz - 5 kHz)"},
		                                      [=]() { return int(m->menu.modRange); }, [=](int i) { m->menu.modRange = ModRange(i); }));
		menu->addChild(createBoolPtrMenuItem("Full CV range (knob reaches ±5 V, not ±2 V)", "", &m->menu.fullCvRange));
		menu->addChild(createBoolPtrMenuItem("Filter mode runs on to high-pass", "", &m->menu.filterHp));
		menu->addChild(createBoolPtrMenuItem("Equal-power blend", "", &m->menu.blendEqualPower));
		menu->addChild(createBoolPtrMenuItem("Output soft limiter", "", &m->menu.limiter));
	}
};

// The module's IDs and src/param_map.hpp must agree: presets and the headless tools use the
// latter.
static_assert(int(Minotaur::PARAMS_LEN) == pid::COUNT, "param count");
static_assert(int(Minotaur::EG_MIX_PARAM) == pid::EG_MIX && int(Minotaur::CORRUPT1_PARAM) == pid::CORRUPT1 &&
                  int(Minotaur::TEMPO_PARAM) == pid::TEMPO && int(Minotaur::ORDER_PARAM) == pid::ORDER &&
                  int(Minotaur::VOLUME_PARAM) == pid::VOLUME && int(Minotaur::ROOT_PARAM) == pid::ROOT &&
                  int(Minotaur::RANGE1_PARAM) == pid::RANGE1 && int(Minotaur::CUTOFF_PARAM) == pid::CUTOFF &&
                  int(Minotaur::ENG1_PARAM) == pid::ENG1 && int(Minotaur::ENG2_PARAM) == pid::ENG2 &&
                  int(Minotaur::CHARACTER_PARAM) == pid::CHARACTER,
              "param IDs");

Model* modelMinotaur = createModel<Minotaur, MinotaurWidget>("MINOTAUR");
