// MINOTAUR M2 gates: the reference signal graph, its normals, sources OFF/EXTERNAL, thru-zero
// FM, stability, click-free ORDER changes, the analog character and CPU.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Build: g++ -std=c++17 -O2 -Wall -Wextra -Idsp/include tests/test_voice.cpp -o build/test_voice
#include <minotaur/instrument.hpp>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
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

constexpr float SR = 48000.f;
using Fill = std::function<void(int, VoiceIn&)>;

static std::vector<VoiceOut> render(Voice& v, const VoiceParams& P, int n, Fill fill = nullptr) {
	std::vector<VoiceOut> out(n);
	for (int i = 0; i < n; i++) {
		VoiceIn in;
		if (fill) fill(i, in);
		out[i] = v.process(P, in);
	}
	return out;
}
static std::vector<VoiceOut> render(const VoiceParams& P, int n, Fill fill = nullptr, float sr = SR) {
	Voice v;
	v.sampleRate = sr;
	return render(v, P, n, fill);
}
static double rms(const std::vector<VoiceOut>& a, float VoiceOut::*f, int from = 4000) {
	double s = 0;
	for (size_t i = from; i < a.size(); i++) s += double(a[i].*f) * (a[i].*f);
	return std::sqrt(s / double(a.size() - from));
}
static double maxAbs(const std::vector<VoiceOut>& a, float VoiceOut::*f) {
	double m = 0;
	for (auto& o : a) m = std::fmax(m, std::fabs(o.*f));
	return m;
}
static bool allFinite(const std::vector<VoiceOut>& a) {
	for (auto& o : a)
		if (!std::isfinite(o.main) || !std::isfinite(o.vcw) || !std::isfinite(o.vcf) || !std::isfinite(o.mixer)) return false;
	return true;
}
static float sine(int i, float hz, float amp, float sr = SR) { return amp * std::sin(kTwoPi * hz * float(i) / sr); }

// Sources off, nothing in the mixer: only what is patched reaches the processors.
static VoiceParams silentSources() {
	VoiceParams P;
	P.source[0] = P.source[1] = SourceKind::Off;
	P.cutoff = 1.f;
	return P;
}

static void testGraph() {
	std::printf("\n-- DSP-001 reference graph --\n");
	const double ref = 2.5 / std::sqrt(2.0);
	VoiceParams P = silentSources();
	Fill wIn = [](int i, VoiceIn& in) {
		in.vcwInPatched = true;
		in.vcwIn = sine(i, 200.f, 2.5f);
	};
	P.order = Order::Parallel;
	auto par = render(P, 24000, wIn);
	check(std::fabs(rms(par, &VoiceOut::vcw) - ref) < 0.02 * ref && rms(par, &VoiceOut::vcf) < 1e-4,
	      "PARALLEL: VCW IN reaches the VCW only; the VCF hears the (silent) mixer", rms(par, &VoiceOut::vcw), rms(par, &VoiceOut::vcf));
	P.order = Order::FoldThenFilter;
	auto wf = render(P, 24000, wIn);
	check(std::fabs(rms(wf, &VoiceOut::vcf) - ref) < 0.03 * ref, "VCW>VCF: the VCF is fed from the VCW", rms(wf, &VoiceOut::vcf), ref);
	auto wfOverride = render(P, 24000, [](int i, VoiceIn& in) {
		in.vcwInPatched = true;
		in.vcwIn = sine(i, 200.f, 2.5f);
		in.vcfInPatched = true; // patched, 0 V
	});
	check(rms(wfOverride, &VoiceOut::vcf) < 1e-4, "VCW>VCF with VCF IN patched: the jack replaces the serial feed");
	Fill fIn = [](int i, VoiceIn& in) {
		in.vcfInPatched = true;
		in.vcfIn = sine(i, 200.f, 2.5f);
	};
	P.order = Order::FilterThenFold;
	auto fw = render(P, 24000, fIn);
	check(std::fabs(rms(fw, &VoiceOut::vcw) - ref) < 0.03 * ref, "VCF>VCW: the VCW is fed from the VCF", rms(fw, &VoiceOut::vcw), ref);
	P.order = Order::Parallel;
	auto fp = render(P, 24000, fIn);
	check(rms(fp, &VoiceOut::vcw) < 1e-4, "PARALLEL: VCF IN does not reach the VCW");
}

static void testNormals() {
	std::printf("\n-- DSP-002 normals --\n");
	VoiceParams P;
	P.vcoFreq = 0.4f;
	P.eg2Decay = 1.f; // 8 s: effectively held during the test
	auto trig = [](int i, VoiceIn& in) { in.eg1Trig = in.eg2Trig = i == 0 ? 1.f : 0.f; };
	P.blend = 0.f;
	auto w = render(P, 12000, trig);
	auto wCut = render(P, 12000, [&](int i, VoiceIn& in) {
		trig(i, in);
		in.vcwVcaPatched = true; // 0 V
	});
	P.blend = 1.f;
	auto fCut = render(P, 12000, [&](int i, VoiceIn& in) {
		trig(i, in);
		in.vcwVcaPatched = true;
	});
	check(rms(w, &VoiceOut::main) > 0.5, "EG2 opens the VCW-path VCA", rms(w, &VoiceOut::main), 0.5);
	check(rms(wCut, &VoiceOut::main) < 1e-3, "VCW VCA CV patched (0 V) breaks EG2 for that path only");
	check(rms(fCut, &VoiceOut::main) > 0.5, "…while the VCF path still follows EG2", rms(fCut, &VoiceOut::main), 0.5);

	VoiceParams F = P;
	F.foldEgAmt = 1.f;
	F.eg1Decay = 1.f;
	auto folded = render(F, 12000, trig);
	auto broken = render(F, 12000, [&](int i, VoiceIn& in) {
		trig(i, in);
		in.foldPatched = true; // 0 V: no fold at all
	});
	double dFold = 0, dBroken = 0;
	for (int i = 4000; i < 12000; i++) {
		dFold = std::fmax(dFold, std::fabs(folded[i].vcw - folded[i].mixer));
		dBroken = std::fmax(dBroken, std::fabs(broken[i].vcw - broken[i].mixer));
	}
	check(dFold > 0.5 && dBroken < 0.05, "EG1 folds by default; a patched FOLD jack (0 V) breaks the EG1 normal", dFold, dBroken);

	// U MIX: ring normalled to channel 1, channel 2 at unity, separate from the main mix.
	VoiceParams U;
	U.oversample = 1;
	U.uMix1Lvl = 1.f;
	auto u = render(U, 2000, [](int i, VoiceIn& in) { in.uMix2 = i == 1000 ? 3.f : 0.f; });
	double err = 0;
	for (int i = 0; i < 2000; i++)
		if (i != 1000) err = std::fmax(err, std::fabs(u[i].uMix - u[i].vco * u[i].mod / 5.f));
	check(err < 1e-3 && std::fabs(u[1000].uMix - u[1000].vco * u[1000].mod / 5.f - 3.f) < 1e-3,
	      "U MIX: RING normalled to channel 1, channel 2 added at unity", err, 0);
	auto up = render(U, 100, [](int, VoiceIn& in) {
		in.uMix1Patched = true;
		in.uMix1 = 1.f;
	});
	check(std::fabs(up[50].uMix - 1.f) < 1e-6, "U MIX 1 patched replaces the RING normal");
}

static void testSources() {
	std::printf("\n-- DSP-003..006 sources --\n");
	{ // DSP-003
		VoiceParams P = silentSources();
		P.blend = 1.f;
		auto o = render(P, 24000, [](int i, VoiceIn& in) {
			in.vcfInPatched = true;
			in.vcfIn = sine(i, 300.f, 2.f);
			in.vcfVcaPatched = true;
			in.vcfVcaCv = 8.f;
		});
		check(o.back().sourceSamples == 0, "DSP-003 both sources OFF: not one oscillator sample computed");
		check(rms(o, &VoiceOut::main) > 0.5, "DSP-003 …and external audio still goes through the processors to the output",
		      rms(o, &VoiceOut::main), 0.5);
	}
	{ // DSP-004
		VoiceParams P;
		P.source[0] = SourceKind::External;
		P.source[1] = SourceKind::Off;
		P.oversample = 1;
		P.vcoLvl = 0.5f;
		auto o = render(P, 4800, [](int i, VoiceIn& in) { in.ext1 = sine(i, 440.f, 3.f); });
		double err = 0;
		for (int i = 0; i < 4800; i++) err = std::fmax(err, std::fabs(o[i].mixer - sine(i, 440.f, 3.f)));
		check(err < 1e-5 && o.back().sourceSamples == 0, "DSP-004 EXTERNAL slot 1 at noon = the jack at unity, no oscillator runs", err, 0);
	}
	{ // DSP-005
		VoiceParams P;
		P.source[0] = SourceKind::External;
		P.modLvl = 0.f;
		P.oversample = 1;
		auto fill = [](int i, VoiceIn& in) { in.ext1 = sine(i, 220.f, 2.f); };
		auto plain = render(P, 4800, fill);
		P.fmAmt = 1.f;
		auto fm = render(P, 4800, fill);
		double d = 0;
		for (int i = 0; i < 4800; i++) d = std::fmax(d, std::fabs(plain[i].mixer - fm[i].mixer));
		check(!fm.back().fmApplicable && plain.back().fmApplicable && d == 0.0,
		      "DSP-005 FM into an EXTERNAL slot 1 is reported not applicable and leaves the audio untouched");
	}
	{ // DSP-006: over whole MOD periods the triangle integrates to zero, so with TZFM the VCO
	  // ends on the same phase as without: the pitch centre holds, though the instantaneous
	  // frequency goes negative (deviation 4 x the carrier).
		VoiceParams P;
		P.oversample = 1;
		P.vcoFreq = 0.5f;
		P.modFreq = 0.f;
		const float modBase = std::log2(modKnobHz(0.f, P.modRange) / kC4);
		const float modV = std::log2(100.f / kC4) - modBase; // MOD exactly 100 Hz: 480-sample period
		auto fill = [&](int, VoiceIn& in) { in.modPitch = modV; };
		auto run = [&](float fm) {
			VoiceParams Q = P;
			Q.fmAmt = fm;
			Voice v;
			auto o = render(v, Q, 48000, fill);
			return o;
		};
		auto a = run(0.f), b = run(1.f);
		// Compare the VCO outputs at the end: same phase -> same sample.
		check(std::fabs(a.back().vco - b.back().vco) < 0.05 && maxAbs(b, &VoiceOut::vco) <= 5.0001 && allFinite(b),
		      "DSP-006 thru-zero FM (deviation 4x carrier) keeps the pitch centre and stays bounded", a.back().vco, b.back().vco);
	}
}

static void testStability() {
	std::printf("\n-- DSP-009 filter stability --\n");
	for (Character c : {Character::Clean, Character::Analog, Character::Worn})
		for (float mode : {0.f, 0.5f, 1.f}) {
			VoiceParams P = silentSources();
			P.character = c;
			P.resonance = 1.f;
			P.filterMode = mode;
			P.filterHp = mode == 1.f;
			P.blend = 1.f;
			Voice v;
			WhiteNoise nz;
			bool ok = true;
			double peak = 0;
			for (int i = 0; i < 96000; i++) {
				P.cutoff = 0.5f + 0.5f * std::sin(float(i) * 0.001f);
				VoiceIn in;
				in.vcfInPatched = true;
				in.vcfIn = (i / 9000) % 2 ? 10.f * nz.next() : 0.f; // bursts of ±10 V noise
				in.vcfVcaPatched = true;
				in.vcfVcaCv = 8.f;
				VoiceOut o = v.process(P, in);
				ok &= std::isfinite(o.vcf) && std::isfinite(o.main);
				peak = std::fmax(peak, std::fabs(o.main));
			}
			char what[120];
			std::snprintf(what, sizeof what, "DSP-009 character %d, mode %.1f: cutoff sweeps, full resonance, ±10 V bursts: finite, bounded",
			              int(c), mode);
			check(ok && peak <= 6.0, what, peak, 6.0);
		}
	{
		VoiceParams P = silentSources();
		P.character = Character::Analog;
		P.resonance = 1.f;
		P.cutoff = 0.5f;
		P.blend = 1.f;
		auto o = render(P, 48000, [](int, VoiceIn& in) {
			in.vcfVcaPatched = true;
			in.vcfVcaCv = 8.f;
		});
		check(rms(o, &VoiceOut::vcf, 24000) > 0.1, "Analog: the filter self-oscillates from silence at full resonance",
		      rms(o, &VoiceOut::vcf, 24000), 0.1);
	}
}

static void testClicksAt(float hz, int gap = 600, int span = 1200);
static void testClicks() {
	std::printf("\n-- DSP-012 ORDER switching --\n");
	// Low, middle and high register: a slow waveform makes any crossfade step stand out most.
	for (float hz : {63.f, 110.f, 182.f}) testClicksAt(hz);
	// Changes far faster than the crossfade: each one lands mid-fade and must continue from
	// the current mix (a restart from the half-finished target jumped by 2.6 V).
	testClicksAt(110.f, 50, 250);
}

static void testClicksAt(float hz, int gap, int span) {
	VoiceParams P;
	P.vcoFreq = std::log2(hz / vcoKnobHz(0.f)) / 8.f;
	P.fold = 0.4f;
	P.cutoff = 0.45f;
	P.resonance = 0.5f;
	P.blend = 0.5f;
	auto held = [](int, VoiceIn& in) {
		in.vcwVcaPatched = in.vcfVcaPatched = true;
		in.vcwVcaCv = in.vcfVcaCv = 8.f;
	};
	double baseline = 0;
	for (Order o : {Order::Parallel, Order::FoldThenFilter, Order::FilterThenFold}) {
		P.order = o;
		auto r = render(P, 24000, held);
		for (int i = 4001; i < 24000; i++) baseline = std::fmax(baseline, std::fabs(r[i].main - r[i - 1].main));
	}
	Voice v;
	Pcg32 rng;
	rng.seedStream(12, "clicks");
	double worst = 0, prev = 0;
	int next = 4000, switches = 0, lastSwitch = 0, worstAfter = -1;
	Order from = P.order, worstFrom = P.order, worstTo = P.order;
	for (int i = 0; i < 1000 * 1200 + 4000; i++) {
		if (i == next) {
			from = P.order;
			P.order = Order(rng.next() % 3);
			next += gap + int(rng.next() % unsigned(span));
			switches++;
			lastSwitch = i;
		}
		VoiceIn in;
		held(i, in);
		double y = v.process(P, in).main;
		if (i > 4000 && std::fabs(y - prev) > worst) {
			worst = std::fabs(y - prev);
			worstAfter = i - lastSwitch;
			worstFrom = from;
			worstTo = P.order;
		}
		prev = y;
	}
	std::printf("     worst step %.3f V, %d samples after a switch from order %d to %d\n", worst, worstAfter, int(worstFrom), int(worstTo));
	char what[120];
	std::snprintf(what, sizeof what, "DSP-012 %d ORDER changes %d-%d samples apart, VCO %.0f Hz: no step bigger than the steady signal's own", switches, gap, gap + span, hz);
	check(switches >= 1000 && worst <= 1.25 * baseline, what, worst, baseline);
}

static void testCharacter() {
	std::printf("\n-- character, envelopes, rates --\n");
	VoiceParams P;
	P.vcoFreq = 0.45f;
	P.modLvl = 0.3f;
	P.fold = 0.3f;
	auto trig = [](int i, VoiceIn& in) { in.eg1Trig = in.eg2Trig = (i % 12000) == 0 ? 1.f : 0.f; };
	auto c1 = render(P, 48000, trig), c2 = render(P, 48000, trig);
	bool same = true;
	for (int i = 0; i < 48000; i++) same &= c1[i].main == c2[i].main;
	check(same, "Clean is exactly repeatable");
	P.character = Character::Analog;
	auto a1 = render(P, 48000, trig), a2 = render(P, 48000, trig);
	P.seed = 2;
	auto b = render(P, 48000, trig);
	double dCA = 0, dAA = 0, dAB = 0;
	for (int i = 0; i < 48000; i++) {
		dCA = std::fmax(dCA, std::fabs(c1[i].main - a1[i].main));
		dAA = std::fmax(dAA, std::fabs(a1[i].main - a2[i].main));
		dAB = std::fmax(dAB, std::fabs(a1[i].main - b[i].main));
	}
	check(dCA > 0.01 && dAA == 0.0, "Analog differs from Clean, and the same unit (seed) renders the same", dCA, dAA);
	check(dAB > 0.01, "another seed is another unit", dAB, 0.01);
	check(allFinite(a1) && allFinite(b), "Analog output finite");

	// EG2: -60 dB at the decay time.
	VoiceParams E;
	E.eg2Decay = 0.5f; // 10 ms * 800^0.5 = 283 ms
	const float T = egSeconds(0.5f);
	auto e = render(E, int(T * SR) + 10, [](int i, VoiceIn& in) { in.eg2Trig = i == 0 ? 1.f : 0.f; });
	check(std::fabs(e[0].eg2 - 8.f) < 1e-4 && std::fabs(e[int(T * SR)].eg2 / 8.f - 0.001f) < 0.0002f,
	      "EG: instant onset (Clean) to 8 V, -60 dB at the decay time", e[0].eg2, e[int(T * SR)].eg2);
	E.character = Character::Analog;
	auto ea = render(E, 200, [](int i, VoiceIn& in) { in.eg2Trig = i == 0 ? 1.f : 0.f; });
	check(ea[0].eg2 < 7.f && ea[100].eg2 > 7.f, "EG Analog: a short rise instead of a jump", ea[0].eg2, ea[100].eg2);

	// Mixer: noon clean, overdrive above, RING never overdrives.
	VoiceParams M;
	M.oversample = 1;
	M.vcoLvl = 0.f;
	M.ringLvl = 1.f;
	auto m = render(M, 4800);
	double ringErr = 0;
	for (auto& o : m) ringErr = std::fmax(ringErr, std::fabs(o.mixer - o.vco * o.mod / 5.f));
	check(ringErr < 1e-4, "RING channel is linear at full level", ringErr, 0);
	check(std::fabs(mixerChannel(0.9f, 0.5f, SatModel::Soft) - 0.9f) < 1e-7 && mixerChannel(0.9f, 1.f, SatModel::Soft) < 0.9f * 4.f &&
	          mixerChannel(0.9f, 1.f, SatModel::Soft) > 0.9f,
	      "mixer channel: unity at noon, louder and saturated at max");

	for (float sr : {44100.f, 96000.f, 192000.f}) {
		VoiceParams R;
		R.vcoFreq = 0.5f;
		R.fold = 0.5f;
		R.resonance = 0.8f;
		R.character = Character::Worn;
		auto o = render(R, int(sr), [&](int i, VoiceIn& in) { in.eg1Trig = in.eg2Trig = (i % int(sr / 4)) == 0 ? 1.f : 0.f; }, sr);
		char what[80];
		std::snprintf(what, sizeof what, "Worn at %.0f Hz: finite, audible", sr);
		check(allFinite(o) && rms(o, &VoiceOut::main, 0) > 0.1, what, rms(o, &VoiceOut::main, 0), 0.1);
	}
}

static void testCpu() {
	std::printf("\n-- RT budget (spec §12.3) --\n");
	for (Character c : {Character::Clean, Character::Analog}) {
		Instrument inst(3);
		inst.voiceParams.character = c;
		inst.voiceParams.fold = 0.3f;
		inst.voiceParams.modLvl = 0.3f;
		inst.voiceParams.fmAmt = 0.2f;
		inst.seqParams.corrupt[0] = 0.6f;
		inst.engine.seq.setRunning(true);
		for (int b = 0; b < 8; b += 2) {
			inst.engine.seq.s.heads[0].pos = uint8_t(b);
			inst.engine.seq.bitFlipButton(0);
		}
		const int n = 48000 * 10;
		auto t0 = std::chrono::steady_clock::now();
		double sink = 0;
		for (int i = 0; i < n; i++) {
			InstrumentIn in;
			InstrumentOut out;
			inst.process(in, out);
			sink += out.voice.main;
		}
		double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
		char what[120];
		std::snprintf(what, sizeof what, "%s, 2x oversampling, sequencer running: %% of one core at 48 kHz",
		              c == Character::Clean ? "Clean" : "Analog");
		check(std::isfinite(sink) && s / 10.0 * 100.0 < 5.0, what, s / 10.0 * 100.0, 5.0);
	}
}

// The knob maps: noon is a playable register, MOD in Audio range matches the VCO, the
// display inverse round-trips, CV RANGE tops out at ±2 V unless full.
static void testKnobMaps() {
	std::printf("\n-- knob ranges --\n");
	check(std::fabs(vcoKnobHz(0.5f) - 110.f) < 0.01f && std::fabs(vcoKnobHz(0.f) - 6.875f) < 1e-4f &&
	          std::fabs(vcoKnobHz(1.f) - 1760.f) < 0.1f,
	      "VCO knob: 6.875 Hz .. 1760 Hz, noon = 110 Hz (A2)", vcoKnobHz(0.5f), 110.0);
	bool same = true;
	for (float k = 0.f; k <= 1.f; k += 0.125f) same &= std::fabs(modKnobHz(k, ModRange::Audio) / vcoKnobHz(k) - 1.f) < 1e-4f;
	check(same, "MOD in Audio range follows the VCO knob exactly (FM at equal knobs = 1:1)");
	check(std::fabs(modKnobHz(0.f, ModRange::Lfo) - 0.05f) < 1e-6f && std::fabs(modKnobHz(1.f, ModRange::Lfo) - 1300.f) < 0.5f &&
	          std::fabs(modKnobHz(1.f, ModRange::Wide) - 5000.f) < 1.f,
	      "MOD LFO range 0.05 Hz .. 1.3 kHz (Labyrinth), Wide to 5 kHz");
	bool rt = true;
	for (int r = 0; r < 3; r++)
		for (float k = 0.f; k <= 1.f; k += 0.1f) rt &= std::fabs(modKnobFromHz(modKnobHz(k, ModRange(r)), ModRange(r)) - k) < 1e-4f;
	check(rt, "MOD Hz display round-trips in every range");
	check(cvRangeScale(1.f, false) == 0.4f && cvRangeScale(1.f, true) == 1.f && cvRangeScale(0.5f, false) == 0.2f,
	      "CV RANGE: full knob = ±2 V by default, ±5 V with full range");
}

// Single-frequency DFT magnitude (Goertzel) of x at f Hz.
static double tone(const std::vector<double>& x, double f, double sr) {
	const double w = 2.0 * 3.14159265358979 * f / sr, c = 2.0 * std::cos(w);
	double s1 = 0, s2 = 0;
	for (double v : x) {
		const double s0 = v + c * s1 - s2;
		s2 = s1;
		s1 = s0;
	}
	return std::sqrt(s1 * s1 + s2 * s2 - c * s1 * s2) / double(x.size());
}

// M4a: the VA source.
static void testVa() {
	std::printf("\n-- VA source --\n");
	VoiceParams P;
	P.oversample = 1;
	P.vcoFreq = 0.45f;
	auto vco = [](const std::vector<VoiceOut>& o) {
		std::vector<double> x;
		for (auto& f : o) x.push_back(f.vco);
		return x;
	};
	auto a = render(P, 4800);
	VoiceParams V = P;
	V.source[0] = SourceKind::Va;
	V.vaWave[0] = VaWave::Sine;
	auto b = render(V, 4800);
	double d = 0;
	for (int i = 0; i < 4800; i++) d = std::fmax(d, std::fabs(a[i].vco - b[i].vco));
	check(d < 1e-4, "VA sine is the classic sine", d, 1e-4);

	// Saw at f0 = 3517 Hz, no oversampling. PolyBLEP
	// must keep that alias far under a naive saw's.
	const double f0 = 3517.0;
	V.vaWave[0] = VaWave::Saw;
	// The knob tops out at 1.76 kHz: 110 Hz on the knob plus V/OCT gets to f0 (it once silently
	// clamped, so the "3.5 kHz" saw was 1.76 kHz and the comparison was meaningless).
	V.vcoFreq = 0.5f;
	const float up = float(std::log2(f0 / 110.0));
	auto saw = vco(render(V, 48000, [=](int, VoiceIn& in) { in.vcoPitch = up; }));
	std::vector<double> naive(48000);
	double ph = 0.0;
	const double f = f0;
	for (int i = 0; i < 48000; i++) {
		ph += f / SR;
		ph -= std::floor(ph);
		naive[i] = 5.0 * (2.0 * ph - 1.0);
	}
	// Harmonic 9 (31.7 kHz) folds to 16.3 kHz: an alias you can hear. (Harmonic 7 folds to 23.4
	// kHz, above hearing and inside the 2x decimator's transition band: the wrong thing to judge.)
	const double alias = 9.0 * f - 48000.0, fund = tone(saw, f, SR);
	const double blepDb = 20 * std::log10(tone(saw, alias, SR) / fund), naiveDb = 20 * std::log10(tone(naive, alias, SR) / tone(naive, f, SR));
	// A two-sample PolyBLEP alone helps least near Nyquist; 2x oversampling does the rest.
	check(blepDb < naiveDb - 6.0, "VA saw at 3.5 kHz, 1x: the 9th harmonic folded to 16.3 kHz is >6 dB under a naive saw's", blepDb, naiveDb);
	{ // At the module's default 2x oversampling that harmonic is filtered before it can fold.
		VoiceParams V2 = V;
		V2.oversample = 2;
		auto s2 = vco(render(V2, 48000, [=](int, VoiceIn& in) { in.vcoPitch = up; }));
		const double db2 = 20 * std::log10(tone(s2, alias, SR) / tone(s2, f, SR));
		check(db2 < -50.0, "VA saw at 3.5 kHz, 2x (default): the 9th harmonic folded to 16.3 kHz < -50 dB", db2, -50.0);
	}

	V.vcoFreq = 0.45f;
	V.vaWave[0] = VaWave::Pulse;
	V.vaPw[0] = 0.5f;
	auto pul = vco(render(V, 48000));
	double mean = 0, peak = 0;
	for (double v : pul) {
		mean += v / double(pul.size());
		peak = std::fmax(peak, std::fabs(v));
	}
	check(std::fabs(mean) < 0.05 && peak < 6.5, "VA pulse 50 %: no DC, bounded", mean, peak);
	V.vaPw[0] = 0.1f;
	auto narrow = vco(render(V, 48000));
	double m2 = 0;
	for (double v : narrow) m2 += v / double(narrow.size());
	check(m2 < -3.0, "VA pulse 10 %: mostly low (mean about -4 V)", m2, -4.0);

	V.vaWave[0] = VaWave::Saw;
	V.fmAmt = 1.f;
	V.modLvl = 0.f;
	auto fm = render(V, 48000);
	check(allFinite(fm) && maxAbs(fm, &VoiceOut::vco) < 6.5 && fm.back().fmApplicable, "VA saw takes thru-zero FM, finite and bounded",
	      maxAbs(fm, &VoiceOut::vco), double(fm.back().fmApplicable));
}

// M4b: the FM source.
static void testFm() {
	std::printf("\n-- FM source --\n");
	VoiceParams P;
	P.oversample = 1;
	P.vcoFreq = 0.45f;
	auto vco = [](const std::vector<VoiceOut>& o, int from = 0) {
		std::vector<double> x;
		for (size_t i = size_t(from); i < o.size(); i++) x.push_back(o[i].vco);
		return x;
	};
	VoiceParams S = P;
	S.source[0] = SourceKind::Va;
	S.vaWave[0] = VaWave::Sine;
	VoiceParams F = P;
	F.source[0] = SourceKind::Fm;
	F.fm[0].algo = 0;
	F.fm[0].level[0] = 1.f;
	F.fm[0].level[1] = 0.f;
	F.fm[0].decay[0] = F.fm[0].decay[1] = 1.f;
	auto a = render(S, 4800), b = render(F, 4800);
	double d = 0;
	for (int i = 0; i < 4800; i++) d = std::fmax(d, std::fabs(a[i].vco - b[i].vco));
	check(d < 1e-3, "FM with the modulator at 0 is a plain sine", d, 1e-3);

	const double f = 6.875 * std::exp2(8.0 * double(P.vcoFreq));
	auto h3 = [&](float index) {
		VoiceParams G = F;
		G.fm[0].level[1] = index;
		auto x = vco(render(G, 24000));
		return tone(x, 3.0 * f, SR) / tone(x, f, SR);
	};
	check(h3(0.6f) > 5.0 * h3(0.2f) && h3(0.2f) > 1e-4, "more modulation index, more harmonics (3rd: index 0.6 vs 0.2)", h3(0.6f), h3(0.2f));

	// A short modulator decay, restarted by EG1: bright at the hit, darker a moment later.
	VoiceParams G = F;
	G.fm[0].level[1] = 0.7f;
	G.fm[0].decay[1] = 0.2f; // ~38 ms to -60 dB
	auto hit = render(G, 24000, [](int i, VoiceIn& in) { in.eg1Trig = i == 0 ? 1.f : 0.f; });
	const std::vector<double> all = vco(hit);
	// Whole periods in both windows, or the fundamental leaks into the 3rd-harmonic bin.
	const int per = int(SR / f * 4.0 + 0.5), late0 = 12000;
	const std::vector<double> early(all.begin(), all.begin() + per), late(all.begin() + late0, all.begin() + late0 + per);
	const double eB = tone(early, 3.0 * f, SR) / tone(early, f, SR), lB = tone(late, 3.0 * f, SR) / tone(late, f, SR);
	check(eB > 10.0 * lB, "operator decay: the modulator dies away after a step (3rd harmonic, first 4 periods vs 4 periods from 250 ms)", eB, lB);
	{ // Found live: an operator that had decayed, then set to held, stayed silent until a step.
		Voice v;
		render(v, G, 24000); // no trigger: the modulator decays away
		VoiceParams H = G;
		H.fm[0].decay[1] = 1.f;
		const auto x = vco(render(v, H, per));
		check(tone(x, 3.0 * f, SR) / tone(x, f, SR) > 0.01, "held operator plays at full level without waiting for a step",
		      tone(x, 3.0 * f, SR) / tone(x, f, SR), 0.01);
	}

	bool ok = true;
	double peak = 0;
	for (int algo = 0; algo < kFmAlgoCount; algo++) {
		VoiceParams H = P;
		H.source[0] = SourceKind::Fm;
		H.fm[0].algo = uint8_t(algo);
		H.fm[0].feedback = 1.f;
		for (int i = 0; i < 4; i++) {
			H.fm[0].level[i] = 1.f;
			H.fm[0].decay[i] = 1.f;
		}
		H.fmAmt = 0.6f;
		auto o = render(H, 9600);
		ok &= allFinite(o);
		peak = std::fmax(peak, maxAbs(o, &VoiceOut::vco));
	}
	check(ok && peak <= 5.0001, "every algorithm at full index, full feedback and thru-zero FM: finite, within ±5 V", peak, 5.0);
}

// M4c: the modal source.
static void testModal() {
	std::printf("\n-- modal source --\n");
	VoiceParams P;
	P.oversample = 1;
	P.vcoFreq = 0.5f; // 110 Hz
	P.source[0] = SourceKind::Modal;
	P.modal[0].material = 0; // string: harmonic
	P.modal[0].decay = 0.3f; // T0 ~ 0.25 s to -60 dB
	P.modal[0].brightness = 0.7f;
	const double f = 110.0;
	auto vco = [](const std::vector<VoiceOut>& o, int from, int n) {
		std::vector<double> x;
		for (int i = from; i < from + n && i < int(o.size()); i++) x.push_back(o[size_t(i)].vco);
		return x;
	};
	auto strikeAt0 = [](int i, VoiceIn& in) { in.eg1Trig = i == 2400 ? 1.f : 0.f; };
	auto o = render(P, 48000, strikeAt0);
	double before = 0, early = 0, late = 0;
	for (int i = 0; i < 2400; i++) before = std::fmax(before, std::fabs(o[size_t(i)].vco));
	for (int i = 2400; i < 4800; i++) early += o[size_t(i)].vco * o[size_t(i)].vco;
	for (int i = 2400 + 14400; i < 2400 + 16800; i++) late += o[size_t(i)].vco * o[size_t(i)].vco;
	check(before == 0.0, "modal: silent until struck");
	check(late < 1e-4 * early, "modal: a strike decays (300 ms later < -40 dB at decay 30 %)", late / early, 1e-4);
	const int per = int(SR / f * 8.0 + 0.5);
	const auto x = vco(o, 2400, per);
	check(tone(x, f, SR) > 5.0 * tone(x, 1.5 * f, SR), "modal string rings at its pitch", tone(x, f, SR), tone(x, 1.5 * f, SR));

	VoiceParams B = P;
	B.modal[0].material = 1; // bar: 1, 2.78, 5.44, ...
	B.modal[0].brightness = 1.f;
	const auto y = vco(render(B, 12000, strikeAt0), 2400, per);
	check(tone(y, 2.7778 * f, SR) > 3.0 * tone(y, 2.0 * f, SR), "modal bar: its second mode at 2.78x, not 2x",
	      tone(y, 2.7778 * f, SR), tone(y, 2.0 * f, SR));

	// Fast strikes on a long decay, and noise into EXCITE IN: bounded and finite.
	VoiceParams L = P;
	L.modal[0].decay = 1.f;
	L.modal[0].modes = 32;
	L.modal[0].brightness = 1.f;
	auto hard = render(L, 48000, [](int i, VoiceIn& in) {
		in.eg1Trig = (i % 437) == 0 ? 1.f : 0.f; // about every 4 periods
		in.ext1 = 5.f * float(std::sin(i * 0.37) * std::sin(i * 0.011));
	});
	check(allFinite(hard) && maxAbs(hard, &VoiceOut::vco) <= 5.0001, "modal: repeated strikes on a 10 s decay plus EXCITE IN stay within ±5 V",
	      maxAbs(hard, &VoiceOut::vco), 5.0);
	VoiceParams E = P;
	E.modal[0].decay = 0.6f;
	auto ex = render(E, 24000, [](int i, VoiceIn& in) { in.ext1 = 5.f * float(std::sin(6.2831853 * 110.0 * i / 48000.0)); });
	check(rms(ex, &VoiceOut::vco, 12000) > 0.1 && rms(ex, &VoiceOut::vco, 12000) < 2.5,
	      "modal: a continuous exciter on the EXT jack makes it sing, near its own level (not into the saturator)", rms(ex, &VoiceOut::vco, 12000), 2.5);
	VoiceParams F = P;
	F.fmAmt = 0.5f;
	check(!render(F, 480).back().fmApplicable, "modal slot 1 reports FM as not applicable");
}

// M4d: the wavetable source (FDAM's banks).
static void testWavetable() {
	std::printf("\n-- wavetable source --\n");
	VoiceParams P;
	P.oversample = 1;
	P.vcoFreq = 0.5f; // 110 Hz
	P.source[0] = SourceKind::Wavetable;
	const double f = 110.0;
	const int per = int(SR / f * 16.0 + 0.5);
	auto vco = [](const std::vector<VoiceOut>& o) {
		std::vector<double> x;
		for (auto& v : o) x.push_back(v.vco);
		return x;
	};
	P.wtPos[0] = 0.f; // built-in frame 1: sine
	auto s = vco(render(P, per));
	check(tone(s, f, SR) > 1000.0 * tone(s, 2.0 * f, SR), "wavetable, built-in frame 1: a sine", tone(s, f, SR), tone(s, 2.0 * f, SR));
	P.wtPos[0] = 2.f / 7.f; // frame 3: saw
	auto w = vco(render(P, per));
	const double h2 = tone(w, 2.0 * f, SR) / tone(w, f, SR), h5 = tone(w, 5.0 * f, SR) / tone(w, f, SR);
	check(std::fabs(h2 - 0.5) < 0.02 && std::fabs(h5 - 0.2) < 0.02, "wavetable, built-in Saw frame: harmonics at 1/n", h2, h5);

	// High up, the mip level drops the harmonics that would fold: at 3.5 kHz, harmonic 7
	// (24.6 kHz) must not appear folded at 23.4 kHz.
	P.vcoFreq = 0.5f; // 110 Hz on the knob (its top is 1.76 kHz), V/OCT takes it to 3517 Hz
	const double fh = 3517.0;
	auto hi = vco(render(P, 48000, [](int, VoiceIn& in) { in.vcoPitch = float(std::log2(3517.0 / 110.0)); }));
	check(20 * std::log10(tone(hi, 48000.0 - 7.0 * fh, SR) / tone(hi, fh, SR)) < -60.0, "wavetable at 3.5 kHz: no folded 7th harmonic (< -60 dB)",
	      20 * std::log10(tone(hi, 48000.0 - 7.0 * fh, SR) / tone(hi, fh, SR)), -60.0);

	// A user table from a WAV file: one single cycle of a square, written here.
	const std::string path = "build/test_wt_square.wav";
	{
		std::vector<float> cyc(600);
		for (int i = 0; i < 600; i++) cyc[size_t(i)] = i < 300 ? 0.8f : -0.8f;
		FILE* fp = std::fopen(path.c_str(), "wb");
		const uint32_t bytes = 600 * 4, riff = 36 + bytes, fl = 16, rate = 48000, br = rate * 4;
		const uint16_t fmt = 3, ch = 1, al = 4, bits = 32;
		std::fwrite("RIFF", 1, 4, fp);
		std::fwrite(&riff, 4, 1, fp);
		std::fwrite("WAVEfmt ", 1, 8, fp);
		std::fwrite(&fl, 4, 1, fp);
		std::fwrite(&fmt, 2, 1, fp);
		std::fwrite(&ch, 2, 1, fp);
		std::fwrite(&rate, 4, 1, fp);
		std::fwrite(&br, 4, 1, fp);
		std::fwrite(&al, 2, 1, fp);
		std::fwrite(&bits, 2, 1, fp);
		std::fwrite("data", 1, 4, fp);
		std::fwrite(&bytes, 4, 1, fp);
		std::fwrite(cyc.data(), 4, 600, fp);
		std::fclose(fp);
	}
	std::string err;
	auto bank = loadWavetable(path, &err);
	check(bank && bank->frames() == 1, ("a single-cycle WAV loads as a one-frame table " + err).c_str());
	if (bank) {
		VoiceParams U = P;
		U.vcoFreq = 0.5f;
		U.wtBank[0] = bank.get();
		auto q = vco(render(U, per));
		const double e2 = tone(q, 2.0 * f, SR) / tone(q, f, SR), e3 = tone(q, 3.0 * f, SR) / tone(q, f, SR);
		check(e2 < 0.01 && std::fabs(e3 - 1.0 / 3.0) < 0.03, "the user square plays: odd harmonics at 1/n, no even ones", e2, e3);
	}
	auto missing = loadWavetable("build/does_not_exist.wav", &err);
	check(!missing && !err.empty(), "a missing file is an error, not a crash (the module then plays the built-in table)");
}

int main() {
	testWavetable();
	testModal();
	testFm();
	testVa();
	testKnobMaps();
	testGraph();
	testNormals();
	testSources();
	testStability();
	testClicks();
	testCharacter();
	testCpu();
	std::printf("\n%d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
