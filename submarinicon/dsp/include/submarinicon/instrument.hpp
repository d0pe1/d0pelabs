// SUBMARINICON instrument: one bounded sample function. Two groups (a parent
// and two integer children each), six slots with their own engine, chord,
// articulation and destination (Classic mixer + ladder + VCA, mono Bass, or
// the stereo Stab bus with its send), four rhythms, two lanes, the dub delay
// (DESIGN.md §5-§10). No Rack headers, no allocation after setSampleRate().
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
#include <submarinicon/mixer.hpp>
#include <submarinicon/pitch.hpp>
#include <submarinicon/sources.hpp>
#include <submarinicon/voicing.hpp>

namespace submarinicon {

constexpr int kSlots = 6;      // A0 A1 A2 B0 B1 B2
constexpr int kGroups = 2;
constexpr int kOs = 2;
constexpr int kSlotVoices = kMaxTones * kMaxCopies;  // 56
constexpr int kDefaultCapacity = 96;

inline const char* slotName(int s) {
	static const char* n[kSlots] = {"A0", "A1", "A2", "B0", "B1", "B2"};
	return n[std::clamp(s, 0, kSlots - 1)];
}

enum class Dest : int { Classic = 0, Bass, Stab };
// Where a slot's strike comes from.
enum class StrikeSrc : int { LaneA = 0, LaneB, R1, R2, R3, R4, Trigger, Silent };
constexpr int kStrikeSrcs = 8;

struct SlotParams {
	float level = 0.f;          // 0..1, the reference mixer knob
	Engine engine = Engine::Divide;
	Dest dest = Dest::Classic;
	int shape = Single;         // default chord
	int answerShape = -1;       // -1: none
	int answerRhythm = 2;       // R3
	int lift = 0, invert = 0;
	int copies = 1;             // 1 3 5 7
	float detuneCents = 8.f;    // outer copy deviation
	float width = 0.78f;        // 0..1
	float position = 0.35f;     // wavetable 0..1
	float scan = 0.46f;         // envelope to position, -1..1
	float spread = 0.f;         // rank spread across the table, -1..1
	float transpose = 0.f;      // semitones after division
	float decay = 0.63f;        // seconds, 60 dB (Bass / Stab contour)
	StrikeSrc strike = StrikeSrc::LaneA;
};

struct GroupParams {
	float freq = 0.33f;              // 0..1 -> C4..C8
	float sub[2] = {0.5f, 0.5f};     // denominator knobs
	Wave wave = Wave::Saw;
	bool assignParent = false, assignSub[2] = {false, false};
	float steps[kMaxSteps] = {0.f, 0.f, 0.f, 0.f};  // the lane driving this group, -1..1
};

struct Params {
	SlotParams slot[kSlots];
	GroupParams group[kGroups];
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
	bool trig10V = true;
	bool liveEdit = false;           // chord edits sound at once instead of at the next strike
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
	float ext[kGroups] = {0.f, 0.f};
	float shape[kGroups] = {0.f, 0.f};
	bool shapeConnected[kGroups] = {false, false};
	float strike[kGroups] = {0.f, 0.f};
	bool strikeConnected[kGroups] = {false, false};
	float throwV = 0.f;              // jack + button
	float cut = 0.f;                 // jack + button
	bool clear = false;
	float returnL = 0.f, returnR = 0.f;
	bool returnLConnected = false, returnRConnected = false;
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
};

// One slot's rendered tones.
struct SlotState {
	ToneOsc osc[kSlotVoices];
	double ratio[kSlotVoices] = {};
	float gL[kSlotVoices] = {}, gR[kSlotVoices] = {}, gM[kSlotVoices] = {};
	float frame[kSlotVoices] = {};
	int voices = 0, tones = 0, copies = 1;
	double toneSemi[kMaxTones] = {};
	StrikeContour env;
	double accent = 1.0;
	int shapeNow = 0;
	bool answered = false;
	int sinceStrike = 1 << 30;
	Smooth level;
	// Plan inputs last built from.
	int pShape = -2, pLift = -99, pInvert = -99, pCopies = -1;
	float pDetune = -1.f, pWidth = -1.f, pSpread = -9.f, pTranspose = -999.f, pPosition = -9.f;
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
	ContourPair egs;
	ClassicPath classic;
	StabFilter stabFilter;
	DubDelay delay;
	fdam::Decimator decClassic, decRaw[kSlots];
	Schmitt trigIn, throwIn, strikeIn[kGroups];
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

	Instrument() {
		decClassic.factor = kOs;
		for (auto& d : decRaw) d.factor = kOs;
		setSampleRate(48000.0);
		for (int j = 0; j < kRhythms; ++j) rsel[j].init(p.rhythm[j]);
	}

	void setSampleRate(double sr) {
		fs = sr > 0.0 ? sr : 48000.0;
		transport.setSampleRate(fs);
		transport.clock.fs = fs;
		transport.clock.recompute();
		delay.setSampleRate(fs);  // flushes old delay audio (a rate change)
	}

	// Ordinary load / Initialize: clear live state, keep the configuration.
	void clearLive() {
		for (auto& s : slot) {
			s.env = StrikeContour{};
			s.sinceStrike = 1 << 30;
		}
		egs = ContourPair{};
		classic.clear();
		stabFilter.clear();
		delay.clear();
		armed = firedGate = false;
		send = 0.0;
		transport.lanes.reset();
		transport.clock.reset();
	}

	// ---- control helpers ----
	static int groupOf(int s) { return s / 3; }
	static int childOf(int s) { return s % 3 - 1; }  // -1: the parent
	double anchorHz(int s) const {
		const int g = groupOf(s), k = childOf(s);
		return k < 0 ? pitch[g].parentHz : pitch[g].childHz(k);
	}

	// Copies per slot within the oscillator capacity (§11.2): one centre copy
	// per note first; extra pairs go B1, A1, B2, A2, B0, A0.
	void allocateCopies() {
		int tones[kSlots], want[kSlots];
		int total = 0;
		for (int s = 0; s < kSlots; ++s) {
			const SlotParams& sp = p.slot[s];
			const bool sounding = sp.engine != Engine::Off && sp.engine != Engine::External && sp.engine != Engine::Divide;
			int n = buildVoicing(sp.shape, {sp.lift, sp.invert, 0, false}).count;
			if (sp.answerShape >= 0) n = std::max(n, buildVoicing(sp.answerShape, {sp.lift, sp.invert, 0, false}).count);
			tones[s] = sounding ? n : 0;
			want[s] = sounding ? validCopies(sp.copies) : 1;
			capacityCopies[s] = 1;
			total += tones[s];
		}
		const int order[kSlots] = {4, 1, 5, 2, 3, 0};
		const int cap = std::max(p.capacity, 1);
		bool grew = true;
		while (grew) {
			grew = false;
			for (int i : order) {
				const int s = i;
				if (capacityCopies[s] + 2 > want[s]) continue;
				if (total + 2 * tones[s] > cap) continue;
				capacityCopies[s] += 2;
				total += 2 * tones[s];
				grew = true;
			}
		}
	}

	// Rebuild a slot's tone plan (pitch ratios, pans, gains, frames). The
	// voicing (shape, lift, invert, transpose) is the one chosen at the last
	// strike; copies, detune, width and spread follow the panel at once.
	void plan(int s, int shapeIndex, int liftN, int invertN, float transpose) {
		SlotState& st = slot[s];
		const SlotParams& sp = p.slot[s];
		Voicing v = buildVoicing(shapeIndex, {liftN, invertN, 0, false});
		const int U = std::clamp(capacityCopies[s], 1, kMaxCopies);
		st.tones = v.count;
		st.copies = U;
		st.voices = v.count * U;
		st.shapeNow = shapeIndex;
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
			st.toneSemi[i] = v.semi[i] + transpose;
			const double rank = v.count == 1 ? 0.0 : 2.0 * i / (v.count - 1) - 1.0;
			for (int j = 0; j < U; ++j) {
				const int n = i * U + j;
				const double x = copyPosition(j, U);
				st.ratio[n] = std::exp2((v.semi[i] + transpose) / 12.0 + x * sp.detuneCents / 1200.0);
				const double w = (1.0 - 0.24 * std::fabs(x)) * (0.9 + 0.1 * (1.0 - double(i) / v.count)) * norm;
				double l, r;
				panGains(coherent ? 0.0 : x * sp.width, l, r);
				st.gL[n] = float(w * l);
				st.gR[n] = float(w * r);
				st.gM[n] = float(w);
				st.frame[n] = float(rank * sp.spread * 0.5);
			}
		}
		st.pShape = shapeIndex;
		st.pLift = liftN;
		st.pInvert = invertN;
		st.pCopies = U;
		st.pDetune = sp.detuneCents;
		st.pWidth = sp.width;
		st.pSpread = sp.spread;
		st.pTranspose = transpose;
		refreshLevels(s);
	}
	// The wavetable mip level per copy, from its frequency at the host rate.
	void refreshLevels(int s) {
		SlotState& st = slot[s];
		const double a = anchorHz(s);
		for (int n = 0; n < st.voices; ++n) st.osc[n].setLevel(a * st.ratio[n] / fs);
	}

	void strikeSlot(int s, unsigned mask, bool accent) {
		SlotState& st = slot[s];
		const SlotParams& sp = p.slot[s];
		const int g = groupOf(s);
		const int shape = resolveShape(sp.shape, sp.answerShape, sp.answerRhythm, mask, inShapeConnected[g], inShape[g]);
		st.answered = shape != sp.shape;
		if (shape != st.pShape || sp.lift != st.pLift || sp.invert != st.pInvert || sp.transpose != st.pTranspose)
			plan(s, shape, sp.lift, sp.invert, sp.transpose);
		st.accent = accent ? 1.0 : 0.8;
		st.env.strike(int(std::ceil(0.002 * fs)));
		st.sinceStrike = 0;
	}

	// Cached for strikeSlot().
	bool inShapeConnected[kGroups] = {false, false};
	float inShape[kGroups] = {0.f, 0.f};

	Outputs process(const Inputs& in) {
		Outputs o;
		const bool ctlTick = (ctl++ & 15) == 0;

		// ---- 1. Snapshot, clock source, transport ----
		MasterClock& clk = transport.clock;
		clk.setSource(in.clockConnected ? ClockSource::External : ClockSource::Internal);
		clk.setBpm(p.bpm);
		clk.ppqn = std::clamp(p.ppqn, 1, 96);
		clk.convert = p.convert;
		for (int g = 0; g < kGroups; ++g) {
			inShapeConnected[g] = in.shapeConnected[g];
			inShape[g] = in.shape[g];
		}
		// Rhythm divisors: knob + 0.1 CV, latched at the tick; PAIR follows the
		// children's committed denominators.
		for (int j = 0; j < kRhythms; ++j) {
			const int d = rsel[j].update(p.rhythm[j] + 0.1f * in.rhythmCv[j]);
			pattern.div[j] = p.pair ? committedDen[j] : d;
			pattern.phase[j] = p.rhythmPhase[j];
		}
		for (int i = 0; i < kLanes; ++i) {
			pattern.routes[i] = p.routes[i] & 15u;
			pattern.logic[i] = p.logic[i];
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
		const TransportOut to = transport.process(ti, pattern);
		if (to.resetEdge) {
			for (int g = 0; g < kGroups; ++g) {
				pitch[g].qStep.clear();
			}
		}
		const bool running = transport.running;
		o.running = running;
		o.waiting = clk.source == ClockSource::External && clk.waiting;
		const double q = clk.quarterSeconds();
		if (q > 0.0) lastQuarter = q;

		// ---- 2. Pitch for both groups (steps continuous, latched at entry) ----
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
			pi.transposeOct = p.transposeSemis / 12.0;
			pi.grid = p.grid;
			pitch[g].process(pi);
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

		// ---- 3. Plans: rebuild on edits (copies, detune, width, chord ops) ----
		if (ctlTick) {
			allocateCopies();
			for (int s = 0; s < kSlots; ++s) {
				const SlotParams& sp = p.slot[s];
				SlotState& st = slot[s];
				if (st.pShape < 0 || p.liveEdit) {
					// Before the first strike, or Live edit: the panel's voicing now.
					const int shape = st.answered && sp.answerShape >= 0 ? sp.answerShape : sp.shape;
					if (shape != st.pShape || sp.lift != st.pLift || sp.invert != st.pInvert || sp.transpose != st.pTranspose ||
					    capacityCopies[s] != st.pCopies || sp.detuneCents != st.pDetune || sp.width != st.pWidth ||
					    sp.spread != st.pSpread)
						plan(s, shape, sp.lift, sp.invert, sp.transpose);
				} else if (capacityCopies[s] != st.pCopies || sp.detuneCents != st.pDetune || sp.width != st.pWidth ||
				           sp.spread != st.pSpread) {
					plan(s, st.pShape, st.pLift, st.pInvert, st.pTranspose);
				}
				refreshLevels(s);
			}
		}

		// ---- 4. Events: lanes, rhythms, strikes, contour requests ----
		bool seqRequest = false;
		const bool manual = [&] {
			const bool b = in.triggerButton && !trigButtonLast;
			trigButtonLast = in.triggerButton;
			return trigIn.process(in.trigger) || b;
		}();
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
			seqRequest = e.due[0] || e.due[1];
			pClock.fire(fs);
			if (e.meet) pMeet.fire(fs);
			for (int j = 0; j < kRhythms; ++j)
				if ((mask >> j) & 1u) pDiv[j].fire(fs);
			for (int i = 0; i < kLanes; ++i)
				if (e.moved[i]) pSeqClk[i].fire(fs);
		}
		o.pos[0] = transport.lanes.pos[0];
		o.pos[1] = transport.lanes.pos[1];
		// The MEET forecast is for the display: refreshed with the control rate.
		if ((ctl & 1023) == 1) meetIn = p.meetMask ? nextMeet(pattern, p.meetMask, transport.lanes.t > 0 ? transport.lanes.t - 1 : 0, 256) : -2;
		o.meetIn = meetIn;

		// Classic contours: sequencer events (EG ON) and manual triggers.
		if (ctlTick) {
			aF = int(std::lround(attackSeconds(p.vcfAttack) * fs));
			dF = int(std::lround(decaySeconds(p.vcfDecay) * fs));
			aA = int(std::lround(attackSeconds(p.vcaAttack) * fs));
			dA = int(std::lround(decaySeconds(p.vcaDecay) * fs));
			cutBaseHz = cutoffKnobHz(p.cutoff);
		}
		const auto eo = egs.process(p.egMode, seqRequest, manual, in.triggerButton, aF, dF, aA, dA);
		const bool trigBus = (p.egMode == EgMode::On && seqRequest) || (p.egMode != EgMode::Held && manual);
		if (trigBus) pTrig.fire(fs);

		// Slot strikes.
		bool stabStruck = false, stabAccent = false;
		double stabDecay = 0.63;
		for (int s = 0; s < kSlots; ++s) {
			const SlotParams& sp = p.slot[s];
			SlotState& st = slot[s];
			if (st.sinceStrike < (1 << 30)) ++st.sinceStrike;
			if (sp.dest == Dest::Classic || sp.engine == Engine::Off) continue;
			const int g = groupOf(s);
			bool hit = false;
			if (in.strikeConnected[g]) {
				hit = strikeJack[g];  // a STRIKE cable replaces the group's articulation source
			} else if (sp.strike == StrikeSrc::Trigger) {
				hit = trigBus;
			} else if (to.tick) {
				const TickEvent& e = to.ev;
				switch (sp.strike) {
					case StrikeSrc::LaneA: hit = e.due[0]; break;
					case StrikeSrc::LaneB: hit = e.due[1]; break;
					case StrikeSrc::R1: case StrikeSrc::R2: case StrikeSrc::R3: case StrikeSrc::R4:
						hit = (mask >> (int(sp.strike) - int(StrikeSrc::R1))) & 1u;
						break;
					default: hit = false; break;
				}
			}
			if (!hit) continue;
			strikeSlot(s, mask, accentNow);
			if (sp.dest == Dest::Stab) {
				stabStruck = true;
				stabAccent = stabAccent || accentNow;
				stabDecay = sp.decay;
			}
		}
		if (stabStruck) {
			// Send eligibility is sampled at the onset: a held THROW, an armed
			// tap (consumed), or the AUTO rhythm in this tick's mask.
			const bool autoSend = p.autoRhythm >= 0 && ((mask >> p.autoRhythm) & 1u);
			firedGate = holdSend || armed || autoSend;
			armed = false;
			fenvPeak = stabAccent ? 1.0 : 0.71;
			stabFenv.stage = Contour::Idle;
			stabFenv.trigger(1);
			stabFenvDecay = int(std::lround(0.82 * std::clamp(stabDecay, 0.02, 10.0) * fs));
		}
		if (!running) armed = false;  // Stop clears a pending throw
		o.armed = armed;
		o.sending = firedGate;

		// ---- 5. Group oscillators and the Classic path at 2x ----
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
		const double cutHz = cutBaseHz *
		                     std::exp2(std::clamp(double(in.cutoff), -5.0, 5.0) + 5.0 * std::clamp(double(p.vcfDepth), -1.0, 1.0) * fEg);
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
				else if (sp.dest == Dest::Classic) v = renderMono(s, fsOs, fEg, in);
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

		// ---- 6. Bass and Stab at the host rate ----
		double bass = 0.0, stL = 0.0, stR = 0.0;
		const double fenv = fenvPeak * stabFenv.process(false, stabFenvDecay);
		for (int s = 0; s < kSlots; ++s) {
			const SlotParams& sp = p.slot[s];
			if (sp.dest == Dest::Classic || sp.engine == Engine::Off) continue;
			SlotState& st = slot[s];
			const int dec = int(std::lround(std::clamp(double(sp.decay), 0.02, 10.0) * fs));
			const double env = st.env.process(dec) * st.accent;
			double l = 0.0, r = 0.0, m = 0.0;
			if (sp.engine == Engine::Divide) {
				m = rawHost[s];
				l = r = m;
			} else if (sp.engine == Engine::External) {
				const double x = std::clamp(double(in.ext[groupOf(s)]) / 5.0, -3.0, 3.0);
				l = r = m = x;
			} else {
				renderStereo(s, fs, env, l, r, m);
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
			stabFilter.set(double(p.stabCutoffHz) * std::exp2(double(p.stabEnvOct) * fenv), p.stabRes, fs);
		double sL = sat(1.38 * stL), sR = sat(1.38 * stR);
		stabFilter.process(sL, sR);
		sL *= 0.47;
		sR *= 0.47;
		// Send: the gate sampled at the onset, slewed 1.1 ms; before the dry fader.
		send += ((firedGate ? 1.0 : 0.0) - send) * (1.0 - std::exp(-1.0 / (0.0011 * fs)));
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

		// ---- 7. Event jacks, SEQ, poly pitch ----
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

	// A Classic slot with its own engine: the mono sum of its tones at `rate`.
	double renderMono(int s, double rate, double env, const Inputs& in) {
		const SlotParams& sp = p.slot[s];
		if (sp.engine == Engine::External) return std::clamp(double(in.ext[groupOf(s)]) / 5.0, -3.0, 3.0);
		if (sp.engine == Engine::Off) return 0.0;
		SlotState& st = slot[s];
		const double a = anchorHz(s);
		const double scan = std::clamp(double(sp.position) + double(sp.scan) * env, 0.0, 1.0);
		double m = 0.0;
		for (int n = 0; n < st.voices; ++n) {
			const double f = a * st.ratio[n];
			const bool audible = f < 0.45 * fs;
			const double inc = std::min(f / rate, 0.49);
			const double y = st.osc[n].next(sp.engine, inc, std::clamp(scan + double(st.frame[n]), 0.0, 1.0), &studyBank());
			if (audible) m += st.gM[n] * y;
		}
		return m;
	}
	// A Bass / Stab slot: stereo copies and the mono sum at the host rate.
	void renderStereo(int s, double rate, double env, double& l, double& r, double& m) {
		const SlotParams& sp = p.slot[s];
		SlotState& st = slot[s];
		const double a = anchorHz(s);
		const double scan = std::clamp(double(sp.position) + double(sp.scan) * env, 0.0, 1.0);
		l = r = m = 0.0;
		const WaveBank* bank = &studyBank();
		for (int n = 0; n < st.voices; ++n) {
			const double f = a * st.ratio[n];
			const double inc = std::min(f / rate, 0.49);
			// Partials fade between 0.40 and 0.45 of the host rate, mute above.
			const double fade = f < 0.40 * fs ? 1.0 : std::clamp((0.45 - f / fs) / 0.05, 0.0, 1.0);
			const double y = fade * st.osc[n].next(sp.engine, inc, std::clamp(scan + double(st.frame[n]), 0.0, 1.0), bank);
			l += st.gL[n] * y;
			r += st.gR[n] * y;
			m += st.gM[n] * y;
		}
	}
};

}  // namespace submarinicon
