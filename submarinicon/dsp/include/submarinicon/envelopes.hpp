// SUBMARINICON contours: the reference attack-decay state machine (each one
// refuses triggers during its own attack), the EG mode ON / OFF / HELD, and
// the dub strike contour that restarts on every accepted strike
// (DESIGN.md §1.2, §8.1, §8.2).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cmath>

namespace submarinicon {

constexpr double kLn1000 = 6.907755278982137;

// Log-time knob maps: attack 1 ms..10 s, decay 5 ms..10 s.
inline double attackSeconds(float knob) { return 0.001 * std::pow(10000.0, double(std::clamp(knob, 0.f, 1.f))); }
inline double decaySeconds(float knob) { return 0.005 * std::pow(2000.0, double(std::clamp(knob, 0.f, 1.f))); }

// Attack ramps from the current level to 1 in A samples; a trigger during
// Attack is consumed; the peak holds while the gate stays high; decay falls
// 60 dB in D samples from where it starts and snaps to zero. A fresh trigger
// during decay restarts at the current level.
struct Contour {
	enum Stage { Idle, Attack, Hold, Decay };
	Stage stage = Idle;
	double env = 0.0, start = 0.0;
	int age = 0, span = 1;

	// Returns true when the trigger was accepted.
	bool trigger(int attackSamples) {
		if (stage == Attack) return false;
		stage = Attack;
		age = 0;
		start = env;
		span = std::max(attackSamples, 1);
		return true;
	}
	double process(bool gate, int decaySamples) {
		if (stage == Hold && !gate) {
			stage = Decay;
			age = 0;
			start = env;
			span = std::max(decaySamples, 1);
		}
		if (stage == Attack) {
			env = start + (1.0 - start) * (double(++age) / span);
			if (age >= span) {
				env = 1.0;
				stage = gate ? Hold : Decay;
				age = 0;
				start = 1.0;
				span = std::max(decaySamples, 1);
			}
		} else if (stage == Decay) {
			env = start * std::exp(-kLn1000 * (double(++age) / span));
			if (age >= span) {
				stage = Idle;
				env = 0.0;
			}
		}
		return env;
	}
	void clear() { *this = Contour{}; }
};

enum class EgMode : int { On = 0, Off, Held };

// The reference pair: filter and amplifier contours with independent
// attack inhibits, one shared request bus.
struct ContourPair {
	Contour vcf, vca;
	bool heldLast = false;
	struct Out {
		double vcf = 0.0, vca = 0.0;
		bool acceptedVcf = false, acceptedVca = false;
	};
	// `seqRequest`: an accepted sequencer event; `manual`: button or TRIGGER
	// jack edge; `manualGate`: the button held (OFF mode uses it as a gate).
	Out process(EgMode mode, bool seqRequest, bool manual, bool manualGate, int aF, int dF, int aA, int dA) {
		Out o;
		bool req = false, gate = false;
		switch (mode) {
			case EgMode::On: req = seqRequest || manual; break;
			case EgMode::Off:
				req = manual;
				gate = manualGate;
				break;
			case EgMode::Held:
				// Both rise and hold at peak; the button and jack are ignored.
				req = !heldLast;
				gate = true;
				break;
		}
		// Leaving HELD: the gate drops (unless OFF's button is held), both release.
		heldLast = mode == EgMode::Held;
		if (req) {
			o.acceptedVcf = vcf.trigger(aF);
			o.acceptedVca = vca.trigger(aA);
		}
		o.vcf = vcf.process(gate, dF);
		o.vca = vca.process(gate, dA);
		return o;
	}
};

// The dub strike contour: restarts from its current value on every strike
// (Strike) or obeys the attack inhibit (Classic). Exponential-ish attack in
// a few ms, then a 60 dB decay over D.
struct StrikeContour {
	Contour c;
	bool classic = false;
	bool strike(int attackSamples) {
		if (!classic && c.stage == Contour::Attack) c.stage = Contour::Idle;  // restart from here
		return c.trigger(attackSamples);
	}
	double process(int decaySamples) { return c.process(false, decaySamples); }
};

}  // namespace submarinicon
