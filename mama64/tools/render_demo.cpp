// Renders the design study's four passes through the whole MAMA64 instrument
// (real transport, lanes, locks, voice) to a WAV, for listening next to the
// study's MAMA64_145.wav. Same layout: four dry mono passes of four bars at
// 145 BPM, 48 kHz, one common peak trim, short edge fades.
//
//   g++ -std=c++17 -O2 -Imama64/dsp/include -Ifdam/dsp/include mama64/tools/render_demo.cpp -o render_demo
//   ./render_demo <out.wav>
// SPDX-License-Identifier: GPL-3.0-or-later
#include <cmath>
#include <cstdio>
#include <fstream>
#include <memory>
#include <vector>

#include <mama64/instrument.hpp>

using namespace mama64;

constexpr int SR = 48000;
constexpr double kQ = SR * 60.0 / 145.0;
constexpr int notes[16] = {33, 33, 45, 36, 33, 43, 33, 40, 33, 33, 36, 43, 33, 45, 40, 36};
constexpr int widths[16] = {3, 2, 8, 4, 2, 3, 2, 4, 3, 3, 8, 4, 2, 2, 3, 4};
constexpr int art[7] = {3, 8, 5, 2, 4, 8, 3};
constexpr float colour[8] = {0, .6f, -.2f, .25f, -.1f, 1.05f, .28f, .8f};

static void material(Instrument& in, int pass) {
	Pattern& m = in.bank[0];
	m.length = 16;
	for (int p = 0; p < 16; p++) {
		Cell& c = m.cells[p];
		c.note = notes[p]; c.gate = widths[p] / 8.f; c.tie = widths[p] == 8; c.hits = p == 14 ? 2 : 1;
		c.rest = p == 1 || p == 6 || p == 9 || p == 12; c.glide = p == 3 || p == 11;
		c.accent = (p == 0 || p == 5 || p == 10) ? 1.f : 0.f;
	}
	for (int i = 0; i < 7; i++) {
		Cell& c = in.bank[1].cells[i];
		c.gate = art[i] / 8.f; c.tie = art[i] == 8; c.glide = i == 2 || i == 6; c.hits = i == 3 ? 2 : 1;
	}
	for (int i = 0; i < 5; i++) in.bank[2].cells[i].accent = (i == 0 || i == 3) ? 1.f : 0.f;
	for (int j = 0; j < 8; j++) {
		in.bank[3].cells[j].locks[0] = {LockCutoff, colour[j]};
		in.bank[3].cells[j].locks[1] = {LockWave, .10f + .8f * j / 7};
	}
	if (pass >= 2) {
		m.lanes[LaneArt] = Lane{1, 0, 7, 0, Order::Forward, LaneMode::Free, 1, 1, 1};
		m.lanes[LaneAcc] = Lane{2, 0, 5, 0, Order::Forward, LaneMode::Free, 1, 1, 1};
	}
	if (pass == 3) m.lanes[LaneColour] = Lane{3, 0, 8, 0, Order::Forward, LaneMode::Follow, 1, 1, 1};
}

int main(int argc, char** argv) {
	const char* out = argc > 1 ? argv[1] : "mama64_demo.wav";
	std::vector<float> audio;
	for (int pass = 0; pass < 4; pass++) {
		auto in = std::make_unique<Instrument>();
		in->setSampleRate(SR);
		material(*in, pass);
		Params& p = in->p;
		p.bpm = 145;
		p.stepDiv = kSixteenth;
		p.swingDiv = kEighthTriplet;
		p.swing = pass == 0 ? 0.5f : 0.61f;
		// A plain bass patch: saw, the ladder a little open, the contour on the
		// filter, sustain on so ties hold, a short slide.
		p.voice.wave = 0.f;
		p.voice.cutoff = 0.36f;
		p.voice.resonance = 0.42f;
		p.voice.vcfModSource = 0;
		p.voice.vcfModAmount = 0.22f;
		p.voice.sustain = true;
		p.voice.vcaOn = false;
		p.voice.volume = 0.9f;
		p.voice.accentVcf = 0.16f;
		p.voice.accentVca = 0.3f;
		p.attackKnob = 0.f;
		p.decayKnob = 0.42f;
		p.glideKnob = 0.11f;   // about 24 ms, as in the study
		p.runButton = true;
		const long long n = std::llround(16 * kQ);
		std::vector<float> take;
		Jacks j;
		for (long long i = 0; i < n; i++) {
			j.laneConn[LaneColour] = pass == 3;
			j.lane[LaneColour] = float(4.95 * std::sin(in->tr.content * .39));
			Outs o = in->process(j);
			take.push_back(o.v.vca / 5.f);
		}
		for (size_t i = 0; i < take.size(); i++) {
			const double gain = std::min(1.0, std::min(double(i) / 96, double(take.size() - 1 - i) / 480));
			audio.push_back(float(gain * take[i]));
		}
		std::printf("%c  %.3f s\n", 'A' + pass, double(audio.size() - take.size()) / SR);
	}
	float peak = 0.f;
	for (float x : audio) peak = std::max(peak, std::fabs(x));
	std::ofstream f(out, std::ios::binary);
	auto put = [&](uint32_t x, int len) { for (int i = 0; i < len; i++) f.put(char((x >> (8 * i)) & 255)); };
	f << "RIFF"; put(uint32_t(36 + audio.size() * 2), 4); f << "WAVEfmt "; put(16, 4);
	put(1, 2); put(1, 2); put(SR, 4); put(SR * 2, 4); put(2, 2); put(16, 2); f << "data"; put(uint32_t(audio.size() * 2), 4);
	for (float x : audio) put(uint16_t(int16_t(std::lround(23300 * x / peak))), 2);
	double rms = 0;
	for (float x : audio) rms += double(x / peak) * (x / peak);
	std::printf("%s: %.2f s, peak trimmed, RMS %.1f dBFS\n", out, audio.size() / double(SR), 20 * std::log10(std::sqrt(rms / audio.size()) * 23300 / 32768));
	return 0;
}
