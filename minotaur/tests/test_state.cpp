// MINOTAUR SER gates: the patch state through JSON and back (src/state_json.hpp), headless.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// jansson comes from Rack: link the SDK's import library and run with Rack's folder on PATH.
// Build (MSYS2 MINGW64):
//   g++ -std=c++17 -O2 -Wall -Wextra -Idsp/include -Isrc -I$RACK_SDK/dep/include
//       tests/test_state.cpp -o build/test_state -L$RACK_SDK -lRack     (one line)
//   PATH="/c/Program Files/VCV/Rack2Pro:$PATH" ./build/test_state
#include "state_json.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>

using namespace minotaur;

static int failures = 0, checks = 0;
static void check(bool ok, const char* what) {
	checks++;
	if (!ok) failures++;
	std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
}

static std::string dump(json_t* j) {
	char* s = json_dumps(j, JSON_SORT_KEYS | JSON_COMPACT);
	std::string r = s ? s : "";
	std::free(s);
	return r;
}

static bool sameFm(const FmParams& a, const FmParams& b) {
	bool s = a.algo == b.algo && a.feedback == b.feedback;
	for (int i = 0; i < 4; i++) s &= a.ratio[i] == b.ratio[i] && a.level[i] == b.level[i] && a.decay[i] == b.decay[i];
	return s;
}
static bool sameMenu(const MenuSettings& a, const MenuSettings& b) {
	return a.source[0] == b.source[0] && a.source[1] == b.source[1] && a.character == b.character && a.unitSeed == b.unitSeed &&
	       a.oversample == b.oversample && a.sat == b.sat && a.foldModel == b.foldModel && a.fmTracks == b.fmTracks &&
	       a.modRange == b.modRange && a.fullCvRange == b.fullCvRange && a.filterHp == b.filterHp && a.blendEqualPower == b.blendEqualPower && a.limiter == b.limiter &&
	       a.unipolar == b.unipolar && a.resetRecallsBuffer == b.resetRecallsBuffer && a.glideTime == b.glideTime &&
	       a.vaWave[0] == b.vaWave[0] && a.vaWave[1] == b.vaWave[1] && a.vaPw[0] == b.vaPw[0] && a.vaPw[1] == b.vaPw[1] &&
	       sameFm(a.fm[0], b.fm[0]) && sameFm(a.fm[1], b.fm[1]) && a.modal[0].material == b.modal[0].material &&
	       a.modal[0].modes == b.modal[0].modes && a.modal[0].stretch == b.modal[0].stretch && a.modal[1].decay == b.modal[1].decay &&
	       a.wtPos[1] == b.wtPos[1] && a.wtPath[0] == b.wtPath[0];
}

static bool sameFuture(Sequencer a, Sequencer b, int ticks) {
	for (int i = 0; i < ticks; i++)
		for (int h = 0; h < 2; h++) {
			TickResult x = a.tick(h, 0.8f), y = b.tick(h, 0.8f);
			if (x.play != y.play || x.trigger != y.trigger || x.flipped != y.flipped || x.cvRenewed != y.cvRenewed) return false;
			if (a.outputCv(h, 0.7f) != b.outputCv(h, 0.7f)) return false;
		}
	return true;
}

int main() {
	// A state that has lived a little: mutations, a buffer, chain, offsets, settings.
	Sequencer q(0xC0FFEEull);
	q.setMode(SeqMode::Minotaur16);
	q.setLength(0, 13);
	q.setLength(1, 6);
	q.setRunning(true);
	for (int i = 0; i < 3000; i++) {
		q.tick(0, 0.9f);
		q.tick(1, 0.4f);
	}
	q.writeOffsetInc(0);
	q.writeOffsetInc(0);
	q.s.scale = 12;
	q.s.rootMidi = 63;
	q.bufferSave();
	// M5 state: step extras, a snapshot, FREEZE, the probability streams mid-way.
	for (int i = 0; i < kBankSteps; i += 3) {
		Step st = q.s.banks[0].steps[i];
		st.prob = uint8_t(7 * i);
		st.ratchet = uint8_t(1 + i % kMaxRatchet);
		st.glide = (i % 2) == 0;
		q.setStep(0, i, st);
	}
	q.setLock(0, 3, 16, 12345);
	q.setLock(0, 3, 4, 65535);
	q.setLock(1, 15, 0, 7);
	{
		Step st = q.s.banks[1].steps[5];
		st.cond = Cond3of4;
		q.setStep(1, 5, st);
	}
	q.snapshotSave(2);
	q.snapshotSave(7);
	q.s.pendingSnap = 7;
	q.s.pendingAt = RecallAt::NextBar;
	q.setFrozen(true);
	q.setChain(true);
	q.bitShift(1);
	q.bitShift(0);
	for (int i = 0; i < 777; i++) q.tick(1, 1.f);
	MenuSettings m;
	m.source[0] = SourceKind::External;
	m.character = Character::Worn;
	m.unitSeed = 4242;
	m.oversample = 4;
	m.sat = SatModel::Asymmetric;
	m.foldModel = FoldModel::Sharp;
	m.fmTracks = false;
	m.fullCvRange = m.filterHp = m.blendEqualPower = m.unipolar = m.resetRecallsBuffer = true;
	m.limiter = false;
	m.modRange = ModRange::Wide;
	m.glideTime = 2;
	m.source[1] = SourceKind::Va;
	m.vaWave[0] = VaWave::Triangle;
	m.vaPw[1] = 0.25f;
	m.fm[1].algo = 4;
	m.fm[1].ratio[2] = 9;
	m.fm[1].level[3] = 0.875f;
	m.fm[1].decay[1] = 0.125f;
	m.fm[1].feedback = 0.625f;
	m.modal[0].material = 3;
	m.modal[0].modes = 24;
	m.modal[0].stretch = 0.375f;
	m.wtPos[1] = 0.625f;
	m.wtPath[0] = "C:/tables/x.wav";

	// SER-001: save -> load -> save is identical, and the loaded state has the same future.
	json_t* j1 = patchToJson(q.s, m, nullptr);
	Sequencer r(1);
	MenuSettings m2;
	std::string warn;
	json_t* extra = patchFromJson(j1, r.s, m2, &warn);
	json_t* j2 = patchToJson(r.s, m2, extra);
	check(dump(j1) == dump(j2), "SER-001 save -> load -> save gives the same JSON");
	check(warn.empty() && extra == nullptr, "SER-001 no warnings, no unknown keys");
	check(sameMenu(m, m2), "SER-001 every right-click setting survives");
	check(sameFuture(q, r, 20000), "SER-001 the reloaded state plays the same 20k steps (RNG states saved)");
	{
		Sequencer a = q, b = r;
		a.bufferRecall();
		b.bufferRecall();
		bool same = a.s.scale == b.s.scale && a.s.mode == b.s.mode;
		for (int k = 0; k < 2; k++)
			for (int i = 0; i < kBankSteps; i++)
				same &= a.s.banks[k].steps[i].gate == b.s.banks[k].steps[i].gate && a.s.banks[k].steps[i].cv == b.s.banks[k].steps[i].cv;
		check(same && b.s.buffer.valid, "SER-001 the BUFFER survives and recalls the same sequence");
		bool extras = r.s.frozen && r.s.snaps[2].valid && r.s.snaps[7].valid && !r.s.snaps[0].valid;
		for (int k = 0; k < 2; k++)
			for (int i = 0; i < kBankSteps; i++) {
				const Step &x = q.s.banks[k].steps[i], &y = r.s.banks[k].steps[i];
				extras &= x.prob == y.prob && x.ratchet == y.ratchet && x.glide == y.glide;
				const Step &sx = q.s.snaps[2].banks[k].steps[i], &sy = r.s.snaps[2].banks[k].steps[i];
				extras &= sx.gate == sy.gate && sx.cv == sy.cv && sx.prob == sy.prob && sx.ratchet == sy.ratchet;
			}
		extras &= r.s.probRng[0].state == q.s.probRng[0].state && r.s.probRng[1].inc == q.s.probRng[1].inc;
		for (int k = 0; k < 2; k++)
			for (int i = 0; i < kBankSteps; i++) {
				const Step &x = q.s.banks[k].steps[i], &y = r.s.banks[k].steps[i];
				extras &= x.cond == y.cond;
				for (int l = 0; l < kLocks; l++) extras &= x.lockParam[l] == y.lockParam[l] && (x.lockParam[l] == kNoLock || x.lockVal[l] == y.lockVal[l]);
			}
		extras &= r.s.pendingSnap == 7 && r.s.pendingAt == RecallAt::NextBar && r.s.heads[1].loop == q.s.heads[1].loop && q.s.heads[1].loop > 0;
		check(extras, "SER-001 step probability, ratchets, glide, conditions, locks, snapshots, a pending recall, loop counts, FREEZE and the probability streams survive");
	}
	json_decref(j2);
	if (extra) json_decref(extra);

	// SER-003: forward compatibility and damage.
	{
		json_t* j = patchToJson(q.s, m, nullptr);
		json_object_set_new(j, "futureFeature", json_pack("{s:i}", "lanes", 4));
		Sequencer t(1);
		MenuSettings tm;
		json_t* ex = patchFromJson(j, t.s, tm);
		json_t* back = patchToJson(t.s, tm, ex);
		json_t* ff = json_object_get(back, "futureFeature");
		check(ff && json_integer_value(json_object_get(ff, "lanes")) == 4, "SER-003 unknown keys from a newer version are written back");
		json_decref(back);
		json_decref(ex);
		json_decref(j);
	}
	{
		json_t* j = json_loads("{\"schema\":\"minotaur.patch\",\"version\":1,\"sequencer\":{\"banks\":[{\"gates\":\"1100\"}]}}", 0, nullptr);
		Sequencer t(9);
		SeqState before = t.s;
		MenuSettings tm;
		patchFromJson(j, t.s, tm);
		check(t.s.banks[0].steps[0].gate && t.s.banks[0].steps[1].gate && !t.s.banks[0].steps[2].gate &&
		          t.s.banks[0].length == before.banks[0].length && t.s.mode == before.mode && tm.oversample == 2,
		      "SER-003 an older, sparse patch loads; missing fields keep their defaults");
		json_decref(j);
	}
	{
		json_t* j = json_loads("{\"schema\":\"minotaur.patch\",\"sequencer\":{\"mode\":9,\"scale\":99,\"banks\":[{\"length\":40,"
		                       "\"cv\":[99,-1e9,\"x\",null,1.5]}],\"heads\":[{\"pos\":200}],\"rng\":{\"cvA\":{\"state\":\"1\",\"inc\":\"2\"}}},"
		                       "\"settings\":{\"oversample\":3,\"character\":7,\"sources\":[9,2]}}",
		                       0, nullptr);
		Sequencer t(9);
		SeqState before = t.s;
		MenuSettings tm;
		patchFromJson(j, t.s, tm);
		const Step* st = t.s.banks[0].steps;
		bool ok = st[0].cv == 5.f && st[1].cv == -5.f && st[2].cv == before.banks[0].steps[2].cv && st[4].cv == 1.5f;
		ok &= t.s.mode == before.mode && t.s.scale == before.scale && t.s.banks[0].length == before.banks[0].length;
		ok &= t.s.heads[0].pos == before.heads[0].pos;
		ok &= t.s.cvRng[0].inc == before.cvRng[0].inc; // an even increment is not a valid PCG stream
		ok &= tm.oversample == 2 && tm.character == Character::Clean && tm.source[0] == SourceKind::Internal &&
		      tm.source[1] == SourceKind::External;
		check(ok, "SER-003 damaged values are clamped or ignored, never trusted");
		json_decref(j);
	}
	{
		json_t* j = patchToJson(q.s, m, nullptr);
		json_object_set_new(json_object_get(json_object_get(j, "sequencer"), "rng"), "algorithm", json_string("xoshiro-v9"));
		Sequencer t(5);
		Pcg32 before = t.s.cvRng[0];
		MenuSettings tm;
		std::string w;
		json_t* ex = patchFromJson(j, t.s, tm, &w);
		check(!w.empty() && t.s.cvRng[0].state == before.state && t.s.banks[0].steps[0].cv == q.s.banks[0].steps[0].cv,
		      "SER-003 an unknown RNG algorithm warns and reseeds; the steps still load");
		if (ex) json_decref(ex);
		json_decref(j);
	}
	{
		json_t* j = json_loads("{\"schema\":\"something.else\",\"sequencer\":{\"scale\":3}}", 0, nullptr);
		Sequencer t(5);
		MenuSettings tm;
		std::string w;
		patchFromJson(j, t.s, tm, &w);
		check(!w.empty() && t.s.scale == kScaleMajor, "SER-003 another module's data is refused");
		json_decref(j);
	}
	{ // Patches from before "modRange": their MOD knob was the LFO span, "modWide" extended it.
		MenuSettings a, b, c;
		json_t* o1 = json_loads("{\"modWide\":true}", 0, nullptr);
		json_t* o2 = json_loads("{\"modWide\":false}", 0, nullptr);
		json_t* o3 = json_loads("{}", 0, nullptr);
		menuFromJson(o1, a);
		menuFromJson(o2, b);
		menuFromJson(o3, c);
		check(a.modRange == ModRange::Wide && b.modRange == ModRange::Lfo && c.modRange == ModRange::Audio && !c.fullCvRange,
		      "SER-003 old modWide patches keep their MOD range; new modules default to Audio, CV RANGE ±2 V");
		json_decref(o1);
		json_decref(o2);
		json_decref(o3);
	}
	json_decref(j1);
	std::printf("\n%d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
