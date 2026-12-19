// rackbridge VCV Rack plugin: the beat timeline LINK and SEND share.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "timeline.hpp"

#include <atomic>

namespace {
rb::SeqBox<rb::BeatMap> gMap;  // written by the owning LINK only (single writer)
std::atomic<const void*> gOwner{nullptr};

constexpr int kBuses = 16;
std::atomic<double> gLatMs[kBuses + 1];
std::atomic<int64_t> gLatNs[kBuses + 1];  // 0 = never
}  // namespace

bool timelineClaim(const void* owner) {
	const void* cur = gOwner.load(std::memory_order_acquire);
	if (cur == owner) return true;
	if (cur) return false;
	return gOwner.compare_exchange_strong(cur, owner, std::memory_order_acq_rel);
}

void timelineRelease(const void* owner) {
	const void* cur = owner;
	if (gOwner.load(std::memory_order_acquire) != owner) return;
	// The owner's audio thread no longer runs (module destructor), so this write
	// does not race another writer.
	gMap.write(rb::BeatMap{});
	gOwner.compare_exchange_strong(cur, nullptr, std::memory_order_acq_rel);
}

void timelinePublish(const rb::BeatMap& m) { gMap.write(m); }

bool timelineRead(rb::BeatMap& m) { return gMap.read(m); }

void latenessPost(int bus, double ms, int64_t atNs) {
	if (bus < 1 || bus > kBuses) return;
	gLatMs[bus].store(ms, std::memory_order_relaxed);
	gLatNs[bus].store(atNs, std::memory_order_release);
}

bool latenessFreshest(double& ms, int& bus, int64_t& ageNs, int64_t now) {
	int64_t best = 0;
	for (int b = 1; b <= kBuses; ++b) {
		const int64_t t = gLatNs[b].load(std::memory_order_acquire);
		if (t && now - t < rb::kLatenessMaxAgeNs && t > best) {
			best = t;
			bus = b;
			ms = gLatMs[b].load(std::memory_order_relaxed);
		}
	}
	if (!best) return false;
	ageNs = now - best;
	return true;
}
