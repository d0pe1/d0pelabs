// Render a MINOTAUR module preset (.vcvm) headless, as the module plays it, to a float WAV,
// and print its level and trigger counts. For auditioning and tuning the factory presets.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Build (MSYS2 MINGW64, jansson from Rack):
//   g++ -std=c++17 -O2 -Idsp/include -Isrc -Itools -I$RACK_SDK/dep/include
//       tools/render_preset.cpp -o build/render_preset -L$RACK_SDK -lRack     (one line)
// Use: PATH="/c/Program Files/VCV/Rack2Pro:$PATH" ./build/render_preset preset.vcvm [seconds] [out.wav]
#include "preset_render.hpp"

#include <cstdio>
#include <cstdlib>

using namespace minotaur;

static void writeWav(const char* path, const std::vector<float>& x, int sr) {
	FILE* f = std::fopen(path, "wb");
	if (!f) return;
	const uint32_t bytes = uint32_t(x.size() * 4), riff = 36 + bytes, fmtLen = 16, rate = uint32_t(sr), byteRate = rate * 4;
	const uint16_t fmt = 3, ch = 1, align = 4, bits = 32;
	std::fwrite("RIFF", 1, 4, f);
	std::fwrite(&riff, 4, 1, f);
	std::fwrite("WAVEfmt ", 1, 8, f);
	std::fwrite(&fmtLen, 4, 1, f);
	std::fwrite(&fmt, 2, 1, f);
	std::fwrite(&ch, 2, 1, f);
	std::fwrite(&rate, 4, 1, f);
	std::fwrite(&byteRate, 4, 1, f);
	std::fwrite(&align, 2, 1, f);
	std::fwrite(&bits, 2, 1, f);
	std::fwrite("data", 1, 4, f);
	std::fwrite(&bytes, 4, 1, f);
	for (float v : x) {
		const float s = v / 5.f; // ±5 V = full scale
		std::fwrite(&s, 4, 1, f);
	}
	std::fclose(f);
}

int main(int argc, char** argv) {
	if (argc < 2) {
		std::fprintf(stderr, "usage: render_preset preset.vcvm [seconds] [out.wav]\n");
		return 2;
	}
	json_error_t err;
	json_t* j = json_load_file(argv[1], 0, &err);
	if (!j) {
		std::fprintf(stderr, "%s: %s (line %d)\n", argv[1], err.text, err.line);
		return 1;
	}
	const double seconds = argc > 2 ? std::atof(argv[2]) : 10.0;
	PresetRender r;
	const bool ok = renderPreset(j, seconds, 48000.0, r);
	json_decref(j);
	if (!ok) {
		std::fprintf(stderr, "%s: %s\n", argv[1], r.error.c_str());
		return 1;
	}
	std::printf("%s: %.1f s  rms %.3f V  peak %.3f V  triggers %d / %d  nonfinite %d\n", argv[1], seconds, r.rms, r.peak,
	            r.triggers[0], r.triggers[1], r.nonFinite);
	if (argc > 3) writeWav(argv[3], r.main, 48000);
	return r.nonFinite ? 3 : 0;
}
