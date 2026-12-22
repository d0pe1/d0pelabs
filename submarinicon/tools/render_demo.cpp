// Renders the study's five 145 BPM passes (render.js layout: 64 ticks each,
// per-pass RMS trim to 0.115, the fifth keeps the fourth's trim and a 3 s
// tail) through the SUBMARINICON instrument, and, given the kit's
// SUBMARINICON_145.wav, compares 10 ms RMS envelopes pass by pass.
// SPDX-License-Identifier: GPL-3.0-or-later
//
//   g++ -std=c++17 -O2 -Isubmarinicon/dsp/include -Ifdam/dsp/include submarinicon/tools/render_demo.cpp -o render_demo
//   render_demo out.wav [SUBMARINICON_145.wav]
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <vector>

#include <submarinicon/scenes.hpp>

using namespace submarinicon;

static void writeWav(const char* path, const std::vector<float>& L, const std::vector<float>& R, int sr) {
	FILE* f = std::fopen(path, "wb");
	if (!f) return;
	const uint32_t n = uint32_t(L.size()), bytes = n * 4;
	auto u32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
	auto u16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
	std::fwrite("RIFF", 1, 4, f);
	u32(36 + bytes);
	std::fwrite("WAVEfmt ", 1, 8, f);
	u32(16);
	u16(1);
	u16(2);
	u32(uint32_t(sr));
	u32(uint32_t(sr) * 4);
	u16(4);
	u16(16);
	std::fwrite("data", 1, 4, f);
	u32(bytes);
	for (uint32_t i = 0; i < n; ++i)
		for (float v : {L[i], R[i]}) {
			const int16_t s = int16_t(std::lround(std::clamp(v, -1.f, 1.f) * 32767.f));
			std::fwrite(&s, 2, 1, f);
		}
	std::fclose(f);
}

static bool readWav16(const char* path, std::vector<float>& L, std::vector<float>& R) {
	FILE* f = std::fopen(path, "rb");
	if (!f) return false;
	std::fseek(f, 44, SEEK_SET);
	int16_t s[2];
	while (std::fread(s, 2, 2, f) == 2) {
		L.push_back(s[0] / 32768.f);
		R.push_back(s[1] / 32768.f);
	}
	std::fclose(f);
	return !L.empty();
}

static std::vector<double> envelope(const std::vector<float>& L, const std::vector<float>& R, size_t a, size_t b, int win) {
	std::vector<double> e;
	for (size_t i = a; i + size_t(win) <= b; i += size_t(win)) {
		double s = 0.0;
		for (size_t k = i; k < i + size_t(win); ++k) s += double(L[k]) * L[k] + double(R[k]) * R[k];
		e.push_back(std::sqrt(s / (2.0 * win)));
	}
	return e;
}

static double corr(const std::vector<double>& a, const std::vector<double>& b) {
	const size_t n = std::min(a.size(), b.size());
	double ma = 0, mb = 0;
	for (size_t i = 0; i < n; ++i) {
		ma += a[i];
		mb += b[i];
	}
	ma /= double(n);
	mb /= double(n);
	double sab = 0, saa = 0, sbb = 0;
	for (size_t i = 0; i < n; ++i) {
		sab += (a[i] - ma) * (b[i] - mb);
		saa += (a[i] - ma) * (a[i] - ma);
		sbb += (b[i] - mb) * (b[i] - mb);
	}
	return sab / std::sqrt(saa * sbb + 1e-30);
}

int main(int argc, char** argv) {
	const int sr = 48000;
	const int span = int(std::lround(16 * sr * 60.0 / 145.0));
	const int tail = 3 * sr;
	std::vector<float> outL, outR;
	double trim4 = 1.0;
	std::vector<size_t> starts;
	for (int pass = 1; pass <= 5; ++pass) {
		auto ins = std::make_unique<Instrument>();
		ins->p = dubScene(pass);
		ins->setSampleRate(sr);
		ins->clearLive();
		Inputs in;
		const int len = span + (pass == 5 ? tail : 0);
		std::vector<float> L(static_cast<size_t>(len)), R(static_cast<size_t>(len));
		int ticks = 0;
		for (int n = 0; n < len; ++n) {
			in.playButton = n == span;  // stop: let the release and the echo ring
			const Outputs o = ins->process(in);
			ticks += o.tick;
			L[size_t(n)] = o.mainL / 5.f;
			R[size_t(n)] = o.mainR / 5.f;
		}
		double e = 0.0;
		for (int i = 0; i < len; ++i) {
			const double fade = std::min({1.0, i / 96.0, (len - 1 - i) / (pass == 5 ? 9600.0 : 768.0)});
			L[size_t(i)] = float(L[size_t(i)] * fade);
			R[size_t(i)] = float(R[size_t(i)] * fade);
			if (i < span) e += double(L[size_t(i)]) * L[size_t(i)] + double(R[size_t(i)]) * R[size_t(i)];
		}
		const double rms = std::sqrt(e / (2.0 * span));
		const double gain = pass == 5 ? trim4 : 0.115 / std::max(rms, 1e-9);
		if (pass == 4) trim4 = gain;
		starts.push_back(outL.size());
		double peak = 0.0;
		for (int i = 0; i < len; ++i) {
			outL.push_back(float(gain * L[size_t(i)]));
			outR.push_back(float(gain * R[size_t(i)]));
			peak = std::max(peak, std::fabs(double(outL.back())));
		}
		std::printf("pass %d: %d ticks, rms %.4f, gain %.2f, peak %.3f\n", pass, ticks, rms, gain, peak);
	}
	writeWav(argc > 1 ? argv[1] : "submarinicon_render.wav", outL, outR, sr);
	if (argc > 2) {
		std::vector<float> rL, rR;
		if (!readWav16(argv[2], rL, rR)) {
			std::printf("cannot read %s\n", argv[2]);
			return 1;
		}
		std::printf("reference %zu frames, render %zu frames\n", rL.size(), outL.size());
		for (int pass = 0; pass < 5; ++pass) {
			const size_t a = starts[size_t(pass)], b = a + size_t(span);
			if (b > rL.size()) break;
			const auto x = envelope(outL, outR, a, b, 480), y = envelope(rL, rR, a, b, 480);
			std::printf("pass %d: 10 ms envelope correlation with the study %.3f\n", pass + 1, corr(x, y));
		}
	}
	return 0;
}
