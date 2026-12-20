// Profile MINOTAUR's DSP the way the module runs it (tools/preset_render.hpp: the module's knob
// mapping, locks, sequencer, voice): per 128-sample block, as Rack's engine does, report the
// mean, p99 and worst block as a share of the block's real-time budget, for every factory
// preset and for every source engine at 1x / 2x / 4x oversampling.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Build (MSYS2 MINGW64, jansson from Rack; -O3 -march=nocona like Rack's build):
//   g++ -std=c++17 -O3 -march=nocona -Idsp/include -Isrc -Itools -I$RACK_SDK/dep/include
//       tools/profile_dsp.cpp -o build/profile_dsp -L$RACK_SDK -lRack     (one line)
// Use: PATH="/c/Program Files/VCV/Rack2Pro:$PATH" ./build/profile_dsp ../presets/MINOTAUR [seconds]
#include "preset_render.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

using namespace minotaur;

// Each configuration renders kRepeats times (deterministic: same seed); a block's time is its
// fastest across the repeats, so OS scheduling noise drops out and what remains is the DSP's own
// cost. The first block (one-time setup such as building the built-in wavetable bank, which
// the module does in its constructor) is left out.
constexpr int kRepeats = 5;
static double gStopAfter = -1.0;
static void report(const std::string& name, json_t* preset, double seconds, std::function<void(MenuSettings&, float*)> tweak) {
	std::vector<double> v;
	for (int rep = 0; rep < kRepeats; rep++) {
		PresetRender r;
		r.blockSize = 128;
		r.tweak = tweak;
		r.stopAfterSeconds = gStopAfter;
		renderPreset(preset, seconds, 48000.0, r);
		if (r.blockNs.size() < 2) return;
		if (v.empty()) v.assign(r.blockNs.begin() + 1, r.blockNs.end());
		else
			for (size_t i = 0; i < v.size() && i + 1 < r.blockNs.size(); i++) v[i] = std::min(v[i], r.blockNs[i + 1]);
	}
	const double budgetNs = 128.0 / 48000.0 * 1e9;
	double sum = 0;
	for (double x : v) sum += x;
	std::sort(v.begin(), v.end());
	const double mean = sum / double(v.size()) / budgetNs * 100.0;
	const double p99 = v[size_t(double(v.size()) * 0.99)] / budgetNs * 100.0;
	const double mx = v.back() / budgetNs * 100.0;
	int over = 0;
	for (double x : v) over += x > budgetNs * 0.5;
	std::printf("%-34s mean %6.2f %%  p99 %6.2f %%  max %7.2f %%  blocks >50%% budget: %d / %zu\n", name.c_str(), mean, p99, mx, over,
	            v.size());
	std::fflush(stdout);
}

int main(int argc, char** argv) {
	const std::string dir = argc > 1 ? argv[1] : "../presets/MINOTAUR";
	const double seconds = argc > 2 ? std::atof(argv[2]) : 20.0;
	std::vector<std::filesystem::path> files;
	for (const auto& e : std::filesystem::directory_iterator(dir))
		if (e.path().extension() == ".vcvm") files.push_back(e.path());
	std::sort(files.begin(), files.end());
	json_error_t err;
	for (const auto& f : files) {
		json_t* j = json_load_file(f.string().c_str(), 0, &err);
		if (!j) continue;
		report(f.filename().string(), j, seconds, nullptr);
		json_decref(j);
	}
	if (files.empty()) return 1;
	json_t* base = json_load_file(files[0].string().c_str(), 0, &err);
	struct Engine {
		const char* name;
		SourceKind k;
	};
	const Engine engines[] = {{"internal", SourceKind::Internal}, {"VA saw", SourceKind::Va}, {"FM", SourceKind::Fm},
	                          {"modal 32", SourceKind::Modal}, {"wavetable", SourceKind::Wavetable}};
	for (int os : {1, 2, 4})
		for (const Engine& e : engines)
			for (int ch = 0; ch < 2; ch++) {
				char name[80];
				std::snprintf(name, sizeof name, "%s both slots %dx %s", e.name, os, ch ? "Worn" : "Clean");
				report(name, base, seconds, [=](MenuSettings& m, float* k) {
					m.oversample = os;
					m.character = ch ? Character::Worn : Character::Clean;
					for (int s = 0; s < 2; s++) {
						m.source[s] = e.k;
						m.modal[s].modes = 32;
					}
					k[pid::MOD_LVL] = 0.5f;
					k[pid::FM] = 0.3f;
				});
			}
	// Stopped after 1 s, so for most of the run every state decays toward zero: a denormal
	// slowdown would show here. Rack's engine threads flush denormals to zero (FTZ/DAZ), this
	// profiler does not, so this is the worse case.
	gStopAfter = 1.0;
	for (const Engine& e : engines) {
		char name[80];
		std::snprintf(name, sizeof name, "%s stopped (tails) 2x Worn", e.name);
		report(name, base, seconds, [=](MenuSettings& m, float* k) {
			m.character = Character::Worn;
			for (int s = 0; s < 2; s++) {
				m.source[s] = e.k;
				m.modal[s].decay = 1.f; // the longest ring-out
			}
			k[pid::RES] = 0.9f;
			k[pid::EG1_DECAY] = k[pid::EG2_DECAY] = 1.f;
		});
	}
	json_decref(base);
	return 0;
}
