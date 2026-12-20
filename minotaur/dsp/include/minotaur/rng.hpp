// MINOTAUR deterministic random streams (spec §5.2).
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Algorithm "pcg32-v1": PCG-XSH-RR 64/32 (M. O'Neill), seeded per named stream from
// {baseSeed, tag} through FNV-1a and SplitMix64. Frozen: changing any of this changes
// every saved patch's future, so a new algorithm gets a new id instead.
#pragma once
#include <cstdint>

namespace minotaur {

constexpr const char* kRngAlgorithm = "pcg32-v1";

constexpr uint64_t fnv1a64(const char* s) {
	uint64_t h = 0xcbf29ce484222325ull;
	while (*s) {
		h ^= uint8_t(*s++);
		h *= 0x100000001b3ull;
	}
	return h;
}

constexpr uint64_t splitmix64(uint64_t x) {
	x += 0x9e3779b97f4a7c15ull;
	x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
	x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
	return x ^ (x >> 31);
}

struct Pcg32 {
	uint64_t state = 0x853c49e6748fea9bull;
	uint64_t inc = 0xda3e39cb94b95bdbull;

	void seed(uint64_t initState, uint64_t initSeq) {
		state = 0;
		inc = (initSeq << 1) | 1u;
		next();
		state += initState;
		next();
	}
	// One named stream of a patch: same baseSeed + tag, same numbers, on any platform.
	void seedStream(uint64_t baseSeed, const char* tag) {
		uint64_t s = splitmix64(baseSeed ^ fnv1a64(tag));
		seed(s, splitmix64(s + 1));
	}
	uint32_t next() {
		uint64_t old = state;
		state = old * 6364136223846793005ull + inc;
		uint32_t xorshifted = uint32_t(((old >> 18) ^ old) >> 27);
		uint32_t rot = uint32_t(old >> 59);
		return (xorshifted >> rot) | (xorshifted << ((32u - rot) & 31u));
	}
	// Uniform in [0, 1): 24 bits, exact in float.
	float uniform() { return float(next() >> 8) * (1.f / 16777216.f); }
	// Uniform in [-5, +5) V: a new stored CV.
	float voltage() { return uniform() * 10.f - 5.f; }
};

} // namespace minotaur
