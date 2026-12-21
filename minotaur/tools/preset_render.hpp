// Load a MINOTAUR module preset (.vcvm, Rack's module JSON) into the headless Instrument and
// render it the way the module plays it: knobs through src/param_map.hpp, sequence and
// right-click settings through src/state_json.hpp, panel knobs winning over the stored data
// for length / write offset / scale / root / chain / run, as in Minotaur::process().
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Used by tools/render_preset.cpp and tests/test_presets.cpp. Needs jansson (from Rack).
#pragma once
#include "param_map.hpp"

#include <chrono>
#include <cmath>
#include <functional>
#include <minotaur/instrument.hpp>
#include <string>
#include <vector>

namespace minotaur {

struct PresetRender {
	std::vector<float> main;         // MAIN output, volts
	int triggers[2] = {0, 0};        // played steps per sequencer
	int nonFinite = 0;
	double rms = 0.0, peak = 0.0;
	std::string error;
	// Profiling (tools/profile_dsp.cpp): when blockSize > 0, the wall time of every block of
	// that many samples, in nanoseconds.
	int blockSize = 0;
	std::vector<double> blockNs;
	// Optional edits applied after loading, before rendering (engine, oversampling, ...).
	std::function<void(MenuSettings&, float* knobs)> tweak;
	double stopAfterSeconds = -1.0; // > 0: stop the sequencer then, so the tails decay (denormal check)
};

// `vcvm` is the module JSON (Rack's "Save preset" file). The knobs not in the file keep the
// module defaults given here.
inline bool renderPreset(json_t* vcvm, double seconds, double sampleRate, PresetRender& r, uint64_t seed = 1) {
	float k[pid::COUNT];
	for (int i = 0; i < pid::COUNT; i++) k[i] = paramDefault(i);
	if (!json_is_object(vcvm)) {
		r.error = "not a module preset";
		return false;
	}
	if (json_t* ps = json_object_get(vcvm, "params"); json_is_array(ps))
		for (size_t i = 0; i < json_array_size(ps); i++) {
			json_t* p = json_array_get(ps, i);
			json_t* id = json_object_get(p, "id");
			json_t* v = json_object_get(p, "value");
			if (json_is_integer(id) && json_is_number(v) && json_integer_value(id) >= 0 && json_integer_value(id) < pid::COUNT)
				k[json_integer_value(id)] = float(json_number_value(v));
		}

	Instrument inst(seed, float(sampleRate));
	MenuSettings menu;
	if (json_t* data = json_object_get(vcvm, "data")) {
		std::string warn;
		json_t* extra = patchFromJson(data, inst.engine.seq.s, menu, &warn);
		if (extra) json_decref(extra);
		if (!warn.empty()) {
			r.error = warn;
			return false;
		}
	}
	if (r.tweak) r.tweak(menu, k);
	knobsFromMenu(menu, k); // the stored settings win over the engine parameters, as in the module (2.1)
	Sequencer& q = inst.engine.seq;
	q.setChain(k[pid::CHAIN] > 0.5f);
	for (int h = 0; h < 2; h++) {
		q.setLength(h, int(std::lround(k[pid::LENGTH1 + h])));
		q.s.heads[h].writeOffset = uint8_t(int(std::lround(k[pid::WOFS1 + h])) % q.activeLen(h));
	}
	q.s.scale = uint8_t(std::lround(k[pid::SCALE]));
	q.s.rootMidi = uint8_t(60 + std::lround(k[pid::ROOT]));
	q.setRunning(k[pid::RUN] > 0.5f);
	const float noCv[2] = {0.f, 0.f};
	seqParamsFromKnobs(k, noCv, menu, inst.seqParams);
	voiceParamsFromKnobs(k, menu, inst.voiceParams);

	const long n = long(seconds * sampleRate);
	r.main.resize(size_t(n));
	double sum = 0.0;
	LockTable locks;
	float kl[pid::COUNT];
	auto blockStart = std::chrono::steady_clock::now();
	for (long i = 0; i < n; i++) {
		if (r.blockSize > 0 && i % r.blockSize == 0) {
			const auto now = std::chrono::steady_clock::now();
			if (i > 0) r.blockNs.push_back(double(std::chrono::duration_cast<std::chrono::nanoseconds>(now - blockStart).count()));
			blockStart = now;
		}
		if (r.stopAfterSeconds > 0.0 && i == long(r.stopAfterSeconds * sampleRate)) q.setRunning(false);
		InstrumentIn in;
		InstrumentOut out;
		inst.processSeq(in, out);
		locks.apply(q, out.seq);
		for (int j = 0; j < pid::COUNT; j++) kl[j] = locks.get(j, k[j]);
		voiceParamsFromKnobs(kl, menu, inst.voiceParams);
		inst.processVoice(in, out);
		const float y = out.voice.main;
		for (int h = 0; h < 2; h++) r.triggers[h] += out.seq.tick[h].trigger;
		if (!std::isfinite(y)) {
			r.nonFinite++;
			r.main[size_t(i)] = 0.f;
			continue;
		}
		r.main[size_t(i)] = y;
		sum += double(y) * y;
		r.peak = std::fmax(r.peak, std::fabs(double(y)));
	}
	r.rms = n > 0 ? std::sqrt(sum / double(n)) : 0.0;
	return true;
}

} // namespace minotaur
