// SUBMARINICON MIDI (DESIGN.md §2.1): notes transpose a running sequence or
// play a stopped one, pitch bend, the CC table (pitch offsets, divisor and
// contour replacements with knob takeover, the rhythm logic), and the timing
// clock / Start / Continue / Stop. Rack-free: the module decodes bytes into
// these calls on the audio thread.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cmath>

namespace submarinicon {

// A value a CC replaces until its knob moves (by more than a hair).
struct Takeover {
	bool active = false;
	float value = 0.f;   // the replacement (knob units)
	float knobAt = 0.f;  // the knob when the CC took over
	void take(float v, float knob) {
		active = true;
		value = v;
		knobAt = knob;
	}
	float apply(float knob) {
		if (active && std::fabs(knob - knobAt) > 0.005f) active = false;  // the knob reclaims it
		return active ? value : knob;
	}
};

struct MidiState {
	// Notes: the held stack, newest last.
	int held[16] = {};
	int nHeld = 0;
	int priority = 2;              // 0 low, 1 high, 2 last (CC 91)
	int note = -1;                 // the note that sounds / transposes, -1 none
	bool latchTranspose = true;    // keep the last transpose after release
	double transposeSemis = 0.0;
	double bendSemis = 0.0, bendRange = 2.0;
	bool trigger = false;          // a new note: request articulation (consumed by the instrument)
	// CC pairs (MSB, LSB)
	int msb[128] = {};
	double offsetSemis[2] = {0.0, 0.0};      // CC 4/36 (A), 12/44 (B): +-2.5 octaves
	int den[4] = {0, 0, 0, 0};               // CC 103..106 (A1 A2 B1 B2); 0: none
	float denKnobAt[4] = {};
	bool denActive[4] = {};
	Takeover eg[4];                          // filter attack, decay; amp attack, decay (knob 0..1)
	int logic = -1;                          // CC 113: 0 ANY (OR), 1 ONE (XOR); -1 none
	int logicKnobAt[2] = {0, 0};
	// Knob values the takeovers compare against (set by the instrument).
	float subKnob[4] = {}, egKnob[4] = {};
	int logicKnob[2] = {0, 0};

	void reset() { *this = MidiState{}; }

	int pick() const {
		if (!nHeld) return -1;
		if (priority == 2) return held[nHeld - 1];
		int v = held[0];
		for (int i = 1; i < nHeld; ++i) v = priority == 0 ? std::min(v, held[i]) : std::max(v, held[i]);
		return v;
	}
	void noteOn(int n, int vel) {
		if (vel <= 0) {
			noteOff(n);
			return;
		}
		noteOff(n);
		if (nHeld == 16) {
			for (int i = 1; i < 16; ++i) held[i - 1] = held[i];
			--nHeld;
		}
		held[nHeld++] = n;
		const int was = note;
		note = pick();
		transposeSemis = note - 60;  // note zero reference: C4 plays the panel's pitch
		if (note != was || nHeld == 1) trigger = true;
	}
	void noteOff(int n) {
		for (int i = 0; i < nHeld; ++i)
			if (held[i] == n) {
				for (int k = i + 1; k < nHeld; ++k) held[k - 1] = held[k];
				--nHeld;
				break;
			}
		const int was = note;
		note = pick();
		if (note >= 0) {
			transposeSemis = note - 60;
			if (note != was) trigger = true;
		} else if (!latchTranspose) {
			transposeSemis = 0.0;
		}
	}
	bool gate() const { return nHeld > 0; }
	void bend(int value14) { bendSemis = bendRange * (double(std::clamp(value14, 0, 16383)) - 8192.0) / 8192.0; }

	// One controller message.
	void cc(int num, int val) {
		num &= 127;
		val = std::clamp(val, 0, 127);
		auto fourteen = [&](int m) { return double((msb[m] << 7) | val) / 16383.0; };
		switch (num) {
			case 4: case 12: case 23: case 24: case 28: case 29:
				msb[num] = val;
				// An MSB alone acts at once; its LSB refines it.
				onPair(num, double(val << 7) / 16383.0);
				break;
			case 36: case 44: case 55: case 56: case 60: case 61:
				onPair(num - 32, fourteen(num - 32));
				break;
			case 91: priority = val <= 42 ? 0 : val <= 85 ? 1 : 2; break;
			case 103: case 104: case 105: case 106: {
				const int k = num - 103;
				den[k] = 16 - val / 8;
				denActive[k] = true;
				denKnobAt[k] = subKnob[k];
				break;
			}
			case 113:
				logic = val < 64 ? 0 : 1;
				logicKnobAt[0] = logicKnob[0];
				logicKnobAt[1] = logicKnob[1];
				break;
			default: break;
		}
	}
	void onPair(int m, double x) {
		switch (m) {
			case 4: offsetSemis[0] = (x - 0.5) * 60.0; break;  // +-2.5 octaves, centre neutral
			case 12: offsetSemis[1] = (x - 0.5) * 60.0; break;
			case 23: eg[0].take(float(x), egKnob[0]); break;
			case 24: eg[1].take(float(x), egKnob[1]); break;
			case 28: eg[2].take(float(x), egKnob[2]); break;
			case 29: eg[3].take(float(x), egKnob[3]); break;
			default: break;
		}
	}
	// A divisor replacement, until its knob moves.
	int denFor(int k, float knob) {
		if (denActive[k] && std::fabs(knob - denKnobAt[k]) > 0.005f) denActive[k] = false;
		return denActive[k] ? std::clamp(den[k], 1, 16) : 0;
	}
	int logicFor(int lane, int knob) {
		if (logic >= 0 && knob != logicKnobAt[lane]) logic = -1;
		return logic;
	}
};

}  // namespace submarinicon
