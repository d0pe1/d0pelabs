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
	COUNT
};
} // namespace pid

// The sound knobs a step can lock (VCO_FREQ .. EG_MIX), and each one's range: a lock value
// 0..65535 spans it.
constexpr int kLockableParams = pid::EG_MIX + 1;
inline void paramRange(int id, float& lo, float& hi) {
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
	int8_t owner[kLockableParams];
	float value[kLockableParams] = {};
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
				if (p >= kLockableParams) continue;
				owner[p] = int8_t(h);
				value[p] = lockToValue(p, st.lockVal[k]);
			}
		}
	}
	float get(int id, float knob) const { return (id < kLockableParams && owner[id] >= 0) ? value[id] : knob; }
};

constexpr float kTempoMinHz = 0.5f, kTempoRatio = 80.f; // 0.5 .. 40 steps/s
constexpr float kTempoDefault = 0.6327f;                // 8 steps/s = 120 BPM in 16ths

// Every knob's default, as src/Minotaur.cpp configures it.
constexpr float kParamDefaults[pid::COUNT] = {
    0.5f, 0.f, 0.f, 0.5f, 0.f, 0.f, 0.f,     // VCO .. FM
    0.5f, 0.f, 0.f, 0.f, 0.5f,               // levels, noise tone
    0.f, 0.f, 0.f, 0.f,                      // fold
    1.f, 0.f, 0.f, 0.f, 0.f,                 // filter
    1.f, 0.5f, 0.8f, 0.5f, 0.3f, 0.4f, 0.5f, // order .. EG mix
    0.f, 0.f, 0.f, 0.f, 8.f, 8.f, 0.f, 0.f,  // corrupt .. write offset
    0.f, 0.f, 0.f, 0.f,                      // flip, shift
    kTempoDefault, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, // tempo .. trigger
    2.f, 0.f};                               // scale (Major), root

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
	vp.source[0] = m.source[0];
	vp.source[1] = m.source[1];
	for (int i = 0; i < 2; i++) {
		vp.vaWave[i] = m.vaWave[i];
		vp.vaPw[i] = m.vaPw[i];
		vp.fm[i] = m.fm[i];
		vp.modal[i] = m.modal[i];
		vp.wtPos[i] = m.wtPos[i]; // the bank pointer is the caller's (the module loads the file)
	}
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
	vp.character = m.character;
	vp.seed = m.unitSeed;
	vp.oversample = m.oversample;
	vp.limiter = m.limiter;
}

} // namespace minotaur
