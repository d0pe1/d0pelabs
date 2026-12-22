// MINOTAUR sample-domain clocking and transport around the Sequencer kernel.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Everything is decided per sample from sample-indexed edges (spec §4, §6.1); nothing depends
// on the UI or wall-clock time. Reference precedence (manual p. 43-47):
//   master clock = MIDI clock while it pulsed within the last 5 s, else the internal TEMPO
//   SEQ1 clock   = CLOCK 1 jack if patched, else master
//   SEQ2 clock   = CLOCK 2 jack if patched, else whatever SEQ1 gets (CLOCK 1 is normalled to it)
// Per sample: RESET first (so a reset and a clock on the same sample play bit 1), then SEQ1's
// edge, then SEQ2's (spec §4.1).
#pragma once
#include "sequencer.hpp"

namespace minotaur {

// Rising-edge detector with hysteresis. Thresholds per ledger §2.2 [EXT DEFAULT].
struct Schmitt {
	bool high = false;
	float on = 1.f, off = 0.2f;
	// True on the sample the input goes high.
	bool process(float v) {
		if (high) {
			if (v <= off) high = false;
			return false;
		}
		if (v >= on) {
			high = true;
			return true;
		}
		return false;
	}
};

// Phase accumulator in double: a tick each time the phase crosses an integer. Rate changes keep
// the phase, so a tempo edit can neither double nor drop a tick (CLK-004).
struct PhaseClock {
	double phase = 0.0;
	bool process(double ticksPerSecond, double sampleRate) {
		phase += ticksPerSecond / sampleRate;
		if (phase >= 1.0) {
			phase -= double(int64_t(phase));
			return true;
		}
		return false;
	}
};

// Fixed-length gate for TRIG and CLOCK outputs (width [MEASURE], 1 ms [EXT DEFAULT]).
struct Pulse {
	int remaining = 0;
	void fire(int samples) { remaining = samples; }
	bool process() {
		if (remaining <= 0) return false;
		remaining--;
		return true;
	}
};

struct SeqFrameIn {
	float clock[2] = {0.f, 0.f};
	bool clockPatched[2] = {false, false};
	float reset = 0.f; // RESET jack (the button calls SeqEngine::seq.reset() directly)
	float flip[2] = {0.f, 0.f};
	// MIDI, already parsed, on the sample it arrived.
	bool midiClock = false, midiStart = false, midiStop = false, midiContinue = false, midiSongPosZero = false;
	int midiNote = -1;
};

struct SeqParams {
	double tempoHz = 8.0; // internal clock in steps per second (TEMPO range [MEASURE])
	float corrupt[2] = {0.f, 0.f};
	float range[2] = {0.f, 0.f};
	float egTrigMix = 0.5f;
	bool unipolar = false;
	bool resetRecallsBuffer = false; // global setting (p. 46), off by default
	int midiPulsesPerStep = 6;       // MIDI clock division; the manual's 1-16 values are [MEASURE]
	float pulseSeconds = 0.001f;
	float glideFraction = 0.5f;      // [EXT] a glide step slides over this share of the step
};

struct SeqFrameOut {
	TickResult tick[2];
	float cv[2] = {0.f, 0.f};
	float trig[2] = {0.f, 0.f}; // 0 or 5 V
	float clockOut = 0.f;       // 0 or 5 V
	float egVelocity = 0.f;     // >0 on the sample the EGs fire from the sequencers
	bool masterTick = false;
	bool midiClockActive = false;
};

class SeqEngine {
public:
	Sequencer seq;
	double sampleRate = 48000.0;

	explicit SeqEngine(uint64_t seed = 1, double sr = 48000.0) : seq(seed), sampleRate(sr) {}

	void process(const SeqFrameIn& in, const SeqParams& p, SeqFrameOut& out) {
		// MIDI transport (p. 47).
		if (in.midiStart) {
			seq.reset();
			seq.setRunning(true);
			midiPulse = 0;
		}
		if (in.midiStop) seq.setRunning(false);
		if (in.midiContinue) seq.setRunning(true);
		if (in.midiSongPosZero) {
			seq.reset();
			midiPulse = 0;
		}
		if (in.midiNote >= 0) seq.midiNote(in.midiNote);

		// Master clock: MIDI wins while active, else TEMPO.
		bool midiTick = false;
		if (in.midiClock) {
			samplesSinceMidi = 0;
			midiTick = (midiPulse % (p.midiPulsesPerStep < 1 ? 1 : p.midiPulsesPerStep)) == 0;
			midiPulse++;
		} else if (samplesSinceMidi < midiTimeoutSamples()) {
			samplesSinceMidi++;
		}
		bool midiActive = samplesSinceMidi < midiTimeoutSamples();
		bool internalTick = internal.process(p.tempoHz, sampleRate);
		bool master = midiActive ? midiTick : internalTick;

		// RESET before any clock on this sample.
		if (resetIn.process(in.reset)) {
			seq.reset();
			if (p.resetRecallsBuffer) seq.bufferRecall();
		}

		bool edge1 = in.clockPatched[0] ? clockIn[0].process(in.clock[0]) : master;
		bool edge2 = in.clockPatched[1] ? clockIn[1].process(in.clock[1]) : edge1;
		bool edges[2] = {edge1, edge2};
		int pulseLen = int(p.pulseSeconds * sampleRate + 0.5);
		bool fire[2] = {false, false};
		for (int h = 0; h < 2; h++) {
			bool flipEdge = flipIn[h].process(in.flip[h]);
			if (flipEdge) seq.bitFlipEdge(h);
			HeadTiming& ht = timing[h];
			if (!seq.s.running) {
				// Stopped: freeze the interval timer so the stopped time stays out of the
				// next period, and drop any pending repeats (issue #3).
				ht.paused = true;
				ht.ratchetNext = ht.ratchets;
			} else if (ht.since < INT64_MAX / 2) {
				ht.since++;
			}
			out.tick[h] = edges[h] ? seq.tick(h, p.corrupt[h], flipIn[h].high) : TickResult{};
			const TickResult& r = out.tick[h];
			const float target = seq.outputCv(h, p.range[h], p.unipolar);
			if (r.ticked) {
				// The step period: the last interval between this head's edges, or the tempo's
				// until two edges have been seen. Ratchets and glide are timed against it, and
				// the next edge cancels whatever is still pending (spec §4.1 item 7).
				if (ht.seen && !ht.paused) ht.period = ht.since;
				else if (!ht.seen) ht.period = int64_t(sampleRate / (p.tempoHz > 0.01 ? p.tempoHz : 0.01));
				if (ht.period < 1) ht.period = 1;
				ht.seen = true;
				ht.paused = false;
				ht.since = 0;
				ht.ratchets = r.trigger ? r.ratchet : 1;
				ht.ratchetNext = 1;
				ht.glideLen = r.glide ? int64_t(double(ht.period) * p.glideFraction) : 0;
				ht.glideFrom = ht.cvOut;
				fire[h] = r.trigger;
			} else if (seq.s.running && ht.ratchetNext < ht.ratchets &&
			           ht.since >= ht.period * ht.ratchetNext / ht.ratchets) {
				fire[h] = true; // a ratchet repeat
				ht.ratchetNext++;
			}
			if (fire[h]) {
				// A repeat must end before the next one starts: at most half the spacing.
				int64_t spacing = ht.period / (ht.ratchets > 0 ? ht.ratchets : 1);
				trigOut[h].fire(int(spacing / 2 < pulseLen ? (spacing / 2 > 0 ? spacing / 2 : 1) : pulseLen));
			}
			out.trig[h] = trigOut[h].process() ? 5.f : 0.f;
			if (ht.glideLen > 0 && ht.since < ht.glideLen)
				ht.cvOut = ht.glideFrom + (target - ht.glideFrom) * float(double(ht.since) / double(ht.glideLen));
			else
				ht.cvOut = target;
			out.cv[h] = ht.cvOut;
		}
		out.egVelocity = egTriggerVelocity(fire[0], fire[1], p.egTrigMix);
		if (master) clockOut.fire(pulseLen);
		out.clockOut = clockOut.process() ? 5.f : 0.f;
		out.masterTick = master;
		out.midiClockActive = midiActive;
	}

private:
	struct HeadTiming {
		int64_t since = INT64_MAX / 2; // samples since this head's last edge
		int64_t period = 1;            // the last interval between edges
		bool seen = false;
		bool paused = false; // frozen by a stop; the frozen since is not a new period
		int ratchets = 1, ratchetNext = 1;
		int64_t glideLen = 0;
		float glideFrom = 0.f, cvOut = 0.f;
	};
	HeadTiming timing[2];
	PhaseClock internal;
	Schmitt clockIn[2], flipIn[2], resetIn;
	Pulse trigOut[2], clockOut;
	int64_t samplesSinceMidi = INT64_MAX / 2;
	uint32_t midiPulse = 0;
	int64_t midiTimeoutSamples() const { return int64_t(5.0 * sampleRate); }
};

} // namespace minotaur
