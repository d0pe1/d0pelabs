// rackbridge core: beat-sync compensation. Rack stamps the stream with the Link
// beat its frames play at; a receiver in the DAW compares the beat it hears with the
// host's grid and publishes the lateness; Rack's LINK clock integrates it away.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Everything here is plain arithmetic on caller-supplied clocks, so the simulator
// (core/test/test_core.cpp) runs exactly the code the plug-ins run.
#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>

#include "receiver.hpp"

namespace rb {

// `d` wrapped into [-q/2, q/2).
inline double wrapBeats(double d, double q) {
	if (!(q > 0)) return d;
	double r = std::fmod(d + 0.5 * q, q);
	if (r < 0) r += q;
	return r - 0.5 * q;
}

// Host time of a per-sample producer's frames (Rack calls process() once per
// sample, in bursts of one host block). A line `baseUs + (frame - baseFrame) *
// usPerSample`; a pause of more than 250 us between calls marks a block start,
// where the line is compared with the clock. A host can wake late (and then catch
// up with blocks back to back) but never early, so the line follows the EARLY side:
// the smallest block-start error of each 0.5 s window (the lower envelope of the
// wakes) drives a PI loop on both the offset and the rate. Tracking the rate matters:
// an offset-only filter saws against a sample clock that drifts from the system clock
// (0.36 ms peak-to-peak at 256-frame blocks and 150 ppm; this loop stays within about
// 3 samples, see docs/DESIGN.md). A symmetric filter would chase late wakes and move
// the beat back.
class HostLine {
public:
	static constexpr double kWindowUs = 500000.0;
	static constexpr double kKp = 0.25;  // share of the window's error taken into the offset
	static constexpr double kKi = 0.04;  // ... and into the rate (per window length)
	static constexpr double kMaxRate = 2e-3;  // +-2000 ppm

	void reset() { sr_ = 0; }
	// `frame` advances by one per call. Returns true at a host block start (or a jump).
	bool update(int64_t frame, int64_t nowUs, double sampleRate) {
		const int64_t gap = nowUs - lastCallUs_;
		lastCallUs_ = nowUs;
		const double err = double(nowUs) - hostUs(frame);
		bool newBlock = false;
		// (Inside a burst the line runs ahead of the clock by up to one block, so only
		// a block start may count as "early".)
		if (sr_ != sampleRate || err > 100000.0 || (gap > 250 && err < -100000.0)) {
			// first call, new rate, or a stall / host restart: jump
			sr_ = sampleRate;
			rate_ = 0;
			usPerSample_ = 1e6 / sampleRate;
			baseUs_ = double(nowUs);
			baseFrame_ = frame;
			winStartUs_ = double(nowUs);
			winMin_ = 1e300;
			newBlock = true;
		} else if (gap > 250) {
			newBlock = true;
			winMin_ = std::min(winMin_, err);
			if (double(nowUs) - winStartUs_ >= kWindowUs) {
				// Re-anchor at this frame first, so a rate change bends the line here
				// instead of swinging it around an old anchor.
				baseUs_ = hostUs(frame) + kKp * winMin_;
				baseFrame_ = frame;
				rate_ = std::clamp(rate_ + kKi * winMin_ / kWindowUs, -kMaxRate, kMaxRate);
				usPerSample_ = 1e6 / sampleRate * (1.0 + rate_);
				winStartUs_ = double(nowUs);
				winMin_ = 1e300;
			}
		}
		// Keep `baseFrame_` recent so the double stays exact.
		if (frame - baseFrame_ > (int64_t(1) << 24)) {
			baseUs_ += double(frame - baseFrame_) * usPerSample_;
			baseFrame_ = frame;
		}
		return newBlock;
	}
	double hostUs(int64_t frame) const { return baseUs_ + double(frame - baseFrame_) * usPerSample_; }
	double baseUs() const { return baseUs_; }
	int64_t baseFrame() const { return baseFrame_; }
	double usPerSample() const { return usPerSample_; }
	double rate() const { return rate_; }  // learned sample-clock rate error (1e-6 = 1 ppm)

private:
	double sr_ = 0, baseUs_ = 0, usPerSample_ = 0, rate_ = 0;
	double winStartUs_ = 0, winMin_ = 1e300;
	int64_t baseFrame_ = 0, lastCallUs_ = 0;
};

// Frame -> host time -> beat: the one mapping behind LINK's outputs and SEND's
// stamps. Host time comes from a HostLine; the session is linear between two
// captures (Link's beatAtTime is linear in time for one captured session state),
// so it is kept as "beat `refBeat` at host time `refUs`" plus the tempo.
struct BeatMap {
	bool valid = false;  // Link on, with at least one peer
	int64_t baseFrame = 0;
	double baseUs = 0, usPerSample = 0;  // host-time line
	double offsetUs = 0;  // effective offset: manual OFFSET + auto term
	double autoMs = 0;  // the auto term alone (other LINK modules follow it)
	double refUs = 0, refBeat = 0, tempo = 120, quantum = 4;

	void setLine(const HostLine& l) {
		baseFrame = l.baseFrame();
		baseUs = l.baseUs();
		usPerSample = l.usPerSample();
	}
	double hostUs(int64_t frame) const { return baseUs + double(frame - baseFrame) * usPerSample; }
	// The time a frame's beat is evaluated at: its host time plus the offset.
	double evalUs(int64_t frame) const { return hostUs(frame) + offsetUs; }
	double beatAtUs(double us) const { return refBeat + (us - refUs) * tempo / 60e6; }
	double beatAt(int64_t frame) const { return beatAtUs(evalUs(frame)); }
};

// A single-writer seqlock box for a trivially copyable value (readers never block
// the writer and never see a torn value).
template <class T>
class SeqBox {
public:
	void write(const T& v) {
		uint64_t buf[kWords] = {};
		std::memcpy(buf, &v, sizeof(T));
		const uint32_t q = (seq_.load(std::memory_order_relaxed) + 1) | 1u;
		seq_.store(q, std::memory_order_relaxed);
		std::atomic_thread_fence(std::memory_order_release);
		for (size_t i = 0; i < kWords; ++i) w_[i].store(buf[i], std::memory_order_relaxed);
		seq_.store(q + 1, std::memory_order_release);
	}
	// False if never written or torn on every try.
	bool read(T& v) const {
		for (int t = 0; t < 8; ++t) {
			const uint32_t a = seq_.load(std::memory_order_acquire);
			if (a == 0 || (a & 1u)) {
				if (a == 0) return false;
				continue;
			}
			uint64_t buf[kWords];
			for (size_t i = 0; i < kWords; ++i) buf[i] = w_[i].load(std::memory_order_relaxed);
			std::atomic_thread_fence(std::memory_order_acquire);
			if (seq_.load(std::memory_order_relaxed) == a) {
				std::memcpy(&v, buf, sizeof(T));
				return true;
			}
		}
		return false;
	}

private:
	static constexpr size_t kWords = (sizeof(T) + 7) / 8;
	std::atomic<uint32_t> seq_{0};
	std::atomic<uint64_t> w_[kWords] = {};
};

// The auto term of LINK's offset: a slow integrator that drives the measured
// lateness to zero. A deadband keeps it still once it is close, and a slew limit
// keeps clock edges from jumping (2 ms/s is a 0.2 % tempo nudge at most).
class AutoOffset {
public:
	static constexpr double kDeadbandMs = 0.05;  // was 0.3: left ~0.1-0.3 ms uncorrected in Live (2026-12-18)
	static constexpr double kSlewMsPerSec = 2.0;
	static constexpr double kGainPerSec = 0.6;  // ms/s per ms of lateness, below the slew limit
	static constexpr double kMaxMs = 100.0;

	double value() const { return v_; }
	void set(double ms) { v_ = std::clamp(std::isfinite(ms) ? ms : 0.0, 0.0, kMaxMs); }
	// `dt` seconds since the last call. Integrates only while `valid`.
	double update(bool valid, double latenessMs, double dt) {
		if (valid && std::fabs(latenessMs) > kDeadbandMs) {
			const double rate = std::clamp(kGainPerSec * latenessMs, -kSlewMsPerSec, kSlewMsPerSec);
			v_ = std::clamp(v_ + rate * dt, 0.0, kMaxMs);
		}
		return v_;
	}

private:
	double v_ = 0;
};

// Receiver side: once per host block, compares the host's musical position with the
// beat Rack played at the source frame being heard, and publishes the median over
// about a second back through the stream header.
//
// Assumption (docs/DESIGN.md): for a plug-in that reports 0 latency, the host's ppq
// at block start is the grid position at which the block's first sample is heard at
// the main output. Lateness > 0: Rack is heard after the host's grid.
class LatenessMeter {
public:
	static constexpr int64_t kWindowNs = 1'000'000'000;  // median window
	static constexpr int64_t kMinSpanNs = 250'000'000;  // publish once the window covers this
	static constexpr int64_t kPublishNs = 50'000'000;
	static constexpr int64_t kGapNs = 250'000'000;  // a pause this long restarts the window

	void reset() {
		count_ = head_ = nStamps_ = 0;
		lastNs_ = publishedNs_ = 0;
	}

	// After rx.process*() for this block, on the audio thread, while `rx` is open.
	// `hostValid`: transport playing, with a valid tempo and musical position.
	void process(Receiver& rx, bool hostValid, double ppq, double tempo, int64_t now) {
		double pos = 0, rate = 0;
		const bool have = rx.blockSource(pos, rate);
		process(rx, hostValid && have, ppq, tempo, pos, rate, now);
	}
	// The same, with the block's source position taken by the caller (a host that
	// splits a block into several process calls needs the first call's position).
	void process(Receiver& rx, bool valid, double ppq, double tempo, double pos, double rate, int64_t now) {
		BeatStamp st;
		if (!rx.beatStamp(st) || !st.valid || !(st.tempo > 0) || !(st.quantum > 0)) {
			nStamps_ = 0;  // no Link timing on the producer side
		} else if (!nStamps_ || stamps_[(stampHead_ + kStamps - 1) % kStamps].frame != st.frame) {
			stamps_[stampHead_] = st;
			stampHead_ = (stampHead_ + 1) % kStamps;
			nStamps_ = std::min(nStamps_ + 1, kStamps);
		}
		if (!valid || !(tempo > 0) || !nStamps_ || !(rate > 0)) return;
		// The newest stamp at or before the frame heard (exact across a tempo change).
		const BeatStamp* s = nullptr;
		for (int i = 1; i <= nStamps_; ++i) {
			s = &stamps_[(stampHead_ + kStamps - i) % kStamps];
			if (double(s->frame) <= pos) break;
		}
		if (std::fabs(pos - double(s->frame)) > 0.5 * rate) return;  // stale stamp
		const double rackBeat = s->beat + (pos - double(s->frame)) / rate * s->tempo / 60.0;
		const double ms = wrapBeats(ppq - rackBeat, s->quantum) * 60000.0 / tempo;
		add(ms, now);
		if (now - publishedNs_ >= kPublishNs && count_ >= 8 && now - oldestNs() >= kMinSpanNs) {
			const double m = median();
			rx.publishLateness(m, now);
			latestMs_.store(m, std::memory_order_relaxed);
			latestNs_.store(now, std::memory_order_relaxed);
			publishedNs_ = now;
		}
	}

	// The last published median, if younger than `maxAgeNs` (any thread).
	bool latest(double& ms, int64_t now, int64_t maxAgeNs = kLatenessMaxAgeNs) const {
		const int64_t t = latestNs_.load(std::memory_order_relaxed);
		if (!t || now - t > maxAgeNs) return false;
		ms = latestMs_.load(std::memory_order_relaxed);
		return true;
	}

private:
	static constexpr int kMax = 2048;  // samples (one per host block)
	static constexpr int kStamps = 64;

	void add(double ms, int64_t now) {
		if (lastNs_ && now - lastNs_ > kGapNs) count_ = 0;  // transport stopped, stream lost...
		lastNs_ = now;
		while (count_ > 0 && now - oldestNs() > kWindowNs) --count_;
		ms_[head_] = ms;
		ns_[head_] = now;
		head_ = (head_ + 1) % kMax;
		count_ = std::min(count_ + 1, kMax);
	}
	int64_t oldestNs() const { return ns_[(head_ + kMax - count_) % kMax]; }
	double median() {
		for (int i = 0; i < count_; ++i) scratch_[i] = ms_[(head_ + kMax - count_ + i) % kMax];
		const int mid = count_ / 2;
		std::nth_element(scratch_, scratch_ + mid, scratch_ + count_);
		double m = scratch_[mid];
		if (count_ % 2 == 0) m = 0.5 * (m + *std::max_element(scratch_, scratch_ + mid));
		return m;
	}

	double ms_[kMax] = {}, scratch_[kMax] = {};
	int64_t ns_[kMax] = {};
	int count_ = 0, head_ = 0;
	BeatStamp stamps_[kStamps];
	int stampHead_ = 0, nStamps_ = 0;
	int64_t lastNs_ = 0, publishedNs_ = 0;
	std::atomic<double> latestMs_{0};
	std::atomic<int64_t> latestNs_{0};
};

}  // namespace rb
