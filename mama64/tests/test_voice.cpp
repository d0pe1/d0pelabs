// MAMA64 stage 2 (M2 voice) checks. Headless, no Rack.
// SPDX-License-Identifier: GPL-3.0-or-later
#include <cmath>
#include <cstdio>
#include <functional>
#include <vector>

#include <mama64/voice.hpp>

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

constexpr double FS = 48000.0;

static std::vector<VoiceOut> run(Voice& v, int n, const std::function<VoiceIn(int)>& f) {
	std::vector<VoiceOut> out;
	out.reserve(n);
	for (int i = 0; i < n; i++) out.push_back(v.process(f(i)));
	return out;
}
template <class Get>
static double rms(const std::vector<VoiceOut>& o, int from, Get g) {
	double s = 0;
	for (size_t i = from; i < o.size(); i++) s += double(g(o[i])) * g(o[i]);
	return std::sqrt(s / double(o.size() - from));
}
template <class Get>
static double peak(const std::vector<VoiceOut>& o, int from, Get g) {
	double m = 0;
	for (size_t i = from; i < o.size(); i++) m = std::max(m, std::fabs(double(g(o[i]))));
	return m;
}
// Frequency from upward zero crossings with linear interpolation.
template <class Get>
static double freqOf(const std::vector<VoiceOut>& o, int from, Get g) {
	double first = -1, last = -1;
	int count = 0;
	for (size_t i = from + 1; i < o.size(); i++) {
		const double a = g(o[i - 1]), b = g(o[i]);
		if (a < 0 && b >= 0) {
			const double t = double(i - 1) + a / (a - b);
			if (first < 0) first = t;
			last = t;
			count++;
		}
	}
	return count > 1 ? (count - 1) * FS / (last - first) : 0.0;
}

static Voice drone() {
	Voice v;
	v.setSampleRate(FS);
	v.p.vcaOn = true;
	v.p.cutoff = 1.f;
	return v;
}

static void testTaps() {
	Voice v = drone();
	auto o = run(v, 48000, [](int) { return VoiceIn{}; });
	const double fs = freqOf(o, 1000, [](const VoiceOut& x) { return -x.saw; });
	CHECK(std::fabs(fs - kC4) < 0.05, "0 V = C4: %.3f Hz", fs);
	// Nominal +-5 V; the band-limited edge overshoots a little (Gibbs).
	CHECK(std::fabs(peak(o, 1000, [](const VoiceOut& x) { return x.saw; }) - 5.0) < 0.7, "saw +-5 V");
	CHECK(std::fabs(peak(o, 1000, [](const VoiceOut& x) { return x.pulse; }) - 5.0) < 0.7, "pulse +-5 V");
	CHECK(rms(o, 1000, [](const VoiceOut& x) { return x.noise; }) > 2.0, "noise jack");
	// Phase-coherent taps: the saw's jump and the pulse's rising edge coincide.
	int sawJump = -1, pulseRise = -1;
	for (int i = 2000; i < 4000 && (sawJump < 0 || pulseRise < 0); i++) {
		if (sawJump < 0 && o[i].saw - o[i - 1].saw > 4.0) sawJump = i;
		if (pulseRise < 0 && o[i].pulse - o[i - 1].pulse > 4.0 && i >= sawJump && sawJump >= 0) pulseRise = i;
	}
	CHECK(sawJump > 0 && std::abs(pulseRise - sawJump) <= 1, "one phase: saw jump %d, pulse edge %d", sawJump, pulseRise);

	// 1 V/oct at the jack adds to KB, which does not see it.
	Voice w = drone();
	auto o2 = run(w, 48000, [](int) { VoiceIn in; in.kbV = 1.f; in.voct = 1.f; return in; });
	const double f2 = freqOf(o2, 1000, [](const VoiceOut& x) { return -x.saw; });
	CHECK(std::fabs(f2 / kC4 - 4.0) < 0.002, "KB + 1V/OCT: %.2f Hz", f2);
	CHECK(o2.back().kb == 1.f, "KB OUT without the jack: %.3f", o2.back().kb);

	// Linear FM: +1 V adds 100 Hz.
	Voice l = drone();
	auto o3 = run(l, 48000, [](int) { VoiceIn in; in.linFm = 1.f; return in; });
	CHECK(std::fabs(freqOf(o3, 1000, [](const VoiceOut& x) { return -x.saw; }) - (kC4 + 100)) < 0.1, "lin FM");
}

static void testPulseWidth() {
	for (float w : {0.f, 0.5f, 1.f}) {
		Voice v = drone();
		v.p.width = w;
		auto o = run(v, 24000, [](int) { return VoiceIn{}; });
		int hi = 0, n = 0;
		for (size_t i = 4000; i < o.size(); i++) { hi += o[i].pulse > 0; n++; }
		const double duty = double(hi) / n;
		const double want = 0.02 + 0.96 * w;
		CHECK(std::fabs(duty - want) < 0.01, "duty %.3f for width %.1f", duty, w);
	}
	// Modulation reaches 0 and 100 %: the pulse (and the voice on PULSE) goes silent.
	for (float w : {0.f, 1.f}) {
		Voice v = drone();
		v.p.wave = 1;
		v.p.width = w;
		v.p.vcoModSource = 0;
		v.p.vcoModDest = 1;
		v.p.vcoModAmount = 1.f;
		v.p.sustain = true;
		v.p.attack = 0.001f;
		auto o = run(v, 48000, [w](int i) { VoiceIn in; in.gate = true; in.attack = i == 0; in.vcoModConnected = true; in.vcoMod = w > 0.5f ? 5.f : -5.f; return in; });
		CHECK(o.back().duty == (w > 0.5f ? 1.f : 0.f), "duty pinned %.2f", o.back().duty);
		CHECK(rms(o, 36000, [](const VoiceOut& x) { return x.vca; }) < 0.01, "PWM silence (width %.0f)", w);
	}
}

static void testMixSubstitution() {
	// MIX at noise with nothing patched: noise. EXT AUDIO patched (0 V): silence,
	// but the NOISE jack still runs and MIX at the oscillator side still plays it.
	Voice v = drone();
	v.p.mix = 1.f;
	auto noisy = run(v, 24000, [](int) { return VoiceIn{}; });
	CHECK(rms(noisy, 4000, [](const VoiceOut& x) { return x.vca; }) > 0.5, "noise side");
	Voice e = drone();
	e.p.mix = 1.f;
	auto ext = run(e, 24000, [](int) { VoiceIn in; in.extConnected = true; in.ext = 0.f; return in; });
	CHECK(rms(ext, 4000, [](const VoiceOut& x) { return x.vca; }) < 0.01, "EXT replaces noise");
	CHECK(rms(ext, 4000, [](const VoiceOut& x) { return x.noise; }) > 2.0, "NOISE jack stays");
	Voice h = drone();
	h.p.mix = 0.5f;
	auto half = run(h, 24000, [](int) { VoiceIn in; in.extConnected = true; return in; });
	CHECK(rms(half, 4000, [](const VoiceOut& x) { return x.vca; }) > 0.5, "oscillator side stays");
	// Two quick proofs (§1.2): PULSE OUT into EXT AUDIO next to the saw.
	Voice q = drone();
	q.p.mix = 0.5f;
	std::vector<VoiceOut> o;
	float lastPulse = 0.f;
	for (int i = 0; i < 24000; i++) {
		VoiceIn in; in.extConnected = true; in.ext = lastPulse;
		VoiceOut r = q.process(in);
		lastPulse = r.pulse;
		o.push_back(r);
	}
	CHECK(freqOf(o, 4000, [](const VoiceOut& x) { return x.vcf; }) > 200, "saw + pulse blend plays");
	// VC MIX: both inputs unplugged, the knob goes from 0 V to +5 V.
	Voice m = drone();
	m.p.vcMix = 0.f;
	CHECK(m.process(VoiceIn{}).vcMix == 0.f, "VC MIX 0 V");
	m.p.vcMix = 1.f;
	CHECK(m.process(VoiceIn{}).vcMix == 5.f, "VC MIX 5 V");
	m.p.vcMix = 0.5f;
	VoiceIn in; in.vcMixCv = 5.f;
	CHECK(m.process(in).vcMix == 5.f, "VC MIX CV to the extreme");
	in = VoiceIn{}; in.mix1Connected = true; in.mix1 = -3.f; in.mix2Connected = true; in.mix2 = 1.f; in.vcMixCv = -5.f;
	CHECK(m.process(in).vcMix == -3.f, "MIX 1 replaces 0 V");
}

static void testVcoModSubstitution() {
	// VCO MOD patched replaces the EG on the EG branch: a constant +5 V with depth 1
	// raises the pitch by vcoModOctaves, no gate needed.
	Voice v = drone();
	v.p.vcoModAmount = 1.f;
	v.p.vcoModOctaves = 1.f;
	auto o = run(v, 48000, [](int) { VoiceIn in; in.vcoModConnected = true; in.vcoMod = 5.f; return in; });
	CHECK(std::fabs(o.back().freqHz / kC4 - 2.0) < 1e-3, "VCO MOD replaces EG: %.2f Hz", o.back().freqHz);
	// LFO stays the other source: the jack changes nothing there.
	Voice l = drone();
	l.p.vcoModSource = 1;
	l.p.vcoModAmount = 1.f;
	l.p.lfoRate = 0.5f;
	auto a = run(l, 48000, [](int) { VoiceIn in; in.vcoModConnected = true; in.vcoMod = 5.f; return in; });
	double lo = 1e9, hi = 0;
	for (auto& x : a) { lo = std::min(lo, double(x.freqHz)); hi = std::max(hi, double(x.freqHz)); }
	CHECK(hi / lo > 10.0, "LFO still moves the pitch: %.1f..%.1f", lo, hi);
}

static void testVca() {
	// VCA ON: a drone without any gate; EG: silent without a gate.
	Voice on = drone();
	CHECK(rms(run(on, 12000, [](int) { return VoiceIn{}; }), 2000, [](const VoiceOut& x) { return x.vca; }) > 0.5, "ON drones");
	Voice eg = drone();
	eg.p.vcaOn = false;
	CHECK(rms(run(eg, 12000, [](int) { return VoiceIn{}; }), 2000, [](const VoiceOut& x) { return x.vca; }) < 1e-3, "EG silent");
	// VCA CV adds: +8 V opens the EG-mode VCA fully, +5 V on ON doubles to 1.5 max.
	Voice cv = drone();
	cv.p.vcaOn = false;
	auto o = run(cv, 4000, [](int) { VoiceIn in; in.vcaCv = 8.f; return in; });
	CHECK(std::fabs(o.back().amp - 1.f) < 1e-6, "8 V opens EG mode: %.3f", o.back().amp);
	Voice cv2 = drone();
	o = run(cv2, 4000, [](int) { VoiceIn in; in.vcaCv = 5.f; return in; });
	CHECK(std::fabs(o.back().amp - 1.5f) < 1e-6, "ON + 5 V: %.3f (capped at 1.5)", o.back().amp);
}

static void testContour() {
	// Release during attack: decay starts from the current value, no jump.
	Voice v = drone();
	v.p.vcaOn = false;
	v.p.attack = 0.1f;
	v.p.decay = 0.1f;
	auto o = run(v, 12000, [](int i) { VoiceIn in; in.gate = i < 1200; in.attack = i == 0; return in; });
	const float atRelease = o[1199].eg;
	CHECK(atRelease > 0.5f && atRelease < 7.0f, "mid-attack at the release: %.2f V", atRelease);
	CHECK(o[1200].eg <= atRelease && o[1200].eg > atRelease - 0.2f, "decays from there");
	// Sustain on holds while gated; off decays right after the attack.
	Voice s = drone();
	s.p.vcaOn = false; s.p.sustain = true; s.p.attack = 0.005f; s.p.decay = 0.05f;
	o = run(s, 24000, [](int i) { VoiceIn in; in.gate = true; in.attack = i == 0; return in; });
	CHECK(o.back().eg == 7.5f, "ASD holds the peak");
	Voice d = drone();
	d.p.vcaOn = false; d.p.sustain = false; d.p.attack = 0.005f; d.p.decay = 0.05f;
	o = run(d, 24000, [](int i) { VoiceIn in; in.gate = true; in.attack = i == 0; return in; });
	CHECK(o.back().eg == 0.f, "AD decays while gated");
	// The segment snaps at T: attack 5 ms reaches the top at sample 240.
	CHECK(o[239].eg == 7.5f && o[237].eg < 7.5f, "snap after T (%.4f %.4f)", o[237].eg, o[239].eg);
	// Legato: a join (no attack flag) keeps the contour where it is.
	Voice g = drone();
	g.p.vcaOn = false; g.p.sustain = true; g.p.attack = 0.005f;
	o = run(g, 9600, [](int i) { VoiceIn in; in.gate = true; in.attack = i == 0; in.kbV = i < 4800 ? 0.f : 0.5f; return in; });
	bool flat = true;
	for (int i = 4800; i < 9600; i++) flat = flat && o[i].eg == 7.5f;
	CHECK(flat, "legato: no retrigger");
	// Glide: with the note's glide flag the pitch slews; without, it lands.
	Voice sl = drone();
	sl.p.glide = 0.05f;
	o = run(sl, 48000, [](int i) { VoiceIn in; in.kbV = i < 100 ? 0.f : 1.f; in.glide = true; return in; });
	CHECK(o[200].kb > 0.f && o[200].kb < 0.5f && o.back().kb > 0.99f, "glide slews: %.3f", o[200].kb);
	Voice jp = drone();
	jp.p.glide = 0.05f;
	o = run(jp, 400, [](int i) { VoiceIn in; in.kbV = i < 100 ? 0.f : 1.f; return in; });
	CHECK(o[100].kb == 1.f, "no glide: lands at once");
}

static void testAccent() {
	// Accent reaches brightness and loudness independently.
	Voice f = drone();
	f.p.vcaOn = true; f.p.cutoff = 0.4f; f.p.accentVcf = 0.3f; f.p.accentVca = 0.f;
	auto o = run(f, 10, [](int i) { VoiceIn in; in.accent = i == 0 ? 1.f : 0.f; return in; });
	CHECK(o[0].cutoffHz > 20.0 * std::pow(1000.0, 0.69) && o[0].amp == 1.f, "VCF only: %.0f Hz amp %.2f", o[0].cutoffHz, o[0].amp);
	Voice a = drone();
	a.p.vcaOn = true; a.p.cutoff = 0.4f; a.p.accentVcf = 0.f; a.p.accentVca = 0.4f;
	o = run(a, 10, [](int i) { VoiceIn in; in.accent = i == 0 ? 1.f : 0.f; return in; });
	CHECK(std::fabs(o[0].cutoffHz - 20.0 * std::pow(1000.0, 0.4)) < 0.5 && o[0].amp > 1.35f, "VCA only");
	// 42 ms time constant.
	Voice t = drone();
	o = run(t, 2017, [](int i) { VoiceIn in; in.accent = i == 0 ? 1.f : 0.f; return in; });
	CHECK(std::fabs(o[2016].accent - std::exp(-1.0)) < 0.01, "tau 42 ms: %.3f", o[2016].accent);
}

static void testFilter() {
	// Cutoff law: knob 0 = 20 Hz, 1 = 20 kHz (below 0.45 Fs at 2x).
	Voice v = drone();
	v.p.cutoff = 0.f;
	CHECK(std::fabs(v.process(VoiceIn{}).cutoffHz - 20.f) < 1e-3, "20 Hz");
	v.p.cutoff = 1.f;
	CHECK(std::fabs(v.process(VoiceIn{}).cutoffHz - 20000.f) < 1.f, "20 kHz");
	// LP self-oscillates near the top with no input at all.
	Voice s = drone();
	s.p.cutoff = 0.55f; s.p.resonance = 1.f; s.p.mix = 1.f;
	auto o = run(s, 96000, [](int) { VoiceIn in; in.extConnected = true; return in; });
	CHECK(rms(o, 48000, [](const VoiceOut& x) { return x.vcf; }) > 0.2, "self-oscillation");
	// HP: Clean rejects a low saw more than Classic with resonance up.
	auto lowRms = [](int mode, float res) {
		Voice h = drone();
		h.p.filterMode = mode; h.p.cutoff = 0.6f; h.p.resonance = res; h.p.tune = -2.f;  // 65 Hz saw, cutoff ~1.26 kHz
		auto r = run(h, 24000, [](int) { return VoiceIn{}; });
		return rms(r, 8000, [](const VoiceOut& x) { return x.vcf; });
	};
	const double clean = lowRms(2, 0.6f), classic = lowRms(1, 0.6f), lp = lowRms(0, 0.f);
	CHECK(clean < 0.5 * lp, "Clean HP rejects lows: %.3f vs LP %.3f", clean, lp);
	CHECK(classic > 1.5 * clean, "Classic HP returns lows with resonance: %.3f vs %.3f", classic, clean);
	// LFO rate law: centre knob, +-5 V -> about 0.18 and 190 Hz.
	const double centre = 0.1 * std::pow(3500.0, 0.5);
	CHECK(std::fabs(centre * std::exp2(-5) - 0.18) < 0.01 && std::fabs(centre * std::exp2(5) - 190) < 2, "LFO CV range");
}

static void testHotAndRecovery() {
	// Hot modulation: everything cranked, absurd CVs. Outputs stay finite and bounded.
	Voice v = drone();
	v.p.resonance = 1.f; v.p.vcoModAmount = 1.f; v.p.vcoModSource = 1; v.p.lfoRate = 1.f;
	v.p.vcfModAmount = 1.f; v.p.vcfModSource = 1; v.p.drive = 1.f;
	bool ok = true;
	float maxV = 0.f;
	for (int i = 0; i < 96000; i++) {
		VoiceIn in;
		in.linFm = (i % 37) * 10.f - 180.f;
		in.voct = (i % 101) * 0.3f - 15.f;
		in.cutoffCv = (i % 13) * 20.f - 120.f;
		in.resCv = 50.f; in.lfoRateCv = 20.f;
		in.extConnected = true; in.ext = (i % 2) ? 1e6f : -1e6f;
		in.mixCv = 5.f; in.vcaCv = 100.f; in.accent = (i % 500) == 0 ? 1.f : 0.f;
		VoiceOut o = v.process(in);
		for (float x : {o.saw, o.pulse, o.vcf, o.vca, o.eg, o.kb, o.lfoTri, o.vcMix}) {
			ok = ok && std::isfinite(x);
			maxV = std::max(maxV, std::fabs(x));
		}
	}
	CHECK(ok && maxV < 40.f, "hot modulation stays finite (max %.1f V)", maxV);
	// Zero-input recovery: unplug everything, VCA EG, no gate: silence returns.
	v.p.vcaOn = false; v.p.resonance = 0.f; v.p.vcoModAmount = 0.f; v.p.vcfModAmount = 0.f;
	auto o = run(v, 48000, [](int) { return VoiceIn{}; });
	CHECK(rms(o, 24000, [](const VoiceOut& x) { return x.vca; }) < 1e-3, "recovers to silence");
}

int main() {
	testTaps();
	testPulseWidth();
	testMixSubstitution();
	testVcoModSubstitution();
	testVca();
	testContour();
	testAccent();
	testFilter();
	testHotAndRecovery();
	std::printf("%d/%d checks passed\n", checks - failures, checks);
	return failures ? 1 : 0;
}
