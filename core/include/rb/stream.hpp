// rackbridge core: the shared stream layout and the Sender (producer side).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <string>
#include <thread>

#include "shm.hpp"

namespace rb {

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

// Shared layout. Producer and consumer fields sit on separate cache lines.
struct StreamHeader {
	std::atomic<uint32_t> magic;  // set last by the creator
	uint32_t version;
	uint32_t capacity;
	uint32_t maxChannels;
	char pad0[64 - 16];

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
	char pad2[64 - 8];
};
static_assert(sizeof(StreamHeader) == 192, "layout");
static_assert(std::atomic<uint64_t>::is_always_lock_free, "lock-free 64-bit atomics required");
static_assert(std::atomic<double>::is_always_lock_free, "lock-free double atomics required");

constexpr size_t kStreamBytes = sizeof(StreamHeader) + size_t(kCapacity) * kMaxChannels * sizeof(float);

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
		return status_ = Status::Ok;
	}

	void close() {
		if (stream_.isOpen() && status_ == Status::Ok) {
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
