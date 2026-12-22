// FDAM sequencer: 16 steps of pitch, velocity and gate, four address modes.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Transport follows the DFAM [M]: a clock edge advances and fires the step,
// TRIGGER fires the current step without advancing, ADVANCE moves without
// firing. FDAM additions: 16 steps, length, direction, per-step gates, a reset
// input, and addressing by CV:
//   Clocked       the counter picks the step
//   Direct        CV 0..10 V picks the step (a voltage-addressed lookup table)
//   Offset        counter + CV, wrapped
//   Interpolated  CV picks a fractional position; pitch and velocity blend
//                 between neighbours, the gate is the nearest step's
// A reset arms the counter: the next clock plays step 1, so a reset arriving
// with (or just before) the clock never skips the downbeat.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace fdam {

constexpr int kSteps = 16;

struct Step {
	float pitch = 0.f;    // -5..5 V
	float velocity = 4.5f;  // 0..5 V
	bool gate = true;
	float probability = 1.f;  // 0..1: chance the step fires (rolled once per step, ratchets included)
	int ratchet = 1;          // 1..4 hits, spread evenly across the step
};

enum class Direction { Forward, Backward, Pendulum, Random };
enum class AddressMode { Clocked, Direct, Offset, Interpolated };

struct SeqOut {
	bool trigger = false;  // fire the voice this sample
	int step = 0;          // the step being played (0-based)
	float pitch = 0.f, velocity = 0.f;
	bool gate = false;
};

struct Sequencer {
	Step steps[kSteps];
	int length = kSteps;
	Direction direction = Direction::Forward;
	AddressMode mode = AddressMode::Clocked;

	int counter = 0;
	bool armed = true;  // next clock plays step 0

	void reset() { armed = true; }

	// Measured clock period in samples (0 until two clocks have arrived).
	long clockPeriod() const { return period; }

	// Move one step without firing (the ADVANCE button).
	void advance() { step(); }

	// One sample. `address` is 0..10 V (ignored in Clocked mode).
	SeqOut process(bool clock, bool fireOnly, bool running, float address) {
		SeqOut o;
		if (length < 1) length = 1;
		if (length > kSteps) length = kSteps;
		if (counter >= length) counter %= length;

		// The clock period, for spreading ratchets across a step.
		if (sinceClock >= 0) sinceClock++;  // -1 until the first clock
		bool fire = false;
		// Measure the period on every clock edge, even when stopped, so a
		// resumed step spreads its ratchets at the clock's tempo; a gap over
		// twice the last period is a pause, not a new period.
		if (clock) {
			if (sinceClock > 0 && sinceClock < 20L * 192000L && (period == 0 || sinceClock <= 2 * period))
				period = sinceClock;
			sinceClock = 0;
		}
		if (clock && running) {
			step();
			fire = true;
		}
		if (fireOnly) fire = true;
		if (!running) ratchetLeft = 0;

		const float a = (address < 0.f ? 0.f : (address > 10.f ? 10.f : address)) / 10.f;
		int idx = counter;
		float pitch, vel;
		bool gate;
		switch (mode) {
			case AddressMode::Direct:
				idx = std::min(int(a * length), length - 1);
				break;
			case AddressMode::Offset:
				idx = (counter + std::min(int(a * length), length - 1)) % length;
				break;
			default:
				break;
		}
		if (mode == AddressMode::Interpolated) {
			const float pos = a * float(length - 1);
			const int i0 = int(pos);
			const int i1 = std::min(i0 + 1, length - 1);
			const float t = pos - float(i0);
			pitch = steps[i0].pitch + (steps[i1].pitch - steps[i0].pitch) * t;
			vel = steps[i0].velocity + (steps[i1].velocity - steps[i0].velocity) * t;
			idx = int(pos + 0.5f);
			gate = steps[idx].gate;
		}
		else {
			pitch = steps[idx].pitch;
			vel = steps[idx].velocity;
			gate = steps[idx].gate;
		}
		o.step = idx;
		o.pitch = pitch;
		o.velocity = vel;
		o.gate = gate;

		bool hit = fire && gate;
		if (fire) ratchetLeft = 0;  // a new step cancels what is left of the last one
		if (hit) {
			const Step& s = steps[idx];
			// Probability: only for clocked steps; the TRIGGER button always fires.
			if (!fireOnly && s.probability < 1.f && random01() >= s.probability) hit = false;
			const int r = s.ratchet < 1 ? 1 : (s.ratchet > 4 ? 4 : s.ratchet);
			if (hit && r > 1 && period > 0) {
				ratchetLeft = r - 1;
				ratchetInterval = double(period) / r;
				ratchetTimer = ratchetInterval;
			}
		}
		else if (ratchetLeft > 0) {
			ratchetTimer -= 1.0;
			if (ratchetTimer <= 0.0) {
				hit = true;
				ratchetLeft--;
				ratchetTimer += ratchetInterval;
			}
		}
		o.trigger = hit;
		return o;
	}

  private:
	bool up = true;
	uint32_t rng = 0x2545f491u;
	uint32_t probRng = 0x9e3779b9u;
	long sinceClock = -1, period = 0;
	int ratchetLeft = 0;
	double ratchetInterval = 0, ratchetTimer = 0;

	float random01() {
		probRng ^= probRng << 13;
		probRng ^= probRng >> 17;
		probRng ^= probRng << 5;
		return float(probRng >> 8) / 16777216.f;
	}

	void step() {
		if (armed) {
			armed = false;
			counter = direction == Direction::Backward ? length - 1 : 0;
			up = true;
			return;
		}
		switch (direction) {
			case Direction::Forward:
				counter = (counter + 1) % length;
				break;
			case Direction::Backward:
				counter = (counter + length - 1) % length;
				break;
			case Direction::Pendulum:
				if (length == 1) {
					counter = 0;
					break;
				}
				if (up && counter >= length - 1) up = false;
				else if (!up && counter <= 0) up = true;
				counter += up ? 1 : -1;
				break;
			case Direction::Random: {
				rng ^= rng << 13;
				rng ^= rng >> 17;
				rng ^= rng << 5;
				counter = int(rng % uint32_t(length));
				break;
			}
		}
	}
};

}  // namespace fdam
