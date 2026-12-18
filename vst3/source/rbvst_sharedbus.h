// rackbridge VST3: several Send instances in one host process feeding one stream.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A Live track is stereo, so a Send carries one pair. Every Send in this process with
// the same BUS joins one SharedBus; each writes its pair (1/2 .. 15/16) into a ring
// keyed by the host's audio cycle, and the stream gets a frame once every member has
// written it. So pitch, gate and velocity on three tracks stay sample-aligned.
//
// Which cycle a call belongs to: the host processes all tracks for cycle k before any
// of cycle k+1, in any order and on any thread. A call starts a new cycle when its
// member has already written the current cycle. That alone is exact as long as no
// member skips a cycle. A host time (ProcessContext continuousTimeSamples or
// systemTime) also marks cycles, and then skipped cycles are harmless too, but only if
// the host gives every plug-in the same value within a cycle; hosts are not obliged to
// (latency compensation may shift it per track). So each time source is checked:
// it is trusted after kTrustCycles cycles in which every member brought the same
// value, and dropped at the first disagreement. sync() says what is in use.
// Members that stop being processed for longer than half the ring are ignored, so
// one stuck track never stops the others.
#pragma once

#include <rb/stream.hpp>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <memory>
#include <mutex>

namespace rbvst {

class SharedBus {
public:
	static constexpr int kPairs = 8;
	static constexpr int64_t kRing = 8192;  // frames (power of two)

	enum class Join { Ok, PairInUse, NameInUse, Error };
	enum Clock { kCont = 0, kSys = 1, kNumClocks = 2 };
	enum Sync { kByOrder = 0, kByContTime = 1, kBySysTime = 2 };
	static constexpr int kTrustCycles = 500;

	// The host times one process() call brings (has[k]: the host set it).
	struct HostTime {
		bool has[kNumClocks] = {false, false};
		int64_t t[kNumClocks] = {0, 0};
	};

	// --- non-real-time (worker / setActive) ------------------------------------------

	// The bus object for `bus` in this process, created on first use. Never freed (16 at most).
	static SharedBus& get(int bus) {
		static std::mutex m;
		static std::unique_ptr<SharedBus> buses[17];
		std::lock_guard<std::mutex> lock(m);
		bus = std::clamp(bus, 1, 16);
		if (!buses[bus]) buses[bus].reset(new SharedBus(bus));
		return *buses[bus];
	}

	// Claims `pair` (1..8). The first member opens the stream (it may be held by another
	// process: NameInUse, retried by the caller).
	Join join(int pair, double rate) {
		std::lock_guard<std::mutex> life(life_);
		const int p = std::clamp(pair, 1, kPairs) - 1;
		if (members_[p].active.load()) return Join::PairInUse;
		if (tx_.status() != rb::Sender::Status::Ok) {
			const rb::Sender::Status s = tx_.open(rb::busStreamName(rb::Dir::ToRack, bus_), 2, rate);
			if (s == rb::Sender::Status::NameInUse) return Join::NameInUse;
			if (s != rb::Sender::Status::Ok) return Join::Error;
			rate_ = rate;
		}
		SpinLock lock(spin_);
		Member& m = members_[p];
		m.next = std::max(curStart_, committed_);
		m.lastSeen = curStart_;
		m.active.store(true);
		updateFormat();
		return Join::Ok;
	}

	void leave(int pair) {
		std::lock_guard<std::mutex> life(life_);
		const int p = std::clamp(pair, 1, kPairs) - 1;
		{
			SpinLock lock(spin_);
			members_[p].active.store(false);
			updateFormat();
		}
		bool any = false;
		for (const Member& m : members_) any = any || m.active.load();
		if (!any) {
			SpinLock lock(spin_);
			tx_.close();
			curStart_ = curN_ = committed_ = 0;
			for (int k = 0; k < kNumClocks; ++k) agree_[k] = 0, cycleHas_[k] = false;
			conflicts_ = 0;
			for (float* c : ring_) std::fill_n(c, kRing, 0.f);
		}
	}

	// --- real-time -------------------------------------------------------------------

	// This member's block.
	void process(int pair, const float* l, const float* r, int frames, const HostTime& ht) {
		if (frames <= 0 || frames > kRing / 4) return;
		SpinLock lock(spin_);
		Member& m = members_[std::clamp(pair, 1, kPairs) - 1];
		if (!m.active.load(std::memory_order_relaxed) || tx_.status() != rb::Sender::Status::Ok) return;

		const bool doneThisCycle = curN_ > 0 && m.next >= curStart_ + curN_;
		const int trusted = trustedClock();
		const bool timeMoved = trusted >= 0 && ht.has[trusted] && ht.t[trusted] != cycleT_[trusted];
		const bool newCycle = curN_ == 0 || doneThisCycle || timeMoved;
		if (trusted >= 0 && newCycle && curN_ > 0) {
			// Cross-check a trusted time against the order: the time starting a cycle for a
			// member that has not written the current one is a skipped cycle (rare) or a
			// time that differs per member (every cycle). Too many: drop the time.
			conflicts_ = timeMoved && !doneThisCycle ? conflicts_ + 10 : std::max(0, conflicts_ - 1);
			if (conflicts_ > 100) agree_[trusted] = conflicts_ = 0;
		}
		if (newCycle) {
			if (curN_ > 0) curStart_ += curN_;
			curN_ = frames;
			for (int k = 0; k < kNumClocks; ++k) cycleHas_[k] = ht.has[k], cycleT_[k] = ht.t[k];
		} else {
			// another member's call in the same cycle: does each host time agree?
			for (int k = 0; k < kNumClocks; ++k) {
				const bool same = cycleHas_[k] && ht.has[k] && ht.t[k] == cycleT_[k];
				agree_[k] = same ? std::min(agree_[k] + 1, kTrustCycles) : 0;
			}
		}
		curN_ = std::max<int64_t>(curN_, frames);

		const int64_t pos = curStart_;
		if (pos + frames > committed_) {  // a late joiner's first block may already be sent: skip it
			const int c = 2 * (std::clamp(pair, 1, kPairs) - 1);
			for (int i = 0; i < frames; ++i) {
				const int64_t k = (pos + i) & (kRing - 1);
				ring_[c][k] += l ? l[i] : 0.f;
				ring_[c + 1][k] += r ? r[i] : 0.f;
			}
		}
		m.next = pos + frames;
		m.lastSeen = pos;

		// Send what every active member has written. A member not seen for half the
		// ring is stuck (track off without setActive): it no longer holds the others back.
		int64_t ready = m.next;
		for (Member& o : members_) {
			if (!o.active.load(std::memory_order_relaxed)) continue;
			if (pos - o.lastSeen > kRing / 2) o.next = std::max(o.next, m.next);
			ready = std::min(ready, o.next);
		}
		if (ready > committed_) {
			commit(ready);
		}
	}

	// What marks cycles now (for display).
	Sync sync() const {
		const int k = trustedClock();
		return k == kCont ? kByContTime : (k == kSys ? kBySysTime : kByOrder);
	}
	rb::Sender::Status status() const { return tx_.status(); }
	bool consumerConnected() const { return tx_.consumerConnected(); }

private:
	struct Member {
		std::atomic<bool> active{false};
		int64_t next = 0;  // position after this member's last block
		int64_t lastSeen = 0;  // position of its last block
	};

	// A short busy-wait lock for the audio threads: the work under it is a few
	// hundred sample copies at most, so a waiter spins for microseconds.
	class SpinLock {
	public:
		explicit SpinLock(std::atomic_flag& f) : f_(f) {
			while (f_.test_and_set(std::memory_order_acquire)) {
			}
		}
		~SpinLock() { f_.clear(std::memory_order_release); }

	private:
		std::atomic_flag& f_;
	};

	explicit SharedBus(int bus) : bus_(bus) {
		for (float*& c : ring_) {
			c = new float[kRing];
			std::fill_n(c, kRing, 0.f);
		}
	}

	int trustedClock() const {
		for (int k = 0; k < kNumClocks; ++k)
			if (agree_[k] >= kTrustCycles) return k;
		return -1;
	}

	// Channel count: up to the highest pair in use (under spin_).
	void updateFormat() {
		int hi = 0;
		for (int p = 0; p < kPairs; ++p)
			if (members_[p].active.load()) hi = p + 1;
		if (hi && tx_.status() == rb::Sender::Status::Ok && uint32_t(2 * hi) != tx_.channels())
			tx_.setFormat(uint32_t(2 * hi), rate_);
	}

	// Frames [committed_, upTo) go to the stream, then their ring slots are cleared.
	void commit(int64_t upTo) {
		if (upTo - committed_ > kRing / 2) committed_ = upTo - kRing / 2;  // never send more than the ring holds
		while (committed_ < upTo) {
			const int64_t k = committed_ & (kRing - 1);
			const int64_t n = std::min(upTo - committed_, kRing - k);
			const float* src[2 * kPairs];
			for (int c = 0; c < 2 * kPairs; ++c) src[c] = ring_[c] + k;
			tx_.write(src, 2 * kPairs, uint32_t(n));
			for (float* c : ring_) std::fill_n(c + k, n, 0.f);
			committed_ += n;
		}
	}

	const int bus_;
	std::mutex life_;
	std::atomic_flag spin_ = ATOMIC_FLAG_INIT;
	rb::Sender tx_;
	double rate_ = 48000;
	Member members_[kPairs];
	float* ring_[2 * kPairs];
	int64_t curStart_ = 0, curN_ = 0, committed_ = 0;
	// host times of the current cycle's first call, and how long each has agreed
	bool cycleHas_[kNumClocks] = {false, false};
	int64_t cycleT_[kNumClocks] = {0, 0};
	int agree_[kNumClocks] = {0, 0};
	int conflicts_ = 0;  // leaky count of order/time disagreements while a time is trusted
};

}  // namespace rbvst
