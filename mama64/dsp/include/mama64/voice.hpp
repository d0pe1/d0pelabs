// MAMA64 voice: one oscillator with two taps, noise or external audio, the
// ladder, one contour, accent, LFO, VC MIX (DESIGN.md §1, §2, §9).
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Units: volts at the boundary (1 V/oct pitch, nominal +-5 V audio), +-1 inside
// for +-5 V audio. The audio path (oscillator, mix, ladder) runs at 2x and is
// decimated with FDAM's half-band stages; contours and the LFO run at the base
// rate. Default connections follow §1.2: EXT AUDIO replaces only the noise side
// of MIX, VCO MOD replaces only the EG on the VCO modulation branch, VCO 1V/OCT
// adds to KB without reaching KB OUT, VCA CV adds to the ON/EG operating point,
// MIX 1 / MIX 2 replace 0 V / +5 V.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

#include <fdam/oversample.hpp>
#include <fdam/parts.hpp>

namespace mama64 {

constexpr int kOs = 2;
constexpr double kC4 = 261.625565;

// 2-sample polyBLEP for a downward jump of 2 at phase 0 (t = phase, dt = |inc|).
inline float polyBlep(float t, float dt) {
	if (dt <= 0.f) return 0.f;
	if (t < dt) {
		const float x = t / dt;
		return x + x - x * x - 1.f;
	}
	if (t > 1.f - dt) {
		const float x = (t - 1.f) / dt;
		return x * x + x + x + 1.f;
	}
	return 0.f;
}

// One phase, two simultaneous waves: a falling saw and a pulse of any duty
// 0..1 (0 and 1 are silence once AC-coupled: both edges coincide).
struct DualOsc {
	float phase = 0.f;
	float saw = 0.f, pulse = 0.f;
	void process(float inc, float duty) {
		inc = std::clamp(inc, 0.f, 0.45f);
		phase += inc;
		if (phase >= 1.f) phase -= std::floor(phase);
		saw = 1.f - 2.f * phase + polyBlep(phase, inc);
		const float d = std::clamp(duty, 0.f, 1.f);
		if (d <= 0.f || d >= 1.f) {
			pulse = d >= 1.f ? 1.f : -1.f;
			return;
		}
		float p = phase < d ? 1.f : -1.f;
		// polyBlep corrects a downward jump of 2: subtract it there, add it on an
		// upward one (as the falling saw does at its wrap).
		p += polyBlep(phase, inc);           // rising edge at the wrap
		float t = phase - d;
		if (t < 0.f) t += 1.f;
		p -= polyBlep(t, inc);               // falling edge at the duty
		pulse = p;
	}
};

// The contour: AD (sustain off) or ASD (sustain on). Each segment approaches its
// target with 1 - exp(-ln(1000) / (Fs T)) and snaps to it after T (§9.1).
struct Contour {
	enum Stage { Idle, Attack, Hold, Decay };
	Stage stage = Idle;
	float v = 0.f;
	double elapsed = 0.0;
	void trigger() { stage = Attack; elapsed = 0.0; }
	float process(bool gate, bool sustain, double attackS, double decayS, double fs) {
		const double ln1000 = 6.907755278982137;
		switch (stage) {
			case Attack: {
				if (!gate) { stage = Decay; elapsed = 0.0; break; }
				const double T = std::max(attackS, 1e-5);
				v += float((1.0 - std::exp(-ln1000 / (fs * T))) * (1.0 - v));
				elapsed += 1.0 / fs;
				if (elapsed >= T) {
					v = 1.f;
					stage = sustain ? Hold : Decay;
					elapsed = 0.0;
				}
				return v;
			}
			case Hold:
				if (!gate || !sustain) { stage = Decay; elapsed = 0.0; }
				return v;
			default: break;
		}
		if (stage == Decay) {
			const double T = std::max(decayS, 1e-5);
			v -= float((1.0 - std::exp(-ln1000 / (fs * T))) * v);
			elapsed += 1.0 / fs;
			if (elapsed >= T) {
				v = 0.f;
				stage = Idle;
			}
		}
		return v;
	}
};

struct VoiceParams {
	// VCO
	float tune = 0.f;          // octaves, -1..1
	float wave = 0.f;          // 0 saw, 1 pulse; between: a blend (locks and the MAMA64 template)
	float width = 0.5f;        // 0..1 -> duty 2..98 %
	int vcoModSource = 0;      // 0 EG (or VCO MOD jack), 1 LFO
	float vcoModAmount = 0.f;  // 0..1
	int vcoModDest = 0;        // 0 frequency, 1 pulse width
	float vcoModOctaves = 2.f; // pitch depth at amount 1 (design choice, U)
	float linFmHzPerV = 100.f;
	// LFO
	float lfoRate = 0.5f;      // knob 0..1: 0.1..350 Hz, centre ~5.9 Hz, CV 1 V/oct
	int lfoWave = 0;           // 0 triangle, 1 square: feeds both selectors
	// Mixer and filter
	float mix = 0.f;           // 0 oscillator .. 1 noise / EXT AUDIO
	float cutoff = 0.6f;       // 0..1 -> 20 Hz..20 kHz
	float resonance = 0.f;     // 0..1, self-oscillates near the top in LP
	int filterMode = 0;        // 0 LP, 1 Classic HP, 2 Clean HP
	float hpReturn = 0.5f;     // Classic HP: how much bass returns with resonance (provisional)
	int vcfModSource = 0;      // 0 EG, 1 LFO
	float vcfModAmount = 0.f;  // 0..1 of the whole cutoff range
	int vcfModPolarity = 1;    // +1 / -1
	float drive = 0.14f;       // ladder saturation (FDAM's `sat`)
	// Contour and output
	float attack = 0.001f;     // seconds, 0.5 ms..8 s
	float decay = 0.2f;
	bool sustain = false;
	bool vcaOn = false;
	float volume = 0.8f;
	float glide = 0.05f;       // seconds, time constant
	float accentVcf = 0.35f;   // 0..1 of the cutoff range at full accent
	float accentVca = 0.35f;   // gain added at full accent
	float accentTau = 0.042f;
	float vcMix = 0.5f;        // VC MIX knob
};

struct VoiceIn {
	// Note
	float kbV = 0.f;           // pitch target in volts (sequence / MIDI / transpose)
	float bendV = 0.f;
	bool glide = false;        // the current note slides
	bool gate = false;
	bool attack = false;       // retrigger the contour this sample
	float accent = 0.f;        // > 0: an accent starts with this strength
	// Jacks (volts); `...Connected` where the jack replaces a normal
	float voct = 0.f, linFm = 0.f;
	float vcoMod = 0.f; bool vcoModConnected = false;
	float lfoRateCv = 0.f;
	float ext = 0.f; bool extConnected = false;
	float mixCv = 0.f, cutoffCv = 0.f, resCv = 0.f, vcaCv = 0.f;
	float mix1 = 0.f, mix2 = 0.f; bool mix1Connected = false, mix2Connected = false;
	float vcMixCv = 0.f;
};

struct VoiceOut {
	float saw = 0.f, pulse = 0.f, noise = 0.f;   // volts
	float vcf = 0.f, vca = 0.f;
	float eg = 0.f;                              // 0..7.5 V
	float kb = 0.f;                              // KB OUT: pitch with glide and bend
	float lfoTri = 0.f, lfoSq = 0.f;
	float vcMix = 0.f;
	float accent = 0.f;                          // the accent control, 0..1
	// Diagnostics for tests and meters.
	float cutoffHz = 0.f, amp = 0.f, freqHz = 0.f, duty = 0.f;
};

struct Voice {
	VoiceParams p;
	double fs = 48000.0;

	DualOsc osc;
	fdam::Noise noise;
	fdam::Ladder ladder;
	fdam::Decimator decMain, decSaw, decPulse;
	Contour eg;
	float lfoPhase = 0.f;
	double kb = 0.0;           // glided KB volts
	float acc = 0.f;
	float dcIn = 0.f;
	uint32_t tick = 0;

	Voice() {
		decMain.factor = decSaw.factor = decPulse.factor = kOs;
		noise.s = 0x2545f491u;
	}
	void setSampleRate(double sr) { fs = sr; }

	VoiceOut process(const VoiceIn& in) {
		VoiceOut o;
		const double fsOs = fs * kOs;

		// Note: glide only where the note asks for it; a zero time lands at once.
		if (in.glide && p.glide > 0.f) kb += (1.0 - std::exp(-1.0 / (fs * p.glide))) * (double(in.kbV) - kb);
		else kb = in.kbV;
		o.kb = float(kb) + in.bendV;

		if (in.attack) eg.trigger();
		const float env = eg.process(in.gate, p.sustain, std::clamp(double(p.attack), 5e-4, 8.0),
		                             std::clamp(double(p.decay), 5e-4, 8.0), fs);
		o.eg = 7.5f * env;
		if (in.accent > 0.f) acc = std::max(acc, std::min(in.accent, 1.f));
		else acc *= float(std::exp(-1.0 / (fs * std::max(1e-3f, p.accentTau))));
		o.accent = acc;

		// LFO: 0.1..350 Hz by hand, 1 V/oct CV, about 600 Hz at most.
		const double lfoHz = std::clamp(0.1 * std::pow(3500.0, double(p.lfoRate)) * std::exp2(double(in.lfoRateCv)), 0.01, 600.0);
		lfoPhase += float(lfoHz / fs);
		if (lfoPhase >= 1.f) lfoPhase -= std::floor(lfoPhase);
		const float tri = 1.f - 4.f * std::fabs(lfoPhase - 0.5f);  // starts at -1, peak at 0.5
		const float sq = lfoPhase < 0.5f ? 1.f : -1.f;
		o.lfoTri = 5.f * tri;
		o.lfoSq = 5.f * sq;
		const float lfo = p.lfoWave ? sq : tri;

		// VCO modulation branch: EG (or the VCO MOD jack in its place) or LFO.
		const float egBranch = in.vcoModConnected ? std::clamp(in.vcoMod / 5.f, -2.f, 2.f) : env;
		const float vcoSrc = p.vcoModSource ? lfo : egBranch;
		const float vcoMod = vcoSrc * std::clamp(p.vcoModAmount, 0.f, 1.f);
		const float pitchModOct = p.vcoModDest == 0 ? vcoMod * p.vcoModOctaves : 0.f;
		const float pwmDepth = p.vcoModDest == 1 ? vcoMod * 0.5f : 0.f;

		const double pitchV = kb + in.bendV + p.tune + in.voct + pitchModOct;
		double freq = kC4 * std::exp2(std::clamp(pitchV, -10.0, 10.0)) + double(p.linFmHzPerV) * in.linFm;
		freq = std::max(0.0, freq);  // Reference: no through-zero (U)
		o.freqHz = float(freq);
		const float inc = float(freq / fsOs);
		const float duty = std::clamp(0.02f + 0.96f * p.width + pwmDepth, 0.f, 1.f);
		o.duty = duty;

		// Filter: 20 Hz * 1000^u, u = knob + CV/10 + modulation + accent.
		const float vcfSrc = p.vcfModSource ? lfo : env;
		const float modNorm = float(p.vcfModPolarity >= 0 ? 1 : -1) * p.vcfModAmount * vcfSrc;
		const float u = std::clamp(p.cutoff + in.cutoffCv / 10.f + modNorm + p.accentVcf * acc, 0.f, 1.f);
		const float cutHz = std::min(float(20.0 * std::pow(1000.0, double(u))), float(0.45 * fsOs));
		o.cutoffHz = cutHz;
		const float res = std::clamp(p.resonance + in.resCv / 10.f, 0.f, 1.f);
		const float k = 4.2f * res;
		const float mix = std::clamp(p.mix + in.mixCv / 10.f, 0.f, 1.f);
		const float hpIn = float(-std::expm1(-2.0 * 3.14159265358979 * 8.0 / fsOs));

		float sMain[4] = {}, sSaw[4] = {}, sPulse[4] = {};
		float noiseNow = 0.f;
		for (int j = 0; j < kOs; j++) {
			osc.process(inc, duty);
			const float wb = std::clamp(p.wave, 0.f, 1.f);
			const float wave = osc.saw + wb * (osc.pulse - osc.saw);
			const float nz = noise.next();
			noiseNow = nz;
			const float other = in.extConnected ? std::clamp(in.ext / 5.f, -3.f, 3.f) : nz;
			float x = wave + mix * (other - wave);
			dcIn += hpIn * (x - dcIn);  // AC-coupled mixer
			x -= dcIn;
			// A whisper of excitation so a silent filter can start to self-oscillate.
			if (res > 0.9f) x += 1e-5f * nz;
			ladder.process(0.56f * x, cutHz, k, float(fsOs), p.drive);
			float y;
			switch (p.filterMode) {
				case 1: y = ladder.hp + p.hpReturn * res * ladder.lp; break;  // Classic HP (provisional)
				case 2: y = ladder.hp; break;                                  // Clean HP
				default: y = ladder.lp; break;
			}
			sMain[j] = y;
			sSaw[j] = osc.saw;
			sPulse[j] = osc.pulse;
		}
		float filtered = decMain.process(sMain);
		if (!std::isfinite(filtered)) {
			ladder = fdam::Ladder();
			filtered = 0.f;
		}
		o.saw = 5.f * decSaw.process(sSaw);
		o.pulse = 5.f * decPulse.process(sPulse);
		o.noise = 5.f * noiseNow;
		const float vcf = fdam::fastTanh(1.6f * filtered);
		o.vcf = 5.f * vcf;

		// VCA: ON or the contour, plus additive CV and the accent.
		const float amp = std::clamp((p.vcaOn ? 1.f : env) + in.vcaCv / (p.vcaOn ? 5.f : 8.f) + p.accentVca * acc, 0.f, 1.5f);
		o.amp = amp;
		o.vca = 5.f * p.volume * amp * vcf;

		// VC MIX: a DC crossfader between MIX 1 (normal 0 V) and MIX 2 (normal +5 V).
		const float a = in.mix1Connected ? in.mix1 : 0.f;
		const float b = in.mix2Connected ? in.mix2 : 5.f;
		const float t = std::clamp(p.vcMix + in.vcMixCv / 10.f, 0.f, 1.f);
		o.vcMix = a + t * (b - a);
		return o;
	}
};

}  // namespace mama64
