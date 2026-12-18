// rackbridge: clock pulses derived from a Link beat position.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cmath>
#include <cstdint>

namespace rb {

// One clock output at `rate` ticks per beat (fractional rates divide: 0.25 = every
// 4 beats). Ticks sit at the multiples of 1/rate on the session's beat line, so every
// output, whatever its rate, is phase-locked to the Link timeline (no PLL, no lag on
// tempo changes).
//
// Counting sequencers (a 32 PPQN step sequencer, a clock divider) must get every tick
// exactly once, so:
// - ticks count forward only: a small step back of the beat (a peer nudging the
//   timeline) fires nothing twice; a step back of more than a quarter beat is a
//   relocation and re-arms;
// - a start (or relocation) within a quarter beat after a beat counts from that beat:
//   ticks the late start announcement already skipped are played as a quick burst
//   (1 ms high / 1 ms low each, at most kMaxOwed) so the sequencer lands on the right
//   step instead of one tick late for good;
// - changing the rate, stopping, or the first call re-arm without a pulse.
// A normal tick is a 50 % gate; a burst tick is a 1 ms trigger.
class ClockEdge {
public:
	static constexpr double kBurstSec = 1e-3;
	static constexpr int kMaxOwed = 16;

	bool process(double beat, bool run, double rate, double dt) {
		const double tick = beat * rate;
		const int64_t idx = int64_t(std::floor(tick));
		const double frac = tick - std::floor(tick);
		if (!armed_ || !run || rate != rate_) {
			// first call, stopped, or a new rate: no pulse, wait for the next tick
			armed_ = true;
			rate_ = rate;
			last_ = idx;
			owed_ = 0;
			state_ = Idle;
		} else if (beat < lastBeat_ - 0.25 || !lastRun_) {
			// just started or relocated: count from the beat we are near, if any
			const double fb = std::floor(beat);
			const double from = beat - fb < 0.25 ? fb : beat;
			last_ = int64_t(std::ceil(from * rate - 1e-9)) - 1;
			owed_ = 0;
			if (state_ == Gate || state_ == BurstHigh) {
				state_ = BurstLow;  // a gate is high: drop it first, so the next tick is an edge
				timer_ = kBurstSec;
			}
		}
		lastBeat_ = beat;
		lastRun_ = run;
		if (run && idx > last_) {
			const int64_t owed = owed_ + (idx - last_);
			owed_ = int(owed > kMaxOwed ? kMaxOwed : owed);
			last_ = idx;
		}
		switch (state_) {
		case Gate:
			if (idx == gateTick_ && frac < 0.5) return true;
			state_ = Idle;
			break;
		case BurstHigh:
			if ((timer_ -= dt) > 0) return true;
			state_ = BurstLow;
			timer_ = kBurstSec;
			return false;
		case BurstLow:
			if ((timer_ -= dt) > 0) return false;
			state_ = Idle;
			break;
		case Idle:
			break;
		}
		if (owed_ == 0) return false;
		if (owed_ == 1 && idx == last_ && frac < 0.5) {
			// the normal case: this tick's gate
			owed_ = 0;
			state_ = Gate;
			gateTick_ = idx;
			return true;
		}
		--owed_;  // catching up: a short trigger
		state_ = BurstHigh;
		timer_ = kBurstSec;
		return true;
	}

private:
	enum State { Idle, Gate, BurstHigh, BurstLow };
	State state_ = Idle;
	bool armed_ = false, lastRun_ = false;
	double rate_ = 0, lastBeat_ = 0, timer_ = 0;
	int64_t last_ = 0, gateTick_ = 0;
	int owed_ = 0;
};

}  // namespace rb
