// Renders a headless MINOTAUR sequencer run: one CSV row per step event, plus an annotated log.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Build: g++ -std=c++17 -O2 -Idsp/include tools/render_trace.cpp -o build/render_trace -static
// Use:   render_trace [seed] [seconds] [corrupt1] [corrupt2] [chain 0|1] [out.csv] [out.log]
//        defaults: 1 16 0.6 0.3 0 trace.csv trace.log; internal clock 8 steps/s at 48 kHz,
//        both SEQs start with bits 1, 3, 5, 6 on (the manual's walkthrough, p. 13-14), Major,
//        CV RANGE 0.5.
#include <minotaur/clock.hpp>

#include <cstdio>
#include <cstdlib>

using namespace minotaur;

int main(int argc, char** argv) {
	uint64_t seed = argc > 1 ? std::strtoull(argv[1], nullptr, 0) : 1;
	double seconds = argc > 2 ? std::atof(argv[2]) : 16.0;
	SeqParams p;
	p.corrupt[0] = argc > 3 ? float(std::atof(argv[3])) : 0.6f;
	p.corrupt[1] = argc > 4 ? float(std::atof(argv[4])) : 0.3f;
	bool chain = argc > 5 && std::atoi(argv[5]) != 0;
	const char* csvPath = argc > 6 ? argv[6] : "trace.csv";
	const char* logPath = argc > 7 ? argv[7] : "trace.log";
	p.range[0] = p.range[1] = 0.5f;

	SeqEngine e(seed, 48000.0);
	Sequencer& q = e.seq;
	for (int h = 0; h < 2; h++)
		for (int bit : {0, 2, 4, 5}) {
			q.s.heads[h].pos = uint8_t(bit);
			q.bitFlipButton(h);
		}
	q.reset();
	if (chain) q.setChain(true);
	q.setRunning(true);

	FILE* csv = std::fopen(csvPath, "w");
	FILE* log = std::fopen(logPath, "w");
	if (!csv || !log) {
		std::fprintf(stderr, "cannot write %s / %s\n", csvPath, logPath);
		return 1;
	}
	std::fprintf(csv, "sample,seq,step,play,write,gate,trigger,flipped,cv_renewed,corrupt_flip,stored_v,out_v\n");
	std::fprintf(log, "# MINOTAUR trace: seed %llu, %s, %.1f s, CORRUPT %.2f/%.2f, rng %s\n",
	             (unsigned long long)seed, chain ? "REFERENCE_CHAIN_16" : "REFERENCE_8", seconds, p.corrupt[0],
	             p.corrupt[1], kRngAlgorithm);
	long n = long(seconds * 48000.0);
	uint64_t steps[2] = {0, 0};
	for (long i = 0; i < n; i++) {
		SeqFrameOut o;
		e.process(SeqFrameIn{}, p, o);
		for (int h = 0; h < 2; h++) {
			const TickResult& r = o.tick[h];
			if (!r.ticked) continue;
			const Step& st = q.stepAt(h, r.play);
			std::fprintf(csv, "%ld,%d,%llu,%d,%d,%d,%d,%d,%d,%d,%.6f,%.6f\n", i, h + 1, (unsigned long long)steps[h]++,
			             r.play + 1, r.write + 1, st.gate, r.trigger, r.flipped, r.cvRenewed, r.corruptFlip, st.cv,
			             o.cv[h]);
			if (r.flipped || r.cvRenewed)
				std::fprintf(log, "%9ld  SEQ%d play %2d write %2d: %s%s%s\n", i, h + 1, r.play + 1, r.write + 1,
				             r.flipped ? (q.stepAt(h, r.write).gate ? "bit ON" : "bit OFF") : "",
				             r.flipped && r.cvRenewed ? " + " : "", r.cvRenewed ? "new voltage" : "");
		}
	}
	std::fprintf(log, "# %llu + %llu steps\n", (unsigned long long)steps[0], (unsigned long long)steps[1]);
	std::fclose(csv);
	std::fclose(log);
	std::printf("%s, %s: %llu + %llu steps\n", csvPath, logPath, (unsigned long long)steps[0],
	            (unsigned long long)steps[1]);
	return 0;
}
