// MINOTAUR wavetables (from FDAM): band-limited banks of single-cycle frames, built in or
// loaded from WAV files (Serum's format and plain single cycles).
// SPDX-License-Identifier: GPL-3.0-or-later
// Copied from d0pe.labs FDAM (same author, GPL-3.0-or-later), dsp/include/fdam/wavetable.hpp at dada71b.
//
// A frame is a harmonic spectrum. It is rendered into kLevels mip levels:
// level L holds the harmonics up to 512 >> L, so a level never contains
// anything above Nyquist at the pitches it is used for. The oscillator picks a
// fractional level from its phase increment and blends the two neighbours, so a
// pitch sweep has no audible steps.
//
// Building costs one FFT per frame and one inverse FFT per frame and level
// (~1 ms per frame). Do it off the audio thread: the built-in bank in the
// module's constructor, user tables when they are picked or a patch loads.
#pragma once
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "wav.hpp"

namespace minotaur {

class WavetableBank {
  public:
	static constexpr int kSize = 2048;
	static constexpr int kLevels = 10;
	static constexpr int kMaxHarmonic = 512;
	static constexpr int kMaxFrames = 64;
	using Spectrum = std::vector<std::complex<double>>;  // index k = harmonic k (0 unused)

	int frames() const { return nFrames; }
	const std::string& frameName(int f) const { return names[std::clamp(f, 0, nFrames - 1)]; }

	// Sample at `phase` [0,1) of frame `f` at mip level `level`.
	float sample(int f, int level, float phase) const {
		const float* t = &data[(size_t(f) * kLevels + level) * kSize];
		const float x = phase * kSize;
		int i = int(x);
		const float fr = x - float(i);
		i &= kSize - 1;
		return t[i] + (t[(i + 1) & (kSize - 1)] - t[i]) * fr;
	}

	// From harmonic spectra. normalizeEach: every frame to peak 1 (built-ins);
	// otherwise one gain for the whole table, keeping the frames' relative
	// loudness (as Serum plays them).
	WavetableBank(const std::vector<Spectrum>& spectra, std::vector<std::string> frameNames, bool normalizeEach)
	    : nFrames(int(spectra.size())), names(std::move(frameNames)), data(size_t(nFrames) * kLevels * kSize) {
		std::vector<std::complex<double>> buf(kSize);
		for (int f = 0; f < nFrames; f++) {
			for (int L = 0; L < kLevels; L++) {
				const int top = kMaxHarmonic >> L;
				std::fill(buf.begin(), buf.end(), 0.0);
				for (int k = 1; k <= top && k < int(spectra[f].size()); k++) buf[k] = spectra[f][k];
				fft(buf, +1);  // sum of c_k e^{+i 2 pi k n / N}; the real part is the wave
				float* t = &data[(size_t(f) * kLevels + L) * kSize];
				for (int n = 0; n < kSize; n++) t[n] = float(buf[n].real());
			}
		}
		auto peakOf = [&](int f) {
			double p = 0;
			const float* t = &data[size_t(f) * kLevels * kSize];
			for (int n = 0; n < kSize; n++) p = std::max(p, double(std::fabs(t[n])));
			return p;
		};
		double global = 0;
		if (!normalizeEach)
			for (int f = 0; f < nFrames; f++) global = std::max(global, peakOf(f));
		for (int f = 0; f < nFrames; f++) {
			double g = normalizeEach ? peakOf(f) : global;
			if (g <= 0) g = 1;
			float* t = &data[size_t(f) * kLevels * kSize];
			for (size_t n = 0; n < size_t(kLevels) * kSize; n++) t[n] = float(t[n] / g);
		}
		if (int(names.size()) != nFrames) {
			names.clear();
			for (int f = 0; f < nFrames; f++) names.push_back("Frame " + std::to_string(f + 1) + "/" + std::to_string(nFrames));
		}
	}

	// From a WAV file: Serum tables (2048-sample frames, or the size its clm
	// chunk states), single cycles (<= 4096 samples: one frame), anything else
	// cut into 2048-sample frames. Longer than kMaxFrames: frames picked evenly.
	static std::shared_ptr<WavetableBank> fromWav(const std::string& path, std::string* error = nullptr) {
		WavData w = readWav(path);
		if (!w.error.empty() || w.samples.size() < 16) {
			if (error) *error = w.error.empty() ? "file too short" : w.error;
			return nullptr;
		}
		const size_t len = w.samples.size();
		size_t frameLen;
		if (w.clmFrameSize > 0) frameLen = size_t(w.clmFrameSize);
		else if (len % kSize == 0) frameLen = kSize;
		else if (len <= 2 * kSize) frameLen = len;  // one single cycle
		else frameLen = kSize;
		size_t count = std::max<size_t>(1, len / frameLen);
		std::vector<size_t> pick;
		if (count <= size_t(kMaxFrames)) {
			for (size_t i = 0; i < count; i++) pick.push_back(i);
		}
		else {
			for (int i = 0; i < kMaxFrames; i++) pick.push_back(size_t(std::llround(double(i) * (count - 1) / (kMaxFrames - 1))));
		}
		std::vector<Spectrum> spectra;
		std::vector<std::complex<double>> buf(kSize);
		for (size_t idx : pick) {
			// One cycle, resampled to kSize when needed (linear; frames are smooth).
			for (int n = 0; n < kSize; n++) {
				const double pos = double(n) * double(frameLen) / kSize;
				const size_t i0 = size_t(pos);
				const double fr = pos - double(i0);
				const size_t a = idx * frameLen + std::min(i0, frameLen - 1);
				const size_t b = idx * frameLen + (i0 + 1) % frameLen;
				buf[n] = (1.0 - fr) * w.samples[std::min(a, len - 1)] + fr * w.samples[std::min(b, len - 1)];
			}
			fft(buf, -1);
			Spectrum s(kMaxHarmonic + 1);
			for (int k = 1; k <= kMaxHarmonic; k++) s[k] = 2.0 * buf[k] / double(kSize);  // DC dropped
			spectra.push_back(std::move(s));
		}
		return std::make_shared<WavetableBank>(spectra, std::vector<std::string>{}, false);
	}

	// In-place radix-2 FFT of size kSize; sign -1 forward, +1 inverse (unscaled).
	static void fft(std::vector<std::complex<double>>& a, int sign) {
		const size_t n = a.size();
		for (size_t i = 1, j = 0; i < n; i++) {
			size_t bit = n >> 1;
			for (; j & bit; bit >>= 1) j ^= bit;
			j ^= bit;
			if (i < j) std::swap(a[i], a[j]);
		}
		for (size_t len = 2; len <= n; len <<= 1) {
			const double ang = sign * 2.0 * 3.141592653589793 / double(len);
			const std::complex<double> wl(std::cos(ang), std::sin(ang));
			for (size_t i = 0; i < n; i += len) {
				std::complex<double> w(1.0);
				for (size_t k = 0; k < len / 2; k++) {
					const std::complex<double> u = a[i + k], v = a[i + k + len / 2] * w;
					a[i + k] = u + v;
					a[i + k + len / 2] = u - v;
					w *= wl;
				}
			}
		}
	}

  private:
	int nFrames;
	std::vector<std::string> names;
	std::vector<float> data;
};

// The built-in bank: 8 frames from harmonic recipes, cosine phase (except
// "digital"), so crossfading frames never cancels.
inline std::shared_ptr<const WavetableBank> builtinWavetables() {
	static const std::shared_ptr<const WavetableBank> bank = [] {
		const int N = WavetableBank::kMaxHarmonic;
		std::vector<WavetableBank::Spectrum> sp(8, WavetableBank::Spectrum(N + 1));
		auto set = [&](int f, int k, double a, double ph = 0.0) { sp[f][k] = std::polar(a, ph); };
		set(0, 1, 1);                                                    // sine
		for (int k = 1; k <= 8; k++) set(1, k, 1.0 / (k * k));           // warm
		for (int k = 1; k <= N; k++) set(2, k, 1.0 / k);                 // saw
		for (int k = 1; k <= N; k += 2) set(3, k, 1.0 / k);              // square
		for (int k = 1; k <= 64; k++) set(4, k, std::exp(-std::pow((k - 5.0) / 2.5, 2)) + 0.3 / k);   // formant low
		for (int k = 1; k <= 96; k++) set(5, k, std::exp(-std::pow((k - 13.0) / 4.0, 2)) + 0.2 / k);  // formant high
		uint32_t r = 0x1234567u;
		for (int k = 1; k <= 64; k++) {  // digital: flat-ish, scrambled phases
			r ^= r << 13;
			r ^= r >> 17;
			r ^= r << 5;
			set(6, k, 1.0 / std::sqrt(double(k)), 2.0 * 3.141592653589793 * double(r % 1000u) / 1000.0);
		}
		const int ks[] = {1, 5, 11, 17, 23, 31, 41, 53};  // metal: sparse partials
		for (int i = 0; i < 8; i++) set(7, ks[i], 1.0 / std::sqrt(double(i + 1)));
		return std::make_shared<const WavetableBank>(
		    sp, std::vector<std::string>{"Sine", "Warm", "Saw", "Square", "Formant low", "Formant high", "Digital", "Metal"}, true);
	}();
	return bank;
}

// A plain reference: the bank lives as long as the program (the static shared_ptr above), and
// the voice calls this per sample, so no shared_ptr copy (atomic refcount traffic) per call.
inline const WavetableBank& wavetables() {
	static const WavetableBank& bank = *builtinWavetables();
	return bank;
}

// User tables, loaded once per path and shared while anything holds them.
inline std::shared_ptr<const WavetableBank> loadWavetable(const std::string& path, std::string* error = nullptr) {
	static std::mutex m;
	static std::map<std::string, std::weak_ptr<const WavetableBank>> cache;
	std::lock_guard<std::mutex> lock(m);
	if (auto hit = cache[path].lock()) return hit;
	std::shared_ptr<const WavetableBank> b = WavetableBank::fromWav(path, error);
	if (b) cache[path] = b;
	return b;
}

}  // namespace minotaur
