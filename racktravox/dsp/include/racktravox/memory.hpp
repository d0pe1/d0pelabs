// RACKTRAVOX envelope memory (DESIGN.md §9.6): 16 snapshots of continuous envelope amplitudes.
// No pitch, audio, matrix or filter state belongs to a frame. Plain data, saved by the Rack adapter.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "filter.hpp"

namespace racktravox {

constexpr int kSlots = 16;

struct Memory {
	float frame[kSlots][kBands] = {};
	bool valid[kSlots] = {};

	// ADDRESS 0..10 V maps to slots 1..16 inclusively (0-based 0..15 here), clamped.
	static float position(float volts) { return std::min(std::max(volts, 0.f), 10.f) / 10.f * (kSlots - 1); }
	static int slotAt(float volts) { return (int)std::lround(position(volts)); }

	// CAPTURE: the mask chooses which components are written. A new slot starts as zeros.
	void capture(int slot, const float* live, const bool* mask) {
		if (slot < 0 || slot >= kSlots) return;
		if (!valid[slot]) for (int i = 0; i < kBands; i++) frame[slot][i] = 0.f;
		for (int i = 0; i < kBands; i++)
			if (!mask || mask[i]) frame[slot][i] = std::min(std::max(std::isfinite(live[i]) ? live[i] : 0.f, 0.f), 1.f);
		valid[slot] = true;
	}
	void clear(int slot) {
		if (slot < 0 || slot >= kSlots) return;
		valid[slot] = false;
		for (int i = 0; i < kBands; i++) frame[slot][i] = 0.f;
	}
	// Stepped: nearest slot. Scan: interpolates adjacent vectors. Empty slots read as zeros.
	void read(float volts, bool scan, float* out) const {
		float pos = position(volts);
		if (!scan) {
			int s = (int)std::lround(pos);
			for (int i = 0; i < kBands; i++) out[i] = valid[s] ? frame[s][i] : 0.f;
			return;
		}
		int a = (int)std::floor(pos), b = std::min(a + 1, kSlots - 1);
		float t = pos - (float)a;
		for (int i = 0; i < kBands; i++) {
			float x = valid[a] ? frame[a][i] : 0.f, y = valid[b] ? frame[b][i] : 0.f;
			out[i] = x + t * (y - x);
		}
	}
};

}  // namespace racktravox
