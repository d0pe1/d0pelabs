// Times one voice at 2x for every filter model and analog character, in a
// small program of its own (timings inside the big test file swing with code
// layout). Build: g++ -std=c++17 -O2 -Idsp/include tools/bench_voice.cpp -o build/bench_voice
// SPDX-License-Identifier: GPL-3.0-or-later
#include <fdam/voice.hpp>
#include <chrono>
#include <cstdio>
using namespace fdam;
int main() {
	for (int type = 0; type < 3; type++)
		for (int lvl = 0; lvl < 3; lvl++) {
			VoiceParams P;
			P.fmAmt = 0.4f; P.sync = true; P.noiseLevel = 0.3f; P.resonance = 0.6f; P.vcfEgAmt = 0.5f; P.vco1EgAmt = 0.6f;
			P.oversample = 2; P.analog = lvl; P.filterType = type;
			Voice w; w.sampleRate = 48000.f;
			const int n = 48000 * 10;
			volatile float sink = 0;
			auto t1 = std::chrono::steady_clock::now();
			for (int i = 0; i < n; i++) { VoiceIn in; in.trigger = i % 6000 == 0; sink = sink + w.process(P, in).vca; }
			double ns = std::chrono::duration<double>(std::chrono::steady_clock::now() - t1).count() / n * 1e9;
			std::printf("type %d analog %d: %.0f ns\n", type, lvl, ns);
		}
}
