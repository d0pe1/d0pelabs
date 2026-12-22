// RACKTRAVOX routing matrices (DESIGN.md §9.4). Columns are sources, rows are destinations:
// routed[j] = sum_i M[j][i] * source[i]. Zero-based indices.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cmath>

namespace racktravox {

constexpr int kMaxLanes = 16;

struct Route {
	int n = 10;
	float m[kMaxLanes][kMaxLanes] = {};

	static Route identity(int n) { Route r; r.n = n; for (int j = 0; j < n; j++) r.m[j][j] = 1.f; return r; }
	static Route mirror(int n) { Route r; r.n = n; for (int j = 0; j < n; j++) r.m[j][n - 1 - j] = 1.f; return r; }
	// rotate(k): destination j reads source (j - k) mod n; rotate(+3) sends the bottom envelope to band 4.
	static Route rotate(int n, int k) {
		Route r; r.n = n;
		for (int j = 0; j < n; j++) r.m[j][((j - k) % n + n) % n] = 1.f;
		return r;
	}
	// Fractional rotation (a SCAN): interpolates the two adjacent wrapped permutations.
	static Route rotateFrac(int n, float k) {
		float fl = std::floor(k);
		float t = k - fl;
		Route a = rotate(n, (int)fl), b = rotate(n, (int)fl + 1), r; r.n = n;
		for (int j = 0; j < n; j++)
			for (int i = 0; i < n; i++) r.m[j][i] = (1 - t) * a.m[j][i] + t * b.m[j][i];
		return r;
	}

	void clearRow(int j) { for (int i = 0; i < n; i++) m[j][i] = 0.f; }
	// Nonnegative weights; each row divided by max(1, rowSum) when editing ends.
	// Keeps intentional attenuation and silent rows (an empty row never reverts to a normal).
	void normalize() {
		for (int j = 0; j < n; j++) {
			float s = 0.f;
			for (int i = 0; i < n; i++) { m[j][i] = std::isfinite(m[j][i]) ? std::max(m[j][i], 0.f) : 0.f; s += m[j][i]; }
			if (s > 1.f) for (int i = 0; i < n; i++) m[j][i] /= s;
		}
	}
	// -1 if not a permutation (exactly one 1 per row, rest 0), else fills perm[j] = source of j.
	bool permutation(int perm[kMaxLanes]) const {
		for (int j = 0; j < n; j++) {
			int src = -1;
			for (int i = 0; i < n; i++) {
				if (m[j][i] == 1.f) { if (src >= 0) return false; src = i; }
				else if (m[j][i] != 0.f) return false;
			}
			if (src < 0) return false;
			perm[j] = src;
		}
		return true;
	}
	void apply(const float* src, float* dst) const {
		for (int j = 0; j < n; j++) {
			float s = 0.f;
			for (int i = 0; i < n; i++) s += m[j][i] * src[i];
			dst[j] = s;
		}
	}
};

// Two routes evaluated on the same source frame and interpolated (a MORPH crossfades endpoints).
// Permutations take the indexed-read fast path; `prepare` must be called after editing.
struct RoutePair {
	Route a = Route::identity(10), b = Route::identity(10);
	void prepare() {
		permA_ = a.permutation(pa_);
		permB_ = b.permutation(pb_);
	}
	void apply(const float* src, float morph, float* dst) const {
		int n = a.n;
		float ya[kMaxLanes], yb[kMaxLanes];
		if (permA_) for (int j = 0; j < n; j++) ya[j] = src[pa_[j]]; else a.apply(src, ya);
		if (morph <= 0.f) { for (int j = 0; j < n; j++) dst[j] = ya[j]; return; }
		if (permB_) for (int j = 0; j < n; j++) yb[j] = src[pb_[j]]; else b.apply(src, yb);
		if (morph >= 1.f) { for (int j = 0; j < n; j++) dst[j] = yb[j]; return; }
		for (int j = 0; j < n; j++) dst[j] = ya[j] + morph * (yb[j] - ya[j]);
	}

private:
	bool permA_ = true, permB_ = true;
	int pa_[kMaxLanes] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
	int pb_[kMaxLanes] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
};

}  // namespace racktravox
