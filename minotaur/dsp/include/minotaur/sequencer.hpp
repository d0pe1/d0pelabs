// MINOTAUR register sequencer kernel: two banks of (gate bit, stored CV) tuples with play and
// write heads, CORRUPT, BIT FLIP, rotation, chaining and the one-slot BUFFER.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Behaviour and its sources: docs/LABYRINTH_REFERENCE.md §2 (manual pages, [MEASURE] items and
// the MINOTAUR defaults chosen for them). Spec: docs/IMPLEMENTATION_SPEC.md §3-§6.
//
// Pure data and arithmetic: no allocation, no locks, no I/O, no Rack. SeqState is trivially
// copyable, so a snapshot (BUFFER, undo, an exact replay checkpoint) is a plain copy, RNG
// state included.
#pragma once
#include "quantizer.hpp"
#include "rng.hpp"

#include <cstdint>
#include <type_traits>

namespace minotaur {

enum class SeqMode : uint8_t {
	Reference8 = 0,       // two independent 8-position memories (Labyrinth)
	ReferenceChain16 = 1, // both 8-position memories as one shared address space (CHAIN SEQ)
	Minotaur16 = 2,       // [EXT] two independent 16-position memories
	MinotaurChain32 = 3,  // [EXT] both 16-position memories shared
};
inline bool isChained(SeqMode m) { return m == SeqMode::ReferenceChain16 || m == SeqMode::MinotaurChain32; }
inline bool isReference(SeqMode m) { return m == SeqMode::Reference8 || m == SeqMode::ReferenceChain16; }
inline int bankMax(SeqMode m) { return isReference(m) ? 8 : 16; }

// How a BIT FLIP jack acts (ledger correction C1).
enum class FlipMode : uint8_t {
	LevelAtWrite = 0, // default: high at a write step = flip that step (manual p. 43, 15, 58)
	Edge = 1,         // a rising edge latches one flip for the next write step
};

constexpr int kBankSteps = 16;

struct Step {
	bool gate = false;
	float cv = 0.f; // stored, unattenuated: always in [-5, +5] V
	// [EXT] Per-step extras, used in MINOTAUR modes only (Classic ignores them, spec §3.2, §9).
	// They belong to the step: rotation, BUFFER and snapshots carry them, CORRUPT and BIT FLIP
	// never change them.
	uint8_t prob = 100;   // % chance an ON step fires
	uint8_t ratchet = 1;  // 1..4 triggers spread over the step
	bool glide = false;   // the CV slides into this step instead of jumping
	uint8_t cond = 0;     // a StepCond: which loops the step plays on
	// Parameter locks (spec §9): while this step is the head's last played step, these
	// module parameters take these values (0..65535 over the parameter's range) instead of
	// their knobs. kNoLock marks an empty entry.
	uint8_t lockParam[8] = {255, 255, 255, 255, 255, 255, 255, 255};
	uint16_t lockVal[8] = {};
};
constexpr int kMaxRatchet = 4;
constexpr int kLocks = 8;
constexpr uint8_t kNoLock = 255;

// [EXT] Step conditions: on which passes of its head through the sequence a step plays.
// A:B = the A-th of every B loops. Counted per head from RESET (the first loop is 1).
enum StepCond : uint8_t {
	CondAlways = 0,
	Cond1of2, Cond2of2, Cond1of3, Cond2of3, Cond3of3, Cond1of4, Cond2of4, Cond3of4, Cond4of4,
	CondFirst,    // only the first loop after RESET
	CondNotFirst, // every loop but the first
	kCondCount
};
inline bool condPasses(uint8_t c, uint32_t loop) { // loop counts from 0
	switch (c) {
		case Cond1of2: return loop % 2 == 0;
		case Cond2of2: return loop % 2 == 1;
		case Cond1of3: return loop % 3 == 0;
		case Cond2of3: return loop % 3 == 1;
		case Cond3of3: return loop % 3 == 2;
		case Cond1of4: return loop % 4 == 0;
		case Cond2of4: return loop % 4 == 1;
		case Cond3of4: return loop % 4 == 2;
		case Cond4of4: return loop % 4 == 3;
		case CondFirst: return loop == 0;
		case CondNotFirst: return loop > 0;
		default: return true;
	}
}
inline const char* condName(uint8_t c) {
	static const char* n[kCondCount] = {"Always", "1:2", "2:2", "1:3", "2:3", "3:3", "1:4", "2:4", "3:4", "4:4", "First loop", "Not first loop"};
	return c < kCondCount ? n[c] : "Always";
}

// [EXT] When a snapshot recall takes effect.
enum class RecallAt : uint8_t { Now = 0, NextStep = 1, NextBar = 2 };
constexpr int kSnapshots = 8;

struct Bank {
	Step steps[kBankSteps];
	uint8_t length = 8; // stored length 1..16; the mode clamps what is active, it never edits this
};

struct Head {
	uint8_t pos = 0;        // address the play head stands on (chain address when chained)
	bool armed = true;      // the next clock plays `pos` instead of advancing first
	uint8_t writeOffset = 0; // write head = play head + offset (kept across RESET)
	bool flipPending = false; // a BIT FLIP press or jack edge waiting for the next write step
	uint32_t loop = 0;        // [EXT] passes through the sequence since RESET (step conditions)
};

// What one clock edge of one head did, for the trace and the UI.
struct TickResult {
	bool ticked = false;
	uint8_t play = 0, write = 0;
	bool trigger = false;     // the play step fires: gate ON and (MINOTAUR modes) its probability passed
	bool skipped = false;     // gate ON but the probability or the condition said no
	uint8_t ratchet = 1;      // triggers to spread over this step (1 in Classic)
	bool glide = false;       // the CV slides into this step (never in Classic)
	bool flipped = false;     // the write step's gate changed
	bool cvRenewed = false;   // the write step got a new voltage (flip ON or CORRUPT)
	bool corruptFlip = false; // CORRUPT asked for the flip (as opposed to button/jack)
};

// CORRUPT knob 0..1 -> probabilities (spec §5.1). Matches the manual's landmarks (p. 16):
// ~25% CV renewal at noon, ~50% at max; bit flips only above noon, ~50% at max. The straight
// lines between them are a MINOTAUR choice, not a measured curve.
inline float corruptCvProb(float c) {
	c = c < 0.f ? 0.f : (c > 1.f ? 1.f : c);
	return c <= 0.5f ? c * 0.5f : 0.25f + 0.5f * (c - 0.5f);
}
inline float corruptGateProb(float c) {
	c = c < 0.f ? 0.f : (c > 1.f ? 1.f : c);
	return c <= 0.5f ? 0.f : c - 0.5f;
}

struct BufferSlot {
	bool valid = false;
	Bank banks[2];
	uint8_t writeOffset[2] = {0, 0};
	int8_t rotation[3] = {0, 0, 0};
	uint8_t chainOffset = 0;
	uint8_t scale = kScaleMajor;
	SeqMode mode = SeqMode::Reference8;
};

struct SeqState {
	Bank banks[2];
	Head heads[2];
	SeqMode mode = SeqMode::Reference8;
	uint8_t scale = kScaleMajor; // one global quantizer in reference modes (factory: Major, p. 16)
	uint8_t rootMidi = 60;       // MIDI Note On sets it; 60 = no transpose
	uint8_t chainOffset = 0;     // SEQ2's play-head displacement in the chain (BIT SHIFT 2)
	int8_t rotation[3] = {0, 0, 0}; // BIT SHIFT count since the last length change: bank 0, bank 1, chain
	bool running = false;
	FlipMode flipMode = FlipMode::LevelAtWrite;
	uint64_t baseSeed = 0;
	Pcg32 cvRng[2], gateRng[2];
	Pcg32 probRng[2]; // [EXT] step probability: one draw per tick, whatever the step holds
	bool frozen = false; // [EXT] FREEZE: CORRUPT writes nothing (its draws are still taken);
	                     // BIT FLIP, being deliberate, still works
	uint64_t ticks[2] = {0, 0};
	BufferSlot buffer;
	BufferSlot snaps[kSnapshots]; // [EXT] snapshot slots
	int8_t pendingSnap = -1;      // [EXT] a scheduled recall: slot, or -1
	RecallAt pendingAt = RecallAt::Now;
};
static_assert(std::is_trivially_copyable<SeqState>::value, "snapshots are plain copies");

class Sequencer {
public:
	SeqState s;

	explicit Sequencer(uint64_t seed = 1) { reseed(seed); }

	// New random future; the stored sequence is untouched.
	void reseed(uint64_t seed) {
		s.baseSeed = seed;
		s.cvRng[0].seedStream(seed, "corrupt_cv_A");
		s.cvRng[1].seedStream(seed, "corrupt_cv_B");
		s.gateRng[0].seedStream(seed, "corrupt_gate_A");
		s.gateRng[1].seedStream(seed, "corrupt_gate_B");
		s.probRng[0].seedStream(seed, "trigger_probability_A");
		s.probRng[1].seedStream(seed, "trigger_probability_B");
	}

	// ---- addressing -------------------------------------------------------------------
	int bankLen(int b) const {
		int l = s.banks[b].length, m = bankMax(s.mode);
		return l < 1 ? 1 : (l > m ? m : l);
	}
	// Length of the address space head h walks.
	int activeLen(int h) const { return isChained(s.mode) ? bankLen(0) + bankLen(1) : bankLen(h); }
	Step& stepAt(int h, int addr) {
		if (isChained(s.mode)) {
			int l0 = bankLen(0);
			return addr < l0 ? s.banks[0].steps[addr] : s.banks[1].steps[addr - l0];
		}
		return s.banks[h].steps[addr];
	}
	const Step& stepAt(int h, int addr) const { return const_cast<Sequencer*>(this)->stepAt(h, addr); }
	int playPos(int h) const { return s.heads[h].pos % activeLen(h); }
	int writePos(int h) const { return (playPos(h) + s.heads[h].writeOffset) % activeLen(h); }
	const Step& playStep(int h) const { return stepAt(h, playPos(h)); }

	// ---- the clock edge (spec §4.1, ledger §2.3) ---------------------------------------
	// `corrupt` is the head's CORRUPT knob 0..1; `flipHigh` is its BIT FLIP jack, already
	// through a Schmitt trigger (only read in LevelAtWrite mode).
	TickResult tick(int h, float corrupt, bool flipHigh = false) {
		TickResult r;
		if (!s.running) return r;
		Head& hd = s.heads[h];
		// A scheduled snapshot recall lands on SEQ1's edge: the next one, or the one that
		// brings SEQ1 back to step 1.
		if (h == 0 && s.pendingSnap >= 0) {
			const int l0 = activeLen(0), next = hd.armed ? hd.pos % l0 : (hd.pos % l0 + 1) % l0;
			if (s.pendingAt != RecallAt::NextBar || next == 0) {
				recallSlot(s.snaps[s.pendingSnap % kSnapshots]);
				s.pendingSnap = -1;
			}
		}
		int len = activeLen(h);
		int pos = hd.pos % len;
		if (hd.armed) hd.armed = false;
		else {
			pos = (pos + 1) % len;
			if (pos == 0) hd.loop++;
		}
		hd.pos = uint8_t(pos);
		int w = (pos + hd.writeOffset) % len;

		// Write: NEW BIT = LAST BIT XOR (button OR jack OR corrupt) (manual p. 58). Both draws
		// are taken every step, so the streams advance the same way whatever the data is.
		Step& ws = stepAt(h, w);
		float ug = s.gateRng[h].uniform(), uc = s.gateRng[h].uniform();
		bool req = hd.flipPending || (s.flipMode == FlipMode::LevelAtWrite && flipHigh);
		hd.flipPending = false;
		r.corruptFlip = !s.frozen && ug < corruptGateProb(corrupt);
		if (req || r.corruptFlip) {
			ws.gate = !ws.gate;
			r.flipped = true;
			if (ws.gate) {
				ws.cv = s.cvRng[h].voltage();
				r.cvRenewed = true;
			}
		} else if (!s.frozen && ws.gate && uc < corruptCvProb(corrupt)) {
			ws.cv = s.cvRng[h].voltage();
			r.cvRenewed = true;
		}

		// Read after write: the play head sees this step's change at once.
		r.ticked = true;
		r.play = uint8_t(pos);
		r.write = uint8_t(w);
		const Step& ps = stepAt(h, pos);
		const float up = s.probRng[h].uniform(); // drawn every tick: the stream never depends on the data
		r.trigger = ps.gate;
		if (!isReference(s.mode)) {
			if (ps.gate && (!condPasses(ps.cond, hd.loop) || up * 100.f >= float(ps.prob))) {
				r.trigger = false;
				r.skipped = true;
			}
			r.ratchet = uint8_t(ps.ratchet < 1 ? 1 : (ps.ratchet > kMaxRatchet ? kMaxRatchet : ps.ratchet));
			r.glide = ps.glide;
		}
		s.ticks[h]++;
		return r;
	}

	// ---- panel commands (UI thread, between samples) --------------------------------------
	void setRunning(bool run) { s.running = run; } // RUN/STOP never resets (p. 34)

	// RESET: play heads to bit 1, write offsets kept (p. 36, 45). In a chain SEQ2 goes to its
	// offset [EXT DEFAULT]. The next clock plays bit 1.
	void reset() {
		for (int h = 0; h < 2; h++) {
			s.heads[h].pos = uint8_t(h == 1 && isChained(s.mode) ? s.chainOffset % activeLen(1) : 0);
			s.heads[h].armed = true;
			s.heads[h].loop = 0;
		}
	}
	// ADVANCE: both play (and so write) heads one bit; only while stopped (p. 36).
	void advance() {
		if (s.running) return;
		for (int h = 0; h < 2; h++) {
			s.heads[h].pos = uint8_t((playPos(h) + 1) % activeLen(h));
			s.heads[h].armed = true;
		}
	}
	// BIT FLIP button. Stopped: flips now. Running: flips at the next write step.
	void bitFlipButton(int h) {
		if (s.running) {
			s.heads[h].flipPending = true;
			return;
		}
		Step& st = stepAt(h, writePos(h));
		st.gate = !st.gate;
		if (st.gate) st.cv = s.cvRng[h].voltage();
	}
	// [EXT] Toggle any stored step directly (the panel grid), wherever the heads are. Like any
	// OFF->ON, it draws a new voltage from that bank's stream.
	void toggleStep(int bank, int i) {
		if (bank < 0 || bank > 1 || i < 0 || i >= kBankSteps) return;
		Step& st = s.banks[bank].steps[i];
		st.gate = !st.gate;
		if (st.gate) st.cv = s.cvRng[bank].voltage();
	}
	// BIT FLIP jack rising edge (Edge mode only).
	void bitFlipEdge(int h) {
		if (s.flipMode == FlipMode::Edge) s.heads[h].flipPending = true;
	}
	// LENGTH: -1, from 1 back to the maximum (8 in reference modes) (p. 15, 35).
	void lengthPress(int b) {
		int l = bankLen(b) - 1;
		setLength(b, l < 1 ? bankMax(s.mode) : l);
	}
	void lengthReset(int b) { setLength(b, bankMax(s.mode)); }
	void setLength(int b, int len) {
		s.banks[b].length = uint8_t(len < 1 ? 1 : (len > kBankSteps ? kBankSteps : len));
		s.rotation[b] = 0;
		s.rotation[2] = 0;
	}
	// BIT SHIFT. Rotates the stored tuples one place right inside the length (p. 15). Chained:
	// BIT SHIFT 1 rotates the whole chain, BIT SHIFT 2 moves SEQ2's play head (p. 35).
	void bitShift(int h) {
		if (isChained(s.mode)) {
			if (h == 1) {
				s.chainOffset = uint8_t((s.chainOffset + 1) % activeLen(1));
				s.heads[1].pos = uint8_t((playPos(1) + 1) % activeLen(1));
				return;
			}
			rotateRight(0, activeLen(0));
			s.rotation[2] = int8_t((s.rotation[2] + 1) % activeLen(0));
			return;
		}
		rotateRight(h, bankLen(h));
		s.rotation[h] = int8_t((s.rotation[h] + 1) % bankLen(h));
	}
	// BIT SHIFT + RESET: back to the positions before the shifts (p. 15, 37). Chained SEQ2:
	// snaps its play head to SEQ1's (p. 37).
	void rotateReset(int h) {
		if (isChained(s.mode)) {
			if (h == 1) {
				s.heads[1].pos = uint8_t(playPos(0));
				s.chainOffset = 0;
				return;
			}
			int len = activeLen(0);
			for (int i = 0; i < (len - s.rotation[2]) % len; i++) rotateRight(0, len);
			s.rotation[2] = 0;
			return;
		}
		int len = bankLen(h);
		for (int i = 0; i < (len - s.rotation[h]) % len; i++) rotateRight(h, len);
		s.rotation[h] = 0;
	}
	// BIT SHIFT + ADVANCE / + ADVANCE + RESET (p. 37).
	void writeOffsetInc(int h) { s.heads[h].writeOffset = uint8_t((s.heads[h].writeOffset + 1) % activeLen(h)); }
	void writeOffsetReset(int h) { s.heads[h].writeOffset = 0; }

	// Quantizer: SEQ1 BIT SHIFT + BIT FLIP / + LENGTH (p. 16, 37). Stops at the ends [EXT DEFAULT].
	void scaleStep(int d) {
		int sc = int(s.scale) + d;
		s.scale = uint8_t(sc < 0 ? 0 : (sc >= kScaleCount ? kScaleCount - 1 : sc));
	}
	// MIDI Note On: new root while a scale is on (p. 47).
	void midiNote(int note) {
		if (s.scale != 0 && note >= 0 && note < 128) s.rootMidi = uint8_t(note);
	}

	// Mode change keeps every stored step; only the view changes (spec §3.1).
	void setMode(SeqMode m) {
		if (m == s.mode) return;
		bool wasChained = isChained(s.mode);
		s.mode = m;
		s.rotation[0] = s.rotation[1] = s.rotation[2] = 0;
		if (isChained(m) && !wasChained) {
			// CHAIN SEQ: play heads set in phase (p. 18).
			s.heads[1].pos = s.heads[0].pos;
			s.chainOffset = 0;
		}
		for (int h = 0; h < 2; h++) {
			s.heads[h].pos = uint8_t(s.heads[h].pos % activeLen(h));
			s.heads[h].writeOffset = uint8_t(s.heads[h].writeOffset % activeLen(h));
		}
	}
	void setChain(bool on) {
		bool ref = isReference(s.mode);
		setMode(on ? (ref ? SeqMode::ReferenceChain16 : SeqMode::MinotaurChain32)
		           : (ref ? SeqMode::Reference8 : SeqMode::Minotaur16));
	}

	// BUFFER (p. 17, 35; ledger C4: stored CVs and rotation are kept too).
	void bufferSave() { saveSlot(s.buffer); }
	// Immediate; heads stay where they are (wrapped into the recalled lengths).
	void bufferRecall() { recallSlot(s.buffer); }
	// [EXT] Snapshot slots: the same content as BUFFER, kept with the patch.
	void snapshotSave(int i) {
		if (i >= 0 && i < kSnapshots) saveSlot(s.snaps[i]);
	}
	void snapshotRecall(int i) {
		if (i >= 0 && i < kSnapshots) recallSlot(s.snaps[i]);
	}
	// Now, or at SEQ1's next edge / next return to step 1 (a later schedule replaces an
	// earlier one). Empty slots are ignored.
	void scheduleRecall(int i, RecallAt at) {
		if (i < 0 || i >= kSnapshots || !s.snaps[i].valid) return;
		if (at == RecallAt::Now || !s.running) {
			recallSlot(s.snaps[i]);
			s.pendingSnap = -1;
			return;
		}
		s.pendingSnap = int8_t(i);
		s.pendingAt = at;
	}

	// [EXT] Parameter locks on a stored step. Setting a parameter already locked on the step
	// replaces its value; a full step (kLocks) ignores new ones.
	bool setLock(int bank, int i, uint8_t param, uint16_t value) {
		if (bank < 0 || bank > 1 || i < 0 || i >= kBankSteps || param == kNoLock) return false;
		Step& st = s.banks[bank].steps[i];
		int free = -1;
		for (int k = 0; k < kLocks; k++) {
			if (st.lockParam[k] == param) {
				st.lockVal[k] = value;
				return true;
			}
			if (free < 0 && st.lockParam[k] == kNoLock) free = k;
		}
		if (free < 0) return false;
		st.lockParam[free] = param;
		st.lockVal[free] = value;
		return true;
	}
	void clearLock(int bank, int i, uint8_t param) {
		if (bank < 0 || bank > 1 || i < 0 || i >= kBankSteps) return;
		Step& st = s.banks[bank].steps[i];
		for (int k = 0; k < kLocks; k++)
			if (param == kNoLock || st.lockParam[k] == param) st.lockParam[k] = kNoLock;
	}

	// ---- [EXT] step editing and mutations (UI thread, between samples) --------------------
	// Writes one stored step as given, clamped to its valid ranges.
	void setStep(int bank, int i, const Step& v) {
		if (bank < 0 || bank > 1 || i < 0 || i >= kBankSteps) return;
		Step& st = s.banks[bank].steps[i];
		st.gate = v.gate;
		st.cv = v.cv != v.cv ? 0.f : (v.cv < -5.f ? -5.f : (v.cv > 5.f ? 5.f : v.cv));
		st.prob = uint8_t(v.prob > 100 ? 100 : v.prob);
		st.ratchet = uint8_t(v.ratchet < 1 ? 1 : (v.ratchet > kMaxRatchet ? kMaxRatchet : v.ratchet));
		st.glide = v.glide;
		st.cond = v.cond < kCondCount ? v.cond : uint8_t(CondAlways); // locks are edited on their own
	}
	// Each works on what head h plays: its bank inside LENGTH, or the whole chain when chained.
	void reverse(int h) {
		const int len = activeLen(h);
		for (int i = 0, j = len - 1; i < j; i++, j--) {
			Step t = stepAt(h, i);
			stepAt(h, i) = stepAt(h, j);
			stepAt(h, j) = t;
		}
	}
	void invertCv(int h) {
		for (int i = 0; i < activeLen(h); i++) stepAt(h, i).cv = -stepAt(h, i).cv;
	}
	// Every stored voltage moves by up to ±amount V (bounded to ±5 V), from head h's CV stream.
	void driftCv(int h, float amount) {
		for (int i = 0; i < activeLen(h); i++) {
			Step& st = stepAt(h, i);
			float v = st.cv + amount * s.cvRng[h].voltage() / 5.f;
			st.cv = v < -5.f ? -5.f : (v > 5.f ? 5.f : v);
		}
	}
	// One CORRUPT pass over every step at strength `c` (the knob's curve), from head h's
	// streams: what `len` clock edges would write, at once and without moving the heads.
	void mutateOnce(int h, float c) {
		for (int i = 0; i < activeLen(h); i++) {
			Step& st = stepAt(h, i);
			const float ug = s.gateRng[h].uniform(), uc = s.gateRng[h].uniform();
			if (ug < corruptGateProb(c)) {
				st.gate = !st.gate;
				if (st.gate) st.cv = s.cvRng[h].voltage();
			} else if (st.gate && uc < corruptCvProb(c)) {
				st.cv = s.cvRng[h].voltage();
			}
		}
	}
	void setFrozen(bool f) { s.frozen = f; }

	// What an edit can change, for undo: the stored music and slots, not the heads, the RNG
	// or the transport, so an undo restores the sequence without rewinding playback.
	struct Content {
		Bank banks[2];
		BufferSlot buffer;
		BufferSlot snaps[kSnapshots];
		uint8_t writeOffset[2] = {0, 0};
		int8_t rotation[3] = {0, 0, 0};
		uint8_t chainOffset = 0, scale = kScaleMajor;
		bool frozen = false;
	};
	Content content() const {
		Content c;
		for (int i = 0; i < 2; i++) {
			c.banks[i] = s.banks[i];
			c.writeOffset[i] = s.heads[i].writeOffset;
		}
		c.buffer = s.buffer;
		for (int i = 0; i < kSnapshots; i++) c.snaps[i] = s.snaps[i];
		for (int i = 0; i < 3; i++) c.rotation[i] = s.rotation[i];
		c.chainOffset = s.chainOffset;
		c.scale = s.scale;
		c.frozen = s.frozen;
		return c;
	}
	void setContent(const Content& c) {
		for (int i = 0; i < 2; i++) {
			s.banks[i] = c.banks[i];
			s.heads[i].writeOffset = c.writeOffset[i];
		}
		s.buffer = c.buffer;
		for (int i = 0; i < kSnapshots; i++) s.snaps[i] = c.snaps[i];
		for (int i = 0; i < 3; i++) s.rotation[i] = c.rotation[i];
		s.chainOffset = c.chainOffset;
		s.scale = uint8_t(c.scale < kScaleCount ? c.scale : 0);
		s.frozen = c.frozen;
		for (int h = 0; h < 2; h++) {
			s.heads[h].pos = uint8_t(s.heads[h].pos % activeLen(h));
			s.heads[h].writeOffset = uint8_t(s.heads[h].writeOffset % activeLen(h));
		}
	}

private:
	void saveSlot(BufferSlot& b) {
		b.valid = true;
		for (int i = 0; i < 2; i++) {
			b.banks[i] = s.banks[i];
			b.writeOffset[i] = s.heads[i].writeOffset;
		}
		for (int i = 0; i < 3; i++) b.rotation[i] = s.rotation[i];
		b.chainOffset = s.chainOffset;
		b.scale = s.scale;
		b.mode = s.mode;
	}
	void recallSlot(const BufferSlot& b) {
		if (!b.valid) return;
		for (int i = 0; i < 2; i++) {
			s.banks[i] = b.banks[i];
			s.heads[i].writeOffset = b.writeOffset[i];
		}
		s.mode = b.mode;
		for (int i = 0; i < 3; i++) s.rotation[i] = b.rotation[i];
		s.chainOffset = b.chainOffset;
		s.scale = b.scale;
		for (int h = 0; h < 2; h++) {
			s.heads[h].pos = uint8_t(s.heads[h].pos % activeLen(h));
			s.heads[h].writeOffset = uint8_t(s.heads[h].writeOffset % activeLen(h));
		}
	}

public:
	// A starting pattern, so a new module plays at once: each step gets a gate with probability
	// `density` and a fresh voltage (on or off, so a later flip ON has one). Uses its own stream;
	// the CORRUPT streams (the future) are untouched. A MINOTAUR addition: the hardware keeps
	// whatever it last had.
	void randomizePattern(uint64_t seed, float density = 0.5f) {
		Pcg32 g, v;
		g.seedStream(seed, "pattern_gate");
		v.seedStream(seed, "pattern_cv");
		for (auto& b : s.banks)
			for (auto& st : b.steps) {
				st.gate = g.uniform() < density;
				st.cv = v.voltage();
			}
	}

	// BUFFER + RESET held: bits, quantizer and write offsets cleared (p. 37). Stored voltages go
	// to 0 V as well; the quantizer goes to Unquantized [EXT DEFAULT].
	void clear() {
		for (auto& b : s.banks)
			for (auto& st : b.steps) st = Step{};
		for (auto& h : s.heads) h.writeOffset = 0;
		s.scale = 0;
		s.rotation[0] = s.rotation[1] = s.rotation[2] = 0;
	}

	// ---- CV out (p. 11, 44, 46) ---------------------------------------------------------
	// Stored CV x CV RANGE (0..1), then the quantizer, then the MIDI root. Computed from the
	// stored value every time, never written back (QTZ-001).
	float rangedCv(int h, float range) const { return playStep(h).cv * clamp01(range); }
	float outputCv(int h, float range, bool unipolar = false) const {
		float v = rangedCv(h, range);
		if (s.scale != 0) v = quantize(v, s.scale) + (int(s.rootMidi) - 60) / 12.f;
		if (unipolar) v = (v + 5.f) * 0.5f; // [EXT DEFAULT] mapping of the unipolar setting
		return v < -10.f ? -10.f : (v > 10.f ? 10.f : v);
	}

private:
	static float clamp01(float x) { return x < 0.f ? 0.f : (x > 1.f ? 1.f : x); }
	// Rotate the first `len` addresses of head h's space one place right: the last wraps to 0.
	// Gate and CV move as one tuple.
	void rotateRight(int h, int len) {
		if (len < 2) return;
		Step last = stepAt(h, len - 1);
		for (int i = len - 1; i > 0; i--) stepAt(h, i) = stepAt(h, i - 1);
		stepAt(h, 0) = last;
	}
};

// EG TRIG MIX (p. 34): mix 0 = only SEQ1 at full velocity, 1 = only SEQ2, 0.5 = both full.
// Simultaneous triggers add and saturate at 1 (spec §10). Returns 0 for "no trigger".
inline float egTriggerVelocity(bool trig1, bool trig2, float mix) {
	mix = mix < 0.f ? 0.f : (mix > 1.f ? 1.f : mix);
	float w1 = 2.f * (1.f - mix), w2 = 2.f * mix;
	w1 = w1 > 1.f ? 1.f : w1;
	w2 = w2 > 1.f ? 1.f : w2;
	float v = (trig1 ? w1 : 0.f) + (trig2 ? w2 : 0.f);
	return v > 1.f ? 1.f : v;
}

} // namespace minotaur
