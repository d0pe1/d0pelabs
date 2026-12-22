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
		p.slot[s].level = (s % 3 == 0) ? 0.f : 0.8f;  // parents muted: they stay the tuning reference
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
	p.volume = 1.f;
	p.drive = 1.6f;
	p.main = 1.f;
	return p;
}

// The 145 BPM study (render.js), kept for the tests and the render tool; the
// rootless chords and moving roots are the study's, not a preset.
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
	stab.shape = pass >= 2 ? Min9NoRoot : Single;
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

// ---- Playable presets (presets/SUBMARINICON, and the module's defaults) ----

// Dub techno chord: a minor 7 stab on A over the 55 Hz A bass, every dotted
// eighth (R2 /3), each stab into the 3/16 echo. Root and bass stay together.
inline Params dubTechnoScene() {
	Params p = dubScene(5);
	p.bpm = 122.f;
	p.group[1].assignParent = false;
	for (float& v : p.group[1].steps) v = 0.f;
	p.routes[1] = 2u;          // R2 only
	p.autoRhythm = 1;          // every stab is thrown
	SlotParams& st = p.slot[4];
	st.shape = Minor7;
	st.answerShape = -1;
	st.copies = 3;
	st.detuneCents = 6.f;
	st.width = 0.6f;
	st.position = 0.3f;
	st.scan = 0.35f;
	st.decay = 0.8f;
	p.feedback = 0.58f;
	p.ret = 0.6f;
	p.dry = 0.8f;
	p.stabCutoffHz = 420.f;
	p.stabEnvOct = 3.f;
	p.stabRes = 0.3f;
	return p;
}

// Minor 9 wash: a question and an answer. The minor 9 on beat 1 (R2 /16), the
// minor 11 on beat 3 (R3 /16, offset 8 sixteenths), the echo in between; Lead
// moves the voices to the nearest notes of the answer (no slide).
inline Params minorWashScene() {
	Params p = dubTechnoScene();
	p.rhythm[1] = knobForDen(16);
	p.rhythm[2] = knobForDen(16);
	p.rhythmPhase[1] = 0;
	p.rhythmPhase[2] = 8;
	p.routes[1] = 2u | 4u;
	p.autoRhythm = 2;
	SlotParams& st = p.slot[4];
	st.shape = Minor9;
	st.answerShape = Minor11;
	st.answerRhythm = 2;
	st.copies = 5;
	st.detuneCents = 10.f;
	st.width = 0.85f;
	st.decay = 1.6f;
	st.change = Change::Lead;
	st.leadGlide = 0.f;
	p.feedback = 0.7f;
	p.ret = 0.7f;
	p.delaySixteenths = 6;
	return p;
}

// Modal chords: a struck minor 7, ringing like tuned metal bars.
inline Params modalScene() {
	Params p = dubTechnoScene();
	SlotParams& st = p.slot[4];
	st.engine = Engine::Modal;
	st.copies = 1;
	st.decay = 1.2f;
	st.modalMaterial = 0.55f;
	st.modalStrike = 0.25f;
	st.modalDamping = 0.4f;
	p.stabCutoffHz = 2500.f;
	p.stabEnvOct = 1.f;
	return p;
}

// PM keys: a minor 9 on two-operator PM, the index falling fast after each strike.
inline Params pmScene() {
	Params p = dubTechnoScene();
	SlotParams& st = p.slot[4];
	st.engine = Engine::Pm;
	st.shape = Minor9;
	st.copies = 1;
	st.pmRatio = 0.5724f;  // 2.01 : 1
	st.pmIndex = 2.2f;
	st.pmIndexDecay = 0.07f;
	st.decay = 0.6f;
	p.stabCutoffHz = 1800.f;
	p.stabEnvOct = 1.5f;
	return p;
}

}  // namespace submarinicon
