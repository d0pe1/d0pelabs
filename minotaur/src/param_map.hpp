// MINOTAUR parameter IDs and the one mapping from knob values to the engine, shared by the
// Rack module, tools/render_preset and tests/test_presets, so a preset renders headless
// exactly as it plays in Rack.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// IDs are append-only (saved patches store them): never reorder. src/Minotaur.cpp checks its
// own enum against these at compile time.
#pragma once
#include "state_json.hpp"

#include <cmath>
#include <minotaur/clock.hpp>
#include <minotaur/voice.hpp>

namespace minotaur {
// 2.1: each source slot's engine settings are parameters, one block per slot (offsets here).
// MACRO A / B are bipolar offsets on two of the engine's settings (see engineMacroNames()).
namespace eng {
enum : int {
	KIND, MACRO_A, MACRO_B,
	VA_WAVE, VA_PW,
	FM_ALGO, FM_FB, FM_RATIO, FM_LEVEL = FM_RATIO + 4, FM_DECAY = FM_LEVEL + 4,
	MODAL_MAT = FM_DECAY + 4, MODAL_MODES, MODAL_DECAY, MODAL_DAMP, MODAL_BRIGHT, MODAL_STRETCH,
	WT_POS,
	STRIDE
};
} // namespace eng
namespace pid {
enum : int {
	VCO_FREQ, VCO_EG, VCO_SEQ, MOD_FREQ, MOD_EG, MOD_SEQ, FM,
	VCO_LVL, MOD_LVL, RING_LVL, NOISE_LVL, NOISE_TONE,
	FOLD, FOLD_EG, FOLD_SEQ, BIAS,
	CUTOFF, CUTOFF_EG, CUTOFF_SEQ, RES, FILTER_MODE,
	ORDER, BLEND, VOLUME, UMIX_LVL, EG1_DECAY, EG2_DECAY, EG_MIX,
	CORRUPT1, CORRUPT2, RANGE1, RANGE2, LENGTH1, LENGTH2, WOFS1, WOFS2,
	FLIP1, FLIP2, SHIFT1, SHIFT2,
	TEMPO, RUN, RESET, ADVANCE, CHAIN, SAVE, RECALL, TRIGGER,
	SCALE, ROOT,
	ENG1, ENG2 = ENG1 + eng::STRIDE, // source 1 / source 2 engine blocks (2.1)
	CHARACTER = ENG2 + eng::STRIDE,   // Clean / Analog / Worn (2.1; was menu-only)
	COUNT
};
} // namespace pid
inline int engParam(int slot, int field) { return (slot ? pid::ENG2 : pid::ENG1) + field; }

// The knobs a step can lock: the sound knobs (VCO_FREQ .. EG_MIX) and, since 2.1, each source's
// engine and two macros. A lock value 0..65535 spans the parameter's range.
inline bool isLockable(int id) {
	if (id >= 0 && id <= pid::EG_MIX) return true;
	for (int s = 0; s < 2; s++)
		if (id == engParam(s, eng::KIND) || id == engParam(s, eng::MACRO_A) || id == engParam(s, eng::MACRO_B)) return true;
	return false;
}
inline void paramRange(int id, float& lo, float& hi) {
	for (int s = 0; s < 2; s++) {
		if (id == engParam(s, eng::KIND)) {
			lo = 0.f;
			hi = 6.f; // SourceKind: Off .. Wavetable
			return;
		}
		if (id == engParam(s, eng::MACRO_A) || id == engParam(s, eng::MACRO_B)) {
			lo = -1.f;
			hi = 1.f;
			return;
		}
	}
	switch (id) {
		case pid::VCO_EG: case pid::MOD_EG: case pid::FOLD_EG: case pid::BIAS: case pid::CUTOFF_EG:
			lo = -1.f;
			hi = 1.f;
			return;
		case pid::ORDER:
			lo = 0.f;
			hi = 2.f;
			return;
		default:
			lo = 0.f;
			hi = 1.f;
	}
}
inline float lockToValue(int id, uint16_t v) {
	float lo, hi;
	paramRange(id, lo, hi);
	return lo + (hi - lo) * float(v) / 65535.f;
}

// Parameter locks while a sequence plays: which sound knobs are held, by which head, at what.
// A head's locks hold until its next played step (spec §9); Classic ignores locks.
struct LockTable {
	int8_t owner[pid::COUNT];
	float value[pid::COUNT] = {};
	LockTable() {
		for (int8_t& o : owner) o = -1;
	}
	void apply(Sequencer& q, const SeqFrameOut& o) {
		if (isReference(q.s.mode)) {
			for (int8_t& x : owner) x = -1;
			return;
		}
		for (int h = 0; h < 2; h++) {
			if (!o.tick[h].trigger) continue;
			for (int8_t& x : owner)
				if (x == h) x = -1;
			const Step& st = q.stepAt(h, o.tick[h].play);
			for (int k = 0; k < kLocks; k++) {
				const int p = st.lockParam[k];
				if (!isLockable(p)) continue;
				owner[p] = int8_t(h);
				value[p] = lockToValue(p, st.lockVal[k]);
			}
		}
	}
	float get(int id, float knob) const { return (id >= 0 && id < pid::COUNT && owner[id] >= 0) ? value[id] : knob; }
};

constexpr float kTempoMinHz = 0.5f, kTempoRatio = 80.f; // 0.5 .. 40 steps/s
constexpr float kTempoDefault = 0.6327f;                // 8 steps/s = 120 BPM in 16ths

// The panel knobs' defaults (IDs below ENG1), as src/Minotaur.cpp configures them; paramDefault()
// has every parameter's.
constexpr float kParamDefaults[pid::ENG1] = {
    0.5f, 0.f, 0.f, 0.5f, 0.f, 0.f, 0.f,     // VCO .. FM
    0.5f, 0.f, 0.f, 0.f, 0.5f,               // levels, noise tone
    0.f, 0.f, 0.f, 0.f,                      // fold
    1.f, 0.f, 0.f, 0.f, 0.f,                 // filter
    1.f, 0.5f, 0.8f, 0.5f, 0.3f, 0.4f, 0.5f, // order .. EG mix
    0.f, 0.f, 0.f, 0.f, 8.f, 8.f, 0.f, 0.f,  // corrupt .. write offset
    0.f, 0.f, 0.f, 0.f,                      // flip, shift
    kTempoDefault, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, // tempo .. trigger
    2.f, 0.f};                               // scale (Major), root

// ---- the engine parameters (2.1) and the saved right-click settings --------------------------
// The patch JSON keeps the engine settings in MenuSettings (state_json.hpp, unchanged since 2.0),
// so older versions and presets still read them; the parameters mirror them: knobsFromMenu() on
// load, menuFromKnobs() on save. The macros are not saved there (they are knobs).
inline void knobsFromMenu(const MenuSettings& m, float* k) {
	for (int s = 0; s < 2; s++) {
		float* e = k + engParam(s, 0);
		e[eng::KIND] = float(int(m.source[s]));
		e[eng::VA_WAVE] = float(int(m.vaWave[s]));
		e[eng::VA_PW] = m.vaPw[s];
		const FmParams& f = m.fm[s];
		e[eng::FM_ALGO] = float(f.algo);
		e[eng::FM_FB] = f.feedback;
		for (int o = 0; o < 4; o++) {
			e[eng::FM_RATIO + o] = float(f.ratio[o]);
			e[eng::FM_LEVEL + o] = f.level[o];
			e[eng::FM_DECAY + o] = f.decay[o];
		}
		const ModalParams& d = m.modal[s];
		e[eng::MODAL_MAT] = float(d.material);
		e[eng::MODAL_MODES] = float(d.modes);
		e[eng::MODAL_DECAY] = d.decay;
		e[eng::MODAL_DAMP] = d.damping;
		e[eng::MODAL_BRIGHT] = d.brightness;
		e[eng::MODAL_STRETCH] = d.stretch;
		e[eng::WT_POS] = m.wtPos[s];
	}
	k[pid::CHARACTER] = float(int(m.character));
}
inline int knobIndex(float v, int lo, int hi) {
	const int i = int(std::lround(v));
	return i < lo ? lo : (i > hi ? hi : i);
}
inline void menuFromKnobs(const float* k, MenuSettings& m) {
	for (int s = 0; s < 2; s++) {
		const float* e = k + engParam(s, 0);
		m.source[s] = SourceKind(knobIndex(e[eng::KIND], 0, 6));
		m.vaWave[s] = VaWave(knobIndex(e[eng::VA_WAVE], 0, 3));
		m.vaPw[s] = e[eng::VA_PW];
		FmParams& f = m.fm[s];
		f.algo = uint8_t(knobIndex(e[eng::FM_ALGO], 0, kFmAlgoCount - 1));
		f.feedback = e[eng::FM_FB];
		for (int o = 0; o < 4; o++) {
			f.ratio[o] = uint8_t(knobIndex(e[eng::FM_RATIO + o], 0, kFmRatioCount - 1));
			f.level[o] = e[eng::FM_LEVEL + o];
			f.decay[o] = e[eng::FM_DECAY + o];
		}
		ModalParams& d = m.modal[s];
		d.material = uint8_t(knobIndex(e[eng::MODAL_MAT], 0, kModalMaterials - 1));
		d.modes = uint8_t(knobIndex(e[eng::MODAL_MODES], 8, 32));
		d.decay = e[eng::MODAL_DECAY];
		d.damping = e[eng::MODAL_DAMP];
		d.brightness = e[eng::MODAL_BRIGHT];
		d.stretch = e[eng::MODAL_STRETCH];
		m.wtPos[s] = e[eng::WT_POS];
	}
	m.character = Character(knobIndex(k[pid::CHARACTER], 0, 2));
}
// Every parameter's default: the panel table, the engine settings of a fresh MenuSettings,
// macros at 0.
inline float paramDefault(int id) {
	static const struct Table {
		float v[pid::COUNT] = {};
		Table() {
			for (int i = 0; i < pid::ENG1; i++) v[i] = kParamDefaults[i];
			knobsFromMenu(MenuSettings(), v);
		}
	} t;
	return id >= 0 && id < pid::COUNT ? t.v[id] : 0.f;
}

// What each source's MACRO A / B moves, by engine ("" = nothing for this engine).
inline const char* engineMacroName(SourceKind kind, int macro) {
	switch (kind) {
		case SourceKind::Va: return macro ? "Wave" : "Pulse width";
		case SourceKind::Fm: return macro ? "Feedback" : "Modulator index";
		case SourceKind::Modal: return macro ? "Decay" : "Brightness";
		case SourceKind::Wavetable: return macro ? "" : "Position";
		default: return "";
	}
}
// The engine settings of slot s from its parameters, with MACRO A / B (bipolar, already summed
// with their CV and locks) added. A macro at 0 leaves the setting exactly as stored.
inline void engineFromKnobs(const float* k, int s, VoiceParams& vp) {
	const float* e = k + engParam(s, 0);
	auto add = [](float v, float macro, float span, float lo, float hi) {
		if (macro == 0.f) return v;
		v += macro * span;
		return v < lo ? lo : (v > hi ? hi : v);
	};
	const SourceKind kind = SourceKind(knobIndex(e[eng::KIND], 0, 6));
	const float A = e[eng::MACRO_A], B = e[eng::MACRO_B];
	vp.source[s] = kind;
	int wave = knobIndex(e[eng::VA_WAVE], 0, 3);
	if (kind == SourceKind::Va && B != 0.f) wave = knobIndex(float(wave) + B * 3.f, 0, 3);
	vp.vaWave[s] = VaWave(wave);
	vp.vaPw[s] = kind == SourceKind::Va ? add(e[eng::VA_PW], A, 0.45f, 0.05f, 0.95f) : e[eng::VA_PW];
	FmParams& f = vp.fm[s];
	f.algo = uint8_t(knobIndex(e[eng::FM_ALGO], 0, kFmAlgoCount - 1));
	f.feedback = kind == SourceKind::Fm ? add(e[eng::FM_FB], B, 1.f, 0.f, 1.f) : e[eng::FM_FB];
	const uint8_t carriers = kFmAlgos[f.algo].carriers;
	for (int o = 0; o < 4; o++) {
		f.ratio[o] = uint8_t(knobIndex(e[eng::FM_RATIO + o], 0, kFmRatioCount - 1));
		const bool modulator = !(carriers & (1 << o));
		f.level[o] = (kind == SourceKind::Fm && modulator) ? add(e[eng::FM_LEVEL + o], A, 1.f, 0.f, 1.f) : e[eng::FM_LEVEL + o];
		f.decay[o] = e[eng::FM_DECAY + o];
	}
	ModalParams& d = vp.modal[s];
	d.material = uint8_t(knobIndex(e[eng::MODAL_MAT], 0, kModalMaterials - 1));
	d.modes = uint8_t(knobIndex(e[eng::MODAL_MODES], 8, 32));
	d.decay = kind == SourceKind::Modal ? add(e[eng::MODAL_DECAY], B, 1.f, 0.f, 1.f) : e[eng::MODAL_DECAY];
	d.damping = e[eng::MODAL_DAMP];
	d.brightness = kind == SourceKind::Modal ? add(e[eng::MODAL_BRIGHT], A, 1.f, 0.f, 1.f) : e[eng::MODAL_BRIGHT];
	d.stretch = e[eng::MODAL_STRETCH];
	vp.wtPos[s] = kind == SourceKind::Wavetable ? add(e[eng::WT_POS], A, 1.f, 0.f, 1.f) : e[eng::WT_POS];
}

// k: every knob's value (locks already resolved), indexed by pid. corruptCv: the CORRUPT
// jacks in volts (0 when unpatched).
inline void seqParamsFromKnobs(const float* k, const float corruptCv[2], const MenuSettings& m, SeqParams& sp) {
	sp.tempoHz = kTempoMinHz * std::pow(kTempoRatio, k[pid::TEMPO]);
	for (int h = 0; h < 2; h++) {
		const float c = k[pid::CORRUPT1 + h] + corruptCv[h] / 10.f;
		sp.corrupt[h] = c < 0.f ? 0.f : (c > 1.f ? 1.f : c);
		sp.range[h] = cvRangeScale(k[pid::RANGE1 + h], m.fullCvRange);
	}
	sp.egTrigMix = k[pid::EG_MIX];
	sp.glideFraction = m.glideTime == 0 ? 0.25f : (m.glideTime == 2 ? 1.f : 0.5f);
	sp.unipolar = m.unipolar;
	sp.resetRecallsBuffer = m.resetRecallsBuffer;
}

inline void voiceParamsFromKnobs(const float* k, const MenuSettings& m, VoiceParams& vp) {
	// The engines come from their parameters (2.1); the wavetable bank pointer is the caller's
	// (the module loads the file).
	for (int s = 0; s < 2; s++) engineFromKnobs(k, s, vp);
	vp.vcoFreq = k[pid::VCO_FREQ];
	vp.vcoEg1Amt = k[pid::VCO_EG];
	vp.vcoSeqAmt = k[pid::VCO_SEQ];
	vp.modFreq = k[pid::MOD_FREQ];
	vp.modEg1Amt = k[pid::MOD_EG];
	vp.modSeqAmt = k[pid::MOD_SEQ];
	vp.modRange = m.modRange;
	vp.fmAmt = k[pid::FM];
	vp.fmTracks = m.fmTracks;
	vp.vcoLvl = k[pid::VCO_LVL];
	vp.modLvl = k[pid::MOD_LVL];
	vp.ringLvl = k[pid::RING_LVL];
	vp.noiseLvl = k[pid::NOISE_LVL];
	vp.noiseTone = k[pid::NOISE_TONE];
	vp.sat = m.sat;
	vp.fold = k[pid::FOLD];
	vp.foldEgAmt = k[pid::FOLD_EG];
	vp.foldSeqAmt = k[pid::FOLD_SEQ];
	vp.bias = k[pid::BIAS];
	vp.foldModel = m.foldModel;
	vp.cutoff = k[pid::CUTOFF];
	vp.cutoffEgAmt = k[pid::CUTOFF_EG];
	vp.cutoffSeqAmt = k[pid::CUTOFF_SEQ];
	vp.resonance = k[pid::RES];
	vp.filterMode = k[pid::FILTER_MODE];
	vp.filterHp = m.filterHp;
	// The ORDER switch reads left to right: VCW > VCF, Parallel, VCF > VCW.
	static const Order kOrder[3] = {Order::FoldThenFilter, Order::Parallel, Order::FilterThenFold};
	const int o = int(std::lround(k[pid::ORDER]));
	vp.order = kOrder[o < 0 ? 0 : (o > 2 ? 2 : o)];
	vp.blend = k[pid::BLEND];
	vp.blendEqualPower = m.blendEqualPower;
	vp.volume = k[pid::VOLUME];
	vp.uMix1Lvl = k[pid::UMIX_LVL];
	vp.eg1Decay = k[pid::EG1_DECAY];
	vp.eg2Decay = k[pid::EG2_DECAY];
	vp.character = Character(knobIndex(k[pid::CHARACTER], 0, 2));
	vp.seed = m.unitSeed;
	vp.oversample = m.oversample;
	vp.limiter = m.limiter;
}

} // namespace minotaur
