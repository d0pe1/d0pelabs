// SUBMARINICON panel map: the Rack parameter IDs (append-only), their ranges,
// and the conversion between stored parameter values and Params. No Rack
// headers, so the preset tool and the tests use the same table as the module.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cmath>

#include <submarinicon/instrument.hpp>

namespace submarinicon {
namespace panel {

// Per-slot editor parameters, in this order inside each slot's block.
enum SlotField {
	FLD_ENGINE = 0, FLD_DEST, FLD_CHORD, FLD_ANSWER, FLD_ANSWER_ON, FLD_STRIKE, FLD_LIFT, FLD_INVERT,
	FLD_COPIES, FLD_DETUNE, FLD_WIDTH, FLD_SPREAD, FLD_POSITION, FLD_SCAN, FLD_TRANSPOSE, FLD_DECAY,
	SLOT_FIELDS
};

enum ParamId {
	// Groups A, B: 11 each
	A_FREQ, A_SUB1, A_SUB2, A_WAVE, A_ASSIGN_P, A_ASSIGN_S1, A_ASSIGN_S2, A_STEP1, A_STEP2, A_STEP3, A_STEP4,
	B_FREQ, B_SUB1, B_SUB2, B_WAVE, B_ASSIGN_P, B_ASSIGN_S1, B_ASSIGN_S2, B_STEP1, B_STEP2, B_STEP3, B_STEP4,
	// Six levels: A0 A1 A2 B0 B1 B2
	LEVEL_A0, LEVEL_A1, LEVEL_A2, LEVEL_B0, LEVEL_B1, LEVEL_B2,
	// Slot editors: 6 x SLOT_FIELDS
	SLOT_BASE,
	RATE1 = SLOT_BASE + kSlots * SLOT_FIELDS, RATE2, RATE3, RATE4,
	ROUTE_A1, ROUTE_A2, ROUTE_A3, ROUTE_A4, ROUTE_B1, ROUTE_B2, ROUTE_B3, ROUTE_B4,
	LOGIC_A, LOGIC_B, LENGTH_A, LENGTH_B,
	TEMPO, PLAY, RESET, NEXT, TRIGGER, RANGE, QUANTIZE, FINE,
	CUTOFF, RESONANCE, DRIVE, VOLUME, F_ATTACK, F_DECAY, F_DEPTH, EG_MODE, A_ATTACK, A_DECAY,
	STAB_CUTOFF, STAB_RES, STAB_ENV,
	TIME, FEEDBACK, CROSS, LOW_CUT, HIGH_CUT, DRY, RETURN, THROW, CUT, AUTO, MAIN, CLEAR,
	// 2.4: steps 5-16 of each lane (pages 2-4), the page shown, glide time
	A_STEP5, B_STEP5 = A_STEP5 + 12, PAGE_A = B_STEP5 + 12, PAGE_B, GLIDE,
	// 2.4: a second block of slot fields (6 x SLOT2_FIELDS), then LEARN
	SLOT2_BASE,
	LEARN = SLOT2_BASE + kSlots * 4,
	// PM and Modal parameters per slot (6 x SLOT3_FIELDS)
	SLOT3_BASE,
	// The answer chord's own inversion per slot
	SLOT4_BASE = SLOT3_BASE + kSlots * 7,
	NUM_PARAMS = SLOT4_BASE + kSlots
};

enum Slot3Field { FLD3_PM_RATIO = 0, FLD3_PM_INDEX, FLD3_PM_DECAY, FLD3_PM_FEEDBACK, FLD3_MATERIAL, FLD3_STRIKE_POS, FLD3_DAMPING, SLOT3_FIELDS };

enum Slot2Field { FLD2_CHANGE = 0, FLD2_LEAD_GLIDE, FLD2_STRUM, FLD2_STRUM_DIR, SLOT2_FIELDS };
static_assert(SLOT2_FIELDS == 4, "LEARN follows the second slot block");

inline int slotParam(int slot, int field) { return SLOT_BASE + slot * SLOT_FIELDS + field; }
inline int slot2Param(int slot, int field) { return SLOT2_BASE + slot * SLOT2_FIELDS + field; }
inline int slot3Param(int slot, int field) { return SLOT3_BASE + slot * SLOT3_FIELDS + field; }
inline int answerInvertParam(int slot) { return SLOT4_BASE + slot; }
// Step i (0..15) of lane / group g.
inline int stepParam(int g, int i) {
	return i < 4 ? A_STEP1 + g * (B_FREQ - A_FREQ) + i : A_STEP5 + g * 12 + (i - 4);
}

// Knob value <-> quantity.
inline double slotDecaySeconds(float k) { return 0.02 * std::pow(200.0, double(std::clamp(k, 0.f, 1.f))); }
inline float slotDecayKnob(double s) { return float(std::log(std::clamp(s, 0.02, 4.0) / 0.02) / std::log(200.0)); }
inline double stabCutHz(float k) { return 50.0 * std::pow(100.0, double(std::clamp(k, 0.f, 1.f))); }
inline float stabCutKnob(double hz) { return float(std::log(std::clamp(hz, 50.0, 5000.0) / 50.0) / std::log(100.0)); }
inline int copiesFor(float v) {
	static const int c[4] = {1, 3, 5, 7};
	return c[std::clamp(int(std::lround(v)), 0, 3)];
}
inline float copiesValue(int c) { return float(std::clamp((validCopies(c) - 1) / 2, 0, 3)); }

// Stored parameter values -> Params. `v` holds NUM_PARAMS values; `base`
// carries the settings that live in the module's JSON (menu options).
inline void toParams(const float* v, Params& p) {
	for (int g = 0; g < kGroups; ++g) {
		const int o = g * (B_FREQ - A_FREQ);
		GroupParams& gp = p.group[g];
		gp.freq = v[A_FREQ + o];
		gp.sub[0] = v[A_SUB1 + o];
		gp.sub[1] = v[A_SUB2 + o];
		gp.wave = Wave(std::clamp(int(std::lround(v[A_WAVE + o])), 0, 2));
		gp.assignParent = v[A_ASSIGN_P + o] > 0.5f;
		gp.assignSub[0] = v[A_ASSIGN_S1 + o] > 0.5f;
		gp.assignSub[1] = v[A_ASSIGN_S2 + o] > 0.5f;
		for (int i = 0; i < kMaxSteps; ++i) gp.steps[i] = v[stepParam(g, i)];
	}
	for (int s = 0; s < kSlots; ++s) {
		SlotParams& sp = p.slot[s];
		auto f = [&](int field) { return v[slotParam(s, field)]; };
		auto i = [&](int field) { return int(std::lround(f(field))); };
		sp.level = v[LEVEL_A0 + s];
		sp.engine = Engine(std::clamp(i(FLD_ENGINE), 0, kEngines - 1));
		sp.dest = Dest(std::clamp(i(FLD_DEST), 0, 2));
		sp.shape = std::clamp(i(FLD_CHORD), 0, kShapes - 1);
		sp.answerShape = std::clamp(i(FLD_ANSWER), -1, kShapes - 1);
		sp.answerRhythm = std::clamp(i(FLD_ANSWER_ON), 0, 3);
		sp.strike = StrikeSrc(std::clamp(i(FLD_STRIKE), 0, kStrikeSrcs - 1));
		sp.lift = std::clamp(i(FLD_LIFT), 0, 3);
		sp.invert = std::clamp(i(FLD_INVERT), -3, 3);
		sp.copies = copiesFor(f(FLD_COPIES));
		sp.detuneCents = std::clamp(f(FLD_DETUNE), 0.f, 50.f);
		sp.width = std::clamp(f(FLD_WIDTH), 0.f, 1.f);
		sp.spread = std::clamp(f(FLD_SPREAD), -1.f, 1.f);
		sp.position = std::clamp(f(FLD_POSITION), 0.f, 1.f);
		sp.scan = std::clamp(f(FLD_SCAN), -1.f, 1.f);
		sp.transpose = float(std::clamp(i(FLD_TRANSPOSE), -36, 36));
		sp.decay = float(slotDecaySeconds(f(FLD_DECAY)));
		sp.change = Change(std::clamp(int(std::lround(v[slot2Param(s, FLD2_CHANGE)])), 0, 1));
		sp.leadGlide = std::clamp(v[slot2Param(s, FLD2_LEAD_GLIDE)], 0.f, 0.25f);
		sp.strumMs = std::clamp(v[slot2Param(s, FLD2_STRUM)], 0.f, 32.f);
		sp.strumDir = StrumDir(std::clamp(int(std::lround(v[slot2Param(s, FLD2_STRUM_DIR)])), 0, 2));
		sp.pmRatio = std::clamp(v[slot3Param(s, FLD3_PM_RATIO)], 0.f, 1.f);
		sp.pmIndex = std::clamp(v[slot3Param(s, FLD3_PM_INDEX)], 0.f, 8.f);
		sp.pmIndexDecay = std::clamp(v[slot3Param(s, FLD3_PM_DECAY)], 0.005f, 2.f);
		sp.pmFeedback = std::clamp(v[slot3Param(s, FLD3_PM_FEEDBACK)], 0.f, 0.8f);
		sp.modalMaterial = std::clamp(v[slot3Param(s, FLD3_MATERIAL)], 0.f, 1.f);
		sp.modalStrike = std::clamp(v[slot3Param(s, FLD3_STRIKE_POS)], 0.f, 1.f);
		sp.modalDamping = std::clamp(v[slot3Param(s, FLD3_DAMPING)], 0.f, 1.f);
		sp.answerInvert = std::clamp(int(std::lround(v[answerInvertParam(s)])), -3, 3);
	}
	p.glideSeconds = std::clamp(v[GLIDE], 0.f, 2.f);
	for (int j = 0; j < kRhythms; ++j) p.rhythm[j] = v[RATE1 + j];
	for (int l = 0; l < kLanes; ++l) {
		unsigned r = 0;
		for (int j = 0; j < kRhythms; ++j)
			if (v[ROUTE_A1 + l * 4 + j] > 0.5f) r |= 1u << j;
		p.routes[l] = r;
		p.logic[l] = Logic(std::clamp(int(std::lround(v[LOGIC_A + l])), 0, 3));
		p.length[l] = std::clamp(int(std::lround(v[LENGTH_A + l])), 1, kMaxSteps);  // 1..16 since 2.4
	}
	p.bpm = std::clamp(v[TEMPO], 20.f, 300.f);
	p.range = std::clamp(int(std::lround(v[RANGE])), 0, 2);
	p.grid = Grid(std::clamp(int(std::lround(v[QUANTIZE])), 0, kGrids - 1));
	p.fineCents = std::clamp(v[FINE], -50.f, 50.f);
	p.cutoff = v[CUTOFF];
	p.resonance = v[RESONANCE];
	p.drive = std::clamp(v[DRIVE], 0.25f, 4.f);
	p.volume = v[VOLUME];
	p.vcfAttack = v[F_ATTACK];
	p.vcfDecay = v[F_DECAY];
	p.vcfDepth = std::clamp(v[F_DEPTH], -1.f, 1.f);
	p.egMode = EgMode(std::clamp(int(std::lround(v[EG_MODE])), 0, 2));
	p.vcaAttack = v[A_ATTACK];
	p.vcaDecay = v[A_DECAY];
	p.stabCutoffHz = float(stabCutHz(v[STAB_CUTOFF]));
	p.stabRes = v[STAB_RES];
	p.stabEnvOct = std::clamp(v[STAB_ENV], 0.f, 5.f);
	p.delaySixteenths = std::clamp(int(std::lround(v[TIME])), 1, 8);
	p.feedback = std::clamp(v[FEEDBACK], 0.f, 0.88f);
	p.cross = std::clamp(v[CROSS], 0.f, 1.f);
	p.hpHz = std::clamp(v[LOW_CUT], 80.f, 600.f);
	p.lpHz = std::clamp(v[HIGH_CUT], 800.f, 12000.f);
	p.dry = v[DRY];
	p.ret = v[RETURN];
	p.autoRhythm = std::clamp(int(std::lround(v[AUTO])), 0, 4) - 1;
	p.main = v[MAIN];
}

// Params -> stored values (scenes and presets). Fields without a panel
// control (menu settings) are left to the caller.
inline void fromParams(const Params& p, float* v) {
	for (int g = 0; g < kGroups; ++g) {
		const int o = g * (B_FREQ - A_FREQ);
		const GroupParams& gp = p.group[g];
		v[A_FREQ + o] = gp.freq;
		v[A_SUB1 + o] = gp.sub[0];
		v[A_SUB2 + o] = gp.sub[1];
		v[A_WAVE + o] = float(int(gp.wave));
		v[A_ASSIGN_P + o] = gp.assignParent ? 1.f : 0.f;
		v[A_ASSIGN_S1 + o] = gp.assignSub[0] ? 1.f : 0.f;
		v[A_ASSIGN_S2 + o] = gp.assignSub[1] ? 1.f : 0.f;
		for (int i = 0; i < kMaxSteps; ++i) v[stepParam(g, i)] = gp.steps[i];
		v[PAGE_A + g] = 0.f;
	}
	v[GLIDE] = p.glideSeconds;
	v[LEARN] = 0.f;
	for (int s = 0; s < kSlots; ++s) {
		const SlotParams& sp = p.slot[s];
		auto set = [&](int field, float x) { v[slotParam(s, field)] = x; };
		v[LEVEL_A0 + s] = sp.level;
		set(FLD_ENGINE, float(int(sp.engine)));
		set(FLD_DEST, float(int(sp.dest)));
		set(FLD_CHORD, float(sp.shape));
		set(FLD_ANSWER, float(sp.answerShape));
		set(FLD_ANSWER_ON, float(sp.answerRhythm));
		set(FLD_STRIKE, float(int(sp.strike)));
		set(FLD_LIFT, float(sp.lift));
		set(FLD_INVERT, float(sp.invert));
		set(FLD_COPIES, copiesValue(sp.copies));
		set(FLD_DETUNE, sp.detuneCents);
		set(FLD_WIDTH, sp.width);
		set(FLD_SPREAD, sp.spread);
		set(FLD_POSITION, sp.position);
		set(FLD_SCAN, sp.scan);
		set(FLD_TRANSPOSE, std::round(sp.transpose));
		set(FLD_DECAY, slotDecayKnob(sp.decay));
		v[slot2Param(s, FLD2_CHANGE)] = float(int(sp.change));
		v[slot2Param(s, FLD2_LEAD_GLIDE)] = sp.leadGlide;
		v[slot2Param(s, FLD2_STRUM)] = sp.strumMs;
		v[slot2Param(s, FLD2_STRUM_DIR)] = float(int(sp.strumDir));
		v[slot3Param(s, FLD3_PM_RATIO)] = sp.pmRatio;
		v[slot3Param(s, FLD3_PM_INDEX)] = sp.pmIndex;
		v[slot3Param(s, FLD3_PM_DECAY)] = sp.pmIndexDecay;
		v[slot3Param(s, FLD3_PM_FEEDBACK)] = sp.pmFeedback;
		v[slot3Param(s, FLD3_MATERIAL)] = sp.modalMaterial;
		v[slot3Param(s, FLD3_STRIKE_POS)] = sp.modalStrike;
		v[slot3Param(s, FLD3_DAMPING)] = sp.modalDamping;
		v[answerInvertParam(s)] = float(sp.answerInvert);
	}
	for (int j = 0; j < kRhythms; ++j) v[RATE1 + j] = p.rhythm[j];
	for (int l = 0; l < kLanes; ++l) {
		for (int j = 0; j < kRhythms; ++j) v[ROUTE_A1 + l * 4 + j] = ((p.routes[l] >> j) & 1u) ? 1.f : 0.f;
		v[LOGIC_A + l] = float(int(p.logic[l]));
		v[LENGTH_A + l] = float(p.length[l]);
	}
	v[TEMPO] = p.bpm;
	v[PLAY] = v[RESET] = v[NEXT] = v[TRIGGER] = v[THROW] = v[CUT] = v[CLEAR] = 0.f;
	v[RANGE] = float(p.range);
	v[QUANTIZE] = float(int(p.grid));
	v[FINE] = p.fineCents;
	v[CUTOFF] = p.cutoff;
	v[RESONANCE] = p.resonance;
	v[DRIVE] = p.drive;
	v[VOLUME] = p.volume;
	v[F_ATTACK] = p.vcfAttack;
	v[F_DECAY] = p.vcfDecay;
	v[F_DEPTH] = p.vcfDepth;
	v[EG_MODE] = float(int(p.egMode));
	v[A_ATTACK] = p.vcaAttack;
	v[A_DECAY] = p.vcaDecay;
	v[STAB_CUTOFF] = stabCutKnob(p.stabCutoffHz);
	v[STAB_RES] = p.stabRes;
	v[STAB_ENV] = p.stabEnvOct;
	v[TIME] = float(p.delaySixteenths);
	v[FEEDBACK] = p.feedback;
	v[CROSS] = p.cross;
	v[LOW_CUT] = p.hpHz;
	v[HIGH_CUT] = p.lpHz;
	v[DRY] = p.dry;
	v[RETURN] = p.ret;
	v[AUTO] = float(p.autoRhythm + 1);
	v[MAIN] = p.main;
}

}  // namespace panel
}  // namespace submarinicon
