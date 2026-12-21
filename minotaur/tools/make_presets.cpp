// Generate MINOTAUR's factory presets (../presets/MINOTAUR/*.vcvm at the plugin root). Each preset is code here:
// knob values, right-click settings and a composed sequence, written with the module's own
// JSON writer (src/state_json.hpp) so the format can't drift. Audition with render_preset.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Build (MSYS2 MINGW64, jansson from Rack):
//   g++ -std=c++17 -O2 -Idsp/include -Isrc -Itools -I$RACK_SDK/dep/include
//       tools/make_presets.cpp -o build/make_presets -L$RACK_SDK -lRack     (one line)
// Use (from minotaur/): PATH="/c/Program Files/VCV/Rack2Pro:$PATH" ./build/make_presets ../presets/MINOTAUR
#include "param_map.hpp"

#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

using namespace minotaur;

namespace {

struct Preset {
	std::string file;
	std::vector<std::pair<int, float>> knobs; // pid, value; the rest keep their defaults
	std::function<void(MenuSettings&)> menu;
	std::function<void(Sequencer&)> seq;
};

// A note `semis` semitones from the root, as the stored voltage that CV RANGE knob `range`
// turns into it (stored x range x 0.4 = volts at 1 V/oct).
float note(float semis, float range) {
	const float v = semis / 12.f / (0.4f * range);
	return v < -5.f ? -5.f : (v > 5.f ? 5.f : v);
}

void step(Sequencer& q, int bank, int i, bool gate, float cv, uint8_t prob = 100, uint8_t ratchet = 1, bool glide = false,
          uint8_t cond = CondAlways) {
	Step s;
	s.gate = gate;
	s.cv = cv;
	s.prob = prob;
	s.ratchet = ratchet;
	s.glide = glide;
	s.cond = cond;
	q.setStep(bank, i, s);
}
uint16_t lv(float x) { return uint16_t(std::lround((x < 0.f ? 0.f : (x > 1.f ? 1.f : x)) * 65535.f)); } // 0..1 of the range

// A melodic line: semitones (or a rest marker) per step.
constexpr float R = 1000.f; // rest
void line(Sequencer& q, int bank, const std::vector<float>& semis, float range) {
	for (size_t i = 0; i < semis.size() && i < size_t(kBankSteps); i++)
		step(q, bank, int(i), semis[i] != R, semis[i] != R ? note(semis[i], range) : 0.f);
	q.setLength(bank, int(semis.size()));
}

std::vector<Preset> presets() {
	std::vector<Preset> v;

	v.push_back({"01 Bass line",
	             {{pid::VCO_FREQ, 0.375f}, {pid::VCO_SEQ, 1.f}, {pid::RANGE1, 0.625f}, {pid::RANGE2, 0.5f}, {pid::CORRUPT1, 0.1f},
	              {pid::CORRUPT2, 0.3f}, {pid::FOLD, 0.12f}, {pid::CUTOFF, 0.48f}, {pid::CUTOFF_EG, 0.5f}, {pid::CUTOFF_SEQ, 0.25f},
	              {pid::RES, 0.25f}, {pid::EG1_DECAY, 0.36f}, {pid::EG2_DECAY, 0.42f}, {pid::BLEND, 0.6f}, {pid::EG_MIX, 0.3f},
	              {pid::SCALE, 13.f}, {pid::LENGTH1, 16.f}, {pid::LENGTH2, 5.f}, {pid::RUN, 1.f}},
	             [](MenuSettings& m) { m.character = Character::Analog; },
	             [](Sequencer& q) {
		             line(q, 0, {0, R, 12, 0, 7, R, 10, 12, 0, R, 3, 0, 7, 5, R, -2}, 0.625f);
		             q.s.banks[0].steps[3].prob = 60;
		             q.s.banks[0].steps[7].glide = true;
		             q.s.banks[0].steps[13].glide = true;
		             q.s.banks[0].steps[11].ratchet = 2;
		             line(q, 1, {5, R, -3, R, 2}, 0.5f);
	             }});

	v.push_back({"02 Folded lead",
	             {{pid::VCO_FREQ, 0.56f}, {pid::VCO_SEQ, 1.f}, {pid::RANGE1, 0.8f}, {pid::CORRUPT1, 0.2f}, {pid::FOLD, 0.45f},
	              {pid::FOLD_EG, 0.45f}, {pid::BIAS, 0.08f}, {pid::ORDER, 0.f}, {pid::CUTOFF, 0.72f}, {pid::CUTOFF_EG, 0.2f},
	              {pid::RES, 0.35f}, {pid::BLEND, 0.35f}, {pid::EG1_DECAY, 0.42f}, {pid::EG2_DECAY, 0.5f}, {pid::EG_MIX, 0.f},
	              {pid::SCALE, 12.f}, {pid::LENGTH1, 8.f}, {pid::LENGTH2, 1.f}, {pid::VOLUME, 0.5f}, {pid::RUN, 1.f}},
	             [](MenuSettings& m) { m.character = Character::Analog; },
	             [](Sequencer& q) {
		             line(q, 0, {0, 3, 7, 10, 12, 10, 7, R}, 0.8f);
		             q.s.banks[0].steps[2].glide = true;
		             q.s.banks[0].steps[4].glide = true;
		             q.s.banks[0].steps[5].ratchet = 3;
		             line(q, 1, {R}, 0.5f);
	             }});

	v.push_back({"03 FM bells",
	             {{pid::VCO_FREQ, 0.62f}, {pid::VCO_SEQ, 1.f}, {pid::MOD_FREQ, 0.62f + std::log2(3.5f) / 8.f}, {pid::MOD_SEQ, 1.f},
	              {pid::FM, 0.3f}, {pid::RING_LVL, 0.2f}, {pid::RANGE1, 0.7f}, {pid::RANGE2, 0.7f}, {pid::CORRUPT1, 0.25f},
	              {pid::CUTOFF, 0.9f}, {pid::RES, 0.1f}, {pid::BLEND, 0.8f}, {pid::EG1_DECAY, 0.5f}, {pid::EG2_DECAY, 0.58f},
	              {pid::EG_MIX, 0.f}, {pid::SCALE, 3.f}, {pid::LENGTH1, 11.f}, {pid::LENGTH2, 11.f}, {pid::VOLUME, 0.5f}, {pid::RUN, 1.f}},
	             [](MenuSettings&) {},
	             [](Sequencer& q) {
		             line(q, 0, {0, 7, 12, R, 4, 9, R, 16, 12, R, 7}, 0.7f);
		             for (int i = 0; i < 11; i++) q.s.banks[0].steps[i].prob = uint8_t(i % 3 == 0 ? 100 : 75);
		             line(q, 1, {0, 7, 12, R, 4, 9, R, 16, 12, R, 7}, 0.7f); // MOD follows the melody: the FM ratio holds
	             }});

	v.push_back({"04 Noise kit",
	             {{pid::VCO_FREQ, 0.34f}, {pid::VCO_EG, 0.35f}, {pid::VCO_LVL, 0.7f}, {pid::NOISE_LVL, 0.15f}, {pid::NOISE_TONE, 0.7f},
	              {pid::FOLD, 0.2f}, {pid::CUTOFF, 0.62f}, {pid::CUTOFF_EG, 0.4f}, {pid::RES, 0.2f}, {pid::EG1_DECAY, 0.15f},
	              {pid::EG2_DECAY, 0.25f}, {pid::EG_MIX, 0.f}, {pid::LENGTH1, 16.f}, {pid::LENGTH2, 1.f}, {pid::VOLUME, 0.95f}, {pid::RUN, 1.f}},
	             [](MenuSettings& m) { m.character = Character::Analog; },
	             [](Sequencer& q) {
		             const bool kick[16] = {1, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0};
		             const bool snare[16] = {0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0};
		             const bool hat[16] = {0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 1};
		             for (int i = 0; i < 16; i++) {
			             step(q, 0, i, kick[i] || snare[i] || hat[i], 0.f);
			             if (snare[i]) {
				             q.setLock(0, i, pid::VCO_LVL, lv(0.25f));
				             q.setLock(0, i, pid::NOISE_LVL, lv(0.85f));
				             q.setLock(0, i, pid::EG2_DECAY, lv(0.32f));
			             }
			             if (hat[i]) {
				             q.setLock(0, i, pid::VCO_LVL, lv(0.f));
				             q.setLock(0, i, pid::NOISE_LVL, lv(0.7f));
				             q.setLock(0, i, pid::NOISE_TONE, lv(0.95f));
				             q.setLock(0, i, pid::EG2_DECAY, lv(0.12f));
				             q.setLock(0, i, pid::CUTOFF, lv(0.95f));
			             }
		             }
		             q.s.banks[0].steps[6].ratchet = 2;
		             q.s.banks[0].steps[15].ratchet = 3;
		             q.s.banks[0].steps[15].cond = Cond2of2;
		             q.s.banks[0].steps[14].prob = 70;
		             line(q, 1, {R}, 0.5f);
	             }});

	v.push_back({"05 Labyrinth classic",
	             {{pid::VCO_FREQ, 0.5f}, {pid::VCO_SEQ, 1.f}, {pid::MOD_FREQ, 0.4f}, {pid::FM, 0.12f}, {pid::RANGE1, 0.35f},
	              {pid::RANGE2, 0.3f}, {pid::CORRUPT1, 0.35f}, {pid::CORRUPT2, 0.3f}, {pid::FOLD, 0.3f}, {pid::FOLD_SEQ, 0.2f},
	              {pid::CUTOFF, 0.55f}, {pid::CUTOFF_SEQ, 0.3f}, {pid::RES, 0.45f}, {pid::EG1_DECAY, 0.35f}, {pid::EG2_DECAY, 0.45f},
	              {pid::SCALE, 2.f}, {pid::LENGTH1, 8.f}, {pid::LENGTH2, 6.f}, {pid::RUN, 1.f}},
	             [](MenuSettings& m) {
		             m.character = Character::Analog;
		             m.modRange = ModRange::Lfo;
		             m.fullCvRange = true;
	             },
	             [](Sequencer& q) {
		             q.setMode(SeqMode::Reference8);
		             q.randomizePattern(0x4c4142ull /* "LAB" */, 0.6f);
	             }});

	v.push_back({"06 Slow drift",
	             {{pid::TEMPO, 0.3f}, {pid::VCO_FREQ, 0.5f}, {pid::VCO_SEQ, 1.f}, {pid::MOD_FREQ, 0.48f}, {pid::MOD_LVL, 0.15f},
	              {pid::FM, 0.08f}, {pid::RANGE1, 0.5f}, {pid::RANGE2, 0.5f}, {pid::CORRUPT1, 0.3f}, {pid::FOLD, 0.25f},
	              {pid::FOLD_EG, 0.25f}, {pid::ORDER, 2.f}, {pid::CUTOFF, 0.45f}, {pid::CUTOFF_EG, 0.3f}, {pid::CUTOFF_SEQ, 0.3f},
	              {pid::RES, 0.5f}, {pid::EG1_DECAY, 0.72f}, {pid::EG2_DECAY, 0.8f}, {pid::EG_MIX, 0.2f}, {pid::SCALE, 13.f},
	              {pid::LENGTH1, 6.f}, {pid::LENGTH2, 9.f}, {pid::RUN, 1.f}},
	             [](MenuSettings& m) {
		             m.character = Character::Worn;
		             m.glideTime = 2;
	             },
	             [](Sequencer& q) {
		             line(q, 0, {0, 7, 3, 10, 5, 14}, 0.5f);
		             for (int i = 0; i < 6; i++) {
			             q.s.banks[0].steps[i].glide = true;
			             q.s.banks[0].steps[i].prob = 85;
		             }
		             line(q, 1, {0, 4, R, 9, 2, R, 7, 5, R}, 0.5f);
	             }});

	v.push_back({"07 Locked groove",
	             {{pid::VCO_FREQ, 0.45f}, {pid::VCO_SEQ, 1.f}, {pid::RANGE1, 0.6f}, {pid::CORRUPT1, 0.05f}, {pid::FOLD, 0.2f},
	              {pid::CUTOFF, 0.5f}, {pid::CUTOFF_EG, 0.35f}, {pid::RES, 0.3f}, {pid::EG1_DECAY, 0.3f}, {pid::EG2_DECAY, 0.38f},
	              {pid::EG_MIX, 0.f}, {pid::SCALE, 8.f}, {pid::LENGTH1, 16.f}, {pid::LENGTH2, 1.f}, {pid::RUN, 1.f}},
	             [](MenuSettings& m) { m.character = Character::Analog; },
	             [](Sequencer& q) {
		             line(q, 0, {0, 0, 12, 0, 3, R, 7, 8, 0, 12, R, 3, 0, 7, 0, 15}, 0.6f);
		             const float cut[16] = {.3f, .45f, .8f, .35f, .6f, 0, .5f, .7f, .3f, .85f, 0, .55f, .4f, .65f, .35f, .9f};
		             for (int i = 0; i < 16; i++)
			             if (q.s.banks[0].steps[i].gate) q.setLock(0, i, pid::CUTOFF, lv(cut[i]));
		             q.setLock(0, 2, pid::FOLD, lv(0.6f));
		             q.setLock(0, 9, pid::FOLD, lv(0.55f));
		             q.setLock(0, 15, pid::EG2_DECAY, lv(0.6f));
		             q.s.banks[0].steps[6].cond = Cond1of2;
		             q.s.banks[0].steps[7].cond = Cond2of2;
		             q.s.banks[0].steps[11].ratchet = 3;
		             line(q, 1, {R}, 0.5f);
	             }});

	v.push_back({"08 Ring chaos",
	             {{pid::VCO_FREQ, 0.5f}, {pid::VCO_SEQ, 1.f}, {pid::MOD_FREQ, 0.58f}, {pid::MOD_SEQ, 1.f}, {pid::VCO_LVL, 0.3f},
	              {pid::MOD_LVL, 0.2f}, {pid::RING_LVL, 0.55f}, {pid::RANGE1, 0.6f}, {pid::RANGE2, 0.6f}, {pid::CORRUPT1, 0.62f},
	              {pid::CORRUPT2, 0.55f}, {pid::FOLD, 0.3f}, {pid::CUTOFF, 0.7f}, {pid::RES, 0.3f}, {pid::EG1_DECAY, 0.3f},
	              {pid::EG2_DECAY, 0.35f}, {pid::SCALE, 7.f}, {pid::LENGTH1, 16.f}, {pid::LENGTH2, 16.f}, {pid::CHAIN, 1.f}, {pid::VOLUME, 1.f},
	              {pid::RUN, 1.f}},
	             [](MenuSettings& m) { m.character = Character::Worn; },
	             [](Sequencer& q) {
		             q.randomizePattern(0x52494e47ull /* "RING" */, 0.55f);
		             q.setLength(0, 16);
		             q.setLength(1, 16);
		             q.setChain(true);
	             }});
	return v;
}

} // namespace

int main(int argc, char** argv) {
	if (argc < 2) {
		std::fprintf(stderr, "usage: make_presets <dir>\n");
		return 2;
	}
	int n = 0;
	for (const Preset& p : presets()) {
		float k[pid::COUNT];
		for (int i = 0; i < pid::COUNT; i++) k[i] = paramDefault(i);
		for (auto& kv : p.knobs) k[kv.first] = kv.second;
		MenuSettings m;
		p.menu(m);
		knobsFromMenu(m, k); // the engine parameters mirror the settings (2.1)
		Sequencer q(1);
		q.setMode(SeqMode::Minotaur16);
		p.seq(q);

		json_t* root = json_object();
		json_object_set_new(root, "plugin", json_string("d0pelabs")); // the d0pe.labs plugin
		json_object_set_new(root, "model", json_string("MINOTAUR"));
		json_object_set_new(root, "version", json_string("2.1.0")); // the plugin version whose parameters it carries
		json_t* params = json_array();
		for (int i = 0; i < pid::COUNT; i++) {
			json_t* e = json_object();
			json_object_set_new(e, "value", json_real(k[i]));
			json_object_set_new(e, "id", json_integer(i));
			json_array_append_new(params, e);
		}
		json_object_set_new(root, "params", params);
		// The sequence and settings, without the RNG: each loaded copy keeps its own future.
		json_t* data = patchToJson(q.s, m, nullptr);
		json_object_del(json_object_get(data, "sequencer"), "rng");
		json_object_del(json_object_get(data, "sequencer"), "ticks");
		json_object_del(json_object_get(data, "sequencer"), "running");
		json_object_set_new(root, "data", data);

		const std::string path = std::string(argv[1]) + "/" + p.file + ".vcvm";
		if (json_dump_file(root, path.c_str(), JSON_INDENT(1) | JSON_REAL_PRECISION(6)) != 0) {
			std::fprintf(stderr, "cannot write %s\n", path.c_str());
			return 1;
		}
		json_decref(root);
		std::printf("wrote %s\n", path.c_str());
		n++;
	}
	return n ? 0 : 1;
}
