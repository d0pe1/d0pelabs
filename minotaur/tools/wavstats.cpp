// Per-second level report of a 32-bit float or 16-bit PCM WAV: RMS, peak, non-finite samples.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Build: g++ -std=c++17 -O2 tools/wavstats.cpp -o build/wavstats -static
// Use:   wavstats file.wav        (all channels; one line per second, then a total)
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

int main(int argc, char** argv) {
	if (argc < 2) {
		std::fprintf(stderr, "usage: wavstats file.wav\n");
		return 2;
	}
	FILE* f = std::fopen(argv[1], "rb");
	if (!f) {
		std::fprintf(stderr, "cannot open %s\n", argv[1]);
		return 1;
	}
	char id[4];
	uint32_t sz;
	if (std::fread(id, 1, 4, f) != 4 || std::memcmp(id, "RIFF", 4) || std::fread(&sz, 4, 1, f) != 1 || std::fread(id, 1, 4, f) != 4) return 1;
	uint16_t fmt = 0, ch = 0, bits = 0;
	uint32_t rate = 0;
	std::vector<uint8_t> data;
	while (std::fread(id, 1, 4, f) == 4 && std::fread(&sz, 4, 1, f) == 1) {
		std::vector<uint8_t> chunk(sz);
		if (std::fread(chunk.data(), 1, sz, f) != sz) break;
		if (sz & 1) std::fgetc(f);
		if (!std::memcmp(id, "fmt ", 4) && sz >= 16) {
			std::memcpy(&fmt, &chunk[0], 2);
			std::memcpy(&ch, &chunk[2], 2);
			std::memcpy(&rate, &chunk[4], 4);
			std::memcpy(&bits, &chunk[14], 2);
			if (fmt == 0xFFFE && sz >= 26) std::memcpy(&fmt, &chunk[24], 2);
		} else if (!std::memcmp(id, "data", 4)) {
			data = std::move(chunk);
		}
	}
	std::fclose(f);
	if (!ch || !rate || !((fmt == 3 && bits == 32) || (fmt == 1 && bits == 16))) {
		std::fprintf(stderr, "unsupported format (fmt %u, %u bits)\n", fmt, bits);
		return 1;
	}
	const size_t bytes = bits / 8, frames = data.size() / (bytes * ch);
	auto sample = [&](size_t i) -> double {
		if (bits == 32) {
			float v;
			std::memcpy(&v, &data[i * 4], 4);
			return v;
		}
		int16_t v;
		std::memcpy(&v, &data[i * 2], 2);
		return v / 32768.0;
	};
	std::printf("%s: %u Hz, %u ch, %.2f s\n", argv[1], rate, ch, double(frames) / rate);
	double tSum = 0, tPeak = 0;
	size_t tBad = 0;
	for (size_t start = 0; start < frames; start += rate) {
		size_t end = start + rate < frames ? start + rate : frames;
		double sum = 0, peak = 0;
		size_t bad = 0;
		for (size_t i = start * ch; i < end * ch; i++) {
			double v = sample(i);
			if (!std::isfinite(v)) {
				bad++;
				continue;
			}
			sum += v * v;
			peak = std::fmax(peak, std::fabs(v));
		}
		std::printf("  %4zu s  rms %.4f  peak %.4f  nonfinite %zu\n", start / rate, std::sqrt(sum / double((end - start) * ch)), peak, bad);
		tSum += sum;
		tPeak = std::fmax(tPeak, peak);
		tBad += bad;
	}
	std::printf("total  rms %.4f  peak %.4f  nonfinite %zu\n", std::sqrt(tSum / double(frames * ch)), tPeak, tBad);
	return tBad ? 3 : 0;
}
