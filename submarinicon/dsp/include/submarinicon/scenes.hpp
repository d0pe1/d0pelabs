// SUBMARINICON factory scenes: DIVIDE (the reference topology) and the study's
// dub scenes (DESIGN.md §5, §12.2). Shared by the tests, the render tool and
// the Rack module's Initialize / preset menu.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cmath>

#include <submarinicon/instrument.hpp>

namespace submarinicon {

// The knob position in the middle of a denominator's cell.
inline float knobForDen(int d) { return (16.f - float(d)) / 16.f + 1.f / 32.f; }

// DIVIDE: single notes at all six anchors through the mixer, ladder and VCA;
// both parents at 660 Hz with 12 / 5 and 6 / 4, the four rhythms routed.
inline Params divideScene() {
	Params p;
	for (int g = 0; g < kGroups; ++g) {
		p.group[g].freq = parentKnobFor(660.0);
		p.group[g].wave = Wave::Saw;
	}
	p.group[0].sub[0] = knobForDen(12);
	p.group[0].sub[1] = knobForDen(5);
	p.group[1].sub[0] = knobForDen(6);
	p.group[1].sub[1] = knobForDen(4);
	for (int s = 0; s < kSlots; ++s) {
		p.slot[s] = SlotParams{};
		p.slot[s].engine = Engine::Divide;
		p.slot[s].dest = Dest::Classic;
		p.slot[s].level = (s % 3 == 0) ? 0.f : 0.5f;  // parents muted: they stay the tuning reference
	}
	p.rhythm[0] = knobForDen(4);
	p.rhythm[1] = knobForDen(3);
	p.rhythm[2] = knobForDen(5);
	p.rhythm[3] = knobForDen(8);
	p.routes[0] = 1u | 2u;
	p.routes[1] = 4u | 8u;
	p.cutoff = 0.62f;
	p.resonance = 0.2f;
	p.vcfDepth = 0.25f;
	p.vcfDecay = 0.35f;
	p.vcaDecay = 0.45f;
	p.autoRhythm = -1;
	p.dry = 1.f;
	p.ret = 0.f;
	return p;
}

// The 145 BPM study (render.js): `pass` 1..5 is Dividers, Minor 9,
// Wavetable, Unison, Dub sends. A1 is the 55 Hz centred bass on R1 (tick 2
// mod 4), the upper stab is B1 on R2 /3 or R3 /5, R4 /8 accents.
inline Params dubScene(int pass = 5) {
	Params p;
	p.bpm = 145.f;
	p.rhythm[0] = knobForDen(4);
	p.rhythm[1] = knobForDen(3);
	p.rhythm[2] = knobForDen(5);
	p.rhythm[3] = knobForDen(8);
	p.rhythmPhase[0] = 2;
	p.routes[0] = 1u;
	p.routes[1] = 2u | 4u;
	p.accentRhythm = 3;
	for (int g = 0; g < kGroups; ++g) {
		p.group[g].freq = parentKnobFor(660.0);
		p.group[g].wave = Wave::Saw;
	}
	p.group[0].sub[0] = knobForDen(12);
	p.group[0].sub[1] = knobForDen(5);
	p.group[1].sub[0] = knobForDen(6);
	p.group[1].sub[1] = knobForDen(4);
	// Lane B transposes the B group: steps 0, 0, +5, -2 semitones.
	p.group[1].assignParent = true;
	p.group[1].steps[2] = 5.f / 12.f;
	p.group[1].steps[3] = -2.f / 12.f;
	p.range = 0;
	p.grid = Grid::Free;
	for (int s = 0; s < kSlots; ++s) {
		p.slot[s] = SlotParams{};
		p.slot[s].engine = Engine::Off;
		p.slot[s].level = 0.f;
	}
	SlotParams& bass = p.slot[1];
	bass.engine = Engine::Sine;
	bass.dest = Dest::Bass;
	bass.level = 1.f;
	bass.strike = StrikeSrc::LaneA;
	bass.decay = 0.68f;
	SlotParams& stab = p.slot[4];
	stab.engine = pass >= 3 ? Engine::Table : Engine::SawVa;
	stab.dest = Dest::Stab;
	stab.level = 1.f;
	stab.strike = StrikeSrc::LaneB;
	stab.shape = pass >= 2 ? Min9 : Single;
	stab.copies = pass >= 4 ? 5 : 1;
	stab.detuneCents = 8.f;
	stab.width = 0.78f;
	stab.position = 0.35f;
	stab.scan = 0.46f;
	stab.decay = 0.63f;
	stab.answerShape = -1;
	stab.answerRhythm = 2;
	if (pass == 1) {
		// The raw comparison: B1, B2 and 660/5 (B0 brought down to /5) on saws.
		for (int s : {3, 5}) {
			p.slot[s] = stab;
			p.slot[s].shape = Single;
		}
		p.slot[3].transpose = float(-12.0 * std::log2(5.0));
	}
	p.stabCutoffHz = 382.f;
	p.stabEnvOct = 3.19f;
	p.stabRes = 0.35f;
	p.delaySync = true;
	p.delaySixteenths = 3;
	p.feedback = 0.64f;
	p.cross = 1.f;
	p.hpHz = 205.f;
	p.lpHz = 3900.f;
	p.ret = 0.66f;
	p.dry = 0.88f;
	p.autoRhythm = pass == 5 ? 2 : -1;
	p.main = 0.78f;
	// The classic path is silent in the dub scenes.
	p.volume = 0.f;
	return p;
}

}  // namespace submarinicon
