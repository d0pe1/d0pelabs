// Renders the headless MINOTAUR instrument (sequencer + voice) to a WAV file, to listen to.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Build: g++ -std=c++17 -O2 -Idsp/include tools/render_audio.cpp -o build/render_audio -static
// Use:   render_audio <out.wav> [patch 0..2] [character 0 Clean|1 Analog|2 Worn] [seconds] [seed]
//   patch 0 "melody":  SEQ1 plays the VCO through a Minor 7th quantizer, SEQ2 the cutoff
//   patch 1 "drums":   MOD VCO kick + EG1 pitch drop, folded noise, two rhythms via EG TRIG MIX
//   patch 2 "fold":    VCW>VCF, SEQ1 into the folder, chained 16 shared steps, CORRUPT drifting
// Output: 48 kHz, mono, 32-bit float.
#include <minotaur/instrument.hpp>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

using namespace minotaur;

static void bits(Sequencer& q, int h, std::initializer_list<int> on) {
	for (int b : on) {
		q.s.heads[h].pos = uint8_t(b);
		q.bitFlipButton(h);
	}
	q.s.heads[h].pos = 0;
}

static bool writeWav(const char* path, const std::vector<float>& x, int sr) {
	FILE* f = std::fopen(path, "wb");
	if (!f) return false;
	const uint32_t data = uint32_t(x.size() * 4), riff = 36 + data, fmtLen = 16, rate = uint32_t(sr), byteRate = rate * 4;
	const uint16_t fmt = 3, ch = 1, align = 4, bitsPer = 32;
	std::fwrite("RIFF", 1, 4, f);
	std::fwrite(&riff, 4, 1, f);
	std::fwrite("WAVEfmt ", 1, 8, f);
	std::fwrite(&fmtLen, 4, 1, f);
	std::fwrite(&fmt, 2, 1, f);
	std::fwrite(&ch, 2, 1, f);
	std::fwrite(&rate, 4, 1, f);
	std::fwrite(&byteRate, 4, 1, f);
	std::fwrite(&align, 2, 1, f);
	std::fwrite(&bitsPer, 2, 1, f);
	std::fwrite("data", 1, 4, f);
	std::fwrite(&data, 4, 1, f);
	std::fwrite(x.data(), 4, x.size(), f);
	return std::fclose(f) == 0;
}

int main(int argc, char** argv) {
	if (argc < 2) {
		std::fprintf(stderr, "usage: render_audio out.wav [patch 0..2] [character 0..2] [seconds] [seed]\n");
		return 2;
	}
	const int patch = argc > 2 ? std::atoi(argv[2]) : 0;
	const int character = argc > 3 ? std::atoi(argv[3]) : 1;
	const double seconds = argc > 4 ? std::atof(argv[4]) : 20.0;
	const uint64_t seed = argc > 5 ? std::strtoull(argv[5], nullptr, 0) : 7;
	const int sr = 48000;

	Instrument m(seed, float(sr));
	Sequencer& q = m.engine.seq;
	VoiceParams& V = m.voiceParams;
	SeqParams& S = m.seqParams;
	V.character = Character(character < 0 ? 0 : (character > 2 ? 2 : character));
	V.seed = uint32_t(seed);
	S.tempoHz = 145.0 / 60.0 * 4.0; // 16ths at 145 BPM

	switch (patch) {
		case 1: // drums
			q.setLength(0, 16);
			q.setLength(1, 12);
			bits(q, 0, {0, 4, 8, 11, 12});
			bits(q, 1, {2, 6, 9});
			q.s.scale = 0;
			V.vcoFreq = 0.62f;
			V.modFreq = 0.62f;
			V.vcoLvl = 0.2f;
			V.modLvl = 0.75f;
			V.modEg1Amt = 0.45f;
			V.noiseLvl = 0.45f;
			V.noiseTone = 0.8f;
			V.fold = 0.25f;
			V.foldEgAmt = 0.3f;
			V.cutoff = 0.55f;
			V.cutoffEgAmt = 0.4f;
			V.resonance = 0.3f;
			V.eg1Decay = 0.18f;
			V.eg2Decay = 0.33f;
			V.blend = 0.35f;
			S.egTrigMix = 0.35f;
			S.corrupt[0] = 0.35f;
			S.corrupt[1] = 0.6f;
			S.range[0] = S.range[1] = 0.2f;
			break;
		case 2: // fold
			q.setLength(0, 8);
			q.setLength(1, 8);
			bits(q, 0, {0, 2, 3, 5, 7});
			bits(q, 1, {1, 4, 6});
			q.setChain(true);
			q.bitShift(1);
			q.bitShift(1);
			q.bitShift(1);
			q.s.scale = 8; // Hirajoshi
			V.order = Order::FoldThenFilter;
			V.vcoFreq = 0.35f;
			V.vcoSeqAmt = 1.f;
			V.modFreq = 0.55f;
			V.modSeqAmt = 1.f;
			V.fmAmt = 0.25f;
			V.vcoLvl = 0.6f;
			V.modLvl = 0.3f;
			V.fold = 0.2f;
			V.foldSeqAmt = 0.6f;
			V.foldEgAmt = 0.4f;
			V.bias = 0.2f;
			V.cutoff = 0.6f;
			V.cutoffSeqAmt = 0.5f;
			V.resonance = 0.55f;
			V.filterMode = 0.4f;
			V.eg1Decay = 0.35f;
			V.eg2Decay = 0.42f;
			V.blend = 0.6f;
			S.range[0] = 0.45f;
			S.range[1] = 0.3f;
			S.corrupt[0] = 0.45f;
			S.corrupt[1] = 0.25f;
			break;
		default: // melody
			q.setLength(0, 8);
			q.setLength(1, 5);
			bits(q, 0, {0, 2, 3, 4, 6});
			bits(q, 1, {0, 1, 3});
			q.s.scale = 12; // Minor 7th
			V.vcoFreq = 0.42f;
			V.vcoSeqAmt = 1.f;
			V.modFreq = 0.2f;
			V.fmAmt = 0.08f;
			V.vcoLvl = 0.55f;
			V.ringLvl = 0.15f;
			V.cutoff = 0.45f;
			V.cutoffSeqAmt = 0.8f;
			V.cutoffEgAmt = 0.35f;
			V.resonance = 0.45f;
			V.fold = 0.1f;
			V.eg1Decay = 0.3f;
			V.eg2Decay = 0.45f;
			V.blend = 0.7f;
			S.range[0] = 0.35f;
			S.range[1] = 0.6f;
			S.corrupt[0] = 0.3f;
			S.egTrigMix = 0.2f;
			break;
	}
	q.reset();
	q.setRunning(true);

	const long n = long(seconds * sr);
	std::vector<float> out(static_cast<size_t>(n));
	double peak = 0;
	for (long i = 0; i < n; i++) {
		InstrumentIn in;
		InstrumentOut o;
		m.process(in, o);
		out[size_t(i)] = o.voice.main / 5.f; // ±5 V -> ±1 full scale
		peak = std::fmax(peak, std::fabs(out[size_t(i)]));
	}
	if (!writeWav(argv[1], out, sr)) {
		std::fprintf(stderr, "cannot write %s\n", argv[1]);
		return 1;
	}
	std::printf("%s: patch %d, character %d, %.1f s, peak %.2f FS\n", argv[1], patch, character, seconds, peak);
	return 0;
}
