// SUBMARINICON stage 4: the panel map. IDs stay where patches expect them;
// scenes survive the trip through stored parameter values.
// SPDX-License-Identifier: GPL-3.0-or-later
#include <cmath>
#include <cstdio>

#include <submarinicon/panel.hpp>
#include <submarinicon/scenes.hpp>

using namespace submarinicon;
namespace P = submarinicon::panel;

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

static bool near(double a, double b, double t = 1e-4) { return std::fabs(a - b) <= t; }

// Append-only: these values are in saved patches.
static void testIds() {
	CHECK(P::SLOT_BASE == 28, "SLOT_BASE %d", int(P::SLOT_BASE));
	CHECK(P::RATE1 == 124, "RATE1 %d", int(P::RATE1));
	CHECK(P::TEMPO == 140, "TEMPO %d", int(P::TEMPO));
	CHECK(P::CUTOFF == 148, "CUTOFF %d", int(P::CUTOFF));
	CHECK(P::TIME == 161, "TIME %d", int(P::TIME));
	CHECK(P::CLEAR == 172, "CLEAR %d", int(P::CLEAR));
	// 2.4 additions, after everything 2.3-era patches hold.
	CHECK(P::A_STEP5 == 173 && P::B_STEP5 == 185 && P::PAGE_A == 197 && P::PAGE_B == 198 && P::GLIDE == 199, "2.4 steps");
	CHECK(P::SLOT2_BASE == 200 && P::LEARN == 224 && P::SLOT3_BASE == 225 && P::SLOT4_BASE == 267 && P::NUM_PARAMS == 273,
	      "NUM_PARAMS %d", int(P::NUM_PARAMS));
	CHECK(P::stepParam(0, 3) == P::A_STEP4 && P::stepParam(1, 0) == P::B_STEP1 && P::stepParam(1, 4) == 185 &&
	          P::stepParam(1, 15) == 196,
	      "step map");
	CHECK(P::slotParam(4, P::FLD_DECAY) == 28 + 4 * 16 + 15, "slot field");
}

static void roundTrip(const Params& s, const char* name) {
	float v[P::NUM_PARAMS] = {};
	P::fromParams(s, v);
	Params q;  // defaults, with the scene's menu settings as the module keeps them
	for (int j = 0; j < kRhythms; ++j) q.rhythmPhase[j] = s.rhythmPhase[j];
	q.accentRhythm = s.accentRhythm;
	q.meetMask = s.meetMask;
	P::toParams(v, q);
	for (int g = 0; g < kGroups; ++g) {
		const GroupParams &a = s.group[g], &b = q.group[g];
		CHECK(a.freq == b.freq && a.sub[0] == b.sub[0] && a.sub[1] == b.sub[1] && a.wave == b.wave, "%s group %d", name, g);
		CHECK(a.assignParent == b.assignParent && a.assignSub[0] == b.assignSub[0] && a.assignSub[1] == b.assignSub[1], "%s assign %d", name, g);
		for (int i = 0; i < kMaxSteps; ++i) CHECK(a.steps[i] == b.steps[i], "%s step %d.%d", name, g, i);
	}
	for (int s2 = 0; s2 < kSlots; ++s2) {
		const SlotParams &a = s.slot[s2], &b = q.slot[s2];
		CHECK(a.level == b.level && a.engine == b.engine && a.dest == b.dest && a.shape == b.shape && a.answerShape == b.answerShape &&
		          a.answerRhythm == b.answerRhythm && a.strike == b.strike && a.lift == b.lift && a.invert == b.invert &&
		          a.copies == b.copies,
		      "%s slot %d discrete", name, s2);
		CHECK(a.change == b.change && a.leadGlide == b.leadGlide && a.strumMs == b.strumMs && a.strumDir == b.strumDir,
		      "%s slot %d second block", name, s2);
		CHECK(a.pmRatio == b.pmRatio && a.pmIndex == b.pmIndex && a.pmIndexDecay == b.pmIndexDecay && a.pmFeedback == b.pmFeedback &&
		          a.modalMaterial == b.modalMaterial && a.modalStrike == b.modalStrike && a.modalDamping == b.modalDamping,
		      "%s slot %d engines", name, s2);
		CHECK(a.answerInvert == b.answerInvert, "%s slot %d answer inversion", name, s2);
		CHECK(a.detuneCents == b.detuneCents && a.width == b.width && a.spread == b.spread && a.position == b.position &&
		          a.scan == b.scan && a.transpose == b.transpose && near(a.decay, b.decay, 1e-4),
		      "%s slot %d continuous (decay %g %g)", name, s2, a.decay, b.decay);
	}
	for (int j = 0; j < kRhythms; ++j) CHECK(s.rhythm[j] == q.rhythm[j], "%s rate %d", name, j);
	for (int l = 0; l < kLanes; ++l)
		CHECK(s.routes[l] == q.routes[l] && s.logic[l] == q.logic[l] && s.length[l] == q.length[l], "%s lane %d", name, l);
	CHECK(s.bpm == q.bpm && s.range == q.range && s.grid == q.grid && s.fineCents == q.fineCents && s.glideSeconds == q.glideSeconds, "%s time", name);
	CHECK(s.cutoff == q.cutoff && s.resonance == q.resonance && s.drive == q.drive && s.volume == q.volume && s.vcfDepth == q.vcfDepth &&
	          s.egMode == q.egMode,
	      "%s classic", name);
	CHECK(near(s.stabCutoffHz, q.stabCutoffHz, 0.05) && s.stabRes == q.stabRes && s.stabEnvOct == q.stabEnvOct, "%s stab %g %g", name,
	      s.stabCutoffHz, q.stabCutoffHz);
	CHECK(s.delaySixteenths == q.delaySixteenths && s.feedback == q.feedback && s.cross == q.cross && s.hpHz == q.hpHz &&
	          s.lpHz == q.lpHz && s.dry == q.dry && s.ret == q.ret && s.autoRhythm == q.autoRhythm && s.main == q.main,
	      "%s dub", name);
	// Out-of-range stored values are clamped, never indexed raw.
	float w[P::NUM_PARAMS];
	for (int i = 0; i < P::NUM_PARAMS; ++i) w[i] = 1e6f;
	Params z;
	P::toParams(w, z);
	CHECK(int(z.slot[0].engine) < kEngines && z.slot[0].shape < kShapes && z.slot[0].copies == 7 && z.delaySixteenths == 8 &&
	          z.feedback <= 0.88f && int(z.grid) < kGrids,
	      "%s clamped", name);
}

int main() {
	testIds();
	roundTrip(dubScene(5), "dub");
	roundTrip(dubScene(2), "minor 9");
	roundTrip(divideScene(), "divide");
	{
		Params x = dubScene(5);
		for (int i = 0; i < kMaxSteps; ++i) x.group[1].steps[i] = 0.05f * float(i) - 0.4f;
		x.slot[4].change = Change::Lead;
		x.slot[4].leadGlide = 0.12f;
		x.slot[4].strumMs = 14.f;
		x.slot[4].strumDir = StrumDir::OutsideIn;
		x.slot[4].answerInvert = -2;
		x.glideSeconds = 0.3f;
		roundTrip(x, "16 steps");
	}
	std::printf("test_panel: %d/%d checks passed\n", checks - failures, checks);
	return failures ? 1 : 0;
}
