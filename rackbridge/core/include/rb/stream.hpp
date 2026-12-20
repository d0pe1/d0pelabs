// rackbridge core: the shared stream layout and the Sender (producer side).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

#include "shm.hpp"

namespace rb {

// Buses are one-way: 16 from Rack to Live ("tolive01".."tolive16") and 16 from Live to
// Rack ("torack01".."torack16"), so a direction never competes with the other for a bus.
enum class Dir { ToLive, ToRack };
constexpr int kNumBuses = 16;
inline std::string busStreamName(Dir d, int bus) {
	char b[16];
	std::snprintf(b, sizeof b, "%s%02d", d == Dir::ToLive ? "tolive" : "torack", std::clamp(bus, 1, kNumBuses));
	return b;
}

constexpr uint32_t kMagic = 0x31534252u;  // "RBS1"
constexpr uint32_t kVersion = 1;
constexpr uint32_t kMaxChannels = 16;
constexpr uint32_t kCapacity = 16384;  // frames, power of two
constexpr uint32_t kMask = kCapacity - 1;
constexpr int64_t kStaleNs = 500'000'000;  // a heartbeat older than this means "gone"
constexpr int64_t kBurstGapNs = 250'000;  // a pause this long between calls starts a new host block

inline int64_t nowNs() {
	return std::chrono::duration_cast<std::chrono::nanoseconds>(
	           std::chrono::steady_clock::now().time_since_epoch())
	    .count();
}

// Feature bits in StreamHeader::features. The sync fields live in what version 1
// left as padding: a creator zero-fills the mapping and older builds never touch
// the padding, so an older reader cannot misread them and an older writer leaves
// them zero (no stamp, no lateness). See docs/DESIGN.md, "Sync compensation".
constexpr uint32_t kFeatureBeatStamp = 1u << 0;  // a producer that understands beat stamps opened the stream
constexpr uint32_t kFeatureLateness = 1u << 1;  // a consumer has published a lateness measurement

// Shared layout. Producer and consumer fields sit on separate cache lines.
struct StreamHeader {
	std::atomic<uint32_t> magic;  // set last by the creator
	uint32_t version;
	uint32_t capacity;
	uint32_t maxChannels;

	// sync (producer -> consumers): the musical position of one frame, under a seqlock
	std::atomic<uint32_t> features;  // kFeature* bits (fetch_or)
	std::atomic<uint32_t> stampSeq;  // odd while the producer writes the stamp
	std::atomic<uint64_t> stampFrame;  // stream frame index (same count as writePos)
	std::atomic<double> stampBeat;  // Link beat that frame plays at
	std::atomic<double> stampTempo;  // BPM
	std::atomic<double> stampQuantum;  // beats per bar
	std::atomic<uint32_t> stampValid;  // 0: no Link timing on the producer side
	char pad0[4];

	// producer
	std::atomic<uint64_t> writePos;  // frames written, monotonic over the stream's life
	std::atomic<int64_t> producerNs;  // time of the last write (heartbeat and timing)
	std::atomic<uint64_t> producerToken;  // 0 = no producer
	std::atomic<uint32_t> session;  // bumped on (re)start and format change
	std::atomic<uint32_t> channels;
	std::atomic<double> sampleRate;
	std::atomic<uint32_t> burstFrames;  // frames the producer delivers per host block
	char pad1[64 - 44];

	// consumers
	std::atomic<int64_t> consumerNs;  // heartbeat of any consumer
	// sync (consumers -> producer): measured lateness, one word so several consumers
	// can write it without a lock (last writer wins). High 32 bits: the consumer's
	// clock in ms (truncated; 0 = never), low 32 bits: the lateness in ms as a float.
	std::atomic<uint64_t> lateness;
	char pad2[64 - 16];
};
static_assert(sizeof(StreamHeader) == 192, "layout");
static_assert(offsetof(StreamHeader, features) == 16 && offsetof(StreamHeader, stampValid) == 56, "sync layout");
static_assert(offsetof(StreamHeader, writePos) == 64 && offsetof(StreamHeader, burstFrames) == 104, "v1 layout");
static_assert(offsetof(StreamHeader, consumerNs) == 128 && offsetof(StreamHeader, lateness) == 136, "v1 layout");
static_assert(std::atomic<uint64_t>::is_always_lock_free, "lock-free 64-bit atomics required");
static_assert(std::atomic<double>::is_always_lock_free, "lock-free double atomics required");

constexpr size_t kStreamBytes = sizeof(StreamHeader) + size_t(kCapacity) * kMaxChannels * sizeof(float);

// --- sync fields ------------------------------------------------------------------

// The musical position of one stream frame: frame `frame` is played at Link beat
// `beat`; neighbouring frames are `tempo / 60 / sampleRate` beats apart.
struct BeatStamp {
	uint64_t frame = 0;
	double beat = 0, tempo = 0, quantum = 0;
	bool valid = false;
};

// One producer writes; a seqlock keeps readers from seeing a torn stamp. A writer
// that died mid-write leaves the counter odd; the next write recovers from that.
inline void writeBeatStamp(StreamHeader* h, const BeatStamp& s) {
	const uint32_t q = (h->stampSeq.load(std::memory_order_relaxed) + 1) | 1u;  // odd
	h->stampSeq.store(q, std::memory_order_relaxed);
	std::atomic_thread_fence(std::memory_order_release);
	h->stampFrame.store(s.frame, std::memory_order_relaxed);
	h->stampBeat.store(s.beat, std::memory_order_relaxed);
	h->stampTempo.store(s.tempo, std::memory_order_relaxed);
	h->stampQuantum.store(s.quantum, std::memory_order_relaxed);
	h->stampValid.store(s.valid ? 1u : 0u, std::memory_order_relaxed);
	h->stampSeq.store(q + 1, std::memory_order_release);
}

// False if no stamp-capable producer ever opened the stream, or every try was torn.
inline bool readBeatStamp(const StreamHeader* h, BeatStamp& out) {
	if (!(h->features.load(std::memory_order_relaxed) & kFeatureBeatStamp)) return false;
	for (int i = 0; i < 8; ++i) {
		const uint32_t a = h->stampSeq.load(std::memory_order_acquire);
		if (a & 1u) continue;
		BeatStamp s;
		s.frame = h->stampFrame.load(std::memory_order_relaxed);
		s.beat = h->stampBeat.load(std::memory_order_relaxed);
		s.tempo = h->stampTempo.load(std::memory_order_relaxed);
		s.quantum = h->stampQuantum.load(std::memory_order_relaxed);
		s.valid = h->stampValid.load(std::memory_order_relaxed) != 0;
		std::atomic_thread_fence(std::memory_order_acquire);
		if (h->stampSeq.load(std::memory_order_relaxed) == a) {
			out = s;
			return true;
		}
	}
	return false;
}

inline uint32_t clockMs32(int64_t ns) {
	const uint32_t ms = uint32_t(uint64_t(ns / 1'000'000));
	return ms ? ms : 1u;  // 0 means "never"
}

inline void writeLateness(StreamHeader* h, double ms, int64_t now) {
	const float f = float(ms);
	uint32_t bits;
	std::memcpy(&bits, &f, sizeof bits);
	h->lateness.store((uint64_t(clockMs32(now)) << 32) | bits, std::memory_order_relaxed);
	if (!(h->features.load(std::memory_order_relaxed) & kFeatureLateness))
		h->features.fetch_or(kFeatureLateness, std::memory_order_relaxed);
}

// The last published lateness and its age (ms resolution). False if none was ever published.
inline bool readLateness(const StreamHeader* h, int64_t now, double& ms, int64_t& ageNs) {
	const uint64_t w = h->lateness.load(std::memory_order_relaxed);
	if (!(w >> 32)) return false;
	const uint32_t bits = uint32_t(w);
	float f;
	std::memcpy(&f, &bits, sizeof f);
	if (!std::isfinite(f)) return false;
	ms = f;
	ageNs = int64_t(int32_t(clockMs32(now) - uint32_t(w >> 32))) * 1'000'000;  // wraps every 49 days: fine
	return true;
}

constexpr int64_t kLatenessMaxAgeNs = 2'000'000'000;  // older measurements are ignored

// One mapped stream; shared by Sender and Receiver.
class Stream {
public:
	bool open(const std::string& name) {
		close();
		name_ = SharedMemory::sanitizeName(name);
		if (!shm_.open("rackbridge.v1." + name_, kStreamBytes)) return false;
		h_ = static_cast<StreamHeader*>(shm_.data());
		if (shm_.created()) {
			h_->version = kVersion;
			h_->capacity = kCapacity;
			h_->maxChannels = kMaxChannels;
			h_->magic.store(kMagic, std::memory_order_release);
		} else {
			// The creator may still be initialising: wait up to 100 ms.
			for (int i = 0; i < 100 && h_->magic.load(std::memory_order_acquire) != kMagic; ++i)
				std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		if (h_->magic.load(std::memory_order_acquire) != kMagic || h_->version != kVersion ||
		    h_->capacity != kCapacity || h_->maxChannels != kMaxChannels) {
			close();
			return false;
		}
		data_ = reinterpret_cast<float*>(reinterpret_cast<char*>(shm_.data()) + sizeof(StreamHeader));
		return true;
	}
	void close() {
		shm_.close();
		h_ = nullptr;
		data_ = nullptr;
	}
	bool isOpen() const { return h_ != nullptr; }
	StreamHeader* header() const { return h_; }
	float* data() const { return data_; }
	const std::string& name() const { return name_; }

private:
	SharedMemory shm_;
	StreamHeader* h_ = nullptr;
	float* data_ = nullptr;
	std::string name_;
};

// Producer. open/close/setFormat from any thread but not concurrently with write;
// write* are real-time safe.
class Sender {
public:
	enum class Status { Closed, Ok, NameInUse, Error };

	~Sender() { close(); }

	Status open(const std::string& name, uint32_t channels, double sampleRate, int64_t now = nowNs()) {
		close();
		if (!stream_.open(name)) return status_ = Status::Error;
		token_ = makeToken();
		if (!claim(now)) {
			stream_.close();
			return status_ = Status::NameInUse;
		}
		setFormat(channels, sampleRate, now);
		StreamHeader* h = stream_.header();
		writeBeatStamp(h, BeatStamp{});  // a previous producer's stamp is not ours
		h->features.fetch_or(kFeatureBeatStamp, std::memory_order_relaxed);
		return status_ = Status::Ok;
	}

	void close() {
		if (stream_.isOpen() && status_ == Status::Ok) {
			writeBeatStamp(stream_.header(), BeatStamp{});
			uint64_t mine = token_;
			stream_.header()->producerToken.compare_exchange_strong(mine, 0);
		}
		stream_.close();
		status_ = Status::Closed;
	}

	void setFormat(uint32_t channels, double sampleRate, int64_t now = nowNs()) {
		if (!stream_.isOpen()) return;
		StreamHeader* h = stream_.header();
		channels_ = channels < 1 ? 1 : (channels > kMaxChannels ? kMaxChannels : channels);
		h->channels.store(channels_, std::memory_order_relaxed);
		h->sampleRate.store(sampleRate, std::memory_order_relaxed);
		h->producerNs.store(now, std::memory_order_relaxed);
		h->session.fetch_add(1, std::memory_order_release);
	}

	// One frame of `channels` samples (per-sample producers such as Rack modules).
	void writeFrame(const float* frame, int64_t now = nowNs()) {
		if (status_ != Status::Ok) return;
		StreamHeader* h = stream_.header();
		uint64_t w = h->writePos.load(std::memory_order_relaxed);
		float* dst = stream_.data() + size_t(w & kMask) * kMaxChannels;
		std::memcpy(dst, frame, channels_ * sizeof(float));
		if (now - lastNs_ > kBurstGapNs) {
			// a new host block started: publish how long the last one was
			if (burstAcc_) h->burstFrames.store(burstAcc_, std::memory_order_relaxed);
			burstAcc_ = 0;
		}
		++burstAcc_;
		lastNs_ = now;
		h->producerNs.store(now, std::memory_order_relaxed);
		h->writePos.store(w + 1, std::memory_order_release);
		checkOwnership(now);
	}

	// `frames` frames from per-channel pointers (block producers such as a VST3 plug-in).
	// Channels beyond `numChannels` are written as silence.
	void write(const float* const* in, uint32_t numChannels, uint32_t frames, int64_t now = nowNs()) {
		if (status_ != Status::Ok) return;
		StreamHeader* h = stream_.header();
		uint64_t w = h->writePos.load(std::memory_order_relaxed);
		for (uint32_t i = 0; i < frames; ++i) {
			float* dst = stream_.data() + size_t((w + i) & kMask) * kMaxChannels;
			for (uint32_t c = 0; c < channels_; ++c) dst[c] = c < numChannels && in[c] ? in[c][i] : 0.f;
		}
		if (frames) h->burstFrames.store(frames, std::memory_order_relaxed);
		lastNs_ = now;
		h->producerNs.store(now, std::memory_order_relaxed);
		h->writePos.store(w + frames, std::memory_order_release);
		checkOwnership(now);
	}

	Status status() const { return status_; }
	uint32_t channels() const { return channels_; }
	uint64_t token() const { return token_; }  // this producer's claim on the stream

	// Stream index of the next frame written (for BeatStamp::frame).
	uint64_t nextFrame() const {
		return stream_.isOpen() ? stream_.header()->writePos.load(std::memory_order_relaxed) : 0;
	}
	// Real-time safe. An invalid stamp says "no Link timing here".
	void publishStamp(const BeatStamp& s) {
		if (status_ == Status::Ok) writeBeatStamp(stream_.header(), s);
	}
	// Lateness a consumer measured, if one younger than `maxAgeNs` is there.
	bool lateness(double& ms, int64_t now = nowNs(), int64_t maxAgeNs = kLatenessMaxAgeNs,
	              int64_t* ageNs = nullptr) const {
		if (!stream_.isOpen()) return false;
		int64_t age = 0;
		if (!readLateness(stream_.header(), now, ms, age) || age < -1'000'000 || age >= maxAgeNs) return false;
		if (ageNs) *ageNs = std::max<int64_t>(0, age);
		return true;
	}
	bool consumerConnected(int64_t now = nowNs()) const {
		if (!stream_.isOpen()) return false;
		int64_t c = stream_.header()->consumerNs.load(std::memory_order_relaxed);
		return c != 0 && now - c < kStaleNs;
	}

private:
	bool claim(int64_t now) {
		StreamHeader* h = stream_.header();
		uint64_t cur = h->producerToken.load(std::memory_order_acquire);
		int64_t beat = h->producerNs.load(std::memory_order_relaxed);
		if (cur != 0 && cur != token_ && now - beat < kStaleNs) return false;
		if (!h->producerToken.compare_exchange_strong(cur, token_)) return false;
		h->producerNs.store(now, std::memory_order_relaxed);
		return true;
	}
	void checkOwnership(int64_t) {
		// Another producer took the name over after ours went stale (e.g. Rack paused).
		if ((++writes_ & 1023) == 0 &&
		    stream_.header()->producerToken.load(std::memory_order_relaxed) != token_)
			status_ = Status::NameInUse;
	}
	static uint64_t makeToken() {
		static std::atomic<uint64_t> counter{0};
#ifdef _WIN32
		uint64_t pid = GetCurrentProcessId();
#else
		uint64_t pid = static_cast<uint64_t>(getpid());
#endif
		uint64_t t = static_cast<uint64_t>(nowNs());
		uint64_t x = (pid << 40) ^ (t * 0x9E3779B97F4A7C15ull) ^ (++counter << 20);
		return x ? x : 1;
	}

	Stream stream_;
	Status status_ = Status::Closed;
	uint64_t token_ = 0;
	uint32_t channels_ = 0;
	uint32_t writes_ = 0;
	uint32_t burstAcc_ = 0;
	int64_t lastNs_ = 0;
};

}  // namespace rb
