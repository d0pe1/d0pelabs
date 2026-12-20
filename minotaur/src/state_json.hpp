// MINOTAUR patch state <-> JSON (schema "minotaur.patch", version 1). Spec §13.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Only jansson, no Rack: tests/test_state.cpp runs it headless. Everything that decides the
// future is saved: steps, heads, modes, RNG states (exact replay), the BUFFER, and the
// right-click settings. Unknown top-level keys are kept and written back (forward
// compatibility); missing keys keep their defaults (older patches load).
#pragma once
#include <minotaur/instrument.hpp>

#include <jansson.h>

#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace minotaur {

// Right-click settings of the module (the knobs are Rack params and saved by Rack).
struct MenuSettings {
	SourceKind source[2] = {SourceKind::Internal, SourceKind::Internal};
	Character character = Character::Clean;
	uint32_t unitSeed = 1;
	int oversample = 2;
	SatModel sat = SatModel::Soft;
	FoldModel foldModel = FoldModel::Smooth;
	bool fmTracks = true, filterHp = false, blendEqualPower = false, limiter = true;
	ModRange modRange = ModRange::Audio;
	bool fullCvRange = false; // CV RANGE knob reaches ±5 V instead of ±2 V
	uint8_t glideTime = 1;    // glide over 1/4, 1/2 or a whole step
	uint8_t recallAt = 0;     // snapshot recall: now, next step, next bar (a RecallAt)
	VaWave vaWave[2] = {VaWave::Saw, VaWave::Pulse}; // the wave of a VA source slot
	float vaPw[2] = {0.5f, 0.5f};                   // its pulse width
	FmParams fm[2];                                 // an FM source slot's operators
	ModalParams modal[2];                           // a modal source slot's resonators
	float wtPos[2] = {0.f, 0.f};                    // a wavetable slot's frame position
	std::string wtPath[2];                          // its WAV file; empty = the built-in table
	bool unipolar = false, resetRecallsBuffer = false;
};

constexpr const char* kSchema = "minotaur.patch";
constexpr int kSchemaVersion = 1;

namespace detail {
inline json_t* u64(uint64_t v) {
	char b[24];
	std::snprintf(b, sizeof b, "%016" PRIx64, v);
	return json_string(b);
}
inline bool getU64(json_t* o, const char* k, uint64_t& v) {
	json_t* j = json_object_get(o, k);
	if (!json_is_string(j)) return false;
	v = std::strtoull(json_string_value(j), nullptr, 16);
	return true;
}
template <class T>
inline void getInt(json_t* o, const char* k, T& v, long lo, long hi) {
	json_t* j = json_object_get(o, k);
	if (!json_is_integer(j)) return;
	long x = long(json_integer_value(j));
	if (x >= lo && x <= hi) v = T(x);
}
inline void getBool(json_t* o, const char* k, bool& v) {
	json_t* j = json_object_get(o, k);
	if (json_is_boolean(j)) v = json_is_true(j);
}
template <class T>
inline void getIntAt(json_t* a, int i, T& v, long lo, long hi) {
	json_t* j = json_array_get(a, size_t(i));
	if (!json_is_integer(j)) return;
	long x = long(json_integer_value(j));
	if (x >= lo && x <= hi) v = T(x);
}

inline json_t* bankToJson(const Bank& b) {
	json_t* o = json_object();
	char gates[kBankSteps + 1];
	json_t* cvs = json_array();
	for (int i = 0; i < kBankSteps; i++) {
		gates[i] = b.steps[i].gate ? '1' : '0';
		json_array_append_new(cvs, json_real(b.steps[i].cv));
	}
	gates[kBankSteps] = 0;
	json_object_set_new(o, "gates", json_string(gates));
	json_object_set_new(o, "cv", cvs);
	json_object_set_new(o, "length", json_integer(b.length));
	// [EXT] step extras: probability %, ratchets (digits 1-4), glide bits.
	json_t* prob = json_array();
	char rat[kBankSteps + 1], gl[kBankSteps + 1];
	for (int i = 0; i < kBankSteps; i++) {
		json_array_append_new(prob, json_integer(b.steps[i].prob));
		rat[i] = char('0' + (b.steps[i].ratchet < 1 ? 1 : (b.steps[i].ratchet > kMaxRatchet ? kMaxRatchet : b.steps[i].ratchet)));
		gl[i] = b.steps[i].glide ? '1' : '0';
	}
	rat[kBankSteps] = gl[kBankSteps] = 0;
	json_object_set_new(o, "prob", prob);
	json_object_set_new(o, "ratchet", json_string(rat));
	json_object_set_new(o, "glide", json_string(gl));
	// Conditions, and locks as [param, value, param, value, ...] per step.
	json_t* cond = json_array();
	json_t* locks = json_array();
	for (int i = 0; i < kBankSteps; i++) {
		json_array_append_new(cond, json_integer(b.steps[i].cond));
		json_t* l = json_array();
		for (int k = 0; k < kLocks; k++)
			if (b.steps[i].lockParam[k] != kNoLock) {
				json_array_append_new(l, json_integer(b.steps[i].lockParam[k]));
				json_array_append_new(l, json_integer(b.steps[i].lockVal[k]));
			}
		json_array_append_new(locks, l);
	}
	json_object_set_new(o, "cond", cond);
	json_object_set_new(o, "locks", locks);
	return o;
}
inline void bankFromJson(json_t* o, Bank& b) {
	if (!json_is_object(o)) return;
	if (json_t* g = json_object_get(o, "gates"); json_is_string(g)) {
		const char* s = json_string_value(g);
		for (int i = 0; i < kBankSteps && s[i]; i++) b.steps[i].gate = s[i] == '1';
	}
	if (json_t* c = json_object_get(o, "cv"); json_is_array(c)) {
		for (int i = 0; i < kBankSteps && i < int(json_array_size(c)); i++) {
			json_t* v = json_array_get(c, i);
			if (!json_is_number(v)) continue;
			double x = json_number_value(v);
			// Stored voltages are [-5, +5] by invariant; a damaged file can't break that.
			if (x == x) b.steps[i].cv = float(x < -5.0 ? -5.0 : (x > 5.0 ? 5.0 : x));
		}
	}
	getInt(o, "length", b.length, 1, kBankSteps);
	if (json_t* p = json_object_get(o, "prob"); json_is_array(p))
		for (int i = 0; i < kBankSteps && i < int(json_array_size(p)); i++) getIntAt(p, i, b.steps[i].prob, 0, 100);
	if (json_t* r = json_object_get(o, "ratchet"); json_is_string(r)) {
		const char* s = json_string_value(r);
		for (int i = 0; i < kBankSteps && s[i]; i++)
			if (s[i] >= '1' && s[i] <= char('0' + kMaxRatchet)) b.steps[i].ratchet = uint8_t(s[i] - '0');
	}
	if (json_t* g = json_object_get(o, "glide"); json_is_string(g)) {
		const char* s = json_string_value(g);
		for (int i = 0; i < kBankSteps && s[i]; i++) b.steps[i].glide = s[i] == '1';
	}
	if (json_t* c = json_object_get(o, "cond"); json_is_array(c))
		for (int i = 0; i < kBankSteps && i < int(json_array_size(c)); i++) getIntAt(c, i, b.steps[i].cond, 0, kCondCount - 1);
	if (json_t* L = json_object_get(o, "locks"); json_is_array(L))
		for (int i = 0; i < kBankSteps && i < int(json_array_size(L)); i++) {
			json_t* l = json_array_get(L, size_t(i));
			if (!json_is_array(l)) continue;
			Step& st = b.steps[i];
			for (int k = 0; k < kLocks; k++) st.lockParam[k] = kNoLock;
			int k = 0;
			for (size_t j = 0; j + 1 < json_array_size(l) && k < kLocks; j += 2) {
				uint8_t p = kNoLock;
				uint16_t v = 0;
				getIntAt(l, int(j), p, 0, 254);
				getIntAt(l, int(j + 1), v, 0, 65535);
				if (p == kNoLock) continue;
				st.lockParam[k] = p;
				st.lockVal[k] = v;
				k++;
			}
		}
}
inline json_t* slotToJson(const BufferSlot& b) {
	json_t* j = json_object();
	json_t* bb = json_array();
	for (const Bank& k : b.banks) json_array_append_new(bb, bankToJson(k));
	json_object_set_new(j, "banks", bb);
	json_t* wo = json_array();
	for (uint8_t w : b.writeOffset) json_array_append_new(wo, json_integer(w));
	json_object_set_new(j, "writeOffset", wo);
	json_t* br = json_array();
	for (int8_t r : b.rotation) json_array_append_new(br, json_integer(r));
	json_object_set_new(j, "rotation", br);
	json_object_set_new(j, "chainOffset", json_integer(b.chainOffset));
	json_object_set_new(j, "scale", json_integer(b.scale));
	json_object_set_new(j, "mode", json_integer(int(b.mode)));
	return j;
}
// A slot is valid only if the file has one for it.
inline void slotFromJson(json_t* j, BufferSlot& b) {
	b.valid = false;
	if (!json_is_object(j)) return;
	b.valid = true;
	if (json_t* bb = json_object_get(j, "banks"); json_is_array(bb))
		for (int i = 0; i < 2 && i < int(json_array_size(bb)); i++) bankFromJson(json_array_get(bb, i), b.banks[i]);
	if (json_t* wo = json_object_get(j, "writeOffset"); json_is_array(wo))
		for (int i = 0; i < 2 && i < int(json_array_size(wo)); i++)
			if (json_is_integer(json_array_get(wo, i))) b.writeOffset[i] = uint8_t(json_integer_value(json_array_get(wo, i)) & 31);
	if (json_t* br = json_object_get(j, "rotation"); json_is_array(br))
		for (int i = 0; i < 3 && i < int(json_array_size(br)); i++)
			if (json_is_integer(json_array_get(br, i))) b.rotation[i] = int8_t(json_integer_value(json_array_get(br, i)) % 32);
	getInt(j, "chainOffset", b.chainOffset, 0, 31);
	getInt(j, "scale", b.scale, 0, kScaleCount - 1);
	getInt(j, "mode", b.mode, 0, 3);
}
inline json_t* rngToJson(const Pcg32& r) {
	json_t* o = json_object();
	json_object_set_new(o, "state", u64(r.state));
	json_object_set_new(o, "inc", u64(r.inc));
	return o;
}
inline void rngFromJson(json_t* o, Pcg32& r) {
	if (!json_is_object(o)) return;
	uint64_t s, i;
	if (getU64(o, "state", s) && getU64(o, "inc", i) && (i & 1u)) {
		r.state = s;
		r.inc = i;
	}
}
} // namespace detail

inline json_t* seqToJson(const SeqState& s) {
	using namespace detail;
	json_t* o = json_object();
	json_object_set_new(o, "mode", json_integer(int(s.mode)));
	json_t* banks = json_array();
	for (const Bank& b : s.banks) json_array_append_new(banks, bankToJson(b));
	json_object_set_new(o, "banks", banks);
	json_t* heads = json_array();
	for (const Head& h : s.heads) {
		json_t* j = json_object();
		json_object_set_new(j, "pos", json_integer(h.pos));
		json_object_set_new(j, "armed", json_boolean(h.armed));
		json_object_set_new(j, "writeOffset", json_integer(h.writeOffset));
		json_object_set_new(j, "loop", json_integer(h.loop));
		json_array_append_new(heads, j);
	}
	json_object_set_new(o, "heads", heads);
	json_object_set_new(o, "scale", json_integer(s.scale));
	json_object_set_new(o, "rootMidi", json_integer(s.rootMidi));
	json_object_set_new(o, "chainOffset", json_integer(s.chainOffset));
	json_t* rot = json_array();
	for (int8_t r : s.rotation) json_array_append_new(rot, json_integer(r));
	json_object_set_new(o, "rotation", rot);
	json_object_set_new(o, "running", json_boolean(s.running));
	json_object_set_new(o, "flipMode", json_integer(int(s.flipMode)));
	json_t* rng = json_object();
	json_object_set_new(rng, "algorithm", json_string(kRngAlgorithm));
	json_object_set_new(rng, "seed", u64(s.baseSeed));
	json_object_set_new(rng, "cvA", rngToJson(s.cvRng[0]));
	json_object_set_new(rng, "cvB", rngToJson(s.cvRng[1]));
	json_object_set_new(rng, "gateA", rngToJson(s.gateRng[0]));
	json_object_set_new(rng, "gateB", rngToJson(s.gateRng[1]));
	json_object_set_new(rng, "probA", rngToJson(s.probRng[0]));
	json_object_set_new(rng, "probB", rngToJson(s.probRng[1]));
	json_object_set_new(o, "rng", rng);
	json_object_set_new(o, "frozen", json_boolean(s.frozen));
	json_object_set_new(o, "pendingSnap", json_integer(s.pendingSnap));
	json_object_set_new(o, "pendingAt", json_integer(int(s.pendingAt)));
	json_t* ticks = json_array();
	for (uint64_t t : s.ticks) json_array_append_new(ticks, u64(t));
	json_object_set_new(o, "ticks", ticks);
	if (s.buffer.valid) json_object_set_new(o, "buffer", slotToJson(s.buffer));
	json_t* snaps = json_array();
	for (const BufferSlot& b : s.snaps) json_array_append_new(snaps, b.valid ? slotToJson(b) : json_null());
	json_object_set_new(o, "snapshots", snaps);
	return o;
}

// Loads what is there and valid. Returns false, with a warning, when the RNG algorithm is
// unknown: the steps still load, but the future is reseeded instead of silently different.
inline bool seqFromJson(json_t* o, SeqState& s, std::string* warning = nullptr) {
	using namespace detail;
	if (!json_is_object(o)) return false;
	getInt(o, "mode", s.mode, 0, 3);
	if (json_t* banks = json_object_get(o, "banks"); json_is_array(banks))
		for (int i = 0; i < 2 && i < int(json_array_size(banks)); i++) bankFromJson(json_array_get(banks, i), s.banks[i]);
	if (json_t* heads = json_object_get(o, "heads"); json_is_array(heads))
		for (int i = 0; i < 2 && i < int(json_array_size(heads)); i++) {
			json_t* h = json_array_get(heads, i);
			if (!json_is_object(h)) continue;
			getInt(h, "pos", s.heads[i].pos, 0, 31);
			getBool(h, "armed", s.heads[i].armed);
			getInt(h, "writeOffset", s.heads[i].writeOffset, 0, 31);
			getInt(h, "loop", s.heads[i].loop, 0, 0x7fffffffL);
		}
	getInt(o, "scale", s.scale, 0, kScaleCount - 1);
	getInt(o, "rootMidi", s.rootMidi, 0, 127);
	getInt(o, "chainOffset", s.chainOffset, 0, 31);
	if (json_t* rot = json_object_get(o, "rotation"); json_is_array(rot))
		for (int i = 0; i < 3 && i < int(json_array_size(rot)); i++)
			if (json_is_integer(json_array_get(rot, i))) s.rotation[i] = int8_t(json_integer_value(json_array_get(rot, i)) % 32);
	getBool(o, "running", s.running);
	getInt(o, "flipMode", s.flipMode, 0, 1);
	bool ok = true;
	if (json_t* rng = json_object_get(o, "rng"); json_is_object(rng)) {
		json_t* alg = json_object_get(rng, "algorithm");
		if (json_is_string(alg) && std::strcmp(json_string_value(alg), kRngAlgorithm) != 0) {
			ok = false;
			if (warning) *warning = std::string("unknown random algorithm '") + json_string_value(alg) + "', reseeded";
		} else {
			getU64(rng, "seed", s.baseSeed);
			rngFromJson(json_object_get(rng, "cvA"), s.cvRng[0]);
			rngFromJson(json_object_get(rng, "cvB"), s.cvRng[1]);
			rngFromJson(json_object_get(rng, "gateA"), s.gateRng[0]);
			rngFromJson(json_object_get(rng, "gateB"), s.gateRng[1]);
			// Patches from before step probability: derive the streams from the file's seed,
			// so the same file always plays the same future.
			if (!json_object_get(rng, "probA")) s.probRng[0].seedStream(s.baseSeed, "trigger_probability_A");
			if (!json_object_get(rng, "probB")) s.probRng[1].seedStream(s.baseSeed, "trigger_probability_B");
			rngFromJson(json_object_get(rng, "probA"), s.probRng[0]);
			rngFromJson(json_object_get(rng, "probB"), s.probRng[1]);
		}
	}
	getBool(o, "frozen", s.frozen);
	getInt(o, "pendingSnap", s.pendingSnap, -1, kSnapshots - 1);
	getInt(o, "pendingAt", s.pendingAt, 0, 2);
	if (json_t* t = json_object_get(o, "ticks"); json_is_array(t))
		for (int i = 0; i < 2 && i < int(json_array_size(t)); i++)
			if (json_is_string(json_array_get(t, i))) s.ticks[i] = std::strtoull(json_string_value(json_array_get(t, i)), nullptr, 16);
	slotFromJson(json_object_get(o, "buffer"), s.buffer);
	json_t* snaps = json_object_get(o, "snapshots");
	for (int i = 0; i < kSnapshots; i++) slotFromJson(json_is_array(snaps) ? json_array_get(snaps, size_t(i)) : nullptr, s.snaps[i]);
	return ok;
}

inline json_t* menuToJson(const MenuSettings& m) {
	json_t* o = json_object();
	json_t* src = json_array();
	for (SourceKind k : m.source) json_array_append_new(src, json_integer(int(k)));
	json_object_set_new(o, "sources", src);
	json_object_set_new(o, "character", json_integer(int(m.character)));
	json_object_set_new(o, "unitSeed", json_integer(m.unitSeed));
	json_object_set_new(o, "oversample", json_integer(m.oversample));
	json_object_set_new(o, "mixerCurve", json_integer(int(m.sat)));
	json_object_set_new(o, "foldModel", json_integer(int(m.foldModel)));
	json_object_set_new(o, "fmTracks", json_boolean(m.fmTracks));
	json_object_set_new(o, "modRange", json_integer(int(m.modRange)));
	json_object_set_new(o, "fullCvRange", json_boolean(m.fullCvRange));
	json_object_set_new(o, "glideTime", json_integer(m.glideTime));
	json_object_set_new(o, "recallAt", json_integer(m.recallAt));
	json_object_set_new(o, "vaWave", json_pack("[i,i]", int(m.vaWave[0]), int(m.vaWave[1])));
	json_object_set_new(o, "vaPw", json_pack("[f,f]", double(m.vaPw[0]), double(m.vaPw[1])));
	json_t* fm = json_array();
	for (const FmParams& f : m.fm) {
		json_t* j = json_object();
		json_object_set_new(j, "algo", json_integer(f.algo));
		json_t *r = json_array(), *l = json_array(), *d = json_array();
		for (int i = 0; i < 4; i++) {
			json_array_append_new(r, json_integer(f.ratio[i]));
			json_array_append_new(l, json_real(f.level[i]));
			json_array_append_new(d, json_real(f.decay[i]));
		}
		json_object_set_new(j, "ratio", r);
		json_object_set_new(j, "level", l);
		json_object_set_new(j, "decay", d);
		json_object_set_new(j, "feedback", json_real(f.feedback));
		json_array_append_new(fm, j);
	}
	json_object_set_new(o, "fm", fm);
	json_t* md = json_array();
	for (const ModalParams& p : m.modal)
		json_array_append_new(md, json_pack("{s:i,s:i,s:f,s:f,s:f,s:f}", "material", int(p.material), "modes", int(p.modes), "decay",
		                                    double(p.decay), "damping", double(p.damping), "brightness", double(p.brightness), "stretch",
		                                    double(p.stretch)));
	json_object_set_new(o, "modal", md);
	json_t* wt = json_array();
	for (int i = 0; i < 2; i++) json_array_append_new(wt, json_pack("{s:f,s:s}", "pos", double(m.wtPos[i]), "path", m.wtPath[i].c_str()));
	json_object_set_new(o, "wavetable", wt);
	json_object_set_new(o, "filterHp", json_boolean(m.filterHp));
	json_object_set_new(o, "blendEqualPower", json_boolean(m.blendEqualPower));
	json_object_set_new(o, "limiter", json_boolean(m.limiter));
	json_object_set_new(o, "unipolar", json_boolean(m.unipolar));
	json_object_set_new(o, "resetRecallsBuffer", json_boolean(m.resetRecallsBuffer));
	return o;
}
inline void menuFromJson(json_t* o, MenuSettings& m) {
	using namespace detail;
	if (!json_is_object(o)) return;
	if (json_t* src = json_object_get(o, "sources"); json_is_array(src))
		for (int i = 0; i < 2 && i < int(json_array_size(src)); i++) {
			json_t* v = json_array_get(src, i);
			if (json_is_integer(v) && json_integer_value(v) >= 0 && json_integer_value(v) < kSourceKinds) m.source[i] = SourceKind(json_integer_value(v));
		}
	getInt(o, "character", m.character, 0, 2);
	getInt(o, "unitSeed", m.unitSeed, 0, 0x7fffffffL);
	getInt(o, "oversample", m.oversample, 1, 4);
	if (m.oversample == 3) m.oversample = 2;
	getInt(o, "mixerCurve", m.sat, 0, 3);
	getInt(o, "foldModel", m.foldModel, 0, 1);
	getBool(o, "fmTracks", m.fmTracks);
	{ // before "modRange" the MOD knob was always the LFO span, "modWide" extending it
		bool wide = false;
		getBool(o, "modWide", wide);
		if (json_object_get(o, "modWide")) m.modRange = wide ? ModRange::Wide : ModRange::Lfo;
	}
	getInt(o, "modRange", m.modRange, 0, 2);
	getBool(o, "fullCvRange", m.fullCvRange);
	getInt(o, "glideTime", m.glideTime, 0, 2);
	getInt(o, "recallAt", m.recallAt, 0, 2);
	if (json_t* w = json_object_get(o, "vaWave"); json_is_array(w))
		for (int i = 0; i < 2; i++) getIntAt(w, i, m.vaWave[i], 0, 3);
	if (json_t* p = json_object_get(o, "vaPw"); json_is_array(p))
		for (int i = 0; i < 2; i++) {
			json_t* x = json_array_get(p, size_t(i));
			if (json_is_number(x)) {
				const double v = json_number_value(x);
				if (v >= 0.05 && v <= 0.95) m.vaPw[i] = float(v);
			}
		}
	if (json_t* fm = json_object_get(o, "fm"); json_is_array(fm))
		for (int s = 0; s < 2 && s < int(json_array_size(fm)); s++) {
			json_t* j = json_array_get(fm, size_t(s));
			if (!json_is_object(j)) continue;
			FmParams& f = m.fm[s];
			getInt(j, "algo", f.algo, 0, kFmAlgoCount - 1);
			json_t *r = json_object_get(j, "ratio"), *l = json_object_get(j, "level"), *d = json_object_get(j, "decay");
			for (int i = 0; i < 4; i++) {
				if (json_is_array(r)) getIntAt(r, i, f.ratio[i], 0, kFmRatioCount - 1);
				json_t* lv = json_is_array(l) ? json_array_get(l, size_t(i)) : nullptr;
				json_t* dv = json_is_array(d) ? json_array_get(d, size_t(i)) : nullptr;
				if (json_is_number(lv) && json_number_value(lv) >= 0.0 && json_number_value(lv) <= 1.0) f.level[i] = float(json_number_value(lv));
				if (json_is_number(dv) && json_number_value(dv) >= 0.0 && json_number_value(dv) <= 1.0) f.decay[i] = float(json_number_value(dv));
			}
			json_t* fb = json_object_get(j, "feedback");
			if (json_is_number(fb) && json_number_value(fb) >= 0.0 && json_number_value(fb) <= 1.0) f.feedback = float(json_number_value(fb));
		}
	if (json_t* md = json_object_get(o, "modal"); json_is_array(md))
		for (int s = 0; s < 2 && s < int(json_array_size(md)); s++) {
			json_t* j = json_array_get(md, size_t(s));
			if (!json_is_object(j)) continue;
			ModalParams& p = m.modal[s];
			getInt(j, "material", p.material, 0, kModalMaterials - 1);
			getInt(j, "modes", p.modes, 8, kModalMax);
			auto unit = [&](const char* k, float& v) {
				json_t* x = json_object_get(j, k);
				if (json_is_number(x) && json_number_value(x) >= 0.0 && json_number_value(x) <= 1.0) v = float(json_number_value(x));
			};
			unit("decay", p.decay);
			unit("damping", p.damping);
			unit("brightness", p.brightness);
			unit("stretch", p.stretch);
		}
	if (json_t* wt = json_object_get(o, "wavetable"); json_is_array(wt))
		for (int s = 0; s < 2 && s < int(json_array_size(wt)); s++) {
			json_t* j = json_array_get(wt, size_t(s));
			json_t* pos = json_object_get(j, "pos");
			json_t* path = json_object_get(j, "path");
			if (json_is_number(pos) && json_number_value(pos) >= 0.0 && json_number_value(pos) <= 1.0) m.wtPos[s] = float(json_number_value(pos));
			if (json_is_string(path)) m.wtPath[s] = json_string_value(path);
		}
	getBool(o, "filterHp", m.filterHp);
	getBool(o, "blendEqualPower", m.blendEqualPower);
	getBool(o, "limiter", m.limiter);
	getBool(o, "unipolar", m.unipolar);
	getBool(o, "resetRecallsBuffer", m.resetRecallsBuffer);
}

// The whole module state. `extra` holds unknown top-level keys from a newer version.
inline json_t* patchToJson(const SeqState& s, const MenuSettings& m, json_t* extra) {
	json_t* root = json_object();
	if (extra) json_object_update(root, extra);
	json_object_set_new(root, "schema", json_string(kSchema));
	json_object_set_new(root, "version", json_integer(kSchemaVersion));
	json_object_set_new(root, "sequencer", seqToJson(s));
	json_object_set_new(root, "settings", menuToJson(m));
	return root;
}
// Returns the unknown top-level keys (new reference, or nullptr) for the caller to keep.
inline json_t* patchFromJson(json_t* root, SeqState& s, MenuSettings& m, std::string* warning = nullptr) {
	if (!json_is_object(root)) return nullptr;
	json_t* sch = json_object_get(root, "schema");
	if (json_is_string(sch) && std::strcmp(json_string_value(sch), kSchema) != 0) {
		if (warning) *warning = "not a MINOTAUR patch";
		return nullptr;
	}
	seqFromJson(json_object_get(root, "sequencer"), s, warning);
	menuFromJson(json_object_get(root, "settings"), m);
	json_t* extra = json_object();
	const char* key;
	json_t* val;
	json_object_foreach(root, key, val) {
		if (!std::strcmp(key, "schema") || !std::strcmp(key, "version") || !std::strcmp(key, "sequencer") ||
		    !std::strcmp(key, "settings"))
			continue;
		json_object_set(extra, key, val);
	}
	if (json_object_size(extra) == 0) {
		json_decref(extra);
		return nullptr;
	}
	return extra;
}

} // namespace minotaur
