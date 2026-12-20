// MINOTAUR voice (M2): two source slots, thru-zero FM, ring, toned noise, saturating mixer,
// wavefolder (VCW) and 2-pole state-variable filter (VCF) in three ORDERs, two VCAs, BLEND,
// utility mixer and two decay envelopes.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Topology and normals: docs/LABYRINTH_REFERENCE.md §4 (manual pp. 25-34, 58-59). The DSP is
// designed digital-first: no analog curve is claimed. The CHARACTER setting adds what an
// analog unit does, the way FDAM's does: Clean (exact, repeatable), Analog, Worn: per-unit
// tolerances from a seed, drifting and jittering pitch, rounded VCO waveforms, coloured noise,
// an asymmetric mixer, saturating filter integrators, envelope rise time, VCA bleed and thump.
//
// Units: ±1 inside = ±5 V at the jacks. Envelopes 0..1 inside = 0..8 V.
#pragma once
#include "oversample.hpp"
#include "wavetable.hpp"

#include <cmath>
#include <cstdint>
#include <initializer_list>

namespace minotaur {

constexpr float kC4 = 261.6256f;

// Saved as integers: append only. Internal = the Labyrinth-style source (slot 1 sine, slot 2
// triangle). Va = a virtual-analog oscillator with a selectable wave (M4a).
enum class SourceKind : uint8_t { Off = 0, Internal = 1, External = 2, Va = 3, Fm = 4, Modal = 5, Wavetable = 6 };
constexpr int kSourceKinds = 7;

// ---- Wavetable engine (M4d): FDAM's band-limited banks (wavetable.hpp). The frame position
// morphs between neighbouring frames; the mip level follows |phase step|, so thru-zero FM is
// fine. A null bank means the built-in one.
inline float wtSample(const WavetableBank& b, float pos, double ph, double inc) {
	const int nf = b.frames();
	const float p = (pos < 0.f ? 0.f : (pos > 1.f ? 1.f : pos)) * float(nf - 1);
	int fr = int(p);
	float frMix = p - float(fr);
	if (fr >= nf - 1) {
		fr = nf - 1;
		frMix = 0.f;
	}
	// Level m+1 holds harmonics up to 512 >> (m+1): below Nyquist while log2(1024 |inc|) <= m+1.
	const float ai = float(inc < 0.0 ? -inc : inc);
	const float lv = ai > 0.f ? std::log2(1024.f * ai) : -1.f;
	int level = 0;
	float lMix = 0.f;
	if (lv >= 0.f) {
		const int m = int(lv);
		level = m + 1;
		lMix = lv - float(m);
		if (level >= WavetableBank::kLevels - 1) {
			level = WavetableBank::kLevels - 2;
			lMix = 1.f;
		}
	}
	const float phf = float(ph);
	const float a = (1.f - lMix) * b.sample(fr, level, phf) + lMix * b.sample(fr, level + 1, phf);
	if (frMix == 0.f) return a;
	const float c = (1.f - lMix) * b.sample(fr + 1, level, phf) + lMix * b.sample(fr + 1, level + 1, phf);
	return a + (c - a) * frMix;
}

// ---- Modal engine (M4c): a bank of two-pole resonators, struck by every played step and
// optionally excited continuously by the slot's EXT jack (EXCITE IN, spec §7.2). ----------
constexpr int kModalMax = 32;
constexpr int kModalMaterials = 5;
inline const char* modalMaterialName(int m) {
	static const char* n[kModalMaterials] = {"String", "Bar", "Membrane", "Bell", "Glass"};
	return m >= 0 && m < kModalMaterials ? n[m] : "String";
}
// Mode k's frequency ratio (k from 0) for a material; `stretch` 0..1 adds inharmonicity.
inline float modalRatio(int material, int k, float stretch) {
	static const float membrane[16] = {1.f, 1.594f, 2.136f, 2.296f, 2.653f, 2.918f, 3.156f, 3.501f,
	                                   3.600f, 4.059f, 4.230f, 4.602f, 4.832f, 4.903f, 5.131f, 5.412f};
	static const float bell[16] = {0.5f, 1.f, 1.183f, 1.506f, 2.f, 2.514f, 2.662f, 3.011f,
	                               4.166f, 5.433f, 6.796f, 8.215f, 9.682f, 11.18f, 12.70f, 14.25f};
	const float n = float(k + 1);
	float r;
	switch (material) {
		case 1: r = (2.f * n + 1.f) * (2.f * n + 1.f) / 9.f; break; // free bar: 1, 2.78, 5.44, 9, ...
		case 2: r = k < 16 ? membrane[k] : membrane[15] + 0.25f * float(k - 15); break;
		case 3: r = k < 16 ? bell[k] : bell[15] + 1.6f * float(k - 15); break;
		case 4: r = std::pow(n, 1.35f); break; // glass: stretched
		default: r = n; // string: harmonic
	}
	return r * std::sqrt(1.f + 0.02f * stretch * n * n); // stiffness-style stretch
}
struct ModalParams {
	uint8_t material = 1;  // bar
	uint8_t modes = 16;    // 8 .. 32
	float decay = 0.5f;    // 0..1: 50 ms .. 10 s
	float damping = 0.4f;  // 0..1: how much faster the high modes die
	float brightness = 0.5f; // 0..1: dark .. bright mode levels
	float stretch = 0.f;   // 0..1: inharmonicity added to the material
};

// ---- FM engine (M4b): 4 sine operators A..D per slot, phase-modulated (DX-style) --------
// Algorithms have stable IDs (saved): operator graph, which ops are heard, which op takes the
// feedback (through a one-sample delay, spec §7.2).
struct FmAlgo {
	const char* name;
	uint8_t mods[4]; // bit j set in mods[i]: operator j modulates operator i
	uint8_t carriers, used;
	int8_t feedbackOp; // -1: none
};
constexpr FmAlgo kFmAlgos[] = {
    {"B > A", {0x2, 0, 0, 0}, 0x1, 0x3, 1},
    {"C > B > A", {0x2, 0x4, 0, 0}, 0x1, 0x7, 2},
    {"D > C > B > A", {0x2, 0x4, 0x8, 0}, 0x1, 0xF, 3},
    {"B > A  +  D > C", {0x2, 0, 0x8, 0}, 0x5, 0xF, 3},
    {"B + C + D > A", {0xE, 0, 0, 0}, 0x1, 0xF, 3},
    {"A + B + C + D (additive)", {0, 0, 0, 0}, 0xF, 0xF, -1},
};
constexpr int kFmAlgoCount = int(sizeof(kFmAlgos) / sizeof(kFmAlgos[0]));
constexpr float kFmRatios[] = {0.5f, 1.f, 1.5f, 2.f, 2.5f, 3.f, 3.5f, 4.f, 5.f, 6.f, 7.f, 9.f};
constexpr int kFmRatioCount = int(sizeof(kFmRatios) / sizeof(kFmRatios[0]));
struct FmParams {
	uint8_t algo = 0;
	uint8_t ratio[4] = {1, 1, 3, 1};           // index into kFmRatios: A 1, B 1, C 2, D 1
	float level[4] = {1.f, 0.4f, 0.3f, 0.2f};  // carrier: loudness; modulator: index (squared, up to 8 rad)
	float decay[4] = {1.f, 0.55f, 0.45f, 0.4f}; // 0..1 like the EGs (10 ms .. 8 s); 1 = held
	float feedback = 0.f;                      // 0..1
};
// VA waves. Saw and pulse are band-limited with PolyBLEP; the triangle is continuous.
enum class VaWave : uint8_t { Sine = 0, Triangle = 1, Saw = 2, Pulse = 3 };

// PolyBLEP residual for one step of height H (as met moving forward) at phase position e,
// for a phase that moved from a to b by dt this sample (|dt| < 0.5; dt < 0 under thru-zero FM,
// when every step is met the other way round). The part after the edge is applied only when
// the phase really crossed it this sample; the part before it predicts the next sample, so it
// is applied only when `steady` (no FM on this slot: the prediction is exact). Without that,
// a phase that turns back just short of an edge would get a correction for a step that never
// comes (a 2 V spike).
inline double blepEdge(double e, double H, double a, double b, double dt, bool steady) {
	if (dt == 0.0) return 0.0;
	const double adt = dt < 0.0 ? -dt : dt, Hd = dt < 0.0 ? -H : H;
	auto wrap = [](double x) { return x - std::floor(x); };
	// Distance travelled past the edge (if crossed) and distance still to go to it.
	const double past = dt > 0.0 ? wrap(b - e) : wrap(e - b);
	const double toGo = dt > 0.0 ? wrap(e - b) : wrap(b - e);
	const bool crossed = past < adt && wrap(dt > 0.0 ? e - a : a - e) <= adt && !(a == b);
	if (crossed) {
		const double x = past / adt; // 0..1 after the edge
		return Hd * 0.5 * (x + x - x * x - 1.0);
	}
	if (steady && toGo < adt && toGo > 0.0) {
		const double x = -toGo / adt; // -1..0 before the edge
		return Hd * 0.5 * (x * x + x + x + 1.0);
	}
	return 0.0;
}
// One VA sample: the phase went from a to ph by dt (may be negative under thru-zero FM).
inline float vaSample(VaWave w, double a, double ph, double dt, float pw, bool steady) {
	switch (w) {
		case VaWave::Triangle: return 1.f - 4.f * std::fabs(float(ph) - 0.5f); // same phase as the classic MOD triangle
		case VaWave::Saw: return float(2.0 * ph - 1.0 + blepEdge(0.0, -2.0, a, ph, dt, steady));
		case VaWave::Pulse:
			return float((ph < pw ? 1.0 : -1.0) + blepEdge(0.0, 2.0, a, ph, dt, steady) + blepEdge(pw, -2.0, a, ph, dt, steady));
		default: return std::sin(6.2831853f * float(ph));
	}
}
enum class Order : uint8_t { Parallel = 0, FoldThenFilter = 1, FilterThenFold = 2 };
enum class SatModel : uint8_t { Soft = 0, Hard = 1, Asymmetric = 2, Clean = 3 };
enum class FoldModel : uint8_t { Smooth = 0, Sharp = 1 };
enum class Character : uint8_t { Clean = 0, Analog = 1, Worn = 2 };
// MOD VCO knob range. Audio (default) matches the VCO, so FM at equal knobs is 1:1; Lfo is
// the Labyrinth's span (p. 26: LFO rates to ~1.3 kHz); Wide runs that on to 5 kHz.
enum class ModRange : uint8_t { Audio = 0, Lfo = 1, Wide = 2 };

// Knob 0..1 -> Hz. VCO (and MOD in Audio): 6.875 Hz .. 1760 Hz (A-2 .. A6), noon = 110 Hz
// (A2), so the knob's middle is a playable bass/lead register; SEQ, EG and 1V/OCT go beyond.
// The Labyrinth's ~20 Hz-5 kHz with noon near 316 Hz made the default patch squeal.
inline float knobLo(ModRange r) { return r == ModRange::Audio ? 6.875f : 0.05f; }
inline float knobHi(ModRange r) { return r == ModRange::Audio ? 1760.f : (r == ModRange::Lfo ? 1300.f : 5000.f); }
inline float vcoKnobHz(float k) {
	k = k < 0.f ? 0.f : (k > 1.f ? 1.f : k);
	return 6.875f * std::exp2(8.f * k);
}
inline float modKnobHz(float k, ModRange r) {
	k = k < 0.f ? 0.f : (k > 1.f ? 1.f : k);
	return knobLo(r) * std::pow(knobHi(r) / knobLo(r), k);
}
inline float modKnobFromHz(float hz, ModRange r) {
	float k = std::log(std::fmax(hz, 1e-6f) / knobLo(r)) / std::log(knobHi(r) / knobLo(r));
	return k < 0.f ? 0.f : (k > 1.f ? 1.f : k);
}
// CV RANGE knob 0..1 -> fraction of the stored ±5 V. The default tops out at ±2 V (±2
// octaves at 1 V/oct); `full` gives the Labyrinth's whole ±5 V.
inline float cvRangeScale(float k, bool full) {
	k = k < 0.f ? 0.f : (k > 1.f ? 1.f : k);
	return full ? k : 0.4f * k;
}

// Panel state. Knobs 0..1 unless noted; "amt" knobs marked bipolar are -1..1.
struct VoiceParams {
	SourceKind source[2] = {SourceKind::Internal, SourceKind::Internal};
	VaWave vaWave[2] = {VaWave::Saw, VaWave::Pulse}; // [EXT] the wave of a VA slot
	float vaPw[2] = {0.5f, 0.5f};                   // [EXT] its pulse width, 0.05 .. 0.95
	FmParams fm[2];                                 // [EXT] an FM slot's operators
	ModalParams modal[2];                           // [EXT] a modal slot's resonators
	float wtPos[2] = {0.f, 0.f};                    // [EXT] a wavetable slot's frame position 0..1
	const WavetableBank* wtBank[2] = {nullptr, nullptr}; // its table; null = built-in. Owned by the caller,
	                                                     // which keeps it alive while it is set here.
	float vcoFreq = 0.5f;              // vcoKnobHz(): 6.875 Hz .. 1760 Hz, noon 110 Hz
	float modFreq = 0.5f;               // modKnobHz(modRange)
	ModRange modRange = ModRange::Audio; // [EXT]
	float vcoEg1Amt = 0.f, modEg1Amt = 0.f; // bipolar, ±5 octaves at the ends
	float vcoSeqAmt = 0.f, modSeqAmt = 0.f; // 1 = "QTZ": follows the sequence at 1 V/oct
	float fmAmt = 0.f;                  // MOD -> VCO thru-zero FM
	bool fmTracks = true;               // [EXT] deviation follows the VCO's pitch (same timbre on every note)
	float vcoLvl = 0.5f, modLvl = 0.f, ringLvl = 0.f, noiseLvl = 0.f; // mixer; above 0.5 overdrives (not RING)
	float noiseTone = 0.5f;             // dark .. bright
	SatModel sat = SatModel::Soft;      // [EXT] mixer overdrive curve
	float fold = 0.f, foldEgAmt = 0.f /*bipolar*/, foldSeqAmt = 0.f, bias = 0.f /*bipolar*/;
	FoldModel foldModel = FoldModel::Smooth; // [EXT] Sharp = classic breakpoints
	float cutoff = 1.f, cutoffEgAmt = 0.f /*bipolar*/, cutoffSeqAmt = 0.f, resonance = 0.f;
	float filterMode = 0.f;             // LP .. BP (extended: LP .. BP .. HP)
	bool filterHp = false;              // [EXT] extend FILTER MODE through to high-pass
	Order order = Order::Parallel;
	float orderRampMs = 15.f;           // path crossfade on an ORDER change (15 ms: no step at 63 Hz, DSP-012)
	float blend = 0.5f;                 // VCW path .. VCF path
	bool blendEqualPower = false;       // [EXT]
	float volume = 0.8f;
	float uMix1Lvl = 0.5f;
	float eg1Decay = 0.3f, eg2Decay = 0.4f; // 10 ms .. 8 s
	Character character = Character::Clean;
	uint32_t seed = 1;                  // which "unit": its tolerances in Analog / Worn
	int oversample = 2;                 // 1, 2 or 4
	bool limiter = true;                // soft limit at the output (off for calibrated tests)
};

// Per-sample inputs, resolved by the caller (the module / the sequencer engine).
struct VoiceIn {
	float eg1Trig = 0.f, eg2Trig = 0.f; // velocity 0..1 on the trigger sample, 0 otherwise
	float seq1Cv = 0.f, seq2Cv = 0.f;   // V, the sequencers' outputs (post range + quantizer)
	float vcoPitch = 0.f, modPitch = 0.f; // 1V/OCT jacks
	float syncGate = 0.f;               // M VCO SYNC
	float ext1 = 0.f, ext2 = 0.f;       // source slot EXT jacks, V
	bool vcwInPatched = false, vcfInPatched = false;
	float vcwIn = 0.f, vcfIn = 0.f;
	bool foldPatched = false, cutoffPatched = false; // break the EG1 normal
	float foldCv = 0.f, cutoffCv = 0.f;
	bool vcwVcaPatched = false, vcfVcaPatched = false; // break the EG2 normal
	float vcwVcaCv = 0.f, vcfVcaCv = 0.f;
	float blendCv = 0.f;
	bool uMix1Patched = false;          // breaks the RING normal
	float uMix1 = 0.f, uMix2 = 0.f;
};

struct VoiceOut {
	float main = 0.f, vco = 0.f, mod = 0.f, noise = 0.f, mixer = 0.f, vcw = 0.f, vcf = 0.f, uMix = 0.f; // V
	float eg1 = 0.f, eg2 = 0.f; // 0..8 V
	bool fmApplicable = true;   // false: FM asked for, but slot 1 can't take it (DSP-005)
	uint64_t sourceSamples = 0; // internal oscillator samples computed so far (DSP-003)
};

// Decay-only envelope: instant rise (Clean) or a short analog rise, then exp(-t/tau) reaching
// -60 dB at the decay time. Retriggers from the current level.
struct DecayEg {
	float out = 0.f;
	void trigger(float velocity) {
		peak = velocity;
		rising = true;
	}
	float process(float decayS, float riseA, float sampleRate) {
		if (decayS != lastT || sampleRate != lastSr) {
			lastT = decayS;
			lastSr = sampleRate;
			coef = std::exp(-6.9077553f / (decayS * sampleRate)); // ln(1000)
		}
		if (rising) {
			if (riseA >= 1.f || out >= peak) {
				out = out > peak ? out : peak;
				rising = false;
			} else {
				out += riseA * (peak * 1.02f - out);
				if (out >= peak) {
					out = peak;
					rising = false;
				}
			}
		} else {
			out *= coef;
			if (out < 1e-6f) out = 0.f;
		}
		return out;
	}

private:
	bool rising = false;
	float peak = 0.f, coef = 0.f, lastT = -1.f, lastSr = 0.f;
};

inline float egSeconds(float knob) {
	knob = knob < 0.f ? 0.f : (knob > 1.f ? 1.f : knob);
	return 0.01f * std::pow(800.f, knob); // 10 ms .. 8 s
}

// Mixer channel: level 0..0.5 is a clean gain 0..1; above that the channel is driven into the
// chosen curve (louder and saturated), continuous at noon.
inline float mixerChannel(float x, float lvl, SatModel m) {
	lvl = lvl < 0.f ? 0.f : (lvl > 1.f ? 1.f : lvl);
	if (lvl <= 0.5f || m == SatModel::Clean) return x * 2.f * lvl;
	const float drive = 2.f * lvl - 1.f;   // 0 at noon .. 1 at max
	const float g = 1.f + 3.f * drive;     // up to +12 dB into the curve
	const float d = 0.05f + 1.45f * drive; // curve depth
	const float u = d * g * x;
	switch (m) {
		case SatModel::Hard: {
			float c = u > 1.f ? 1.f : (u < -1.f ? -1.f : u);
			return c / (d > 1.f ? 1.f : d);
		}
		case SatModel::Asymmetric: // the positive side clips earlier: even harmonics
			return (u > 0.f ? fastTanh(1.3f * u) / 1.3f : fastTanh(0.8f * u) / 0.8f) / std::tanh(d);
		default:
			return fastTanh(u) / std::tanh(d);
	}
}

// Folding curves: identity-like for |u| < 1, then the wave turns back on itself.
inline float foldCurve(float u, FoldModel m) {
	if (m == FoldModel::Sharp) {
		float t = (u + 1.f) * 0.25f;
		t -= std::floor(t);
		return 1.f - 4.f * std::fabs(t - 0.5f);
	}
	return std::sin(1.5707963f * u); // smooth: no breakpoints at all
}

// 2-pole state-variable filter (trapezoidal, Simper). Clean: linear, resonance stops short of
// self-oscillation (Q 10). With character: integrators clip softly, the damping can go just
// negative and the filter self-oscillates, held in level by the clipping (FDAM's design).
struct StateVariable {
	float ic1 = 0.f, ic2 = 0.f, lp = 0.f, bp = 0.f, hp = 0.f;
	void process(float x, float cutoffHz, float res, float sampleRate, bool analog) {
		const float fmax = 0.45f * sampleRate;
		float fc = cutoffHz < 10.f ? 10.f : (cutoffHz > fmax ? fmax : cutoffHz);
		res = res < 0.f ? 0.f : (res > 1.f ? 1.f : res);
		const float g = std::tan(kPi * fc / sampleRate);
		const float k = analog ? 2.f - 2.06f * res : 2.f - 1.9f * res;
		const float a1 = 1.f / (1.f + g * (g + k)), a2 = g * a1, a3 = g * a2;
		const float v3 = x - ic2;
		const float v1 = a1 * ic1 + a2 * v3;
		const float v2 = ic2 + a2 * ic1 + a3 * v3;
		ic1 = 2.f * v1 - ic1;
		ic2 = 2.f * v2 - ic2;
		if (analog) {
			ic1 = 1.6f * fastTanh(ic1 * (1.f / 1.6f));
			ic2 = 2.f * fastTanh(ic2 * 0.5f);
		}
		if (!std::isfinite(ic1) || !std::isfinite(ic2)) ic1 = ic2 = 0.f;
		lp = v2;
		bp = 2.f * v1; // unity at the centre with no resonance
		hp = x - k * v1 - v2;
	}
};

class Voice {
public:
	float sampleRate = 48000.f;

	VoiceOut process(const VoiceParams& P, const VoiceIn& in) {
		VoiceOut o;
		const float dt = 1.f / sampleRate;
		const float amt = P.character == Character::Worn ? 2.5f : (P.character == Character::Analog ? 1.f : 0.f);
		if (amt > 0.f) analogStep(P, amt, dt);

		// Envelopes. Analog: a ~0.3 ms rise, and no two hits quite alike.
		const float riseA = amt > 0.f ? 1.f - std::exp(-dt / (0.0003f * amt)) : 1.f;
		float t1 = egSeconds(P.eg1Decay), t2 = egSeconds(P.eg2Decay);
		if (in.eg1Trig > 0.f) eg1.trigger(vel(in.eg1Trig, amt, 0));
		if (in.eg2Trig > 0.f) eg2.trigger(vel(in.eg2Trig, amt, 1));
		if (amt > 0.f) {
			t1 *= an.tolDecay[0] * an.hitDecay[0];
			t2 *= an.tolDecay[1] * an.hitDecay[1];
		}
		const float e1 = eg1.process(t1, riseA, sampleRate), e2 = eg2.process(t2, riseA, sampleRate);

		// Pitch in volts above C4.
		const float vcoBase = std::log2(vcoKnobHz(P.vcoFreq) / kC4);
		const float modBase = std::log2(modKnobHz(P.modFreq, P.modRange) / kC4);
		float v1 = vcoBase + in.vcoPitch + clamp01(P.vcoSeqAmt) * in.seq1Cv + P.vcoEg1Amt * 5.f * e1;
		float v2 = modBase + in.modPitch + clamp01(P.modSeqAmt) * in.seq2Cv + P.modEg1Amt * 5.f * e1;
		if (amt > 0.f) {
			v1 = v1 * an.tolTrack[0] + an.tolPitch[0] + an.drift[0] + an.jitter[0];
			v2 = v2 * an.tolTrack[1] + an.tolPitch[1] + an.drift[1] + an.jitter[1];
		}
		const int os = (P.oversample == 2 || P.oversample == 4) ? P.oversample : 1;
		const float srO = sampleRate * float(os), dto = 1.f / srO;
		const float f1 = clampHz(kC4 * std::exp2(clampV(v1)), srO);
		const float f2 = clampHz(kC4 * std::exp2(clampV(v2)), srO);

		const bool int1 = P.source[0] == SourceKind::Internal, int2 = P.source[1] == SourceKind::Internal;
		const bool va1 = P.source[0] == SourceKind::Va, va2 = P.source[1] == SourceKind::Va;
		const bool fm1 = P.source[0] == SourceKind::Fm, fm2 = P.source[1] == SourceKind::Fm;
		const bool md1 = P.source[0] == SourceKind::Modal, md2 = P.source[1] == SourceKind::Modal;
		const bool wt1 = P.source[0] == SourceKind::Wavetable, wt2 = P.source[1] == SourceKind::Wavetable;
		const WavetableBank& wb1 = P.wtBank[0] ? *P.wtBank[0] : wavetables();
		const WavetableBank& wb2 = P.wtBank[1] ? *P.wtBank[1] : wavetables();
		if (md1) modalCoefs(mdS[0], P.modal[0], f1, srO);
		if (md2) modalCoefs(mdS[1], P.modal[1], f2, srO);
		const float strike = in.eg1Trig > 0.f ? in.eg1Trig : 0.f; // every played step strikes a modal slot
		// FM operator envelopes: per-(oversampled-)sample decay factors, restarted with EG1.
		const bool fmTrig = in.eg1Trig > 0.f;
		for (int s = 0; s < 2; s++) {
			if (!(s == 0 ? fm1 : fm2)) continue;
			for (int i = 0; i < 4; i++) {
				const float d = P.fm[s].decay[i];
				fmCoef[s][i] = d >= 0.999f ? 1.f : std::exp(-6.9078f / (egSeconds(d) * sampleRate * float(os)));
			}
		}
		const float pw1 = P.vaPw[0] < 0.05f ? 0.05f : (P.vaPw[0] > 0.95f ? 0.95f : P.vaPw[0]);
		const float pw2 = P.vaPw[1] < 0.05f ? 0.05f : (P.vaPw[1] > 0.95f ? 0.95f : P.vaPw[1]);
		const float fmD = clamp01(P.fmAmt);
		// FM needs a phase-accumulating carrier: an external or silent slot 1 can't take it.
		o.fmApplicable = fmD <= 0.f || int1 || va1 || P.source[0] == SourceKind::Fm || P.source[0] == SourceKind::Wavetable;
		const float dev = fmD * fmD * (P.fmTracks ? 4.f * f1 : 2000.f); // Hz per unit of MOD
		const bool syncEdge = syncSchmitt(in.syncGate);

		// Control voltages for the processors.
		const float foldSrc = in.foldPatched ? in.foldCv / 5.f : e1;
		const float foldAmt = clamp01(P.fold + P.foldEgAmt * foldSrc + clamp01(P.foldSeqAmt) * in.seq1Cv / 5.f);
		const float cutSrc = in.cutoffPatched ? in.cutoffCv / 5.f : e1;
		float cutOct = std::log2(20.f) + clamp01(P.cutoff) * std::log2(1000.f) + P.cutoffEgAmt * 8.f * cutSrc +
		               clamp01(P.cutoffSeqAmt) * in.seq2Cv;
		if (amt > 0.f) cutOct += an.tolCutoff;
		const float cutHz = std::exp2(cutOct < 0.f ? 0.f : (cutOct > 15.f ? 15.f : cutOct));
		const float gW = in.vcwVcaPatched ? clampG(in.vcwVcaCv / 8.f) : e2;
		const float gF = in.vcfVcaPatched ? clampG(in.vcfVcaCv / 8.f) : e2;
		float bl = clamp01(P.blend + in.blendCv / 5.f);
		float wW = 1.f - bl, wF = bl;
		if (P.blendEqualPower) {
			wW = std::cos(1.5707963f * bl);
			wF = std::sin(1.5707963f * bl);
		}
		const float bias = (P.bias < -1.f ? -1.f : (P.bias > 1.f ? 1.f : P.bias)) * 0.5f + (amt > 0.f ? 0.03f * amt : 0.f);
		const float mode = clamp01(P.filterMode) * (P.filterHp ? 2.f : 1.f);

		// Analog per-rate coefficients.
		float slewA = 1.f, noiseColA = 0.f, bleed = 0.f, thump = 0.f;
		if (amt > 0.f) {
			if (srO != an.coefRate || P.character != an.coefLevel) {
				an.coefRate = srO;
				an.coefLevel = P.character;
				an.slewA = 1.f - std::exp(-kTwoPi * (P.character == Character::Worn ? 9000.f : 14000.f) / srO);
				an.noiseA = 1.f - std::exp(-kTwoPi * (P.character == Character::Worn ? 4000.f : 7000.f) / srO);
			}
			slewA = an.slewA;
			noiseColA = an.noiseA;
			bleed = P.character == Character::Worn ? 0.002f : 0.0005f;
			const float R = 1.f - kTwoPi * 30.f / sampleRate;
			an.thumpY = R * (an.thumpY + e2 - an.thumpX);
			an.thumpX = e2;
			thump = (P.character == Character::Worn ? 0.05f : 0.02f) * an.thumpY;
		}
		// Noise tone: a tilt from dark (low-pass at 150 Hz) through flat to bright (high-pass at 3 kHz).
		const float tone = clamp01(P.noiseTone);
		const float toneLpA = tone < 0.5f ? 1.f - std::exp(-kTwoPi * 150.f * std::pow(128.f, 2.f * tone) * dto) : 1.f;
		const float toneHpA = tone > 0.5f ? 1.f - std::exp(-kTwoPi * 3000.f * (2.f * tone - 1.f) * dto) : 0.f;

		order = P.order; // the target; the routings' weights glide to it (below)
		const float rampStep = P.orderRampMs > 0.f ? 1.f / (P.orderRampMs * 0.001f * srO) : 1.f;

		for (Decimator* d : {&dMain, &dVco, &dMod, &dNoise, &dMix, &dVcw, &dVcf, &dRing}) d->factor = os;
		float yMain[4], yVco[4], yMod[4], yNoise[4], yMix[4], yVcw[4], yVcf[4], yRing[4];
		for (int k = 0; k < os; k++) {
			// MOD VCO (slot 2): triangle, hard-synced by M VCO SYNC.
			float s2 = 0.f;
			if (md2) {
				s2 = modalSample(mdS[1], k == 0 ? strike : 0.f, in.ext2 / 5.f);
				o.sourceSamples = ++sourceCount;
			} else if (fm2) {
				if (syncEdge && k == 0) fmS[1].sync();
				s2 = fmSample(fmS[1], P.fm[1], double(f2 * dto), fmCoef[1], fmTrig && k == 0);
				if (amt > 0.f) s2 = an.vco(1, s2, amt, slewA);
				o.sourceSamples = ++sourceCount;
			} else if (int2 || va2 || wt2) {
				if (syncEdge && k == 0) ph2 = 0.0;
				const double d2 = double(f2 * dto), a2 = ph2;
				ph2 += d2;
				ph2 -= std::floor(ph2);
				s2 = int2  ? 1.f - 4.f * std::fabs(float(ph2) - 0.5f) // -1 at phase 0, +1 at 0.5
				     : wt2 ? wtSample(wb2, P.wtPos[1], ph2, d2)
				           : vaSample(P.vaWave[1], a2, ph2, d2, pw2, true);
				if (amt > 0.f) s2 = an.vco(1, s2, amt, slewA);
				o.sourceSamples = ++sourceCount;
			} else if (P.source[1] == SourceKind::External) {
				s2 = in.ext2 / 5.f;
			}
			// VCO (slot 1): sine with thru-zero FM, the phase increment may run backwards.
			float s1 = 0.f;
			if (md1) {
				// Not a phase oscillator: MOD can't frequency-modulate it (fmApplicable says so).
				s1 = modalSample(mdS[0], k == 0 ? strike : 0.f, in.ext1 / 5.f);
				o.sourceSamples = ++sourceCount;
			} else if (fm1) {
				// Thru-zero FM from MOD reaches every operator, scaled by its ratio.
				s1 = fmSample(fmS[0], P.fm[0], double((f1 + dev * s2) * dto), fmCoef[0], fmTrig && k == 0);
				if (amt > 0.f) s1 = an.vco(0, s1, amt, slewA);
				o.sourceSamples = ++sourceCount;
			} else if (int1 || va1 || wt1) {
				const double d1 = double((f1 + dev * s2) * dto), a1 = ph1;
				ph1 += d1;
				ph1 -= std::floor(ph1);
				s1 = int1  ? std::sin(kTwoPi * float(ph1))
				     : wt1 ? wtSample(wb1, P.wtPos[0], ph1, d1)
				           : vaSample(P.vaWave[0], a1, ph1, d1, pw1, dev == 0.f);
				if (amt > 0.f) s1 = an.vco(0, s1, amt, slewA);
				o.sourceSamples = ++sourceCount;
			} else if (P.source[0] == SourceKind::External) {
				s1 = in.ext1 / 5.f;
			}
			const float ring = s1 * s2;
			// Noise, tone-shaped; Analog: coloured like a real noise source.
			const float white = noise.next();
			float nz = white;
			if (amt > 0.f) {
				an.noiseLp += noiseColA * (white - an.noiseLp);
				nz = 1.6f * an.noiseLp;
			}
			toneLp += toneLpA * (nz - toneLp);
			toneHp += toneHpA * (toneLp - toneHp);
			nz = tone > 0.5f ? (toneLp - toneHp) * (1.f + 2.f * (tone - 0.5f)) : toneLp;

			// Mixer: VCO, MOD, NOISE overdrive above noon; RING stays linear.
			float mix = mixerChannel(s1, P.vcoLvl, P.sat) + mixerChannel(s2, P.modLvl, P.sat) +
			            mixerChannel(nz, P.noiseLvl, P.sat) + clamp01(P.ringLvl) * ring;
			if (amt > 0.f) { // an analog bus leans to one side: even harmonics, AC-coupled
				const float b = 0.05f * amt;
				mix = mixDc.process(fastTanh(mix + b) - fastTanh(b), 10.f, srO);
			}

			// ORDER, with the patched VCW IN / VCF IN replacing what ORDER would feed (p. 59).
			// Each ORDER has its own processor pair (path) and a weight. Normally one path runs.
			// On a change the target's path starts from the state of the path heard most, runs
			// its own topology, and the paths' outputs crossfade: no routing ever loops back
			// on itself mid-fade, and a change that arrives mid-fade continues from the current
			// mix (the target's weight rises linearly, the others shrink in proportion).
			const int t = int(order);
			if (orderW[t] <= 0.f) {
				int dom = 0;
				for (int i = 1; i < 3; i++)
					if (orderW[i] > orderW[dom]) dom = i;
				path[t] = path[dom];
			}
			if (orderW[t] < 1.f) {
				const float nw = orderW[t] + rampStep >= 1.f ? 1.f : orderW[t] + rampStep;
				const float rest = 1.f - orderW[t];
				const float k = rest > 1e-9f ? (1.f - nw) / rest : 0.f;
				for (int i = 0; i < 3; i++) orderW[i] = i == t ? nw : orderW[i] * k;
			}
			float vcwOut = 0.f, vcfOut = 0.f;
			for (int i = 0; i < 3; i++) {
				if (orderW[i] <= 0.f) continue;
				Path& pa = path[i];
				const Order oi = Order(i);
				float w, f;
				if (oi == Order::FilterThenFold) {
					f = filter(pa, filtSrc(oi, in, mix, 0.f), cutHz, P, mode, srO, amt, white);
					w = folder(pa, foldSrc_(oi, in, mix, f), foldAmt, bias, P.foldModel, srO);
				} else {
					w = folder(pa, foldSrc_(oi, in, mix, 0.f), foldAmt, bias, P.foldModel, srO);
					f = filter(pa, filtSrc(oi, in, mix, w), cutHz, P, mode, srO, amt, white);
				}
				vcwOut += orderW[i] * w;
				vcfOut += orderW[i] * f;
			}

			// Two VCAs after the processors (both on EG2 unless patched), then BLEND, VOLUME.
			float out = clamp01(P.volume) * (wW * (gW + bleed) * vcwOut + wF * (gF + bleed) * vcfOut) + thump;
			yMain[k] = 5.f * out;
			yVco[k] = 5.f * s1;
			yMod[k] = 5.f * s2;
			yNoise[k] = 5.f * nz;
			yMix[k] = 5.f * mix;
			yVcw[k] = 5.f * vcwOut;
			yVcf[k] = 5.f * vcfOut;
			yRing[k] = 5.f * ring;
		}
		// Soft limit after decimation: the decimator's ripple can't push it past ±6 V.
		o.main = finite(dMain.process(yMain));
		if (P.limiter) o.main = 6.f * std::tanh(o.main / 6.f);
		o.vco = dVco.process(yVco);
		o.mod = dMod.process(yMod);
		o.noise = dNoise.process(yNoise);
		o.mixer = dMix.process(yMix);
		o.vcw = finite(dVcw.process(yVcw));
		o.vcf = finite(dVcf.process(yVcf));
		const float ringV = dRing.process(yRing);
		// U MIX: separate and DC-coupled; channel 1 normalled to RING (p. 42-43, 59).
		o.uMix = (in.uMix1Patched ? in.uMix1 : ringV) * clamp01(P.uMix1Lvl) + in.uMix2;
		o.eg1 = 8.f * e1;
		o.eg2 = 8.f * e2;
		o.sourceSamples = sourceCount;
		return o;
	}

private:
	double ph1 = 0.0, ph2 = 0.0;

	// FM engine state per slot.
	struct FmState {
		double ph[4] = {0.0, 0.0, 0.0, 0.0};
		float env[4] = {1.f, 1.f, 1.f, 1.f};
		float last[4] = {0.f, 0.f, 0.f, 0.f}; // the one-sample feedback memory
		void sync() {
			for (double& p : ph) p = 0.0;
		}
	};
	FmState fmS[2];

	// Modal state per slot. Resonator: y = c1*y1 - c2*y2 + sin(w)*x, so a unit impulse rings at
	// unit amplitude r^n; mode levels a sum to 1, so a strike stays within ±1.
	struct ModalState {
		float y1[kModalMax] = {}, y2[kModalMax] = {};
		float c1[kModalMax] = {}, c2[kModalMax] = {}, g[kModalMax] = {}, a[kModalMax] = {}, extG[kModalMax] = {};
		int n = 0, countdown = 0;
		float lastHz = -1.f;
		ModalParams lastP;
	};
	ModalState mdS[2];
	// Coefficients at control rate (every 16 samples, or at once when something changed).
	static void modalCoefs(ModalState& st, const ModalParams& p, float hz, float srO) {
		const bool same = std::fabs(hz - st.lastHz) < 1e-3f * hz && p.material == st.lastP.material && p.modes == st.lastP.modes &&
		                  p.decay == st.lastP.decay && p.damping == st.lastP.damping && p.brightness == st.lastP.brightness &&
		                  p.stretch == st.lastP.stretch;
		// Unchanged: nothing to do. Changed: recompute, at most every 16 samples (a glide or an
		// envelope on the pitch changes it every sample).
		if (same) return;
		if (st.countdown > 0) {
			st.countdown--;
			return;
		}
		st.countdown = 16;
		st.lastHz = hz;
		st.lastP = p;
		const int want = p.modes < 8 ? 8 : (p.modes > kModalMax ? kModalMax : p.modes);
		const float T0 = 0.05f * std::pow(200.f, clamp01(p.decay)); // 50 ms .. 10 s
		const float tilt = 2.f * (1.f - clamp01(p.brightness));     // level ~ 1 / k^tilt
		float sum = 0.f;
		int n = 0;
		for (int k = 0; k < want; k++) {
			const float f = hz * modalRatio(p.material, k, clamp01(p.stretch));
			if (f >= 0.45f * srO) break;
			const float w = 6.2831853f * f / srO;
			const float T = T0 / (1.f + 3.f * clamp01(p.damping) * float(k));
			const float r = std::exp(-6.9078f / (T * srO));
			st.c1[k] = 2.f * r * std::cos(w);
			st.c2[k] = r * r;
			st.g[k] = std::sin(w);
			st.extG[k] = 2.f * (1.f - r) * st.g[k]; // a continuous exciter at resonance: about unity gain (|H| ~ 1 / (2 (1-r) sin w))
			st.a[k] = std::pow(float(k + 1), -tilt);
			sum += st.a[k];
			n = k + 1;
		}
		for (int k = 0; k < n; k++) st.a[k] /= (sum > 0.f ? sum : 1.f);
		for (int k = n; k < st.n; k++) st.y1[k] = st.y2[k] = 0.f; // modes now above Nyquist: silence them
		st.n = n;
	}
	// strike: impulse height this sample (0 if none); ext: a continuous exciter (volts / 5).
	static float modalSample(ModalState& st, float strike, float ext) {
		float out = 0.f;
		for (int k = 0; k < st.n; k++) {
			const float x = st.g[k] * strike + st.extG[k] * ext;
			const float y = st.c1[k] * st.y1[k] - st.c2[k] * st.y2[k] + x;
			st.y2[k] = st.y1[k];
			st.y1[k] = y;
			out += st.a[k] * y;
		}
		// A strike rings at most at ±1; strikes landing on a still-ringing body add up, so the
		// sum is soft-saturated (like a real body driven hard) and can never run away.
		return fastTanh(out);
	}
	float fmCoef[2][4] = {{1.f, 1.f, 1.f, 1.f}, {1.f, 1.f, 1.f, 1.f}};
	// One FM sample: operators computed D..A, so a modulator (always a higher letter in every
	// algorithm) is ready before what it modulates. inc = phase step at ratio 1 (may be < 0).
	static float fmSample(FmState& st, const FmParams& p, double inc, const float* coef, bool trig) {
		const FmAlgo& a = kFmAlgos[p.algo < kFmAlgoCount ? p.algo : 0];
		const float fb = clamp01(p.feedback) * 1.5f;
		float out[4] = {0.f, 0.f, 0.f, 0.f}, sum = 0.f;
		int carriers = 0;
		for (int i = 3; i >= 0; i--) {
			if (!((a.used >> i) & 1)) continue;
			// Held (decay at 100 %) means no envelope at all: full level whether or not a step
			// has restarted it, not "frozen wherever it had decayed to".
			if (trig || coef[i] >= 1.f) st.env[i] = 1.f;
			const float r = kFmRatios[p.ratio[i] < kFmRatioCount ? p.ratio[i] : 1];
			st.ph[i] += inc * double(r);
			st.ph[i] -= std::floor(st.ph[i]);
			float pm = 0.f;
			for (int j = i + 1; j < 4; j++)
				if ((a.mods[i] >> j) & 1) pm += out[j];
			if (i == a.feedbackOp) pm += fb * st.last[i];
			const float s = std::sin(6.2831853f * float(st.ph[i]) + pm);
			st.last[i] = s;
			const float lv = clamp01(p.level[i]) * st.env[i];
			st.env[i] *= coef[i];
			if ((a.carriers >> i) & 1) {
				sum += s * lv;
				carriers++;
			} else {
				out[i] = s * 8.f * lv * lv; // modulation index in radians
			}
		}
		return carriers ? sum / float(carriers) : 0.f;
	}
	uint64_t sourceCount = 0;
	DecayEg eg1, eg2;
	WhiteNoise noise;
	float toneLp = 0.f, toneHp = 0.f;
	struct Path { // one VCW + VCF pair, wired as one ORDER
		StateVariable svf;
		DcBlock foldDc;
	};
	Path path[3];
	DcBlock mixDc;
	Order order = Order::Parallel;
	float orderW[3] = {1.f, 0.f, 0.f}; // weight of each path, indexed by Order; sums to 1
	bool syncHigh = false;
	Decimator dMain, dVco, dMod, dNoise, dMix, dVcw, dVcf, dRing;

	static float clamp01(float x) { return x < 0.f ? 0.f : (x > 1.f ? 1.f : x); }
	static float clampG(float x) { return x < 0.f ? 0.f : (x > 1.5f ? 1.5f : x); }
	static float clampV(float v) { return v < -12.f ? -12.f : (v > 7.f ? 7.f : v); }
	static float clampHz(float f, float srO) { return f > 0.45f * srO ? 0.45f * srO : f; }
	static float lerp(float a, float b, float t) { return a + (b - a) * t; }
	static float finite(float x) { return std::isfinite(x) ? x : 0.f; }

	bool syncSchmitt(float v) {
		if (syncHigh) {
			if (v <= 0.2f) syncHigh = false;
			return false;
		}
		if (v >= 1.f) return syncHigh = true;
		return false;
	}
	static float foldSrc_(Order o, const VoiceIn& in, float mix, float vcfOut) {
		if (in.vcwInPatched) return in.vcwIn / 5.f;
		return o == Order::FilterThenFold ? vcfOut : mix;
	}
	static float filtSrc(Order o, const VoiceIn& in, float mix, float vcwOut) {
		if (in.vcfInPatched) return in.vcfIn / 5.f;
		return o == Order::FoldThenFilter ? vcwOut : mix;
	}
	// FOLD 0 is a clean bypass; the folded signal fades in over the first quarter of the knob
	// while the gain into the curve rises to 10x.
	static float folder(Path& pa, float x, float amount, float bias, FoldModel m, float srO) {
		if (amount <= 0.f) return x;
		const float g = 1.f + 9.f * amount;
		const float w = foldCurve(g * (x + bias), m) - foldCurve(g * bias, m);
		const float y = x + (amount * 4.f > 1.f ? 1.f : amount * 4.f) * (w - x);
		return bias != 0.f ? pa.foldDc.process(y, 5.f, srO) : y;
	}
	static float filter(Path& pa, float x, float cutHz, const VoiceParams& P, float mode, float srO, float amt, float white) {
		StateVariable& svf = pa.svf;
		svf.process(x + (amt > 0.f ? 1e-5f * white : 0.f), cutHz, P.resonance, srO, amt > 0.f);
		if (mode <= 1.f) return svf.lp + (svf.bp - svf.lp) * mode;
		return svf.bp + (svf.hp - svf.bp) * (mode - 1.f);
	}
	float vel(float v, float amt, int i) {
		v = clamp01(v);
		if (amt > 0.f) {
			v *= 1.f + 0.015f * amt * an.rnd();
			an.hitDecay[i] = 1.f + 0.03f * amt * an.rnd();
		}
		return v;
	}

	// FDAM's analog character, for this voice: tolerances fixed by the seed, Ornstein-Uhlenbeck
	// drift (~2.5 cents RMS, ~1 s) and jitter (~0.3 cents, ~4 ms) per VCO, waveform rounding and
	// edge slew, coloured noise, bus asymmetry, VCA bleed and thump.
	struct Analog {
		uint32_t seedUsed = 0;
		int levelUsed = -1;
		float tolPitch[2] = {0.f, 0.f}, tolTrack[2] = {1.f, 1.f}, tolCutoff = 0.f;
		float tolDecay[2] = {1.f, 1.f}, hitDecay[2] = {1.f, 1.f};
		float drift[2] = {0.f, 0.f}, jitter[2] = {0.f, 0.f}, slew[2] = {0.f, 0.f};
		float noiseLp = 0.f, thumpX = 0.f, thumpY = 0.f;
		float coefRate = 0.f;
		Character coefLevel = Character::Clean;
		float slewA = 1.f, noiseA = 0.f;
		static constexpr float kThS = kTwoPi * 0.15f, kThJ = kTwoPi * 40.f;
		uint32_t rng = 0x2545f491u;
		float rnd() {
			rng ^= rng << 13;
			rng ^= rng >> 17;
			rng ^= rng << 5;
			return float(int32_t(rng)) * (1.f / 2147483648.f);
		}
		static float tol(uint32_t seed, uint32_t n) {
			return float(int32_t(uint32_t(splitmix(((uint64_t(seed) << 32) | n))))) * (1.f / 2147483648.f);
		}
		static uint64_t splitmix(uint64_t z) {
			z += 0x9e3779b97f4a7c15ull;
			z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
			z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
			return z ^ (z >> 31);
		}
		float vco(int i, float s, float amt, float a) {
			const float r = 0.12f * amt;
			const float shaped = s + r * (fastTanh(1.4f * s) * 1.1295f - s);
			slew[i] += a * (shaped - slew[i]);
			return slew[i];
		}
	};
	Analog an;

	void analogStep(const VoiceParams& P, float amt, float dt) {
		if (P.seed != an.seedUsed || int(P.character) != an.levelUsed) {
			an.seedUsed = P.seed;
			an.levelUsed = int(P.character);
			an.rng = P.seed * 2654435761u + 1u;
			for (int i = 0; i < 2; i++) {
				an.tolPitch[i] = amt * 0.0025f * Analog::tol(P.seed, i);
				an.tolTrack[i] = 1.f + amt * 0.002f * Analog::tol(P.seed, 2 + i);
				an.tolDecay[i] = 1.f + amt * 0.06f * Analog::tol(P.seed, 5 + i);
			}
			an.tolCutoff = amt * 0.12f * Analog::tol(P.seed, 4);
		}
		const float kS = std::sqrt(2.f * Analog::kThS * dt) * 1.7320508f;
		const float kJ = std::sqrt(2.f * Analog::kThJ * dt) * 1.7320508f;
		for (int i = 0; i < 2; i++) {
			an.drift[i] += -Analog::kThS * dt * an.drift[i] + kS * amt * (2.5f / 1200.f) * an.rnd();
			an.jitter[i] += -Analog::kThJ * dt * an.jitter[i] + kJ * amt * (0.3f / 1200.f) * an.rnd();
		}
	}
};

} // namespace minotaur
