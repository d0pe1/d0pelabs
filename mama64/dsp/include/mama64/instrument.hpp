// MAMA64 instrument: transport + lanes + history + voice, the jacks, ASSIGN
// (DESIGN.md §4, §8.2, §10). Header-only; the Rack adapter only maps panel and
// jacks onto Params / Jacks and copies Outs to the outputs.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Clock priority: a patched ADDRESS jack (step address) wins over a patched
// CLOCK jack (external clock, PPQN or single advance), which wins over the
// multiplexed TEMPO jack's role; with nothing patched the BPM knob runs.
// Locks replace the knob they name for that step only, smoothed over 3 ms;
// an unlocked step hears the live knob again. Nothing here allocates.
#pragma once
#include <array>
#include <cmath>
#include <cstdint>

#include "history.hpp"
#include "voice.hpp"

namespace mama64 {

// Rack trigger thresholds (0.1 V low, 1 V high).
struct Schmitt {
	bool high = false;
	bool process(float v) {
		if (high) { if (v <= 0.1f) high = false; }
		else if (v >= 1.f) { high = true; return true; }
		return false;
	}
};

enum TempoRole { TempoCv, TempoAdvance, TempoClock, TempoAddress };
enum ClockKind { ClockPpqn, ClockAdvance };

// ASSIGN sources, numbered as on the hardware (DESIGN.md §4.2).
enum Assign {
	AssignAccent = 1, AssignClock, AssignHalf, AssignQuarter, AssignRampUp, AssignRampDown,
	AssignTriangle, AssignRandom, AssignStepOne, AssignVelocity, AssignPressure, AssignBend,
	AssignCc1, AssignCc2, AssignCc4, AssignCc7
};

inline float timeFromKnob(float v) { return float(0.0005 * std::pow(16000.0, double(std::clamp(v, 0.f, 1.f)))); }  // 0.5 ms .. 8 s
inline float glideFromKnob(float v) { const float c = std::clamp(v, 0.f, 1.f); return 2.f * c * c; }           // 0 .. 2 s
constexpr float kCutoffPerOctave = float(1.0 / 9.965784284662087);  // the cutoff knob spans log2(1000) octaves

struct Params {
	// Voice knobs, normalized where the lock targets use them.
	VoiceParams voice;
	float decayKnob = 0.45f, glideKnob = 0.15f, attackKnob = 0.f;
	// Transport.
	float bpm = 120.f;
	int stepDiv = kSixteenth, swingDiv = kEighth;
	float swing = 0.5f;
	int tempoRole = TempoCv;
	int clockKind = ClockPpqn;
	int ppqnIn = 4, ppqnOut = 4;
	bool clockOutSwing = true;
	Order order = Order::Forward;
	bool addressRatchets = false;
	bool runButton = false;        // edge-sensitive: a change is an action
	bool rackGates = false;        // GATE / clock outs at 10 V instead of 5 V
	// Pattern and performance.
	int pattern = 0;
	bool queueChange = true;
	bool reference = false;
	int transpose = 0;
	bool mute = false;
	std::array<bool, kLanes> freeze{};
	std::array<int, 4> assign = {AssignAccent, AssignClock, AssignRandom, AssignRampUp};
	bool cvOnlyAccent = false;
	PrintOptions print;
	bool audition = false;
	// Lane settings from the panel (the Rack module): applied to the playing
	// pattern. Off, each pattern keeps its own (tests, the demo renderer).
	bool lanesFromParams = false;
	std::array<Lane, kLanes> lanes{};
	bool keepRests = true;
};

struct Jacks {
	float tempo = 0.f; bool tempoConn = false;
	float run = 0.f; bool runConn = false;
	float reset = 0.f, hold = 0.f;
	float gate = 0.f; bool gateConn = false;
	float clock = 0.f; bool clockConn = false;
	float address = 0.f; bool addressConn = false;
	float print = 0.f;
	std::array<float, kLanes> lane{};
	std::array<bool, kLanes> laneConn{};
	float mult = 0.f;
	VoiceIn voice;  // audio and CV jacks (note fields are filled by the instrument)
};

struct Outs {
	VoiceOut v;
	float gate = 0.f, step = 0.f, end = 0.f, clock = 0.f, mult = 0.f;
	std::array<float, 4> assign{};
	std::array<float, 16> bus{};
	bool waiting = false;
	int cell = 0;
	bool visit = false;
};

struct Instrument {
	std::array<Pattern, kPatterns> bank{};
	Transport tr;
	Resolver res;
	Voice voice;
	History history;
	Store store;
	PrintResult pending;   // the latest PRINT, auditioned and stored from here
	bool havePending = false;
	Params p;
	double fs = 48000.0;

	Instrument() {
		res.bank = &bank;
		store.used[0] = true;
	}
	void setSampleRate(double sr) {
		fs = sr;
		tr.setSampleRate(sr);
		voice.setSampleRate(sr);
	}

	// ---- state ----
	Schmitt resetT, clockT, tempoT, printT, gateT, runT, holdT;
	bool runButtonWas = false;
	int mode = -1;               // ClockMode in use
	int lastAddressCell = -1;
	int pendingPattern = -1;
	// Note latched at the start of each note.
	float noteV = 0.f;
	bool noteGlide = false;
	// Locks: target value while a lock is active, smoothed current values.
	std::array<bool, kLockTargets> locked{};
	std::array<float, kLockTargets> lockValue{};
	std::array<float, kLockTargets> smooth{};
	bool smoothInit = false;
	// ASSIGN state.
	float accEnv = 0.f;
	int clockHigh = 0, halfHigh = 0, quarterHigh = 0, stepOneHigh = 0;
	int clockCount = 0;
	int passCount = 0;
	float randomV = 0.f;
	uint32_t randomSeed = 0xa511e9b3u;
	int stepHigh = 0, endHigh = 0;
	int lastCell = 0;

	float gateVolts() const { return p.rackGates ? 10.f : 5.f; }

	ClockMode clockMode(const Jacks& j) const {
		if (j.addressConn) return ClockMode::Address;
		if (j.clockConn) return p.clockKind == ClockAdvance ? ClockMode::SingleAdvance : ClockMode::Ppqn;
		if (j.tempoConn) {
			switch (p.tempoRole) {
				case TempoAdvance: return ClockMode::SingleAdvance;
				case TempoClock: return ClockMode::Ppqn;
				case TempoAddress: return ClockMode::Address;
				default: break;
			}
		}
		return ClockMode::Internal;
	}

	// The knob value a lock target replaces, as the lock stores it.
	float knobOf(int t) const {
		switch (t) {
			case LockCutoff: return 0.f;  // additive
			case LockResonance: return p.voice.resonance;
			case LockWave: return p.voice.wave;
			case LockWidth: return p.voice.width;
			case LockMix: return p.voice.mix;
			case LockDecay: return p.decayKnob;
			case LockGlide: return p.glideKnob;
			case LockFilterMode: return float(p.voice.filterMode);
			default: return 0.f;
		}
	}

	Outs process(const Jacks& j) {
		Outs o;
		// ---- transport settings ----
		const ClockMode m = clockMode(j);
		if (int(m) != mode) {
			const bool wasRunning = tr.running();
			if (wasRunning) tr.stop();
			tr.set.mode = m;
			mode = int(m);
			lastAddressCell = -1;
			if (wasRunning) tr.start();
		}
		double bpm = std::clamp(double(p.bpm), 20.0, 300.0);
		if (j.tempoConn && p.tempoRole == TempoCv && m == ClockMode::Internal)
			bpm = std::clamp(bpm * std::pow(15.0, double(j.tempo) / 10.0), 20.0, 300.0);
		tr.setBpm(bpm);
		tr.setStepDiv(p.stepDiv);
		tr.set.swingDiv = p.swingDiv;
		tr.set.share = p.swing;
		tr.set.ppqnIn = p.ppqnIn;
		tr.set.ppqnOut = p.ppqnOut;
		tr.set.clockOutSwing = p.clockOutSwing;
		tr.set.order = p.order;
		tr.set.addressRatchets = p.addressRatchets;

		// ---- pattern, template, audition ----
		const int want = std::clamp(p.pattern, 0, kPatterns - 1);
		if (want != res.active && want != pendingPattern) {
			if (p.queueChange && tr.running()) pendingPattern = want;
			else { res.active = want; pendingPattern = -1; }
		}
		if (p.lanesFromParams) {
			bank[res.active].lanes = p.lanes;
			bank[res.active].keepRests = p.keepRests;
		}
		res.perf.reference = p.reference;
		res.audition = (p.audition && havePending) ? &pending.pattern : nullptr;
		tr.set.length = res.masterLength();

		// ---- performance ----
		res.perf.transpose = p.transpose;
		res.perf.mute = p.mute;
		res.perf.freeze = p.freeze;
		for (int l = 0; l < kLanes; l++) {
			res.perf.cvConnected[l] = j.laneConn[l];
			res.perf.cv[l] = j.lane[l];
		}

		// ---- run, reset, hold, clocks: the latest action wins ----
		if (p.runButton != runButtonWas) {
			runButtonWas = p.runButton;
			if (p.runButton) tr.start(); else tr.stop();
		}
		if (j.runConn) {
			const bool was = runT.high;
			runT.process(j.run);
			if (runT.high && !was) tr.start();
			if (!runT.high && was) tr.stop();
		}
		Input in;
		in.resetEdge = resetT.process(j.reset);
		in.resetHigh = resetT.high;
		holdT.process(j.hold);
		in.hold = holdT.high;
		if (j.clockConn) in.clock = clockT.process(j.clock);
		else if (j.tempoConn && (p.tempoRole == TempoAdvance || p.tempoRole == TempoClock)) in.clock = tempoT.process(j.tempo);
		if (m == ClockMode::Address) {
			const float v = j.addressConn ? j.address : j.tempo;
			in.address = addressCell(v, -5.0, 5.0, res.masterLength());
		}

		const Tick t = tr.process(res, in);
		o.waiting = t.waiting;
		o.cell = t.cell;
		o.visit = t.visit;
		if (t.visit) onVisit(t);

		// ---- PRINT ----
		if (printT.process(j.print)) doPrint();

		// ---- the note ----
		if (t.attack || t.join) {
			noteV = (float(t.note - 60) + t.fine) / 12.f;
			noteGlide = t.glide;
		}
		const bool extGate = j.gateConn && gateT.process(j.gate);
		const bool extHigh = j.gateConn && gateT.high;

		// ---- locks onto the voice ----
		if (!smoothInit) {
			for (int k = 0; k < kLockTargets; k++) smooth[k] = knobOf(k);
			smoothInit = true;
		}
		const float a = float(1.0 - std::exp(-1.0 / (0.003 * fs)));
		for (int k = 1; k < kLockTargets; k++) {
			const float target = locked[k] ? lockValue[k] : knobOf(k);
			if (k == LockFilterMode) smooth[k] = target;
			else smooth[k] += a * (target - smooth[k]);
		}
		VoiceParams vp = p.voice;
		vp.cutoff = p.voice.cutoff + smooth[LockCutoff] * kCutoffPerOctave;
		vp.resonance = smooth[LockResonance];
		vp.wave = smooth[LockWave];
		vp.width = smooth[LockWidth];
		vp.mix = smooth[LockMix];
		vp.decay = timeFromKnob(smooth[LockDecay]);
		vp.glide = glideFromKnob(smooth[LockGlide]);
		vp.attack = timeFromKnob(p.attackKnob);
		vp.filterMode = std::clamp(int(std::lround(smooth[LockFilterMode])), 0, 2);
		voice.p = vp;

		VoiceIn vi = j.voice;
		vi.kbV = noteV;
		vi.glide = noteGlide;
		vi.gate = t.gate || extHigh;
		vi.attack = t.attack || extGate;
		const bool accentToVoice = !(p.cvOnlyAccent && p.assign[0] == AssignAccent);
		vi.accent = accentToVoice ? t.accent : 0.f;
		o.v = voice.process(vi);

		// ---- outputs ----
		o.gate = t.gate ? gateVolts() : 0.f;
		o.mult = j.mult;
		if (t.accent > 0.f) accEnv = std::max(accEnv, t.accent);
		else accEnv *= float(std::exp(-1.0 / (fs * 0.042)));
		const int pulseLen = std::max(1, int(fs * 0.001));
		if (t.visit) stepHigh = pulseLen;
		if (t.end) endHigh = pulseLen;
		o.step = stepHigh > 0 ? 10.f : 0.f;
		o.end = endHigh > 0 ? 10.f : 0.f;
		if (stepHigh > 0) stepHigh--;
		if (endHigh > 0) endHigh--;
		// Clock out and its divisions: high for half a clock period.
		const int half = std::max(1, int(fs * 60.0 / bpm / std::max(1, p.ppqnOut) / 2.0));
		if (t.clock) {
			clockHigh = half;
			if (clockCount % 2 == 0) halfHigh = 2 * half;
			if (clockCount % 4 == 0) quarterHigh = 4 * half;
			clockCount++;
		}
		if (in.resetEdge) clockCount = 0;
		o.clock = clockHigh > 0 ? gateVolts() : 0.f;
		std::array<float, 17> src{};
		src[AssignAccent] = 5.f * std::min(accEnv, 1.f);
		src[AssignClock] = clockHigh > 0 ? 5.f : 0.f;
		src[AssignHalf] = halfHigh > 0 ? 5.f : 0.f;
		src[AssignQuarter] = quarterHigh > 0 ? 5.f : 0.f;
		const int L = res.masterLength();
		const float ramp = L > 1 ? float(lastCell) / float(L - 1) : 0.f;
		src[AssignRampUp] = -5.f + 10.f * ramp;
		src[AssignRampDown] = 5.f - 10.f * ramp;
		src[AssignTriangle] = (passCount % 2 == 0) ? -5.f + 10.f * ramp : 5.f - 10.f * ramp;
		src[AssignRandom] = randomV;
		src[AssignStepOne] = stepOneHigh > 0 ? 5.f : 0.f;
		// 10..16 come from MIDI on the hardware; this module has no MIDI input yet.
		for (int k = 0; k < 4; k++) o.assign[k] = src[std::clamp(p.assign[k], 1, 16)];
		for (int k = 0; k < 16; k++) o.bus[k] = src[k + 1];
		if (clockHigh > 0) clockHigh--;
		if (halfHigh > 0) halfHigh--;
		if (quarterHigh > 0) quarterHigh--;
		if (stepOneHigh > 0) stepOneHigh--;
		return o;
	}

	void onVisit(const Tick& t) {
		VisitRecord r;
		r.step = t.step;
		r.cell = t.cell;
		r.content = t.content;
		r.laneCell = res.lastCell;
		r.lanePattern = res.lastPattern;
		r.stepDiv = tr.set.stepDiv;
		r.swingDiv = tr.set.swingDiv;
		r.share = float(tr.set.share);
		r.bpm = float(tr.set.bpm);
		history.record(r);
		// Locks: the visit's set, everything else back to the knob.
		locked.fill(false);
		for (const Lock& l : t.step.locks) {
			if (l.target == LockNone || l.target >= kLockTargets) continue;  // unknown targets are ignored
			locked[l.target] = true;
			lockValue[l.target] = l.value;
		}
		lastCell = t.cell;
		randomV = float(int(hash32(randomSeed ^ uint32_t(t.content) * 0x27d4eb2dU) % 10001) - 5000) / 1000.f;
		if (t.cell == 0) stepOneHigh = std::max(1, int(fs * 60.0 / tr.set.bpm * divisionQuarters(tr.set.stepDiv) * 0.5));
		if (t.end) {
			passCount++;
			if (pendingPattern >= 0) {
				res.active = pendingPattern;
				pendingPattern = -1;
			}
		}
	}

	void doPrint() {
		pending = printHistory(history, p.print);
		havePending = pending.length > 0;
	}
	// STORE: the pending print into `slot`; false if it needs confirming.
	bool storePrint(int slot, bool confirm) {
		if (!havePending) return false;
		return store.store(bank, slot, pending.pattern, confirm);
	}
};

}  // namespace mama64
