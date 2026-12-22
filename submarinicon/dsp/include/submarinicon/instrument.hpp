// SUBMARINICON instrument: one bounded sample function. Two groups (a parent
// and two integer children each), six slots with their own engine, chord,
// articulation and destination (Classic mixer + ladder + VCA, mono Bass, or
// the stereo Stab bus with its send), four rhythms, two lanes of up to 16
// steps with gates, probability, ties, ratchets, glide and locks, MIDI, the
// dub echo with audio and event (re-strike) returns (DESIGN.md §5-§11).
// No Rack headers, no allocation after setSampleRate().
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Volts at the boundary (audio +-5 V nominal, 1 V/oct in the C4 convention),
// +-1 inside. The group oscillators and the Classic path run at 2x and are
// decimated with FDAM's half-band stage; Bass and Stab run at the host rate
// (the wavetable's mip levels band-limit at the host rate anyway).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

#include <fdam/oversample.hpp>
#include <submarinicon/clock.hpp>
#include <submarinicon/dub.hpp>
#include <submarinicon/envelopes.hpp>
#include <submarinicon/midi.hpp>
#include <submarinicon/mixer.hpp>
#include <submarinicon/pitch.hpp>
#include <submarinicon/sequence.hpp>
#include <submarinicon/sources.hpp>
#include <submarinicon/voicing.hpp>

namespace submarinicon {

constexpr int kSlots = 6;      // A0 A1 A2 B0 B1 B2
constexpr int kGroups = 2;
constexpr int kOs = 2;
constexpr int kSlotVoices = kMaxTones * kMaxCopies;  // 56
constexpr int kDefaultCapacity = 96;
constexpr int kRestrikes = 32;
constexpr int kMaxGenerations = 4;

inline const char* slotName(int s) {
	static const char* n[kSlots] = {"A0", "A1", "A2", "B0", "B1", "B2"};
	return n[std::clamp(s, 0, kSlots - 1)];
}

enum class Dest : int { Classic = 0, Bass, Stab };
// Where a slot's strike comes from.
enum class StrikeSrc : int { LaneA = 0, LaneB, R1, R2, R3, R4, Trigger, Silent };
constexpr int kStrikeSrcs = 8;
enum class Change : int { Hit = 0, Lead };
enum class StrumDir : int { Up = 0, Down, OutsideIn };
enum class EchoMode : int { Audio = 0, Restrike, Both };

struct SlotParams {
	float level = 0.f;          // 0..1, the reference mixer knob
	Engine engine = Engine::Divide;
	Dest dest = Dest::Classic;
	int shape = Single;         // default chord
	int answerShape = -1;       // -1: none
	int answerRhythm = 2;       // R3
	int answerInvert = 0;       // the answer chord's own inversion (the main chord has `invert`)
	int lift = 0, invert = 0;
	int copies = 1;             // 1 3 5 7
	float detuneCents = 8.f;    // outer copy deviation
	float width = 0.78f;        // 0..1
	float position = 0.35f;     // wavetable position 0..1
	float scan = 0.46f;         // strike contour to position, -1..1
	float spread = 0.f;         // rank spread across the table, -1..1
	// PM: modulator ratio (knob 0..1 -> 1/8..16), index (radians), how fast the
	// index falls (seconds, 60 dB), modulator feedback.
	float pmRatio = 0.5724f, pmIndex = 2.2f, pmIndexDecay = 0.065f, pmFeedback = 0.f;
	// Modal: string (0) .. bar (1), strike point, damping of the upper modes.
	float modalMaterial = 0.3f, modalStrike = 0.3f, modalDamping = 0.5f;
	float transpose = 0.f;      // semitones after division
	float decay = 0.63f;        // seconds, 60 dB (Bass / Stab contour, modal T60)
	StrikeSrc strike = StrikeSrc::LaneA;
	Change change = Change::Hit;
	float leadGlide = 0.f;      // seconds 0..0.25 (Lead)
	float strumMs = 0.f;        // 0..32 ms across the chord's ranks
	StrumDir strumDir = StrumDir::Up;
};

struct GroupParams {
	float freq = 0.33f;              // 0..1 -> C4..C8
	float sub[2] = {0.5f, 0.5f};     // denominator knobs
	Wave wave = Wave::Saw;
	bool assignParent = false, assignSub[2] = {false, false};
	float steps[kMaxSteps] = {};     // the lane driving this group, -1..1
};

struct Params {
	SlotParams slot[kSlots];
	GroupParams group[kGroups];
	Step stepData[kLanes][kMaxSteps];
	// Time
	float bpm = 120.f;
	float rhythm[kRhythms] = {0.8125f, 0.875f, 0.75f, 0.5625f};  // knobs: 4, 3, 5, 8
	int rhythmPhase[kRhythms] = {0, 0, 0, 0};
	unsigned routes[kLanes] = {1u, 6u};
	Logic logic[kLanes] = {Logic::Any, Logic::Any};
	int length[kLanes] = {4, 4};
	bool pair = false;               // PAIR: A1 R1, A2 R2, B1 R3, B2 R4
	unsigned meetMask = 6u;
	int accentRhythm = 3;            // R4; -1 none
	int ppqn = 4;
	bool convert = false;
	float glideSeconds = 0.08f;      // a step's glide into its pitch
	// Pitch
	int range = 0;
	Grid grid = Grid::Free;
	float fineCents = 0.f;
	float transposeSemis = 0.f;
	bool seqForce5 = false, seqQuantize = false;
	// Classic path
	float cutoff = 0.6f, resonance = 0.f, drive = 1.f;
	float vcfAttack = 0.f, vcfDecay = 0.4f, vcfDepth = 0.f;  // depth -1..1
	float vcaAttack = 0.f, vcaDecay = 0.4f;
	EgMode egMode = EgMode::On;
	float volume = 0.8f;
	// Stab
	float stabCutoffHz = 382.f, stabRes = 0.35f, stabEnvOct = 3.19f;
	int capacity = kDefaultCapacity;
	// Dub
	bool delaySync = true;
	int delaySixteenths = 3;
	float delayFreeMs = 310.f;
	float feedback = 0.64f, cross = 1.f, hpHz = 205.f, lpHz = 3900.f;
	float dry = 0.88f, ret = 0.66f;
	int autoRhythm = 2;              // R3; -1 off
	float main = 0.78f;
	EchoMode echoMode = EchoMode::Audio;
	bool restrikeInvert = false;     // each re-strike one inversion up
	bool trig10V = true;
	bool liveEdit = false;           // chord edits sound at once instead of at the next strike
	// Learn
	int learnSlot = 4;
	bool learnLowest = false;
};

struct Inputs {
	float vco[kGroups] = {0.f, 0.f};
	bool vcoConnected[kGroups] = {false, false};
	float sub[kGroups] = {0.f, 0.f};
	float pwm[kGroups] = {0.f, 0.f};
	bool pwmConnected[kGroups] = {false, false};
	float vca = 0.f, cutoff = 0.f;
	float play = 0.f;
	bool playConnected = false;
	bool playButton = false;
	float reset = 0.f;               // jack + button
	bool nextButton = false;
	float trigger = 0.f;             // jack
	bool triggerButton = false;
	float rhythmCv[kRhythms] = {0.f, 0.f, 0.f, 0.f};
	float clock = 0.f;
	bool clockConnected = false;
	float ext[kGroups] = {0.f, 0.f};                 // mono sum
	float extPoly[kGroups][kMaxTones] = {};          // per channel
	int extChannels[kGroups] = {0, 0};
	float shape[kGroups] = {0.f, 0.f};
	bool shapeConnected[kGroups] = {false, false};
	float strike[kGroups] = {0.f, 0.f};
	bool strikeConnected[kGroups] = {false, false};
	float throwV = 0.f;              // jack + button
	float cut = 0.f;                 // jack + button
	bool clear = false;
	float returnL = 0.f, returnR = 0.f;
	bool returnLConnected = false, returnRConnected = false;
	float learnPitch[16] = {};
	int learnChannels = 0;
	float learnTrig = 0.f;           // jack + button
	// MIDI realtime (the module decodes them)
	bool midiPulse = false, midiStart = false, midiStop = false, midiContinue = false;
	bool midiClockPresent = false;
};

struct Outputs {
	float classic = 0.f;
	float raw[kSlots] = {};
	float vcaEg = 0.f, vcfEg = 0.f;
	float seq[kLanes] = {}, seqClk[kLanes] = {};
	float clock = 0.f, trigger = 0.f, meet = 0.f;
	float divisions[kRhythms] = {};
	float mainL = 0.f, mainR = 0.f, bass = 0.f, stabL = 0.f, stabR = 0.f, echoL = 0.f, echoR = 0.f;
	float sendL = 0.f, sendR = 0.f;
	int pitchChannels[kGroups] = {0, 0};
	float pitch[kGroups][kMaxTones] = {};
	float gate[kGroups][kMaxTones] = {};
	// Display and tests
	bool tick = false, waiting = false, running = true, armed = false, sending = false;
	int pos[kLanes] = {};
	int den[kSlots] = {};            // 1 for parents
	double anchorHz[kSlots] = {};
	int effectiveCopies[kSlots] = {};
	int lastShape[kSlots] = {};
	unsigned mask = 0;
	uint64_t t = 0;
	int64_t meetIn = -1;
	bool laneSound[kLanes] = {};     // a lane articulated this sample (first hit or ratchet)
	bool learned = false;            // LEARN took a chord this sample
	int restrikes = 0;               // re-strikes played this sample
};

// One slot's rendered tones.
struct SlotState {
	ToneOsc osc[kSlotVoices];
	ModalTone modal[kSlotVoices];
	double ratio[kSlotVoices] = {};
	double logRatio[kSlotVoices] = {}, logTarget[kSlotVoices] = {};
	float gL[kSlotVoices] = {}, gR[kSlotVoices] = {}, gM[kSlotVoices] = {};
	float frame[kSlotVoices] = {};
	float vg[kSlotVoices] = {}, vgTarget[kSlotVoices] = {};  // per copy: Lead births/deaths, strum
	int startDelay[kSlotVoices] = {};
	int voices = 0, tones = 0, copies = 1, dying = 0;
	bool gliding = false;
	double glideCoef = 0.0;
	double toneSemi[kMaxTones] = {};
	int toneId[kMaxTones] = {};
	StrikeContour env;
	double accent = 1.0;
	double idxEnv = 0.0;             // PM index envelope
	int shapeNow = 0;
	bool answered = false;
	int sinceStrike = 1 << 30;
	Smooth level;
	double planAnchor = 0.0;         // modal coefficients were set for this anchor
	// Plan inputs last built from.
	int pShape = -2, pLift = -99, pInvert = -99, pCopies = -1;
	float pDetune = -1.f, pWidth = -1.f, pSpread = -9.f, pTranspose = -999.f;
	float pPosition = -9.f, pScan = -9.f, pDecay = -1.f;
	float pWidthKnob = -1.f;
	float pDamping = -1.f;         // the WIDTH knob when last applied (a width lock differs from it)
	Engine pEngine = Engine::Off;
	uint32_t learnedGen = 0;         // the learned chord the plan used
};

struct Restrike {
	int64_t due = 0;
	int slot = 0, shape = 0, gen = 0, invert = 0;
	float velocity = 0.f;
};

struct Instrument {
	Params p;
	double fs = 48000.0;

	Transport transport;
	Pattern pattern;
	DivisorSelect rsel[kRhythms];
	GroupPitch pitch[kGroups];
	GroupOsc gosc[kGroups];
	SlotState slot[kSlots];
	LaneState lane[kLanes];
	MidiState midi;
	ContourPair egs;
	ClassicPath classic;
	StabFilter stabFilter;
	DubDelay delay;
	fdam::Decimator decClassic, decRaw[kSlots];
	Schmitt trigIn, throwIn, strikeIn[kGroups], learnIn;
	bool trigButtonLast = false;
	Pulse pClock, pTrig, pMeet, pSeqClk[kLanes], pDiv[kRhythms];
	Contour stabFenv;
	double fenvPeak = 1.0;
	Ramp cutRamp;
	Smooth sDry, sRet, sMain, sVolume, sCut;
	double send = 0.0;
	bool armed = false, firedGate = false;
	int throwHeldSamples = 0;
	int committedDen[kRhythms] = {8, 8, 8, 8};
	double lastQuarter = 0.5;
	int capacityCopies[kSlots] = {1, 1, 1, 1, 1, 1};
	int ctl = 0;
	int64_t sampleN = 0;
	// Glide of each group's stepped pitch (octaves), and whether the current step glides.
	double stepGlide[kGroups] = {0.0, 0.0};
	bool glideOn[kGroups] = {false, false};
	// Learned chords (the module keeps them in the patch).
	Voicing learned[kSlots];
	uint32_t learnedGen[kSlots] = {};
	// User wavetables, set by the module; the previous one stays valid until
	// the next swap (5 ms crossfade).
	const fdam::WavetableBank* table[kSlots] = {};
	const fdam::WavetableBank* tablePrev[kSlots] = {};
	const fdam::WavetableBank* tableSeen[kSlots] = {};
	double tableFade[kSlots] = {1, 1, 1, 1, 1, 1};
	// Re-strikes
	Restrike rq[kRestrikes];
	int nrq = 0;
	// Scratch for Lead reassignment (no stack churn in the audio thread).
	ToneOsc scratchOsc[kSlotVoices];
	ModalTone scratchModal[kSlotVoices];
	double scratchLog[kSlotVoices];
	float scratchGL[kSlotVoices], scratchGR[kSlotVoices], scratchGM[kSlotVoices];

	Instrument() {
		decClassic.factor = kOs;
		for (auto& d : decRaw) d.factor = kOs;
		setSampleRate(48000.0);
		for (int j = 0; j < kRhythms; ++j) rsel[j].init(p.rhythm[j]);
		for (int l = 0; l < kLanes; ++l) lane[l].seed = 0x51ab0001u + uint32_t(l) * 0x1000193u;
	}

	void setSampleRate(double sr) {
		fs = sr > 0.0 ? sr : 48000.0;
		transport.setSampleRate(fs);
		transport.clock.fs = fs;
		transport.clock.recompute();
		delay.setSampleRate(fs);  // flushes old delay audio (a rate change)
		for (auto& st : slot) st.planAnchor = 0.0;
	}

	// Ordinary load / Initialize: clear live state, keep the configuration.
	void clearLive() {
		for (auto& s : slot) {
			s.env = StrikeContour{};
			s.sinceStrike = 1 << 30;
			for (auto& m : s.modal) m.clear();
			s.dying = 0;
		}
		egs = ContourPair{};
		classic.clear();
		stabFilter.clear();
		delay.clear();
		armed = firedGate = false;
		send = 0.0;
		transport.lanes.reset();
		transport.clock.reset();
		for (auto& l : lane) l.reset();
		nrq = 0;
		midi.reset();
	}

	// ---- control helpers ----
	static int groupOf(int s) { return s / 3; }
	static int childOf(int s) { return s % 3 - 1; }  // -1: the parent
	double anchorHz(int s) const {
		const int g = groupOf(s), k = childOf(s);
		return k < 0 ? pitch[g].parentHz : pitch[g].childHz(k);
	}
	static bool rendersTones(Engine e) {
		return e != Engine::Off && e != Engine::External && e != Engine::Divide;
	}

	// Copies per slot within the oscillator capacity (§11.2): one centre copy
	// per note first; extra pairs go B1, A1, B2, A2, B0, A0. PM copies cost 2,
	// modal copies 4.
	void allocateCopies() {
		int tones[kSlots], want[kSlots], weight[kSlots];
		int total = 0;
		for (int s = 0; s < kSlots; ++s) {
			const SlotParams& sp = p.slot[s];
			const bool sounding = rendersTones(sp.engine);
			int n = buildVoicing(sp.shape, {sp.lift, sp.invert, 0, false}, &learned[s]).count;
			if (sp.answerShape >= 0) n = std::max(n, buildVoicing(sp.answerShape, {sp.lift, sp.invert, 0, false}, &learned[s]).count);
			weight[s] = std::max(1, engineWeight(sp.engine));
			tones[s] = sounding ? n : 0;
			want[s] = sounding ? validCopies(sp.copies) : 1;
			capacityCopies[s] = 1;
			total += tones[s] * weight[s];
		}
		const int order[kSlots] = {4, 1, 5, 2, 3, 0};
		const int cap = std::max(p.capacity, 1);
		bool grew = true;
		while (grew) {
			grew = false;
			for (int s : order) {
				if (capacityCopies[s] + 2 > want[s]) continue;
				if (total + 2 * tones[s] * weight[s] > cap) continue;
				capacityCopies[s] += 2;
				total += 2 * tones[s] * weight[s];
				grew = true;
			}
		}
	}

	// Engine parameters with the group's position lock applied.
	float slotPosition(int s) const {
		return lane[groupOf(s)].lock(LockPosition, p.slot[s].position);
	}
	double slotDecay(int s) const {
		const double d = std::clamp(double(p.slot[s].decay), 0.02, 10.0);
		return std::clamp(d * std::exp2(double(lane[groupOf(s)].lock(LockDecay, 0.f))), 0.005, 20.0);
	}

	// Rebuild a slot's tone plan (pitch ratios, pans, gains, frames) for the
	// voicing `v` (semitones from the anchor, transpose included). Phases stay
	// with their index; `jump` puts every ratio at its target at once.
	void planVoicing(int s, const Voicing& v, int shapeIndex, int liftN, int invertN, float transpose, float width, bool jump) {
		SlotState& st = slot[s];
		const SlotParams& sp = p.slot[s];
		const int U = std::clamp(capacityCopies[s], 1, kMaxCopies);
		st.tones = v.count;
		st.copies = U;
		st.voices = v.count * U;
		st.shapeNow = shapeIndex;
		if (jump) st.dying = 0;
		double norm = 0.0;
		for (int i = 0; i < v.count; ++i)
			for (int j = 0; j < U; ++j) {
				const double x = copyPosition(j, U);
				const double w = (1.0 - 0.24 * std::fabs(x)) * (0.9 + 0.1 * (1.0 - double(i) / v.count));
				norm += w * w;
			}
		norm = norm > 0.0 ? 1.0 / std::sqrt(norm) : 1.0;
		const bool coherent = U == 1 || (sp.detuneCents == 0.f);
		for (int i = 0; i < v.count; ++i) {
			st.toneSemi[i] = v.semi[i];
			st.toneId[i] = v.id[i];
			const double rank = v.count == 1 ? 0.0 : 2.0 * i / (v.count - 1) - 1.0;
			for (int j = 0; j < U; ++j) {
				const int n = i * U + j;
				const double x = copyPosition(j, U);
				st.logTarget[n] = v.semi[i] / 12.0 + x * sp.detuneCents / 1200.0;
				if (jump) st.logRatio[n] = st.logTarget[n];
				st.ratio[n] = std::exp2(st.logRatio[n]);
				const double w = (1.0 - 0.24 * std::fabs(x)) * (0.9 + 0.1 * (1.0 - double(i) / v.count)) * norm;
				double l, r;
				panGains(coherent ? 0.0 : x * width, l, r);
				st.gL[n] = float(w * l);
				st.gR[n] = float(w * r);
				st.gM[n] = float(w);
				st.frame[n] = float(rank * sp.spread * 0.5);
				if (st.vgTarget[n] <= 0.f && st.startDelay[n] == 0 && jump) st.vg[n] = 1.f;
				st.vgTarget[n] = 1.f;
			}
		}
		st.pShape = shapeIndex;
		st.pLift = liftN;
		st.pInvert = invertN;
		st.pCopies = U;
		st.pDetune = sp.detuneCents;
		st.pWidth = width;
		st.pSpread = sp.spread;
		st.pTranspose = transpose;
		st.learnedGen = learnedGen[s];
		refreshLevels(s, true);
	}
	void plan(int s, int shapeIndex, int liftN, int invertN, float transpose) {
		Voicing v = buildVoicing(shapeIndex, {liftN, invertN, 0, false}, &learned[s]);
		for (int i = 0; i < v.count; ++i) v.semi[i] += transpose;
		planVoicing(s, v, shapeIndex, liftN, invertN, transpose, p.slot[s].width, true);
	}
	// The wavetable mip level per copy; modal coefficients when the pitch moved.
	void refreshLevels(int s, bool force = false) {
		SlotState& st = slot[s];
		const SlotParams& sp = p.slot[s];
		const double a = anchorHz(s);
		const int n = st.voices + st.dying;
		for (int k = 0; k < n; ++k) st.osc[k].setLevel(a * st.ratio[k] / fs);
		if (sp.engine == Engine::Modal) {
			const double dec = slotDecay(s);
			if (force || std::fabs(a - st.planAnchor) > 0.0006 * a || sp.modalMaterial != st.pPosition ||
			    sp.modalStrike != st.pScan || float(dec) != st.pDecay || sp.modalDamping != st.pDamping) {
				for (int k = 0; k < n; ++k)
					st.modal[k].setup(a * st.ratio[k], fs, dec, sp.modalMaterial, sp.modalStrike, sp.modalDamping);
				st.planAnchor = a;
				st.pPosition = sp.modalMaterial;
				st.pScan = sp.modalStrike;
				st.pDamping = sp.modalDamping;
				st.pDecay = float(dec);
			}
		}
	}

	// Lead (§6.3): move the sounding voices to the nearest notes of `v`.
	void leadInto(int s, Voicing v, int shapeIndex, int liftN, int invertN, float transpose, float width) {
		SlotState& st = slot[s];
		const SlotParams& sp = p.slot[s];
		const int oldTones = st.tones, oldU = std::max(1, st.copies), oldVoices = st.voices;
		double oldSemi[kMaxTones] = {}, newSemi[kMaxTones] = {};
		int from[kMaxTones], octave[kMaxTones];
		for (int i = 0; i < oldTones; ++i) {
			const int c = i * oldU + oldU / 2;  // the centre copy: where the tone is now
			oldSemi[i] = 12.0 * st.logRatio[c];
		}
		for (int j = 0; j < v.count; ++j) newSemi[j] = v.semi[j];
		leadAssign(oldSemi, st.toneId, oldTones, newSemi, v.id, v.count, from, octave);
		for (int j = 0; j < v.count; ++j) v.semi[j] += 12.0 * octave[j];
		// Keep the old states, then lay the new plan over them.
		for (int k = 0; k < oldVoices; ++k) {
			scratchOsc[k] = st.osc[k];
			scratchModal[k] = st.modal[k];
			scratchLog[k] = st.logRatio[k];
			scratchGL[k] = st.gL[k];
			scratchGR[k] = st.gR[k];
			scratchGM[k] = st.gM[k];
		}
		bool used[kMaxTones] = {};
		const int U = std::clamp(capacityCopies[s], 1, kMaxCopies);
		for (int j = 0; j < v.count; ++j)
			for (int c = 0; c < U; ++c) {
				const int n = j * U + c;
				if (from[j] >= 0) {
					const int o = from[j] * oldU + std::min(c, oldU - 1);
					st.osc[n] = scratchOsc[o];
					st.modal[n] = scratchModal[o];
					st.logRatio[n] = scratchLog[o];
					st.vg[n] = 1.f;
					st.startDelay[n] = 0;
				} else {
					// A birth: its own phase, ramps in over 2 ms.
					st.osc[n].phase = std::fmod(0.38196601125 * (n + 1) + 0.1 * s, 1.0);
					st.modal[n].clear();
					st.vg[n] = 0.f;
					st.startDelay[n] = 0;
				}
			}
		for (int j = 0; j < v.count; ++j)
			if (from[j] >= 0) used[from[j]] = true;
		planVoicing(s, v, shapeIndex, liftN, invertN, transpose, width, false);
		for (int j = 0; j < v.count; ++j)
			if (from[j] < 0)
				for (int c = 0; c < U; ++c) st.logRatio[j * U + c] = st.logTarget[j * U + c];
		// Deaths fade over 5 ms after the new voices, at their old pitch and pan.
		int d = 0;
		for (int i = 0; i < oldTones; ++i) {
			if (used[i]) continue;
			for (int c = 0; c < oldU; ++c) {
				const int n = st.voices + d;
				if (n >= kSlotVoices) break;
				const int o = i * oldU + c;
				st.osc[n] = scratchOsc[o];
				st.modal[n] = scratchModal[o];
				st.logRatio[n] = st.logTarget[n] = scratchLog[o];
				st.ratio[n] = std::exp2(scratchLog[o]);
				st.gL[n] = scratchGL[o];
				st.gR[n] = scratchGR[o];
				st.gM[n] = scratchGM[o];
				st.vg[n] = 1.f;
				st.vgTarget[n] = 0.f;
				st.startDelay[n] = 0;
				++d;
			}
		}
		st.dying = d;
		const double g = std::clamp(double(sp.leadGlide), 0.0, 0.25);
		st.gliding = g > 0.0;
		st.glideCoef = g > 0.0 ? 1.0 - std::exp(-1.0 / (fs * g / 5.0)) : 1.0;
		if (!st.gliding)
			for (int n = 0; n < st.voices; ++n) st.logRatio[n] = st.logTarget[n];
		for (int n = 0; n < st.voices; ++n) st.ratio[n] = std::exp2(st.logRatio[n]);
		refreshLevels(s, true);
	}

	// Strum (§8.2): the chord's ranks start over 0-32 ms.
	void strum(int s) {
		SlotState& st = slot[s];
		const SlotParams& sp = p.slot[s];
		const double T = std::clamp(double(sp.strumMs), 0.0, 32.0) * 0.001 * fs;
		if (T < 1.0 || st.tones < 2) return;
		const int N = st.tones;
		for (int i = 0; i < N; ++i) {
			double f = 0.0;
			switch (sp.strumDir) {
				case StrumDir::Up: f = double(i) / (N - 1); break;
				case StrumDir::Down: f = double(N - 1 - i) / (N - 1); break;
				case StrumDir::OutsideIn: {
					const int r = std::min(i, N - 1 - i), half = std::max(1, (N - 1) / 2);
					f = double(r) / half;
					break;
				}
			}
			const int delay = int(std::lround(f * T));
			for (int c = 0; c < st.copies; ++c) {
				const int n = i * st.copies + c;
				st.startDelay[n] = delay;
				if (delay > 0) st.vg[n] = 0.f;
			}
		}
	}

	// A strike: the chord (step override, SHAPE cable, answer, default), the
	// contour, the PM index, the modal exciters, strum.
	// Each chord carries its own inversion: the answer chord its ANSWER inversion,
	// everything else the slot's; a step adds its own; a re-strike repeats the
	// inversion it was thrown with (`forcedInvert`).
	void strikeSlot(int s, unsigned mask, bool accent, int stepShape, float velocity, float widthLock, bool restrike = false,
	                int forcedShape = -1, int forcedInvert = -99, int stepInvert = 0) {
		SlotState& st = slot[s];
		const SlotParams& sp = p.slot[s];
		const int g = groupOf(s);
		const bool usedAnswer = forcedShape < 0 && stepShape < 0 && !inShapeConnected[g] && sp.answerShape >= 0 &&
		                        sp.answerRhythm >= 0 && sp.answerRhythm < 4 && ((mask >> sp.answerRhythm) & 1u);
		int shape = forcedShape >= 0 ? forcedShape
		            : stepShape >= 0 ? std::clamp(stepShape, 0, kShapes - 1)
		                             : resolveShape(sp.shape, sp.answerShape, sp.answerRhythm, mask, inShapeConnected[g], inShape[g]);
		st.answered = usedAnswer;
		const float width = widthLock >= 0.f ? std::clamp(widthLock, 0.f, 1.f) : sp.width;
		const int inv = forcedInvert > -99 ? std::clamp(forcedInvert, -7, 7)
		                                   : std::clamp((usedAnswer ? sp.answerInvert : sp.invert) + stepInvert, -7, 7);
		const bool changed = shape != st.pShape || sp.lift != st.pLift || inv != st.pInvert || sp.transpose != st.pTranspose ||
		                     width != st.pWidth || learnedGen[s] != st.learnedGen || capacityCopies[s] != st.pCopies;
		if (changed) {
			Voicing v = buildVoicing(shape, {sp.lift, inv, 0, false}, &learned[s]);
			for (int i = 0; i < v.count; ++i) v.semi[i] += sp.transpose;
			if (sp.change == Change::Lead && st.pShape >= 0 && st.tones > 0 && rendersTones(sp.engine))
				leadInto(s, v, shape, sp.lift, inv, sp.transpose, width);
			else
				planVoicing(s, v, shape, sp.lift, inv, sp.transpose, width, true);
		}
		st.pWidthKnob = sp.width;
		st.accent = (accent ? 1.0 : 0.8) * std::clamp(double(velocity), 0.0, 1.0);
		st.env.strike(int(std::ceil(0.002 * fs)));
		st.sinceStrike = 0;
		st.idxEnv = 1.0;
		if (sp.engine == Engine::Modal) {
			refreshLevels(s);
			for (int n = 0; n < st.voices; ++n) st.modal[n].strike(fs);
		}
		strum(s);
		(void)restrike;
	}

	// Cached for strikeSlot().
	bool inShapeConnected[kGroups] = {false, false};
	float inShape[kGroups] = {0.f, 0.f};

	void scheduleRestrike(int s, int shape, float velocity, int gen, double delaySamples, int invert = 0) {
		if (nrq >= kRestrikes || gen > kMaxGenerations || velocity < 0.03f) return;
		Restrike& r = rq[nrq++];
		r.due = sampleN + int64_t(std::max(1.0, std::round(delaySamples)));
		r.slot = s;
		r.shape = shape;
		r.gen = gen;
		r.invert = invert;
		r.velocity = velocity;
	}

	Outputs process(const Inputs& in) {
		Outputs o;
		const bool ctlTick = (ctl++ & 15) == 0;
		++sampleN;

		// ---- 1. Snapshot, clock source, transport ----
		MasterClock& clk = transport.clock;
		// MIDI clock outranks the CLOCK jack, which outranks the internal tempo.
		clk.setSource(in.midiClockPresent ? ClockSource::Midi
		              : in.clockConnected ? ClockSource::External
		                                  : ClockSource::Internal);
		clk.setBpm(p.bpm);
		clk.ppqn = std::clamp(p.ppqn, 1, 96);
		clk.convert = p.convert;
		for (int g = 0; g < kGroups; ++g) {
			inShapeConnected[g] = in.shapeConnected[g];
			inShape[g] = in.shape[g];
		}
		// Rhythm divisors: knob + 0.1 CV; PAIR follows the children's committed
		// denominators.
		for (int j = 0; j < kRhythms; ++j) {
			const int d = rsel[j].update(p.rhythm[j] + 0.1f * in.rhythmCv[j]);
			pattern.div[j] = p.pair ? committedDen[j] : d;
			pattern.phase[j] = p.rhythmPhase[j];
		}
		for (int i = 0; i < kLanes; ++i) {
			pattern.routes[i] = p.routes[i] & 15u;
			midi.logicKnob[i] = int(p.logic[i]);
			const int ml = midi.logicFor(i, int(p.logic[i]));
			pattern.logic[i] = ml >= 0 ? (ml ? Logic::One : Logic::Any) : p.logic[i];
			pattern.len[i] = std::clamp(p.length[i], 1, kMaxSteps);
		}
		pattern.meetMask = p.meetMask & 15u;

		TransportIn ti;
		ti.playButton = in.playButton;
		ti.playJack = in.play;
		ti.playJackConnected = in.playConnected;
		ti.resetV = in.reset;
		ti.nextButton = in.nextButton;
		ti.clockV = in.clock;
		ti.midiPulse = in.midiPulse;
		ti.midiStart = in.midiStart;
		ti.midiStop = in.midiStop;
		ti.midiContinue = in.midiContinue;
		const bool wasRunning = transport.running;
		const TransportOut to = transport.process(ti, pattern);
		const bool running = transport.running;
		if (to.resetEdge) {
			for (int g = 0; g < kGroups; ++g) pitch[g].qStep.clear();
			for (auto& l : lane) l.reset();
			nrq = 0;
		}
		if (wasRunning && !running) {
			// Stop cancels everything still scheduled: ratchets, re-strikes.
			for (auto& l : lane) l.cancel();
			nrq = 0;
		}
		o.running = running;
		o.waiting = clk.source != ClockSource::Internal && clk.waiting;
		const double q = clk.quarterSeconds();
		if (q > 0.0) lastQuarter = q;

		// ---- 2. Lane events: step data, probability, ties, ratchets ----
		LaneHit hit[kLanes];
		bool laneEvent[kLanes] = {false, false};
		if (to.tick) {
			for (int i = 0; i < kLanes; ++i) {
				if (!to.ev.due[i]) continue;
				const int s = std::clamp(to.ev.pos[i], 0, kMaxSteps - 1);
				const int ahead = ticksToNextDue(pattern, i, to.ev.t);
				const double stepSamples = ahead > 0 ? ahead * clk.tickSamples() : 0.0;
				hit[i] = lane[i].enter(i, s, p.stepData[i][s], stepSamples);
				laneEvent[i] = true;
				glideOn[i] = hit[i].glide;
			}
		}
		for (int i = 0; i < kLanes; ++i) {
			LaneHit r;
			if (!laneEvent[i] && lane[i].advance(r)) {
				hit[i] = r;
				laneEvent[i] = true;
			}
			o.laneSound[i] = laneEvent[i] && hit[i].sound;
		}

		// ---- 3. Pitch for both groups ----
		const double midiSemis = midi.transposeSemis + midi.bendSemis;
		for (int g = 0; g < kGroups; ++g) {
			const GroupParams& gp = p.group[g];
			GroupPitchIn pi;
			pi.freqKnob = gp.freq;
			pi.subKnob[0] = gp.sub[0];
			pi.subKnob[1] = gp.sub[1];
			pi.stepS = gp.steps[std::clamp(transport.lanes.pos[g], 0, kMaxSteps - 1)];
			pi.range = p.range;
			pi.assignParent = gp.assignParent;
			pi.assignSub[0] = gp.assignSub[0];
			pi.assignSub[1] = gp.assignSub[1];
			// VCO 2 inherits VCO 1's cable until patched (a 0 V cable replaces it).
			double jack = 0.0;
			if (g == 0) jack = in.vcoConnected[0] ? in.vco[0] : 0.0;
			else jack = in.vcoConnected[1] ? in.vco[1] : (in.vcoConnected[0] ? in.vco[0] : 0.0);
			pi.jack = jack;
			pi.subCv = in.sub[g];
			pi.fineCents = p.fineCents;
			pi.transposeOct = (p.transposeSemis + midiSemis + midi.offsetSemis[g]) / 12.0;
			pi.grid = p.grid;
			pi.glideCoef = glideOn[g] && p.glideSeconds > 0.f ? 1.0 - std::exp(-1.0 / (fs * double(p.glideSeconds) / 5.0)) : 1.0;
			pitch[g].process(pi);
			// Divisor locks and MIDI replacements bypass the knob's hysteresis.
			for (int k = 0; k < 2; ++k) {
				midi.subKnob[g * 2 + k] = gp.sub[k];
				const int md = midi.denFor(g * 2 + k, gp.sub[k]);
				if (md > 0) pitch[g].den[k] = md;
				const int lt = k ? LockDen2 : LockDen1;
				if (lane[g].hasLock(lt)) pitch[g].den[k] = std::clamp(int(std::lround(lane[g].lock(lt, 8.f))), 1, 16);
			}
		}
		if (to.tick) {
			// PAIR: the denominators chosen now drive the rhythms from the next tick.
			committedDen[0] = pitch[0].den[0];
			committedDen[1] = pitch[0].den[1];
			committedDen[2] = pitch[1].den[0];
			committedDen[3] = pitch[1].den[1];
		}
		for (int s = 0; s < kSlots; ++s) {
			o.anchorHz[s] = anchorHz(s);
			o.den[s] = childOf(s) < 0 ? 1 : pitch[groupOf(s)].den[childOf(s)];
		}

		// ---- 4. Plans: rebuild on edits ----
		if (ctlTick) {
			allocateCopies();
			for (int s = 0; s < kSlots; ++s) {
				const SlotParams& sp = p.slot[s];
				SlotState& st = slot[s];
				if (sp.engine != st.pEngine) {
					st.pEngine = sp.engine;
					st.planAnchor = 0.0;
				}
				if (st.pShape < 0 || p.liveEdit) {
					// Before the first strike, or Live edit: the panel's voicing now.
					const bool ans = st.answered && sp.answerShape >= 0;
					const int shape = ans ? sp.answerShape : sp.shape;
					const int inv = ans ? sp.answerInvert : sp.invert;
					if (shape != st.pShape || sp.lift != st.pLift || inv != st.pInvert || sp.transpose != st.pTranspose ||
					    capacityCopies[s] != st.pCopies || sp.detuneCents != st.pDetune || sp.width != st.pWidthKnob ||
					    sp.spread != st.pSpread || learnedGen[s] != st.learnedGen) {
						plan(s, shape, sp.lift, inv, sp.transpose);
						st.pWidthKnob = sp.width;
					}
				} else if (capacityCopies[s] != st.pCopies || sp.detuneCents != st.pDetune || sp.spread != st.pSpread ||
				           sp.width != st.pWidthKnob) {
					st.pWidthKnob = sp.width;
					Voicing v;
					v.count = st.tones;
					for (int i = 0; i < st.tones; ++i) {
						v.semi[i] = st.toneSemi[i];
						v.id[i] = st.toneId[i];
					}
					planVoicing(s, v, st.pShape, st.pLift, st.pInvert, st.pTranspose, sp.width, true);
				}
				refreshLevels(s);
				// Table swaps fade over 5 ms.
				if (table[s] != tableSeen[s]) {
					tablePrev[s] = tableSeen[s];
					tableSeen[s] = table[s];
					tableFade[s] = 0.0;
				}
			}
		}

		// ---- 5. Events: manual, throw, learn, rhythms, strikes, contours ----
		const bool manualIn = [&] {
			const bool b = in.triggerButton && !trigButtonLast;
			trigButtonLast = in.triggerButton;
			return trigIn.process(in.trigger) || b;
		}();
		const bool midiTrig = midi.trigger;
		midi.trigger = false;
		const bool manual = manualIn || midiTrig;
		const bool manualGate = in.triggerButton || (!running && midi.gate());
		const bool throwEdge = throwIn.process(in.throwV);
		if (throwEdge) {
			// A second short tap before a hit cancels the arm.
			armed = !armed;
			throwHeldSamples = 0;
		}
		const bool throwHeld = throwIn.high;
		if (throwHeld) ++throwHeldSamples;
		const bool holdSend = throwHeld && throwHeldSamples > int(0.25 * fs);
		if (in.clear) delay.clear();
		if (learnIn.process(in.learnTrig)) {
			const int s = std::clamp(p.learnSlot, 0, kSlots - 1);
			bool over = false;
			if (learnVoicing(in.learnPitch, in.learnChannels, voltsFor(anchorHz(s)), p.learnLowest, learned[s], &over)) {
				++learnedGen[s];
				o.learned = true;
			}
		}

		bool strikeJack[kGroups];
		for (int g = 0; g < kGroups; ++g) strikeJack[g] = strikeIn[g].process(in.strike[g]);

		unsigned mask = 0;
		bool accentNow = false;
		if (to.tick) {
			const TickEvent& e = to.ev;
			mask = e.mask;
			o.mask = mask;
			o.t = e.t;
			o.tick = true;
			accentNow = p.accentRhythm >= 0 && ((mask >> p.accentRhythm) & 1u);
			pClock.fire(fs);
			if (e.meet) pMeet.fire(fs);
			for (int j = 0; j < kRhythms; ++j)
				if ((mask >> j) & 1u) pDiv[j].fire(fs);
			for (int i = 0; i < kLanes; ++i)
				if (e.moved[i]) pSeqClk[i].fire(fs);  // a rest still moves and clocks
		}
		const bool seqRequest = (laneEvent[0] && hit[0].sound) || (laneEvent[1] && hit[1].sound);
		o.pos[0] = transport.lanes.pos[0];
		o.pos[1] = transport.lanes.pos[1];
		if ((ctl & 1023) == 1)
			meetIn = p.meetMask ? nextMeet(pattern, p.meetMask, transport.lanes.t > 0 ? transport.lanes.t - 1 : 0, 256) : -2;
		o.meetIn = meetIn;

		// Classic contours: sequencer events (EG ON), manual and MIDI triggers.
		if (ctlTick) {
			midi.egKnob[0] = p.vcfAttack;
			midi.egKnob[1] = p.vcfDecay;
			midi.egKnob[2] = p.vcaAttack;
			midi.egKnob[3] = p.vcaDecay;
			aF = int(std::lround(attackSeconds(midi.eg[0].apply(p.vcfAttack)) * fs));
			dF = int(std::lround(decaySeconds(midi.eg[1].apply(p.vcfDecay)) * fs));
			aA = int(std::lround(attackSeconds(midi.eg[2].apply(p.vcaAttack)) * fs));
			dA = int(std::lround(decaySeconds(midi.eg[3].apply(p.vcaDecay)) * fs));
			cutBaseHz = cutoffKnobHz(p.cutoff);
		}
		const auto eo = egs.process(p.egMode, seqRequest, manual, manualGate, aF, dF, aA, dA);
		const bool trigBus = (p.egMode == EgMode::On && seqRequest) || (p.egMode != EgMode::Held && manual);
		if (trigBus) pTrig.fire(fs);

		// Slot strikes.
		bool stabStruck = false, stabAccent = false;
		double stabDecay = 0.63, stabVel = 0.0;
		int sendForce = -1;  // a step's Send lock: 1 on, 0 off
		for (int s = 0; s < kSlots; ++s) {
			const SlotParams& sp = p.slot[s];
			SlotState& st = slot[s];
			if (st.sinceStrike < (1 << 30)) ++st.sinceStrike;
			if (sp.dest == Dest::Classic || sp.engine == Engine::Off) continue;
			const int g = groupOf(s);
			bool struck = false;
			int laneIdx = -1;
			if (in.strikeConnected[g]) {
				struck = strikeJack[g];  // a STRIKE cable replaces the group's articulation source
			} else if (sp.strike == StrikeSrc::Trigger) {
				struck = trigBus;
			} else if (sp.strike == StrikeSrc::LaneA || sp.strike == StrikeSrc::LaneB) {
				laneIdx = sp.strike == StrikeSrc::LaneA ? 0 : 1;
				struck = laneEvent[laneIdx] && hit[laneIdx].sound;
			} else if (to.tick && sp.strike != StrikeSrc::Silent) {
				struck = (mask >> (int(sp.strike) - int(StrikeSrc::R1))) & 1u;
			}
			if (!struck) continue;
			const LaneHit* h = laneIdx >= 0 ? &hit[laneIdx] : nullptr;
			const LaneState& ls = lane[laneIdx >= 0 ? laneIdx : g];
			const float widthLock = ls.hasLock(LockWidth) ? ls.lock(LockWidth, sp.width) : -1.f;
			strikeSlot(s, mask, accentNow, h ? h->shape : -1, h ? h->velocity : 1.f, widthLock, false, -1, -99, h ? h->invert : 0);
			if (sp.dest == Dest::Stab) {
				stabStruck = true;
				stabAccent = stabAccent || accentNow;
				stabDecay = slotDecay(s);
				stabVel = std::max(stabVel, h ? double(h->velocity) : 1.0);
				if (ls.hasLock(LockSend)) sendForce = ls.lock(LockSend, 0.f) > 0.5f ? 1 : 0;
				if (p.echoMode != EchoMode::Audio) {
					const bool autoSend = p.autoRhythm >= 0 && ((mask >> p.autoRhythm) & 1u);
					const bool sendIt = sendForce >= 0 ? sendForce == 1 : (holdSend || armed || autoSend);
					if (sendIt) {
						const double ds = delaySeconds(p.delaySync, p.delaySixteenths, lastQuarter, p.delayFreeMs) * fs;
						scheduleRestrike(s, st.shapeNow, float(st.accent * p.feedback), 1, ds, st.pInvert);
					}
				}
			}
		}
		// Due re-strikes: the stored chord (or the next inversion), quieter each time.
		for (int i = 0; i < nrq;) {
			if (rq[i].due > sampleN) {
				++i;
				continue;
			}
			const Restrike r = rq[i];
			rq[i] = rq[--nrq];
			if (!running) continue;
			strikeSlot(r.slot, 0u, false, -1, r.velocity / 0.8f, -1.f, true, r.shape, r.invert + (p.restrikeInvert ? r.gen : 0));
			++o.restrikes;
			const double ds = delaySeconds(p.delaySync, p.delaySixteenths, lastQuarter, p.delayFreeMs) * fs;
			scheduleRestrike(r.slot, r.shape, r.velocity * p.feedback, r.gen + 1, ds, r.invert);
		}
		if (stabStruck) {
			// Send eligibility is sampled at the onset: a held THROW, an armed
			// tap (consumed), the AUTO rhythm in this tick's mask, or a Send lock.
			const bool autoSend = p.autoRhythm >= 0 && ((mask >> p.autoRhythm) & 1u);
			firedGate = sendForce >= 0 ? sendForce == 1 : (holdSend || armed || autoSend);
			if (p.echoMode == EchoMode::Restrike) firedGate = false;  // the event return only
			if (sendForce != 1) armed = false;
			fenvPeak = (stabAccent ? 1.0 : 0.71) * std::max(stabVel, 0.0);
			stabFenv.stage = Contour::Idle;
			stabFenv.trigger(1);
			stabFenvDecay = int(std::lround(0.82 * std::clamp(stabDecay, 0.02, 10.0) * fs));
		}
		if (!running) armed = false;  // Stop clears a pending throw
		o.armed = armed;
		o.sending = firedGate;

		// ---- 6. Group oscillators and the Classic path at 2x ----
		double gw[kGroups][3][kOs];  // parent, sub1, sub2
		const double fsOs = fs * kOs;
		for (int g = 0; g < kGroups; ++g) {
			const double inc = pitch[g].parentHz / fsOs;
			const double pwm = in.pwm[g];
			for (int k = 0; k < kOs; ++k) {
				const GroupWaves w = gosc[g].process(inc, pitch[g].den, p.group[g].wave, in.pwmConnected[g], pwm);
				gw[g][0][k] = w.parent;
				gw[g][1][k] = w.sub[0];
				gw[g][2][k] = w.sub[1];
			}
		}
		const double fEg = eo.vcf, aEg = eo.vca;
		o.vcfEg = float(8.0 * fEg);
		o.vcaEg = float(8.0 * aEg);
		const double cutLock = double(lane[0].lock(LockCutoff, 0.f) + lane[1].lock(LockCutoff, 0.f));
		const double cutHz = cutBaseHz * std::exp2(std::clamp(double(in.cutoff), -5.0, 5.0) + cutLock +
		                                           5.0 * std::clamp(double(p.vcfDepth), -1.0, 1.0) * fEg);
		float classicOs[4] = {};  // sized for fdam::Decimator's 4x path
		float rawOs[kSlots][4] = {};
		double levelNow[kSlots];
		for (int s = 0; s < kSlots; ++s) levelNow[s] = slot[s].level.process(std::clamp(double(p.slot[s].level), 0.0, 1.0), fs);
		for (int k = 0; k < kOs; ++k) {
			double mix = 0.0;
			for (int s = 0; s < kSlots; ++s) {
				const SlotParams& sp = p.slot[s];
				const int g = groupOf(s), c = childOf(s) + 1;
				double v = 0.0;
				if (sp.engine == Engine::Divide) v = gw[g][c][k];
				else if (sp.dest == Dest::Classic) {
					double l, r;
					renderSlot(s, fsOs, fEg, in, l, r, v);
				}
				rawOs[s][k] = float(v);
				if (sp.dest == Dest::Classic && sp.engine != Engine::Off) mix += levelNow[s] * v;
			}
			classicOs[k] = float(classic.process(mix, p.drive, cutHz, p.resonance, fsOs));
		}
		const double filtered = decClassic.process(classicOs);
		const double amp = std::clamp(aEg + double(in.vca) / 8.0, 0.0, 1.5);
		const double vol = sVolume.process(std::clamp(double(p.volume), 0.0, 1.0), fs);
		const double classicOut = filtered * amp * vol;
		o.classic = float(5.0 * classicOut);
		for (int s = 0; s < kSlots; ++s) {
			const double r = decRaw[s].process(rawOs[s]);
			o.raw[s] = float(5.0 * r);
			rawHost[s] = r;
		}

		// ---- 7. Bass and Stab at the host rate ----
		double bass = 0.0, stL = 0.0, stR = 0.0;
		const double fenv = fenvPeak * stabFenv.process(false, stabFenvDecay);
		for (int s = 0; s < kSlots; ++s) {
			const SlotParams& sp = p.slot[s];
			if (sp.dest == Dest::Classic || sp.engine == Engine::Off) continue;
			SlotState& st = slot[s];
			const int dec = int(std::lround(slotDecay(s) * fs));
			const double envRaw = st.env.process(dec);
			// Modal tones carry their own decay: the contour only scales the strike.
			const double env = (sp.engine == Engine::Modal ? 1.0 : envRaw) * st.accent;
			double l = 0.0, r = 0.0, m = 0.0;
			if (sp.engine == Engine::Divide) {
				m = rawHost[s];
				l = r = m;
			} else {
				renderSlot(s, fs, envRaw, in, l, r, m);
			}
			if (sp.engine != Engine::Divide) o.raw[s] = float(5.0 * m);
			if (sp.dest == Dest::Bass) bass += 0.49 * env * sat(1.34 * levelNow[s] * m);
			else {
				stL += levelNow[s] * env * l;
				stR += levelNow[s] * env * r;
			}
		}
		// The stab filter: resting cutoff opened by the hit's filter gesture.
		if ((ctl & 7) == 1 || stabStruck)
			stabFilter.set(double(p.stabCutoffHz) * std::exp2(double(p.stabEnvOct) * fenv + cutLock), p.stabRes, fs);
		double sL = sat(1.38 * stL), sR = sat(1.38 * stR);
		stabFilter.process(sL, sR);
		sL *= 0.47;
		sR *= 0.47;
		// Send: the gate sampled at the onset, slewed 1.1 ms; before the dry fader.
		send += ((firedGate ? 1.0 : 0.0) - send) * sendCoef();
		DubParams dp;
		dp.seconds = delaySeconds(p.delaySync, p.delaySixteenths, lastQuarter, p.delayFreeMs);
		dp.feedback = p.feedback;
		dp.cross = p.cross;
		dp.hpHz = p.hpHz;
		dp.lpHz = std::max(p.lpHz, p.hpHz);
		const double sendL = send * sL, sendR = send * sR;
		o.sendL = float(5.0 * sendL);
		o.sendR = float(5.0 * sendR);
		double wL, wR;
		delay.process(sendL, sendR, dp, wL, wR);
		if (in.returnLConnected) {
			wL = in.returnL / 5.0;
			wR = in.returnRConnected ? in.returnR / 5.0 : wL;
		}
		const double dry = sDry.process(std::clamp(double(p.dry), 0.0, 1.0), fs) * cutRamp.process(in.cut < 1.f, fs);
		const double ret = sRet.process(std::clamp(double(p.ret), 0.0, 1.0), fs);
		const double mainLevel = sMain.process(std::clamp(double(p.main), 0.0, 1.0), fs);
		o.bass = float(5.0 * bass);
		o.stabL = float(5.0 * dry * sL);
		o.stabR = float(5.0 * dry * sR);
		o.echoL = float(5.0 * ret * wL);
		o.echoR = float(5.0 * ret * wR);
		o.mainL = float(5.0 * mainLevel * sat(bass + classicOut + dry * sL + ret * wL));
		o.mainR = float(5.0 * mainLevel * sat(bass + classicOut + dry * sR + ret * wR));

		// ---- 8. Event jacks, SEQ, poly pitch ----
		const float pv = p.trig10V ? 10.f : 5.f;
		o.clock = pClock.process() && running ? pv : 0.f;
		o.trigger = pTrig.process() ? pv : 0.f;
		o.meet = pMeet.process() ? 10.f : 0.f;
		for (int j = 0; j < kRhythms; ++j) o.divisions[j] = pDiv[j].process() ? 10.f : 0.f;
		for (int i = 0; i < kLanes; ++i) {
			o.seqClk[i] = pSeqClk[i].process() ? pv : 0.f;
			const double s = p.group[i].steps[std::clamp(transport.lanes.pos[i], 0, kMaxSteps - 1)];
			o.seq[i] = float(seqOutVolts(s, p.range, p.seqForce5, p.seqQuantize, p.grid));
		}
		for (int g = 0; g < kGroups; ++g) {
			const int s = polySlot[g];
			const SlotState& st = slot[s];
			const double a = anchorHz(s);
			o.pitchChannels[g] = std::max(1, st.tones);
			for (int i = 0; i < o.pitchChannels[g]; ++i) {
				o.pitch[g][i] = float(voltsFor(a * std::exp2(st.toneSemi[i] / 12.0)));
				const bool on = st.env.c.stage != Contour::Idle && st.sinceStrike >= 1;
				o.gate[g][i] = on ? 10.f : 0.f;
			}
		}
		for (int s = 0; s < kSlots; ++s) {
			o.effectiveCopies[s] = slot[s].copies;
			o.lastShape[s] = slot[s].shapeNow;
		}
		return o;
	}

	int polySlot[kGroups] = {1, 4};
	int aF = 48, dF = 4800, aA = 48, dA = 4800;
	double cutBaseHz = 1000.0;
	int64_t meetIn = -2;
	int stabFenvDecay = 30000;
	double rawHost[kSlots] = {};
	double sendCoefCache = 0.0, sendCoefFs = 0.0;
	double sendCoef() {
		if (sendCoefFs != fs) {
			sendCoefCache = 1.0 - std::exp(-1.0 / (0.0011 * fs));
			sendCoefFs = fs;
		}
		return sendCoefCache;
	}

	// One slot's tones at `rate`: stereo copies and their mono sum. Engines:
	// VA, wavetable (the study bank or a user table), PM, modal, external
	// (mono once, or one EXT channel per chord tone).
	void renderSlot(int s, double rate, double env, const Inputs& in, double& l, double& r, double& m) {
		const SlotParams& sp = p.slot[s];
		SlotState& st = slot[s];
		l = r = m = 0.0;
		if (sp.engine == Engine::Off || sp.engine == Engine::Divide) return;
		const int g = groupOf(s);
		if (sp.engine == Engine::External) {
			const int ch = in.extChannels[g];
			if (ch > 1) {
				// Poly returns: channel i is tone i (pad missing channels with silence).
				for (int i = 0; i < st.tones; ++i) {
					if (i >= ch) break;
					const int c = i * st.copies + st.copies / 2;
					const double x = std::clamp(double(in.extPoly[g][i]) / 5.0, -3.0, 3.0);
					double gl, gr;
					panGains(0.0, gl, gr);
					l += x * gl * st.gM[c];
					r += x * gr * st.gM[c];
					m += x * st.gM[c];
				}
			} else {
				const double x = std::clamp(double(in.ext[g]) / 5.0, -3.0, 3.0);
				l = r = m = x;  // a mono feed sounds once
			}
			return;
		}
		const double a = anchorHz(s);
		const float pos = slotPosition(s);
		const double scan = std::clamp(double(pos) + double(sp.scan) * env, 0.0, 1.0);
		const WaveBank* bank = &studyBank();
		const fdam::WavetableBank* user = tableSeen[s];
		const fdam::WavetableBank* prev = tablePrev[s];
		double tf = 1.0;
		if (sp.engine == Engine::Table && tableFade[s] < 1.0 && rate == fs) {
			tableFade[s] = std::min(1.0, tableFade[s] + 1.0 / (0.005 * fs));
			tf = tableFade[s];
		}
		// PM: the index falls from its value to 7 % of it after a strike.
		double pmR = 1.0, pmI = 0.0, pmB = 0.0;
		if (sp.engine == Engine::Pm) {
			pmR = pmRatio(sp.pmRatio);
			if (rate == fs) st.idxEnv *= idxCoef(s);
			pmI = std::clamp(double(sp.pmIndex), 0.0, 8.0) * (0.07 + 0.93 * st.idxEnv);
			pmB = std::clamp(double(sp.pmFeedback), 0.0, 0.8);
		}
		const double ramp = 1.0 / std::max(1.0, 0.002 * rate), rampDown = 1.0 / std::max(1.0, 0.005 * rate);
		const bool hostRate = rate == fs;
		const int n = st.voices + st.dying;
		bool anyDying = false;
		for (int k = 0; k < n; ++k) {
			if (st.gliding && hostRate && k < st.voices) {
				st.logRatio[k] += st.glideCoef * (st.logTarget[k] - st.logRatio[k]);
				st.ratio[k] = std::exp2(st.logRatio[k]);
			}
			if (hostRate) {
				if (st.startDelay[k] > 0) --st.startDelay[k];
				else if (st.vg[k] < st.vgTarget[k]) st.vg[k] = float(std::min(double(st.vgTarget[k]), st.vg[k] + ramp));
				else if (st.vg[k] > st.vgTarget[k]) st.vg[k] = float(std::max(double(st.vgTarget[k]), st.vg[k] - rampDown));
			}
			if (k >= st.voices && st.vg[k] > 0.f) anyDying = true;
			const double f = a * st.ratio[k];
			const double inc = std::min(f / rate, 0.49);
			// Partials fade between 0.40 and 0.45 of the host rate, mute above.
			const double fade = f < 0.40 * fs ? 1.0 : std::clamp((0.45 - f / fs) / 0.05, 0.0, 1.0);
			const double frame01 = std::clamp(scan + double(st.frame[k]), 0.0, 1.0);
			double y;
			ToneOsc& oc = st.osc[k];
			switch (sp.engine) {
				case Engine::Table:
					if (user) {
						y = userTableSample(*user, oc.phase, oc.dHost, frame01);
						if (tf < 1.0) y = tf * y + (1.0 - tf) * (prev ? userTableSample(*prev, oc.phase, oc.dHost, frame01)
						                                                : bank->sampleAt(oc.phase, oc.L, oc.lw, frame01));
					} else {
						y = bank->sampleAt(oc.phase, oc.L, oc.lw, frame01);
						if (tf < 1.0 && prev) y = tf * y + (1.0 - tf) * userTableSample(*prev, oc.phase, oc.dHost, frame01);
					}
					oc.phase += inc;
					if (oc.phase >= 1.0) oc.phase -= 1.0;
					break;
				case Engine::Pm: {
					const double mod = fastSin(oc.mphase + pmB * oc.prevMod / 6.283185307179586);
					oc.prevMod = mod;
					y = fastSin(oc.phase + pmI * mod / 6.283185307179586);
					oc.phase += inc;
					if (oc.phase >= 1.0) oc.phase -= 1.0;
					oc.mphase += inc * pmR;
					oc.mphase -= std::floor(oc.mphase);
					break;
				}
				case Engine::Modal:
					y = hostRate ? st.modal[k].next() : 0.0;  // modal tones need the host rate
					break;
				default: y = oc.next(sp.engine, inc, frame01, bank); break;
			}
			y *= fade * st.vg[k];
			l += st.gL[k] * y;
			r += st.gR[k] * y;
			m += st.gM[k] * y;
		}
		if (hostRate && st.dying > 0 && !anyDying) st.dying = 0;
		if (hostRate && st.gliding && (ctl & 15) == 0) {
			bool done = true;
			for (int k = 0; k < st.voices; ++k)
				if (std::fabs(st.logTarget[k] - st.logRatio[k]) > 1e-6) done = false;
			if (done) st.gliding = false;
		}
	}
	double idxCoefCache[kSlots] = {};
	float idxCoefDecay[kSlots] = {-1, -1, -1, -1, -1, -1};
	double idxCoef(int s) {
		const double d = std::clamp(double(p.slot[s].pmIndexDecay), 0.001, 4.0);
		if (float(d) != idxCoefDecay[s]) {
			idxCoefDecay[s] = float(d);
			idxCoefCache[s] = std::exp(-1.0 / (fs * d / 6.907755278982137));
		}
		return idxCoefCache[s];
	}
};

}  // namespace submarinicon
