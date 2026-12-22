// RACKTRAVOX control delays (DESIGN.md §9.5): each destination's control is delayed after routing
// and before its band VCA, so the carrier stays in the present. Clock tracking for sync mode.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace racktravox {

constexpr float kMaxDelaySec = 0.5f;

// One lane: 32-bit ring, linear-interpolated reads, write before read (a zero tap is the input).
// A tap change crossfades the old and new tap over 10 ms instead of sweeping the timeline.
class ControlDelay {
public:
	// Allocates; call outside the audio callback.
	void setSampleRate(float fs) {
		size_ = (int)std::ceil(kMaxDelaySec * fs) + 8;
		buf_.assign(size_, 0.f);
		xfStep_ = 1.f / (0.010f * fs);
		reset();
	}
	// Clears the logical history: reads older than the last reset return 0.
	void reset() {
		w_ = 0;
		written_ = 0;
		cur_ = old_ = 0.f;
		xf_ = 1.f;
		fresh_ = true;
	}
	float process(float x, float tapSamples) {
		w_ = (w_ + 1) % size_;
		buf_[w_] = x;
		written_++;
		tapSamples = std::min(std::max(tapSamples, 0.f), (float)(size_ - 4));
		if (fresh_) { cur_ = old_ = tapSamples; fresh_ = false; }  // a new line starts at its tap: no leak
		else if (xf_ >= 1.f && std::fabs(tapSamples - cur_) > 1e-3f) { old_ = cur_; cur_ = tapSamples; xf_ = 0.f; }
		float y = read(cur_);
		if (xf_ < 1.f) {
			float o = read(old_);
			y = o + xf_ * (y - o);
			xf_ = std::min(1.f, xf_ + xfStep_);
		}
		return y;
	}
	float tap() const { return cur_; }

private:
	float read(float tap) const {
		if (tap <= 0.f) return buf_[w_];
		int i = (int)tap;
		float f = tap - (float)i;
		float a = at(i), b = at(i + 1);
		return a + f * (b - a);
	}
	float at(int back) const {
		if ((int64_t)back >= written_) return 0.f;  // before the last reset: silence, not stale history
		int k = w_ - back;
		if (k < 0) k += size_;
		return buf_[k];
	}
	std::vector<float> buf_ = std::vector<float>(8, 0.f);
	int size_ = 8, w_ = 0;
	int64_t written_ = 0;
	float cur_ = 0.f, old_ = 0.f, xf_ = 1.f, xfStep_ = 1.f;
	bool fresh_ = true;
};

// Tempo from an external clock: beat = measured edge period x PPQN. 120 BPM before lock;
// the last tempo is held when the clock stops. reset() is the ordinary-load reset: it unlocks and
// restores the 120 BPM default. rearm() is the RESET-jack flush: it only re-arms edge tracking
// (edges in the first 1 ms after RESET are ignored) and keeps the lock and the last tempo.
class ClockTracker {
public:
	float bpm = 120.f;
	bool locked = false;

	void setSampleRate(float fs) { fs_ = fs; }
	// Ordinary load / sample-rate change: unlock and restore the 120 BPM default.
	void reset() { rearm(); locked = false; bpm = 120.f; }
	// RESET jack: re-arm edge tracking only; the lock and last tempo are kept.
	void rearm() { sinceEdge_ = 0; haveEdge_ = false; ignore_ = (int)std::lround(0.001f * fs_); }
	void process(bool edge, int ppqn) {
		sinceEdge_++;
		if (ignore_ > 0) { ignore_--; return; }
		if (!edge) return;
		if (haveEdge_) {
			double b = 60.0 * fs_ / ((double)sinceEdge_ * std::max(ppqn, 1));
			if (b >= 20.0 && b <= 400.0) { bpm = (float)b; locked = true; }
		}
		haveEdge_ = true;
		sinceEdge_ = 0;
	}
	// One sixteenth in samples: Fs * 60 / (4 * BPM).
	double sixteenth() const { return fs_ * 60.0 / (4.0 * bpm); }

private:
	float fs_ = 48000.f;
	int64_t sinceEdge_ = 0;
	bool haveEdge_ = false;
	int ignore_ = 0;
};

}  // namespace racktravox
