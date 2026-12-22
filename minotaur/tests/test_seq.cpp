// MINOTAUR M1 gates: the register sequencer, CORRUPT, quantizer and clocking, headless.
// Test IDs are the spec's (docs/IMPLEMENTATION_SPEC.md §15); status in docs/TEST_MATRIX.md.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Build: g++ -std=c++17 -O2 -Wall -Wextra -Idsp/include tests/test_seq.cpp -o build/test_seq
#include <minotaur/clock.hpp>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace minotaur;

static int failures = 0, checks = 0;
static void check(bool ok, const char* what, double a = NAN, double b = NAN) {
	checks++;
	if (!ok) failures++;
	if (std::isnan(a))
		std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
	else
		std::printf("%s  %s  (%.6g, %.6g)\n", ok ? "ok  " : "FAIL", what, a, b);
}

// FNV-1a over the stored sequence: gates and the exact CV bits.
static uint64_t hashBanks(const SeqState& s) {
	uint64_t h = 0xcbf29ce484222325ull;
	auto mix = [&](uint32_t x) {
		for (int i = 0; i < 4; i++) {
			h ^= (x >> (8 * i)) & 0xff;
			h *= 0x100000001b3ull;
		}
	};
	for (const Bank& b : s.banks) {
		mix(b.length);
		for (const Step& st : b.steps) {
			uint32_t bits;
			std::memcpy(&bits, &st.cv, 4);
			mix(st.gate);
			mix(bits);
		}
	}
	return h;
}

static bool banksEqual(const SeqState& a, const SeqState& b) { return hashBanks(a) == hashBanks(b); }

static void setStep(Sequencer& q, int bank, int i, bool g, float cv) {
	q.s.banks[bank].steps[i].gate = g;
	q.s.banks[bank].steps[i].cv = cv;
}

// A trace of N ticks on head h: one bit per tick for the trigger, folded into a hash.
static uint64_t traceHash(Sequencer& q, int h, int n, float corrupt) {
	uint64_t x = 0x9e3779b97f4a7c15ull;
	for (int i = 0; i < n; i++) {
		TickResult r = q.tick(h, corrupt);
		x = splitmix64(x ^ (uint64_t(r.play) | uint64_t(r.trigger) << 8 | uint64_t(r.flipped) << 9 |
		                    uint64_t(r.cvRenewed) << 10));
	}
	return x;
}

static void testSequencer() {
	std::printf("\n-- SEQ --\n");
	{ // SEQ-001
		Sequencer q(7);
		q.setRunning(true);
		bool ok = q.activeLen(0) == 8 && q.activeLen(1) == 8 && q.playPos(0) == 0 && q.writePos(0) == 0 &&
		          q.playPos(1) == 0 && q.s.heads[0].writeOffset == 0;
		check(ok, "SEQ-001 init: two banks of 8 active steps, heads aligned at bit 1");
		SeqState before = q.s;
		int trig = 0;
		for (int i = 0; i < 10000; i++)
			for (int h = 0; h < 2; h++) trig += q.tick(h, 0.f).trigger;
		check(trig == 0 && banksEqual(before, q.s), "SEQ-001 10k ticks of an empty sequence: no trigger, no mutation");
	}
	{ // SEQ-002
		Sequencer a(42), b(42), c(43);
		for (Sequencer* q : {&a, &b, &c}) q->bitFlipButton(0);
		const Step& s = a.s.banks[0].steps[0];
		check(s.gate && s.cv >= -5.f && s.cv <= 5.f, "SEQ-002 BIT FLIP off->on: gate ON, stored CV in [-5, +5]", s.cv, 0);
		check(a.s.banks[0].steps[0].cv == b.s.banks[0].steps[0].cv, "SEQ-002 same seed, same voltage");
		check(a.s.banks[0].steps[0].cv != c.s.banks[0].steps[0].cv, "SEQ-002 another seed, another voltage");
	}
	{ // SEQ-003
		Sequencer q(5);
		q.bitFlipButton(0);
		float first = q.s.banks[0].steps[0].cv;
		q.bitFlipButton(0);
		bool offKept = !q.s.banks[0].steps[0].gate && q.s.banks[0].steps[0].cv == first;
		q.bitFlipButton(0);
		check(offKept, "SEQ-003 ON->OFF keeps the stored voltage [EXT DEFAULT]");
		check(q.s.banks[0].steps[0].gate && q.s.banks[0].steps[0].cv != first, "SEQ-003 OFF->ON again draws a new voltage",
		      first, q.s.banks[0].steps[0].cv);
		q.bitFlipButton(0); // off again
		q.setRunning(true);
		check(!q.tick(0, 0.f).trigger, "SEQ-003 an OFF bit fires no trigger");
	}
	{ // SEQ-004
		Sequencer q(1);
		q.s.scale = 0;
		setStep(q, 0, 0, true, 1.f);
		setStep(q, 0, 1, false, -2.5f);
		q.setRunning(true);
		TickResult r0 = q.tick(0, 0.f);
		float cv0 = q.outputCv(0, 1.f);
		TickResult r1 = q.tick(0, 0.f);
		float cv1 = q.outputCv(0, 1.f);
		check(r0.trigger && r0.play == 0 && cv0 == 1.f, "SEQ-004 ON step: trigger and its CV", cv0, 1);
		check(!r1.trigger && r1.play == 1 && cv1 == -2.5f, "SEQ-004 rest: no trigger, CV still follows the play head", cv1, -2.5);
	}
	{ // SEQ-005
		Sequencer q(9);
		for (int i = 0; i < 8; i++) setStep(q, 0, i, true, float(i) * 0.5f);
		q.writeOffsetInc(0);
		q.writeOffsetInc(0);
		q.setRunning(true);
		bool ok = true;
		for (int i = 0; i < 64; i++) {
			SeqState before = q.s;
			TickResult r = q.tick(0, 0.5f); // noon: CV renewals only
			ok &= r.write == (r.play + 2) % 8;
			for (int k = 0; k < 8; k++)
				if (k != r.write) ok &= std::memcmp(&before.banks[0].steps[k], &q.s.banks[0].steps[k], sizeof(Step)) == 0;
		}
		check(ok, "SEQ-005 write offset 2: mutations land 2 ahead of the play head and nowhere else");
		Sequencer f(9);
		f.writeOffsetInc(0);
		f.setRunning(true);
		TickResult r = f.tick(0, 0.f, true);
		check(r.flipped && r.write == 1 && f.s.banks[0].steps[1].gate && !f.s.banks[0].steps[0].gate && !r.trigger,
		      "SEQ-005 BIT FLIP acts at the write head; the play head reads its own step");
	}
	{ // SEQ-006
		Sequencer q(3);
		for (int i = 0; i < 8; i++) setStep(q, 0, i, i % 2 == 0, float(i));
		q.setLength(0, 5);
		SeqState orig = q.s;
		q.bitShift(0);
		bool ok = true;
		for (int i = 0; i < 5; i++) {
			const Step& was = orig.banks[0].steps[(i + 4) % 5];
			ok &= q.s.banks[0].steps[i].gate == was.gate && q.s.banks[0].steps[i].cv == was.cv;
		}
		for (int i = 5; i < 8; i++) ok &= q.s.banks[0].steps[i].cv == orig.banks[0].steps[i].cv;
		check(ok, "SEQ-006 BIT SHIFT rotates gate+CV tuples right inside LENGTH 5; bit 5 wraps to 1; 6-8 untouched");
		q.bitShift(0);
		q.bitShift(0);
		q.rotateReset(0);
		check(banksEqual(orig, q.s), "SEQ-006 BIT SHIFT + RESET restores the original positions");
		for (int i = 0; i < 5; i++) q.bitShift(0);
		check(banksEqual(orig, q.s), "SEQ-006 LENGTH shifts make a full turn");
	}
	{ // SEQ-007
		Sequencer q(4);
		setStep(q, 0, 0, true, 1.f);
		q.setRunning(true);
		for (int i = 0; i < 5; i++) q.tick(0, 0.f);
		q.writeOffsetInc(0);
		q.writeOffsetInc(0);
		q.writeOffsetInc(0);
		q.reset();
		bool atStart = q.playPos(0) == 0 && q.s.heads[0].writeOffset == 3 && q.writePos(0) == 3;
		TickResult r = q.tick(0, 0.f);
		check(atStart, "SEQ-007 RESET: play head to bit 1, write offset kept");
		check(r.play == 0 && r.trigger, "SEQ-007 the first clock after RESET plays bit 1");
		q.setRunning(false);
		q.advance();
		q.setRunning(true);
		check(q.tick(0, 0.f).play == 1, "SEQ-007 after ADVANCE the first clock plays the bit the head stands on");
	}
	{ // SEQ-008
		Sequencer q(11);
		q.s.scale = 0;
		for (int i = 0; i < 8; i++) {
			setStep(q, 0, i, true, 0.1f * float(i));
			setStep(q, 1, i, i == 2, -0.1f * float(i));
		}
		q.setRunning(true);
		q.tick(0, 0.f);
		q.tick(0, 0.f);
		q.tick(0, 0.f); // SEQ1 at bit 3
		q.setChain(true);
		check(q.s.mode == SeqMode::ReferenceChain16 && q.activeLen(0) == 16 && q.activeLen(1) == 16,
		      "SEQ-008 CHAIN: one 16-address space for both heads");
		check(q.playPos(1) == q.playPos(0), "SEQ-008 CHAIN sets the play heads in phase");
		check(&q.stepAt(0, 10) == &q.s.banks[1].steps[2] && &q.stepAt(1, 10) == &q.s.banks[1].steps[2],
		      "SEQ-008 both heads address the same storage (address 11 = SEQ2 bit 3)");
		q.reset();
		for (int i = 0; i < 10; i++) q.tick(0, 0.f); // head 1 -> 9
		for (int i = 0; i < 11; i++) q.tick(1, 0.f); // head 2 -> 10
		check(q.playPos(0) == 9 && q.playPos(1) == 10, "SEQ-008 independent clocks walk the shared steps independently",
		      q.playPos(0), q.playPos(1));
		check(q.outputCv(1, 1.f) == -0.2f && q.outputCv(1, 0.5f) == -0.1f, "SEQ-008 each head has its own CV RANGE");
		q.bitShift(1);
		check(q.playPos(1) == 11 && q.s.chainOffset == 1, "SEQ-008 chained BIT SHIFT 2 moves SEQ2's play head once");
		q.rotateReset(1);
		check(q.playPos(1) == q.playPos(0), "SEQ-008 chained BIT SHIFT 2 + RESET snaps SEQ2 to SEQ1");
		SeqState before = q.s;
		q.bitShift(0);
		check(q.s.banks[1].steps[0].cv == before.banks[0].steps[7].cv &&
		          q.s.banks[0].steps[0].cv == before.banks[1].steps[7].cv,
		      "SEQ-008 chained BIT SHIFT 1 rotates across both banks");
		q.rotateReset(0);
		check(banksEqual(before, q.s), "SEQ-008 chained rotate reset");
		q.setChain(false);
		check(q.s.mode == SeqMode::Reference8 && q.activeLen(0) == 8 && banksEqual(before, q.s),
		      "SEQ-008 unchaining keeps every step");
	}
	{ // SEQ-009
		Sequencer q(12);
		q.setMode(SeqMode::Minotaur16);
		q.lengthReset(0);
		q.lengthReset(1);
		setStep(q, 0, 12, true, 4.f);
		check(q.activeLen(0) == 16 && q.activeLen(1) == 16 && !q.s.banks[1].steps[12].gate,
		      "SEQ-009 MINOTAUR_16: two independent 16-step banks, no aliasing");
		q.setMode(SeqMode::Reference8);
		check(q.activeLen(0) == 8 && q.s.banks[0].steps[12].cv == 4.f, "SEQ-009 a reference view hides steps 9-16, never deletes them");
		q.setMode(SeqMode::Minotaur16);
		q.setRunning(true);
		int last = 0;
		for (int i = 0; i < 13; i++) last = q.tick(0, 0.f).play;
		check(last == 12 && q.outputCv(0, 1.f) > 0.f, "SEQ-009 step 13 plays again in MINOTAUR_16");
	}
	{ // SEQ-010
		Sequencer q(13);
		q.setMode(SeqMode::Minotaur16);
		q.lengthReset(0);
		q.lengthReset(1);
		q.setChain(true);
		q.setRunning(true);
		int last = 0;
		for (int i = 0; i < 32; i++) last = q.tick(1, 0.f).play;
		check(q.s.mode == SeqMode::MinotaurChain32 && q.activeLen(0) == 32 && last == 31,
		      "SEQ-010 MINOTAUR_CHAIN_32: heads traverse 32 shared positions");
	}
	{ // LENGTH cycling (p. 15)
		Sequencer q(1);
		int seen[9];
		for (int i = 0; i < 9; i++) {
			seen[i] = q.bankLen(0);
			q.lengthPress(0);
		}
		check(seen[0] == 8 && seen[1] == 7 && seen[7] == 1 && seen[8] == 8, "LENGTH steps 8,7,...,1,8");
	}
}

static void testMutation() {
	std::printf("\n-- MUT --\n");
	{ // MUT-001
		Sequencer q(99);
		for (int i = 0; i < 8; i++) setStep(q, 0, i, i % 3 != 0, float(i) - 3.f);
		SeqState before = q.s;
		q.setRunning(true);
		uint64_t t1 = traceHash(q, 0, 1000000, 0.f);
		bool same = banksEqual(before, q.s);
		Sequencer r(99);
		r.s.banks[0] = before.banks[0];
		r.setRunning(true);
		check(same, "MUT-001 CORRUPT=0: 10^6 ticks, stored sequence unchanged");
		check(t1 == traceHash(r, 0, 1000000, 0.f), "MUT-001 the trace repeats exactly");
	}
	const int N = 400000;
	{ // MUT-002
		Sequencer q(2024);
		for (int i = 0; i < 8; i++) setStep(q, 0, i, true, 0.f);
		q.setRunning(true);
		int renew = 0, flips = 0;
		for (int i = 0; i < N; i++) {
			TickResult r = q.tick(0, 0.5f);
			renew += r.cvRenewed;
			flips += r.flipped;
		}
		double p = double(renew) / N, sigma = std::sqrt(0.25 * 0.75 / N);
		check(flips == 0, "MUT-002 CORRUPT noon: no bit ever flips");
		check(std::fabs(p - 0.25) < 5 * sigma, "MUT-002 CORRUPT noon: CV renewal ~25% of eligible (ON) steps", p, 5 * sigma);
	}
	{ // MUT-003
		Sequencer q(77);
		q.setRunning(true);
		int flips = 0, eligible = 0, renew = 0;
		for (int i = 0; i < N; i++) {
			bool wasOn = q.stepAt(0, (q.s.heads[0].armed ? q.playPos(0) : (q.playPos(0) + 1) % 8)).gate;
			TickResult r = q.tick(0, 1.f);
			flips += r.flipped;
			if (wasOn && !r.flipped) {
				eligible++;
				renew += r.cvRenewed;
			}
		}
		double pf = double(flips) / N, pr = double(renew) / eligible;
		check(std::fabs(pf - 0.5) < 5 * std::sqrt(0.25 / N), "MUT-003 CORRUPT max: bit flips ~50% of steps", pf, 0.5);
		check(std::fabs(pr - 0.5) < 5 * std::sqrt(0.25 / eligible), "MUT-003 CORRUPT max: CV renewal ~50% of eligible steps", pr,
		      eligible);
	}
	{ // MUT-004: streams are isolated
		Sequencer a(5), b(5);
		for (Sequencer* q : {&a, &b}) {
			for (int i = 0; i < 8; i++) setStep(*q, 0, i, true, 0.f);
			q->setRunning(true);
		}
		Pcg32 analog;
		analog.seedStream(5, "source_analog_A");
		uint64_t x = 0, y = 0;
		for (int i = 0; i < 20000; i++) {
			x = splitmix64(x ^ a.tick(0, 0.8f).flipped);
			a.tick(1, 0.f);
			for (int k = 0; k < 3; k++) analog.next(); // an analog-drift source drawing in between
			y = splitmix64(y ^ b.tick(0, 0.8f).flipped);
			b.tick(1, 1.f); // SEQ2 fully corrupting in this run only
		}
		check(x == y, "MUT-004 SEQ1's flip trace is identical in both runs");
		uint64_t ha = 0, hb = 0;
		for (int i = 0; i < 8; i++) {
			ha = splitmix64(ha ^ a.s.banks[0].steps[i].gate ^ uint64_t(std::fabs(a.s.banks[0].steps[i].cv) * 1e6) << 1);
			hb = splitmix64(hb ^ b.s.banks[0].steps[i].gate ^ uint64_t(std::fabs(b.s.banks[0].steps[i].cv) * 1e6) << 1);
		}
		bool seq2Differs = !banksEqual(a.s, b.s);
		check(seq2Differs, "MUT-004 (control) SEQ2 really ran differently in the two runs");
		check(ha == hb, "MUT-004 other streams (analog drift, SEQ2's CORRUPT) never change SEQ1's mutations");
	}
	{ // MUT-005
		Sequencer q(31);
		q.setRunning(true);
		traceHash(q, 0, 5000, 1.f);
		SeqState snap = q.s;
		uint64_t t1 = traceHash(q, 0, 5000, 0.7f);
		q.s = snap;
		uint64_t t2 = traceHash(q, 0, 5000, 0.7f);
		check(t1 == t2, "MUT-005 a snapshot (state + RNG) replays the same future");
		q.bufferSave();
		SeqState saved = q.s;
		traceHash(q, 0, 3000, 1.f);
		check(!banksEqual(saved, q.s), "MUT-005 CORRUPT changed the sequence");
		q.bufferRecall();
		check(banksEqual(saved, q.s), "MUT-005 BUFFER recall restores the exact gates and voltages");
	}
	{ // BUFFER contents and clear (p. 35, 37)
		Sequencer q(8);
		q.setLength(0, 5);
		q.writeOffsetInc(1);
		q.s.scale = 12;
		q.setChain(true);
		q.bufferSave();
		q.setChain(false);
		q.setLength(0, 8);
		q.writeOffsetReset(1);
		q.s.scale = 3;
		q.bufferRecall();
		check(q.bankLen(0) == 5 && q.s.heads[1].writeOffset == 1 && q.s.scale == 12 && q.s.mode == SeqMode::ReferenceChain16,
		      "BUFFER keeps lengths, write offsets, quantizer and CHAIN status");
		q.bitFlipButton(0);
		q.clear();
		bool empty = q.s.scale == 0 && q.s.heads[0].writeOffset == 0 && q.s.heads[1].writeOffset == 0;
		for (const Bank& b : q.s.banks)
			for (const Step& st : b.steps) empty &= !st.gate && st.cv == 0.f;
		check(empty, "BUFFER + RESET clears bits, quantizer and write offsets");
	}
	{ // ledger C2: one flip even when button and CORRUPT both ask
		int both = 0, flipped = 0;
		for (uint64_t seed = 1; seed <= 2000; seed++) {
			Sequencer q(seed);
			q.setRunning(true);
			Pcg32 peek = q.s.gateRng[0];
			bool corruptWants = peek.uniform() < corruptGateProb(1.f);
			TickResult r = q.tick(0, 1.f, true);
			if (corruptWants) {
				both++;
				flipped += r.flipped && q.s.banks[0].steps[0].gate;
			}
		}
		check(both > 0 && flipped == both, "C2 BIT FLIP + CORRUPT on the same step flip the bit once, not twice", both, flipped);
	}
}

static void testQuantizer() {
	std::printf("\n-- QTZ --\n");
	{ // QTZ-001
		Sequencer q(1);
		q.s.scale = kScaleMajor;
		setStep(q, 0, 0, true, 3.1f);
		float full = q.outputCv(0, 1.f), half = q.outputCv(0, 0.5f), zero = q.outputCv(0, 0.f);
		check(full != half && half == quantize(3.1f * 0.5f, kScaleMajor) && zero == 0.f,
		      "QTZ-001 CV RANGE comes before the quantizer (same stored CV, different notes)", full, half);
		check(q.s.banks[0].steps[0].cv == 3.1f, "QTZ-001 the stored voltage is never overwritten");
	}
	{ // QTZ-002
		const char* manual[16] = {"Unquantized", "Chromatic", "Major", "Pentatonic", "Melodic Minor", "Harmonic Minor",
		                          "Diminished 6th", "Whole Tone", "Hirajoshi Pentatonic", "7 Sus 4", "Major 7th",
		                          "Major 13th", "Minor 7th", "Minor 11th", "Hang Drum Tuning", "Quads Tuning"};
		bool names = true;
		for (int i = 0; i < 16; i++) names &= std::strcmp(kScales[i].name, manual[i]) == 0;
		check(names, "QTZ-002 16 modes in the manual's order (Unquantized = #1 = SEQ1 bit 1)");
		Pcg32 r;
		r.seedStream(1, "qtz");
		bool inScale = true, idem = true, finite = true;
		for (int sc = 1; sc < 16; sc++)
			for (int i = 0; i < 20000; i++) {
				float v = r.voltage(), qv = quantize(v, sc);
				double semis = qv * 12.0;
				int n = int(std::lround(semis));
				inScale &= std::fabs(semis - n) < 1e-4 && (kScales[sc].mask >> (((n % 12) + 12) % 12) & 1u);
				idem &= quantize(qv, sc) == qv;
				// nearest: no scale note strictly closer
				for (int d = -6; d <= 6; d++) {
					int m = n + d;
					if ((kScales[sc].mask >> (((m % 12) + 12) % 12) & 1u) && std::fabs(m / 12.0 - v) < std::fabs(qv - v) - 1e-6)
						inScale = false;
				}
				finite &= std::isfinite(qv);
			}
		check(inScale, "QTZ-002 every mode outputs the nearest note of its own scale");
		check(idem && finite, "QTZ-002 quantizing twice changes nothing; outputs finite");
		check(quantize(0.125f, 15) == 0.f && quantize(0.25f, 7) == float(2 / 12.0), "QTZ-002 an exact tie goes to the lower note (1.5 semis in Quads, 3 in Whole Tone)");
		check(quantize(NAN, 2) == 0.f && quantize(1.234f, 0) == 1.234f, "QTZ-002 NaN -> 0 V; Unquantized passes through");
	}
	{ // QTZ-003
		Sequencer q(1);
		q.s.scale = kScaleMajor;
		setStep(q, 0, 0, true, 0.f);
		float before = q.outputCv(0, 1.f);
		q.midiNote(62);
		float after = q.outputCv(0, 1.f);
		check(std::fabs(after - before - 2.f / 12.f) < 1e-6 && q.s.banks[0].steps[0].cv == 0.f,
		      "QTZ-003 MIDI Note On transposes the quantized output; raw data untouched", before, after);
		q.s.scale = 0;
		q.midiNote(70);
		check(q.s.rootMidi == 62, "QTZ-003 Unquantized ignores Note On (p. 47)");
	}
}

// Engine helper: n samples, a per-sample hook fills the inputs.
template <class F>
static std::vector<SeqFrameOut> run(SeqEngine& e, const SeqParams& p, int n, F fill) {
	std::vector<SeqFrameOut> out(n);
	for (int i = 0; i < n; i++) {
		SeqFrameIn in;
		fill(i, in);
		e.process(in, p, out[i]);
	}
	return out;
}

static void testClock() {
	std::printf("\n-- CLK --\n");
	SeqParams p;
	{ // CLK-001
		SeqEngine e(1);
		e.seq.setRunning(true);
		int n1 = 0, n2 = 0;
		auto out = run(e, p, 24000, [](int i, SeqFrameIn& in) {
			in.clockPatched[0] = in.clockPatched[1] = true;
			in.clock[0] = (i % 400) < 20 ? 5.f : 0.f;
			in.clock[1] = (i % 300) < 20 ? 5.f : 0.f;
		});
		bool walk = true;
		for (auto& o : out) {
			if (o.tick[0].ticked) walk &= o.tick[0].play == n1++ % 8;
			if (o.tick[1].ticked) walk &= o.tick[1].play == n2++ % 8;
		}
		check(n1 == 60 && n2 == 80 && walk, "CLK-001 clocks at 3:4: 60 and 80 steps, each head on its own phase", n1, n2);
	}
	{ // CLK-002
		SeqEngine e(1);
		e.seq.setRunning(true);
		int ticks = 0;
		for (auto& o : run(e, p, 4000, [](int i, SeqFrameIn& in) {
			     in.clockPatched[0] = true;
			     in.clock[0] = (i >= 100 && i < 3000) ? 10.f : 0.f;
		     }))
			ticks += o.tick[0].ticked;
		check(ticks == 1, "CLK-002 a clock held high is one step", ticks, 1);

		for (FlipMode fm : {FlipMode::LevelAtWrite, FlipMode::Edge}) {
			SeqEngine f(1);
			f.seq.s.flipMode = fm;
			f.seq.setRunning(true);
			int flips = 0;
			for (auto& o : run(f, p, 4000, [](int i, SeqFrameIn& in) {
				     in.clockPatched[0] = true;
				     in.clock[0] = (i % 500) < 10 ? 5.f : 0.f;
				     in.flip[0] = (i >= 250 && i < 2250) ? 5.f : 0.f; // high across 4 clocks
			     }))
				flips += o.tick[0].flipped;
			if (fm == FlipMode::LevelAtWrite)
				check(flips == 4, "CLK-002 BIT FLIP jack held high: every write step flips (LEVEL_AT_WRITE, ledger C1)", flips, 4);
			else
				check(flips == 1, "CLK-002 BIT FLIP jack held high in EDGE mode: one flip", flips, 1);
		}
	}
	{ // CLK-003
		SeqEngine e(1);
		for (int i = 0; i < 8; i++) e.seq.s.banks[0].steps[i].gate = true;
		e.seq.setRunning(true);
		std::vector<int> plays;
		auto rec = [&](const std::vector<SeqFrameOut>& v) {
			for (auto& o : v)
				if (o.tick[0].ticked) plays.push_back(o.tick[0].play);
		};
		// MIDI: start, 3 steps (6 pulses each), stop, continue, 1 step, start again, 1 step.
		auto midi = [&](bool start, bool stop, bool cont, int pulses) {
			rec(run(e, p, 1, [&](int, SeqFrameIn& in) {
				in.midiStart = start;
				in.midiStop = stop;
				in.midiContinue = cont;
			}));
			for (int k = 0; k < pulses; k++)
				rec(run(e, p, 20, [](int i, SeqFrameIn& in) { in.midiClock = i == 0; }));
		};
		midi(true, false, false, 18);
		midi(false, true, false, 12);
		midi(false, false, true, 6);
		midi(true, false, false, 6);
		std::vector<int> want = {0, 1, 2, 3, 0};
		check(plays == want, "CLK-003 MIDI Start resets, Stop holds, Continue resumes without reset, Start again plays bit 1");
		SeqEngine r(1);
		r.seq.setRunning(true);
		r.seq.s.banks[0].steps[0].gate = true;
		auto o = run(r, p, 900, [](int i, SeqFrameIn& in) {
			in.clockPatched[0] = true;
			in.clock[0] = (i % 300) < 10 ? 5.f : 0.f;
			in.reset = (i >= 600 && i < 610) ? 5.f : 0.f; // reset on the same sample as the 3rd clock
		});
		check(o[600].tick[0].ticked && o[600].tick[0].play == 0 && o[600].tick[0].trigger,
		      "CLK-003 RESET and clock on one sample: bit 1 plays, never bit 2");
		r.seq.setRunning(false);
		r.seq.setRunning(true);
		auto o2 = run(r, p, 300, [](int i, SeqFrameIn& in) {
			in.clockPatched[0] = true;
			in.clock[0] = (i % 300) < 10 ? 5.f : 0.f;
		});
		check(o2[0].tick[0].play == 1, "CLK-003 RUN/STOP does not reset");
	}
	{ // CLK-004
		SeqEngine e(1);
		e.seq.setRunning(true);
		SeqParams q = p;
		Pcg32 r;
		r.seedStream(4, "tempo");
		double phase = 0;
		int ticks = 0, expect = 0, minGap = 1 << 30, last = -1;
		for (int i = 0; i < 480000; i++) {
			if (i % 1777 == 0) q.tempoHz = 1.0 + 40.0 * r.uniform();
			SeqFrameOut o;
			e.process(SeqFrameIn{}, q, o);
			phase += q.tempoHz / 48000.0;
			if (o.masterTick) {
				ticks++;
				if (last >= 0 && i - last < minGap) minGap = i - last;
				last = i;
			}
		}
		expect = int(phase);
		check(ticks == expect, "CLK-004 random tempo changes every 37 ms: steps = whole periods elapsed", ticks, expect);
		check(minGap >= int(48000 / 41.0) - 1, "CLK-004 no double step at a tempo change", minGap, 48000 / 41.0);
	}
	// Ratcheted steps 1-2 on SEQ1 (Minotaur16), SEQ2 silent: the shared setup for
	// CLK-005/CLK-006. Stopping mid-step must cancel the pending repeats and keep
	// the stopped time out of the next interval (issue #3).
	auto ratchetSetup = [](SeqEngine& e) {
		e.seq.setMode(SeqMode::Minotaur16);
		for (int i = 0; i < 2; i++) {
			Step& st = e.seq.s.banks[0].steps[i];
			st.gate = true;
			st.cv = 0.f;
			st.prob = 100;
			st.ratchet = 4;
			st.glide = false;
		}
		e.seq.setRunning(true);
	};
	{ // CLK-005: MIDI Stop / Continue mid-step (issue #3 repro)
		SeqEngine e(1);
		ratchetSetup(e);
		auto o = run(e, p, 30000, [](int i, SeqFrameIn& in) {
			in.clockPatched[0] = true;
			in.clock[0] = (i % 6000) < 10 ? 10.f : 0.f;
			in.midiStop = (i == 100);
			in.midiContinue = (i == 18000);
		});
		std::vector<int> edges;
		float prevTrig = 0.f;
		for (int i = 0; i < (int)o.size(); i++) {
			if (o[i].trig[0] > 2.5f && prevTrig <= 2.5f) edges.push_back(i);
			prevTrig = o[i].trig[0];
		}
		check(edges == (std::vector<int>{0, 18000, 19500, 21000, 22500}),
		      "CLK-005 Stop cancels repeats; Continue fires step 2's repeats on the 6000-sample period");
		bool silent = true;
		for (int i = 100; i < 18000; i++)
			silent &= o[i].trig[0] == 0.f && o[i].egVelocity == 0.f && !o[i].tick[0].ticked;
		check(silent, "CLK-005 no TRIG, EG or tick between MIDI Stop and Continue");
		check(o[0].tick[0].play == 0 && o[18000].tick[0].ticked && o[18000].tick[0].play == 1,
		      "CLK-005 Continue resumes on step 2, not a reset or a replay");
	}
	{ // CLK-006: RUN goes low, then returns before the first repeat deadline
		SeqEngine e(1);
		ratchetSetup(e);
		std::vector<SeqFrameOut> out;
		out.reserve(12000);
		std::vector<int> before, after;
		float prevTrig = 0.f;
		for (int i = 0; i < 12000; i++) {
			if (i == 200) e.seq.setRunning(false);
			if (i == 500) e.seq.setRunning(true);
			SeqFrameIn in;
			in.clockPatched[0] = true;
			in.clock[0] = (i % 6000) < 10 ? 10.f : 0.f;
			SeqFrameOut o;
			e.process(in, p, o);
			if (o.trig[0] > 2.5f && prevTrig <= 2.5f) {
				if (i < 6000) before.push_back(i);
				else after.push_back(i);
			}
			prevTrig = o.trig[0];
			out.push_back(o);
		}
		check(before == (std::vector<int>{0}),
		      "CLK-006 RUN low before the first repeat deadline: only step 1 fires, no repeats while stopped");
		check(after == (std::vector<int>{6000, 7500, 9000, 10500}),
		      "CLK-006 early resume: repeats keep the 6000-sample period, not one measured from the resume");
		bool silent = true;
		for (int i = 200; i < 6000; i++)
			silent &= out[i].trig[0] == 0.f && out[i].egVelocity == 0.f && !out[i].tick[0].ticked;
		check(silent, "CLK-006 no TRIG, EG or tick while RUN is low");
		check(out[6000].tick[0].ticked && out[6000].tick[0].play == 1,
		      "CLK-006 first step after RUN returns plays step 2, head not reset");
		check(e.seq.s.heads[0].pos == 1, "CLK-006 head stays on step 2 at the end");
	}
	{ // MIDI clock precedence (p. 47)
		SeqEngine e(1);
		e.seq.setRunning(true);
		SeqParams q = p;
		q.tempoHz = 2.0;
		int midiTicks = 0, intTicks = 0;
		auto o = run(e, q, 48000 * 7, [](int i, SeqFrameIn& in) { in.midiClock = i < 48000 && i % 1000 == 0; });
		for (int i = 0; i < (int)o.size(); i++) {
			if (!o[i].tick[0].ticked) continue;
			if (i < 47000 + 5 * 48000) midiTicks++; // last pulse at 47000
			else intTicks++;
		}
		check(midiTicks == 8, "MIDI clock drives the steps while it pulses, internal TEMPO is ignored", midiTicks, 8);
		check(o[47000 + 5 * 48000 - 10].midiClockActive && !o[47000 + 5 * 48000 + 10].midiClockActive && intTicks >= 1,
		      "MIDI clock times out after 5 s, TEMPO takes over");
		SeqEngine j(1);
		j.seq.setRunning(true);
		int t = 0;
		for (auto& oo : run(j, q, 48000, [](int i, SeqFrameIn& in) {
			     in.midiClock = i % 1000 == 0;
			     in.clockPatched[0] = true; // patched but silent
		     }))
			t += oo.tick[0].ticked + oo.tick[1].ticked;
		check(t == 0, "a patched CLOCK 1 jack overrides MIDI for both SEQs (CLOCK 2 normalled to it)");
	}
	{ // EG TRIG MIX (p. 34)
		check(egTriggerVelocity(true, true, 0.f) == 1.f && egTriggerVelocity(false, true, 0.f) == 0.f,
		      "EG TRIG MIX CCW: SEQ1 at 100%, SEQ2 suppressed");
		check(egTriggerVelocity(true, false, 0.5f) == 1.f && egTriggerVelocity(false, true, 0.5f) == 1.f,
		      "EG TRIG MIX noon: both at the same level");
		check(egTriggerVelocity(true, false, 0.75f) == 0.5f && egTriggerVelocity(false, false, 0.3f) == 0.f,
		      "EG TRIG MIX in between weights the streams [EXT DEFAULT]");
	}
}

// The golden trace: a fixed scenario whose result is pinned. Integer RNG + exactly
// representable float steps, so the hash is the same with any IEEE-754 compiler.
static void testGolden() {
	std::printf("\n-- golden --\n");
	Sequencer q(0x4d494e4fULL);
	q.setRunning(true);
	q.bitFlipButton(0);
	for (int i = 0; i < 4096; i++) {
		q.tick(0, (i % 64) / 63.f);
		q.tick(1, 1.f - (i % 64) / 63.f);
		if (i == 1000) q.setChain(true);
		if (i == 2000) q.bitShift(0);
		if (i == 3000) q.setChain(false);
	}
	uint64_t h = hashBanks(q.s);
	std::printf("     golden hash %016llx\n", (unsigned long long)h);
	check(h == 0x7364d790cc18d39cull, "SER-002 golden trace (seed MINO, 4096 steps, chain + shift) matches the pinned hash");

	auto t0 = std::chrono::steady_clock::now();
	Sequencer b(1);
	b.setRunning(true);
	traceHash(b, 0, 2000000, 0.75f);
	double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
	check(s < 2.0, "2M CORRUPTing ticks in under 2 s (spec §17.2: >100k ticks in seconds)", s, 2.0);
}

// A new module starts with a pattern (MINOTAUR addition): it plays without any setup, the
// pattern is a function of its seed, and the CORRUPT future is not touched by it.
static void testStartPattern() {
	std::printf("\n-- start pattern --\n");
	Sequencer a(7), b(7);
	a.randomizePattern(99);
	b.randomizePattern(99);
	int gates = 0;
	bool same = true, cvSet = true;
	for (int k = 0; k < 2; k++)
		for (int i = 0; i < kBankSteps; i++) {
			const Step &x = a.s.banks[k].steps[i], &y = b.s.banks[k].steps[i];
			gates += x.gate;
			same &= x.gate == y.gate && x.cv == y.cv;
			cvSet &= x.cv != 0.f;
		}
	check(same, "the start pattern is a function of its seed");
	check(gates >= 8 && gates <= 24, "about half the 32 steps start on", double(gates), 16.0);
	check(cvSet, "every step has a voltage, so a later flip ON plays one");
	Sequencer c(7);
	check(c.s.cvRng[0].state == a.s.cvRng[0].state && c.s.gateRng[1].state == a.s.gateRng[1].state,
	      "the CORRUPT streams are untouched");
	a.setRunning(true);
	int trig = 0;
	for (int i = 0; i < 64; i++) trig += a.tick(0, 0.f).trigger;
	check(trig > 0, "with CORRUPT at 0 the start pattern triggers", double(trig), 1.0);
	Sequencer d(7);
	d.randomizePattern(100);
	bool differs = false;
	for (int i = 0; i < kBankSteps; i++) differs |= d.s.banks[0].steps[i].gate != a.s.banks[0].steps[i].gate;
	check(differs, "another seed gives another pattern");
}

// M5: per-step probability, ratchets and glide (MINOTAUR modes only), and the editing /
// mutation / snapshot operations.
static void testWorkstation() {
	std::printf("\n-- M5 workstation --\n");
	auto allOn = [](Sequencer& q, uint8_t prob, uint8_t rat, bool glide) {
		for (int k = 0; k < 2; k++)
			for (int i = 0; i < kBankSteps; i++) {
				Step st;
				st.gate = true;
				st.cv = float(i % 5) - 2.f;
				st.prob = prob;
				st.ratchet = rat;
				st.glide = glide;
				q.setStep(k, i, st);
			}
	};
	{ // probability
		auto fired = [&](SeqMode m, uint8_t prob) {
			Sequencer q(77);
			q.setMode(m);
			allOn(q, prob, 1, false);
			q.setRunning(true);
			int n = 0;
			for (int i = 0; i < 4000; i++) n += q.tick(0, 0.f).trigger;
			return n;
		};
		const int p0 = fired(SeqMode::Minotaur16, 0), p100 = fired(SeqMode::Minotaur16, 100), p50 = fired(SeqMode::Minotaur16, 50);
		check(p0 == 0 && p100 == 4000, "probability 0 % never fires, 100 % always", double(p0), double(p100));
		check(p50 > 1800 && p50 < 2200, "probability 50 % fires about half the steps", double(p50), 2000.0);
		check(fired(SeqMode::Reference8, 0) == 4000, "Classic ignores probability: every ON step fires");
		check(fired(SeqMode::Minotaur16, 50) == p50, "probability is repeatable from the seed");

		// Skips come from their own stream: CORRUPT writes the same with or without them.
		Sequencer a(5), b(5);
		a.setMode(SeqMode::Minotaur16);
		b.setMode(SeqMode::Minotaur16);
		allOn(a, 100, 1, false);
		allOn(b, 30, 1, false);
		a.setRunning(true);
		b.setRunning(true);
		for (int i = 0; i < 5000; i++) {
			a.tick(0, 0.9f);
			b.tick(0, 0.9f);
		}
		bool same = true;
		for (int i = 0; i < kBankSteps; i++)
			same &= a.s.banks[0].steps[i].gate == b.s.banks[0].steps[i].gate && a.s.banks[0].steps[i].cv == b.s.banks[0].steps[i].cv;
		check(same, "skipped steps don't change what CORRUPT writes (separate stream)");
	}
	{ // ratchets and glide, through the engine at a steady external clock
		auto render = [&](SeqMode m, uint8_t rat, bool glide, std::vector<SeqFrameOut>& out) {
			SeqEngine e(3);
			e.seq.setMode(m);
			allOn(e.seq, 100, rat, glide);
			e.seq.setRunning(true);
			SeqParams p;
			p.range[0] = 1.f;
			p.glideFraction = 0.5f;
			out = run(e, p, 4800, [](int i, SeqFrameIn& in) {
				in.clockPatched[0] = true;
				in.clock[0] = (i % 480) < 10 ? 5.f : 0.f;
			});
		};
		auto edges = [](const std::vector<SeqFrameOut>& o) {
			int n = 0;
			// From the second edge on: before two edges the step period is the TEMPO estimate.
			for (size_t i = 480; i < o.size(); i++) n += o[i].trig[0] > 2.5f && o[i - 1].trig[0] <= 2.5f;
			return n;
		};
		std::vector<SeqFrameOut> o1, o3, oc;
		render(SeqMode::Minotaur16, 1, false, o1);
		render(SeqMode::Minotaur16, 3, false, o3);
		render(SeqMode::Reference8, 3, false, oc);
		check(edges(o1) == 9 && edges(o3) == 27, "ratchet 3 gives three triggers per step (9 steps after the first)", edges(o1), edges(o3));
		check(edges(oc) == 9, "Classic ignores ratchets", edges(oc), 9);
		int egs = 0;
		for (size_t i = 480; i < o3.size(); i++) egs += o3[i].egVelocity > 0.f;
		check(egs == 27, "every ratchet also fires the envelopes", egs, 27);

		std::vector<SeqFrameOut> og, on;
		render(SeqMode::Minotaur16, 1, true, og);
		render(SeqMode::Minotaur16, 1, false, on);
		// Steps 1 -> 2 (-1 V -> 0 V): the edge at 960, the slide over 240 samples.
		const float mid = og[960 + 120].cv[0], end = og[960 + 300].cv[0], jump = on[960 + 1].cv[0];
		check(mid > -0.9f && mid < -0.1f && std::fabs(end) < 1e-4f && std::fabs(jump) < 1e-4f,
		      "glide slides into the step over half of it; without glide the CV jumps", mid, end);
	}
	{ // editing and mutations
		Sequencer q(9);
		q.setMode(SeqMode::Minotaur16);
		q.setLength(0, 4);
		for (int i = 0; i < 4; i++) {
			Step st;
			st.gate = i != 2;
			st.cv = float(i);
			st.prob = uint8_t(10 * i);
			q.setStep(0, i, st);
		}
		Step bad;
		bad.cv = 99.f;
		bad.prob = 250;
		bad.ratchet = 9;
		q.setStep(1, 0, bad);
		const Step& b0 = q.s.banks[1].steps[0];
		check(b0.cv == 5.f && b0.prob == 100 && b0.ratchet == kMaxRatchet, "setStep clamps voltage, probability and ratchets");

		q.reverse(0);
		const Step* s = q.s.banks[0].steps;
		check(s[0].cv == 3.f && s[3].cv == 0.f && !s[1].gate && s[0].prob == 30 && s[4].cv == q.s.banks[0].steps[4].cv,
		      "REVERSE swaps whole steps inside LENGTH only");
		q.invertCv(0);
		check(s[0].cv == -3.f && s[1].cv == -2.f, "INVERT flips the voltages' sign");
		q.driftCv(0, 0.5f);
		bool bounded = true;
		const float before[4] = {-3.f, -2.f, -1.f, 0.f};
		for (int i = 0; i < 4; i++) bounded &= std::fabs(s[i].cv - before[i]) <= 0.5f + 1e-6f;
		check(bounded, "DRIFT moves each voltage by at most the amount");

		Sequencer m(4);
		m.setMode(SeqMode::Minotaur16);
		Sequencer m0 = m;
		m0.mutateOnce(0, 0.f);
		check(banksEqual(m0.s, m.s), "MUTATE ONCE at 0 changes nothing");
		m.mutateOnce(0, 1.f);
		check(!banksEqual(m.s, m0.s), "MUTATE ONCE at full rewrites steps");

		Sequencer f(6);
		f.setMode(SeqMode::Minotaur16);
		allOn(f, 100, 1, false);
		f.setFrozen(true);
		f.setRunning(true);
		SeqState before2 = f.s;
		for (int i = 0; i < 2000; i++) f.tick(0, 1.f);
		check(banksEqual(before2, f.s), "FREEZE: CORRUPT at full writes nothing");
		f.bitFlipButton(0);
		f.tick(0, 1.f);
		check(!banksEqual(before2, f.s), "FREEZE still lets BIT FLIP write");

		Sequencer n(8);
		n.setMode(SeqMode::Minotaur16);
		n.snapshotSave(3);
		SeqState saved = n.s;
		n.clear();
		n.snapshotRecall(3);
		n.snapshotRecall(5); // empty: nothing happens
		check(banksEqual(saved, n.s) && n.s.snaps[3].valid && !n.s.snaps[5].valid, "snapshot slots save and recall; an empty slot does nothing");

		// Undo's unit: content back, playback (heads, RNG, transport) untouched.
		Sequencer u(10);
		u.setMode(SeqMode::Minotaur16);
		u.setRunning(true);
		const Sequencer::Content c0 = u.content();
		SeqState pre = u.s;
		u.reverse(0);
		u.invertCv(1);
		u.setFrozen(true);
		u.snapshotSave(1);
		for (int i = 0; i < 37; i++) u.tick(0, 0.f);
		const uint8_t head = u.s.heads[0].pos;
		const uint64_t rng = u.s.cvRng[0].state;
		u.setContent(c0);
		check(banksEqual(pre, u.s) && !u.s.frozen && !u.s.snaps[1].valid && u.s.heads[0].pos == head && u.s.cvRng[0].state == rng,
		      "content restore (undo) brings back steps, FREEZE and slots, and leaves heads and RNG where they are");
	}
	{ // conditions: a one-step sequence, so every tick is a new loop
		auto plays = [](uint8_t c) {
			Sequencer q(12);
			q.setMode(SeqMode::Minotaur16);
			q.setLength(0, 1);
			Step st;
			st.gate = true;
			st.cond = c;
			q.setStep(0, 0, st);
			q.setRunning(true);
			std::string p;
			for (int i = 0; i < 8; i++) p += q.tick(0, 0.f).trigger ? 'x' : '.';
			return p;
		};
		check(plays(CondAlways) == "xxxxxxxx" && plays(Cond1of2) == "x.x.x.x." && plays(Cond2of2) == ".x.x.x.x" &&
		          plays(Cond3of4) == "..x...x." && plays(CondFirst) == "x......." && plays(CondNotFirst) == ".xxxxxxx",
		      "conditions: A:B plays the A-th of every B loops; First / Not first");
		Sequencer q(12);
		q.setMode(SeqMode::Minotaur16);
		q.setLength(0, 1);
		Step st;
		st.gate = true;
		st.cond = CondFirst;
		q.setStep(0, 0, st);
		q.setRunning(true);
		q.tick(0, 0.f);
		q.tick(0, 0.f);
		q.reset();
		check(q.tick(0, 0.f).trigger, "RESET starts the loop count again (First plays after a reset)");
		Sequencer r(12);
		r.setMode(SeqMode::Reference8);
		r.setLength(0, 1);
		r.setStep(0, 0, st);
		r.setRunning(true);
		r.tick(0, 0.f);
		check(r.tick(0, 0.f).trigger, "Classic ignores conditions");
	}
	{ // scheduled snapshot recall
		Sequencer q(13);
		q.randomizePattern(99);
		q.setMode(SeqMode::Minotaur16);
		q.setLength(0, 4);
		q.setRunning(true);
		q.snapshotSave(0);
		const SeqState saved = q.s;
		q.clear();
		q.tick(0, 0.f); // plays step 0
		q.scheduleRecall(0, RecallAt::NextBar);
		q.tick(0, 0.f); // step 1
		q.tick(0, 0.f); // step 2
		const bool waited = !banksEqual(saved, q.s);
		q.tick(0, 0.f); // step 3
		q.tick(0, 0.f); // back to step 0: the recall lands here, before the step plays
		check(waited && banksEqual(saved, q.s) && q.s.pendingSnap < 0, "recall on the next bar waits for SEQ1's return to step 1");
		q.clear();
		q.scheduleRecall(0, RecallAt::NextStep);
		const bool notYet = !banksEqual(saved, q.s);
		q.tick(0, 0.f);
		check(notYet && banksEqual(saved, q.s), "recall on the next step lands on SEQ1's next edge");
		q.setRunning(false);
		q.clear();
		q.scheduleRecall(0, RecallAt::NextBar);
		check(banksEqual(saved, q.s), "stopped, a scheduled recall happens at once");
	}
	{ // locks: stored with the step
		Sequencer q(14);
		q.setMode(SeqMode::Minotaur16);
		check(q.setLock(0, 2, 16, 40000) && q.setLock(0, 2, 16, 1000) && q.s.banks[0].steps[2].lockVal[0] == 1000 &&
		          q.s.banks[0].steps[2].lockParam[1] == kNoLock,
		      "a second lock on the same parameter replaces the value");
		bool full = true;
		for (int p = 0; p < kLocks - 1; p++) full &= q.setLock(0, 2, uint8_t(p), uint16_t(p));
		check(full && !q.setLock(0, 2, 99, 1), "8 locks per step; the 9th is refused");
		q.clearLock(0, 2, 16);
		bool gone = true;
		for (int k = 0; k < kLocks; k++) gone &= q.s.banks[0].steps[2].lockParam[k] != 16;
		q.setLength(0, 4);
		q.reverse(0);
		int moved = 0;
		for (int k = 0; k < kLocks; k++) moved += q.s.banks[0].steps[1].lockParam[k] != kNoLock;
		check(gone && moved == kLocks - 1, "remove one lock; REVERSE carries the locks with their step");
		q.clearLock(0, 1, kNoLock);
		int left = 0;
		for (int k = 0; k < kLocks; k++) left += q.s.banks[0].steps[1].lockParam[k] != kNoLock;
		check(left == 0, "remove all locks");
	}
}

int main() {
	testWorkstation();
	testStartPattern();
	testSequencer();
	testMutation();
	testQuantizer();
	testClock();
	testGolden();
	std::printf("\n%d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
