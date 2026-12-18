// rackbridge core: the Receiver (consumer side) with drift-compensating resampling.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "stream.hpp"

namespace rb {

constexpr double kPi = 3.14159265358979323846;

// Polyphase Kaiser-windowed sinc kernel table, `kTaps` taps, `kPhases` phases
// (plus one guard phase so phase interpolation never reads past the end).
class SincTable {
public:
	static constexpr int kTaps = 64;
	static constexpr int kHalf = kTaps / 2;
	static constexpr int kPhases = 512;

	SincTable() : table_(size_t(kPhases + 1) * kTaps) { build(kCutoff); }
	static constexpr double kCutoff = 0.9;  // -6 dB point; passband to ~0.8, stopband from 1.0

	// `cutoff` relative to the lower of the two Nyquist frequencies (1 = Nyquist).
	// Computes in place: no allocation, but not cheap (~16k kernel evaluations).
	void build(double cutoff, double beta = 10.0) {
		cutoff_ = cutoff;
		const double i0b = besselI0(beta);
		for (int p = 0; p <= kPhases; ++p) {
			double frac = double(p) / kPhases;
			float* h = &table_[size_t(p) * kTaps];
			double sum = 0;
			for (int k = 0; k < kTaps; ++k) {
				// tap k sits at sample index i + k - (kHalf - 1); the read position is i + frac
				double t = double(k - (kHalf - 1)) - frac;
				double x = t / kHalf;
				double w = std::fabs(x) >= 1.0 ? 0.0 : besselI0(beta * std::sqrt(1.0 - x * x)) / i0b;
				double s = t == 0.0 ? 1.0 : std::sin(kPi * cutoff * t) / (kPi * cutoff * t);
				double v = cutoff * s * w;
				h[k] = float(v);
				sum += v;
			}
			for (int k = 0; k < kTaps; ++k) h[k] = float(h[k] / sum);  // unity DC gain per phase
		}
	}
	double cutoff() const { return cutoff_; }

	// Kernel for fractional position `frac` in [0, 1), interpolated between phases.
	void kernel(double frac, float* out) const {
		double fp = frac * kPhases;
		int p = int(fp);
		if (p >= kPhases) p = kPhases - 1;
		float a = float(fp - p);
		const float* h0 = &table_[size_t(p) * kTaps];
		const float* h1 = h0 + kTaps;
		for (int k = 0; k < kTaps; ++k) out[k] = h0[k] + a * (h1[k] - h0[k]);
	}

private:
	static double besselI0(double x) {
		double sum = 1, term = 1, q = x * x / 4;
		for (int k = 1; k < 64; ++k) {
			term *= q / (double(k) * k);
			sum += term;
			if (term < sum * 1e-17) break;
		}
		return sum;
	}
	std::vector<float> table_;
	double cutoff_ = 0;
};

// PI controller on the buffer fill error, producing a relative rate correction.
// Fast while acquiring, then the bandwidth glides down so the locked loop barely
// modulates pitch.
class DriftController {
public:
	// keepDrift: keep the learned clock-rate difference (same two clocks, new start).
	void reset(bool keepDrift = false) {
		eFilt_ = 0;
		if (!keepDrift) integ_ = 0;
		u_ = integ_;
		sinceLock_ = 0;
		first_ = true;
	}
	// `errSec`: buffered audio minus target, in seconds. `dt`: seconds since the last update.
	double update(double errSec, double dt) {
		if (first_) {
			eFilt_ = errSec;
			first_ = false;
			dt = 0;
		}
		dt = std::min(dt, 0.1);
		sinceLock_ += dt;
		const double s = std::exp(-sinceLock_ / kGlideSec);
		const double wn = kWnLock + (kWnAcquire - kWnLock) * s;
		const double tau = kTauLock + (kTauAcquire - kTauLock) * s;
		if (dt > 0) eFilt_ += (errSec - eFilt_) * (1.0 - std::exp(-dt / tau));
		integ_ += wn * wn * eFilt_ * dt;
		integ_ = std::clamp(integ_, -kMaxU, kMaxU);
		u_ = std::clamp(2.0 * kZeta * wn * eFilt_ + integ_, -kMaxU, kMaxU);
		return u_;
	}
	double correction() const { return u_; }
	double filteredError() const { return eFilt_; }

	static constexpr double kWnAcquire = 2 * kPi * 0.2;  // rad/s
	static constexpr double kWnLock = 2 * kPi * 0.01;
	static constexpr double kTauAcquire = 0.05;  // s, error low-pass
	static constexpr double kTauLock = 2.0;
	static constexpr double kGlideSec = 5.0;
	static constexpr double kZeta = 0.8;
	static constexpr double kMaxU = 0.01;  // ±1 %

private:
	double eFilt_ = 0, integ_ = 0, u_ = 0, sinceLock_ = 0;
	bool first_ = true;
};

struct ReceiverStats {
	bool producerAlive = false;
	bool locked = false;  // playing, and the margin is within 1 ms of its target
	uint32_t channels = 0;
	double producerRate = 0;
	double latencyMs = 0;  // average buffered audio (write position minus read position)
	double targetMarginMs = 0;  // headroom the controller aims for at the tightest moment
	double marginMs = 0;  // smallest headroom actually seen over the last second
	double ppm = 0;  // rate correction applied
	uint32_t producerBurst = 0, consumerBurst = 0;  // frames per host block, both sides
	uint32_t underruns = 0, overruns = 0, resyncs = 0;
};

// Consumer. open/close and the setters from a non-audio thread; process() on the
// audio thread. Any number of receivers may follow one stream.
//
// The controlled quantity is the predicted headroom at the tightest moment: just
// before the producer's next block arrives, after the consumer has read its whole
// block. Latency is then the smallest that the two block sizes allow, plus the
// margin.
class Receiver {
public:
	using Kernel = SincTable;

	bool open(const std::string& name) {
		close();
		if (!stream_.open(name)) return false;
		session_ = 0;
		playing_ = false;
		return true;
	}
	void close() {
		stream_.close();
		playing_ = false;
	}
	bool isOpen() const { return stream_.isOpen(); }
	const std::string& name() const { return stream_.name(); }

	// Safety margin on top of the block sizes. In auto mode it starts here and grows
	// by half after every underrun (up to 50 ms).
	void setMarginMs(double ms) { marginMs_.store(std::clamp(ms, 0.1, 50.0)); }
	double marginMs() const { return marginMs_.load(); }
	void setAutoMargin(bool on) { autoMargin_.store(on); }

	// Fills `outChannels` channel buffers with `frames` frames at `consumerRate`.
	// Stream channels beyond outChannels are dropped; missing ones are silent.
	void process(float* const* out, uint32_t outChannels, uint32_t frames, double consumerRate,
	             int64_t now = nowNs()) {
		processChannels(out, 0, outChannels, frames, consumerRate, now);
	}

	// Like process(), but output channel c carries stream channel firstChannel + c
	// (e.g. firstChannel 2 reads the second stereo pair). Stream channels outside the
	// range are dropped; missing ones are silent.
	void processChannels(float* const* out, uint32_t firstChannel, uint32_t outChannels, uint32_t frames,
	                     double consumerRate, int64_t now = nowNs()) {
		blockValid_ = false;
		if (frames == 0) return;
		StreamHeader* h = stream_.header();
		if (!h) {
			silence(out, outChannels, 0, frames);
			return;
		}
		h->consumerNs.store(now, std::memory_order_relaxed);

		const bool burstStart = lastCallNs_ == 0 || now - lastCallNs_ > kBurstGapNs || burstAcc_ >= 8192;
		lastCallNs_ = now;
		if (burstStart) {
			cBurst_ = std::max(burstAcc_, frames);
			burstAcc_ = 0;
		}
		burstAcc_ += frames;

		const uint64_t token = h->producerToken.load(std::memory_order_acquire);
		const int64_t pNs = h->producerNs.load(std::memory_order_relaxed);
		const bool alive = token != 0 && now - pNs < kStaleNs;
		stats_.producerAlive.store(alive, std::memory_order_relaxed);

		uint32_t sess = h->session.load(std::memory_order_acquire);
		if (sess != session_) {
			session_ = sess;
			channels_ = std::min(h->channels.load(std::memory_order_relaxed), kMaxChannels);
			double rate = h->sampleRate.load(std::memory_order_relaxed);
			if (rate != prodRate_) ctl_.reset(false);
			prodRate_ = rate;
			stats_.channels.store(channels_, std::memory_order_relaxed);
			stats_.producerRate.store(prodRate_, std::memory_order_relaxed);
			stopPlaying();
		}
		if (prodRate_ <= 0 || consumerRate <= 0) {
			silence(out, outChannels, 0, frames);
			return;
		}
		if (consumerRate != consRate_) {
			consRate_ = consumerRate;
			ctl_.reset(false);
			stopPlaying();
		}
		const double nominal = prodRate_ / consRate_;
		const double wantCutoff = Kernel::kCutoff * std::min(1.0, 1.0 / nominal);
		if (std::fabs(wantCutoff - kernel_.cutoff()) > 1e-6) kernel_.build(wantCutoff);  // format change only

		if (!alive) {
			stopPlaying();
			silence(out, outChannels, 0, frames);  // nothing left to play: hard stop
			return;
		}

		uint64_t w = h->writePos.load(std::memory_order_acquire);
		if (burstStart) {
			// Producer position at its tightest: the start of its last block, advanced
			// by the time since. This removes the sawtooth of bursty delivery.
			const double pB = std::max<uint32_t>(1, h->burstFrames.load(std::memory_order_relaxed));
			const double ext = std::clamp(double(now - pNs) * 1e-9 * prodRate_, 0.0, 1.5 * pB);
			const double wLow = double(w) - pB + ext;
			const double need = double(cBurst_) * nominal + Kernel::kHalf;  // read during our block
			const double H = marginMs_.load(std::memory_order_relaxed) * 1e-3 * prodRate_;

			if (!playing_) {
				double start = wLow - need - H;
				if (start < double(Kernel::kHalf)) {
					silence(out, outChannels, 0, frames);
					return;
				}
				readPos_ = start;
				ctl_.reset(true);
				playing_ = true;
				gain_ = 0;
				lastUpdateNs_ = now;
				minHeadroom_ = 1e9;
				fillAvg_ = double(w) - readPos_;
				stats_.resyncs.fetch_add(1, std::memory_order_relaxed);
			}
			if (double(w) - readPos_ > double(kCapacity) * 0.75) {
				stats_.overruns.fetch_add(1, std::memory_order_relaxed);
				readPos_ = wLow - need - H;
				ctl_.reset(true);
				stats_.resyncs.fetch_add(1, std::memory_order_relaxed);
			}
			const double head = wLow - (readPos_ + need);
			const double dt = std::min(0.1, double(now - lastUpdateNs_) * 1e-9);
			lastUpdateNs_ = now;
			const double u = ctl_.update((head - H) / prodRate_, dt);
			ratio_ = nominal * (1.0 + u);
			fillAvg_ += ((double(w) - readPos_) - fillAvg_) * (1.0 - std::exp(-dt / 1.0));
			publishStats(H, u, pB, now);
		} else if (!playing_) {
			silence(out, outChannels, 0, frames);  // (re)start only at a block boundary
			return;
		}

		// The first output frame of this call plays source position readPos_ (the
		// kernel is centred on it), so this is what the sync measurement needs.
		blockPos_ = readPos_;
		blockValid_ = true;

		float h32[Kernel::kTaps];
		const float* data = stream_.data();
		for (uint32_t k = 0; k < frames; ++k) {
			int64_t i = int64_t(std::floor(readPos_));
			if (i + Kernel::kHalf > int64_t(w) - 1) {
				w = h->writePos.load(std::memory_order_acquire);
				if (i + Kernel::kHalf > int64_t(w) - 1) {
					stats_.underruns.fetch_add(1, std::memory_order_relaxed);
					if (autoMargin_.load(std::memory_order_relaxed))
						marginMs_.store(std::min(50.0, marginMs_.load() * 1.5));
					stopPlaying();
					silence(out, outChannels, k, frames);
					return;
				}
			}
			double headroom = double(int64_t(w) - 1 - (i + Kernel::kHalf));
			if (headroom < minHeadroom_) minHeadroom_ = headroom;

			kernel_.kernel(readPos_ - double(i), h32);
			const int64_t base = i - (Kernel::kHalf - 1);
			gain_ = std::min(1.f, gain_ + kFadeStep);
			for (uint32_t c = 0; c < outChannels; ++c) {
				const uint32_t sc = firstChannel + c;
				if (sc >= channels_) {
					out[c][k] = 0.f;
					continue;
				}
				float acc = 0.f;
				for (int t = 0; t < Kernel::kTaps; ++t)
					acc += data[size_t(uint64_t(base + t) & kMask) * kMaxChannels + sc] * h32[t];
				out[c][k] = acc * gain_;
			}
			readPos_ += ratio_;
		}
	}

	ReceiverStats stats() const {
		ReceiverStats s;
		s.producerAlive = stats_.producerAlive.load(std::memory_order_relaxed);
		s.locked = stats_.locked.load(std::memory_order_relaxed);
		s.channels = stats_.channels.load(std::memory_order_relaxed);
		s.producerRate = stats_.producerRate.load(std::memory_order_relaxed);
		s.latencyMs = stats_.latencyMs.load(std::memory_order_relaxed);
		s.targetMarginMs = stats_.targetMarginMs.load(std::memory_order_relaxed);
		s.marginMs = stats_.marginMs.load(std::memory_order_relaxed);
		s.ppm = stats_.ppm.load(std::memory_order_relaxed);
		s.producerBurst = stats_.producerBurst.load(std::memory_order_relaxed);
		s.consumerBurst = stats_.consumerBurst.load(std::memory_order_relaxed);
		s.underruns = stats_.underruns.load(std::memory_order_relaxed);
		s.overruns = stats_.overruns.load(std::memory_order_relaxed);
		s.resyncs = stats_.resyncs.load(std::memory_order_relaxed);
		return s;
	}

	static constexpr float kFadeStep = 1.f / 240.f;  // 5 ms fade-in at 48 kHz

	// --- sync (audio thread, same thread as process) ---
	// Source frame (fractional, stream frame index) that the first output frame of the
	// last process call played, and the producer's rate. False if it played silence.
	bool blockSource(double& pos, double& producerRate) const {
		if (!blockValid_) return false;
		pos = blockPos_;
		producerRate = prodRate_;
		return true;
	}
	// The token of the producer now on the stream (0: none).
	uint64_t producerToken() const {
		const StreamHeader* h = stream_.header();
		return h ? h->producerToken.load(std::memory_order_acquire) : 0;
	}
	bool beatStamp(BeatStamp& s) const {
		const StreamHeader* h = stream_.header();
		return h && readBeatStamp(h, s);
	}
	void publishLateness(double ms, int64_t now = nowNs()) {
		if (StreamHeader* h = stream_.header()) writeLateness(h, ms, now);
	}

private:
	void stopPlaying() {
		playing_ = false;
		stats_.locked.store(false, std::memory_order_relaxed);
	}
	static void silence(float* const* out, uint32_t n, uint32_t from, uint32_t to) {
		for (uint32_t c = 0; c < n; ++c)
			for (uint32_t k = from; k < to; ++k) out[c][k] = 0.f;
	}
	void publishStats(double H, double u, double pB, int64_t now) {
		const double ms = 1000.0 / prodRate_;
		stats_.latencyMs.store(fillAvg_ * ms, std::memory_order_relaxed);
		stats_.targetMarginMs.store(H * ms, std::memory_order_relaxed);
		stats_.ppm.store(u * 1e6, std::memory_order_relaxed);
		stats_.producerBurst.store(uint32_t(pB), std::memory_order_relaxed);
		stats_.consumerBurst.store(cBurst_, std::memory_order_relaxed);
		// hysteresis: lock within 1 ms of the target, lose it beyond 3 ms
		const double e = std::fabs(ctl_.filteredError());
		const bool was = stats_.locked.load(std::memory_order_relaxed);
		stats_.locked.store(was ? e < 0.003 : e < 0.001, std::memory_order_relaxed);
		if (now - marginNs_ > 1'000'000'000) {
			stats_.marginMs.store(minHeadroom_ < 1e8 ? minHeadroom_ * ms : 0, std::memory_order_relaxed);
			minHeadroom_ = 1e9;
			marginNs_ = now;
		}
	}

	struct AtomicStats {
		std::atomic<bool> producerAlive{false}, locked{false};
		std::atomic<uint32_t> channels{0}, producerBurst{0}, consumerBurst{0};
		std::atomic<double> producerRate{0}, latencyMs{0}, targetMarginMs{0}, marginMs{0}, ppm{0};
		std::atomic<uint32_t> underruns{0}, overruns{0}, resyncs{0};
	};

	Stream stream_;
	Kernel kernel_;
	DriftController ctl_;
	AtomicStats stats_;
	std::atomic<double> marginMs_{1.5};
	std::atomic<bool> autoMargin_{true};

	// audio-thread state
	uint32_t session_ = 0, channels_ = 0;
	double prodRate_ = 0, consRate_ = 0, ratio_ = 1, readPos_ = 0, fillAvg_ = 0;
	bool playing_ = false, blockValid_ = false;
	double blockPos_ = 0;
	float gain_ = 0;
	int64_t lastCallNs_ = 0, lastUpdateNs_ = 0, marginNs_ = 0;
	uint32_t burstAcc_ = 0, cBurst_ = 0;
	double minHeadroom_ = 1e9;
};

}  // namespace rb
