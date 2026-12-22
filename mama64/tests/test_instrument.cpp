// MAMA64 stage 5 (M5) instrument checks: the whole engine as the Rack module drives it.
// Headless, no Rack. Also prints the CPU cost per sample.
// SPDX-License-Identifier: GPL-3.0-or-later
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

#include <mama64/instrument.hpp>

using namespace mama64;

static int checks = 0, failures = 0;
#define CHECK(cond, ...)                                       \
	do {                                                       \
		checks++;                                              \
		if (!(cond)) {                                         \
			failures++;                                        \
			std::printf("FAIL %s:%d: ", __FILE__, __LINE__);   \
			std::printf(__VA_ARGS__);                          \
			std::printf("\n");                                 \
		}                                                      \
	} while (0)

static std::unique_ptr<Instrument> make(double fs = 48000) {
	auto in = std::make_unique<Instrument>();
	in->setSampleRate(fs);
	Pattern& p = in->bank[0];
	p.length = 8;
	for (int i = 0; i < kCells; i++) { p.cells[i].note = 36 + i; p.cells[i].gate = 0.5f; }
	in->p.bpm = 120;
	in->p.runButton = true;
	return in;
}

// Sample-rate change mid-run (Rack calls setSampleRate): the tempo stays, the pattern
// keeps going from where it was, nothing is lost.
static void testSampleRateChange() {
	auto in = make(44100);
	Jacks j;
	std::vector<std::pair<long long, int>> visits;
	for (long long t = 0; t < 44100; t++) { Outs o = in->process(j); if (o.visit) visits.push_back({t, o.cell}); }
	const size_t before = visits.size();
	in->setSampleRate(96000);
	std::vector<long long> at96;
	std::vector<int> cells96;
	for (long long t = 0; t < 96000; t++) { Outs o = in->process(j); if (o.visit) { at96.push_back(t); cells96.push_back(o.cell); } }
	CHECK(before == 8 && at96.size() == 8, "8 sixteenths per second at both rates: %zu, %zu", before, at96.size());
	bool spacing = true;
	for (size_t k = 1; k < at96.size(); k++) spacing = spacing && std::llabs(at96[k] - at96[k - 1] - 12000) <= 1;
	CHECK(spacing, "a sixteenth is 12000 samples at 96 kHz");
	CHECK(!cells96.empty() && cells96[0] == (visits.back().second + 1) % 8, "the pattern carries on (%d after %d)",
	      cells96.empty() ? -1 : cells96[0], visits.back().second);
	CHECK(in->bank[0].cells[3].note == 39 && in->bank[0].length == 8, "the bank is untouched");
}

static void testLocksReachTheVoice() {
	auto in = make();
	in->p.voice.cutoff = 0.4f;
	in->p.voice.wave = 0.f;
	in->bank[0].cells[2].locks[0] = {LockCutoff, 1.f};
	in->bank[0].cells[2].locks[1] = {LockWave, 1.f};
	in->bank[0].cells[2].locks[2] = {200, 5.f};  // an unknown target is ignored
	Jacks j;
	float cutAt2 = 0, waveAt2 = 0, cutAt4 = 0, waveAt4 = 0;
	for (int t = 0; t < 6000 * 5; t++) {
		in->process(j);
		if (t == 6000 * 3 - 1) { cutAt2 = in->voice.p.cutoff; waveAt2 = in->voice.p.wave; }
		if (t == 6000 * 5 - 1) { cutAt4 = in->voice.p.cutoff; waveAt4 = in->voice.p.wave; }
	}
	CHECK(std::fabs(cutAt2 - (0.4f + kCutoffPerOctave)) < 1e-3 && std::fabs(waveAt2 - 1.f) < 1e-3, "locked step: +1 oct, pulse (%.3f %.3f)", cutAt2, waveAt2);
	CHECK(std::fabs(cutAt4 - 0.4f) < 1e-3 && std::fabs(waveAt4) < 1e-3, "unlocked again: the live knobs (%.3f %.3f)", cutAt4, waveAt4);
}

static void testClockPriority() {
	auto in = make();
	Jacks j;
	in->process(j);
	CHECK(in->tr.set.mode == ClockMode::Internal, "nothing patched: BPM");
	j.tempoConn = true;
	in->p.tempoRole = TempoClock;
	in->process(j);
	CHECK(in->tr.set.mode == ClockMode::Ppqn, "TEMPO as CLOCK");
	j.clockConn = true;
	in->p.clockKind = ClockAdvance;
	in->process(j);
	CHECK(in->tr.set.mode == ClockMode::SingleAdvance, "the CLOCK jack wins over TEMPO");
	j.addressConn = true;
	in->process(j);
	CHECK(in->tr.set.mode == ClockMode::Address, "ADDRESS wins over both");
	// TEMPO as tempo CV: +5 V from 77.46 BPM reaches 300.
	auto c = make();
	c->p.bpm = 77.4597f;
	Jacks k;
	k.tempoConn = true;
	k.tempo = 5.f;
	c->process(k);
	CHECK(std::fabs(c->tr.set.bpm - 300.0) < 0.1, "tempo CV: %.1f BPM", c->tr.set.bpm);
}

static void testQueuedChange() {
	auto in = make();
	Pattern& b = in->bank[1];
	b.length = 4;
	for (int i = 0; i < 4; i++) b.cells[i].note = 60 + i;
	Jacks j;
	std::vector<int> seen;
	for (int t = 0; t < 6000 * 12; t++) {
		if (t == 6000 * 3 + 10) in->p.pattern = 1;  // asked for during step 4 of 8
		Outs o = in->process(j);
		if (o.visit) seen.push_back(in->res.active * 100 + o.cell);
	}
	// The visit that ends pattern A switches it; B starts on the next visit.
	const std::vector<int> want = {0, 1, 2, 3, 4, 5, 6, 107, 100, 101, 102, 103};
	CHECK(seen == want, "the change waits for the end of the pattern");
	auto now = make();
	now->p.queueChange = false;
	now->bank[1] = b;
	seen.clear();
	for (int t = 0; t < 6000 * 6; t++) {
		if (t == 6000 * 3 + 10) now->p.pattern = 1;
		Outs o = now->process(j);
		if (o.visit) seen.push_back(now->res.active * 100 + o.cell);
	}
	CHECK(seen.size() == 6 && seen[3] == 3 && seen[4] / 100 == 1, "AT ONCE switches on the next visit");
}

static void testAssignAndAccent() {
	auto in = make();
	in->bank[0].cells[0].accent = 1.f;
	in->p.assign = {AssignAccent, AssignStepOne, AssignRampUp, AssignClock};
	Jacks j;
	float accPeak = 0, stepOne = 0, rampAt7 = -9, clockHigh = 0;
	int clocks = 0;
	bool wasClock = false;
	for (int t = 0; t < 48000; t++) {
		Outs o = in->process(j);
		if (t < 2000) { accPeak = std::max(accPeak, o.assign[0]); stepOne = std::max(stepOne, o.assign[1]); }
		if (o.visit && o.cell == 7) rampAt7 = o.bus[AssignRampUp - 1];
		clockHigh = std::max(clockHigh, o.assign[3]);
		const bool c = o.bus[AssignClock - 1] > 1.f;
		if (c && !wasClock) clocks++;
		wasClock = c;
	}
	CHECK(accPeak > 4.9f && stepOne == 5.f, "ACCENT and STEP 1 pulses at 5 V (%.2f, %.2f)", accPeak, stepOne);
	CHECK(rampAt7 == 5.f, "the rising ramp reaches +5 V on the last step (%.2f)", rampAt7);
	CHECK(clocks == 8 && clockHigh == 5.f, "4 PPQN for a second at 120 BPM: %d", clocks);
	// CV-only accent: the internal destinations go, the ASSIGN pulse stays.
	auto cv = make();
	cv->bank[0].cells[0].accent = 1.f;
	cv->p.cvOnlyAccent = true;
	float voiceAcc = 0, pulse = 0;
	for (int t = 0; t < 500; t++) {
		Outs o = cv->process(j);
		voiceAcc = std::max(voiceAcc, o.v.accent);
		pulse = std::max(pulse, o.assign[0]);
	}
	CHECK(voiceAcc == 0.f && pulse > 4.9f, "CV-only accent: voice %.2f, ASSIGN %.2f", voiceAcc, pulse);
}

static void testPrintJackAndStore() {
	auto in = make();
	Jacks j;
	for (int t = 0; t < 6000 * 10; t++) in->process(j);
	j.print = 10.f;
	in->process(j);
	j.print = 0.f;
		// The trigger lands on the sample of visit 11: a PRINT on a tick includes that tick (§7.2).
	CHECK(in->havePending && in->pending.length == 11, "PRINT jack: %d steps", in->pending.length);
	CHECK(in->storePrint(5, false) && in->store.used[5], "stored into an empty slot");
	CHECK(!in->storePrint(5, false), "an occupied slot asks first");
	in->p.audition = true;
	const int recorded = in->history.count;
	for (int t = 0; t < 6000 * 3; t++) in->process(j);
	CHECK(in->res.audition == &in->pending.pattern, "auditioning the print");
	CHECK(in->history.count > recorded, "the history keeps recording while auditioning (%d > %d)", in->history.count, recorded);
	CHECK(in->bank[0].cells[0].note == 36 && in->bank[0].length == 8, "audition leaves the bank alone");
}

static void bench() {
	auto in = make();
	in->p.voice.resonance = 0.7f;
	in->p.voice.vcfModAmount = 0.6f;
	in->p.voice.vcoModSource = 1;
	in->p.voice.vcoModAmount = 0.3f;
	Pattern& p = in->bank[0];
	p.lanes[LaneArt] = Lane{-1, 16, 7, 0, Order::Forward, LaneMode::Free, 1, 1, 1};
	for (int i = 0; i < 8; i++) p.cells[i].locks[0] = {LockCutoff, 0.1f * i};
	Jacks j;
	j.voice.linFm = 0.3f;
	const int n = 48000 * 10;
	float sink = 0;
	auto t0 = std::chrono::steady_clock::now();
	for (int t = 0; t < n; t++) {
		j.voice.cutoffCv = std::sin(t * 0.001f);  // the cutoff moving every sample
		sink += in->process(j).v.vca;
	}
	const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
	std::printf("  CPU: %.2f us per sample = %.1f %% of one core at 48 kHz (sink %.1f)\n", 1e6 * s / n, 100.0 * s / 10.0, sink);
}

int main() {
	testSampleRateChange();
	testLocksReachTheVoice();
	testClockPriority();
	testQueuedChange();
	testAssignAndAccent();
	testPrintJackAndStore();
	bench();
	std::printf("%d/%d checks passed\n", checks - failures, checks);
	return failures ? 1 : 0;
}
