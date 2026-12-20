// MINOTAUR instrument: the sequencer engine wired to the voice with the reference normals.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// What the Rack module (M3) will run per sample, and what the headless renderer runs now.
// Normals (manual p. 34, 43-45, 58): the sequencer trigger mix and TRIGGER fire EG1 and EG2;
// a patched EG2 TRIG takes EG2 away from them. SEQ1 CV feeds VCO pitch and FOLD, SEQ2 CV feeds
// MOD pitch and CUTOFF, each through its own AMT knob.
#pragma once
#include "clock.hpp"
#include "voice.hpp"

namespace minotaur {

struct InstrumentIn {
	SeqFrameIn seq;
	VoiceIn voice;          // its eg*Trig and seq*Cv are filled in here
	float trigger = 0.f;    // TRIGGER jack
	bool triggerButton = false;
	bool eg2TrigPatched = false;
	float eg2Trig = 0.f;
};

struct InstrumentOut {
	SeqFrameOut seq;
	VoiceOut voice;
};

class Instrument {
public:
	SeqEngine engine;
	Voice voice;
	SeqParams seqParams;
	VoiceParams voiceParams;

	explicit Instrument(uint64_t seed = 1, float sampleRate = 48000.f) : engine(seed, sampleRate) {
		voice.sampleRate = sampleRate;
		engine.seq.setMode(SeqMode::Minotaur16); // MINOTAUR's default; Classic is the opt-in
	}
	void setSampleRate(float sr) {
		voice.sampleRate = sr;
		engine.sampleRate = sr;
	}

	void process(InstrumentIn& in, InstrumentOut& out) {
		processSeq(in, out);
		processVoice(in, out);
	}
	// The two halves of one sample, so a caller can apply what this sample's steps decided
	// (parameter locks) to voiceParams before the voice runs: same sample, spec §4.1 item 6.
	void processSeq(InstrumentIn& in, InstrumentOut& out) { engine.process(in.seq, seqParams, out.seq); }
	void processVoice(InstrumentIn& in, InstrumentOut& out) {
		const bool manual = trigSchmitt.process(in.trigger) || in.triggerButton;
		float common = out.seq.egVelocity;
		if (manual) common = 1.f;
		in.voice.eg1Trig = common;
		in.voice.eg2Trig = in.eg2TrigPatched ? (eg2Schmitt.process(in.eg2Trig) ? 1.f : 0.f) : common;
		in.voice.seq1Cv = out.seq.cv[0];
		in.voice.seq2Cv = out.seq.cv[1];
		out.voice = voice.process(voiceParams, in.voice);
	}

private:
	Schmitt trigSchmitt, eg2Schmitt;
};

} // namespace minotaur
