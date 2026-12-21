// MINOTAUR factory presets (presets/MINOTAUR/*.vcvm): each one loads without warnings and
// plays: finite, inside the limiter, audible, triggering. Renders with tools/preset_render.hpp,
// the module's own knob mapping and JSON loader.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Build (MSYS2 MINGW64, jansson from Rack):
//   g++ -std=c++17 -O2 -Wall -Wextra -Idsp/include -Isrc -Itools -I$RACK_SDK/dep/include
//       tests/test_presets.cpp -o build/test_presets -L$RACK_SDK -lRack     (one line)
//   PATH="/c/Program Files/VCV/Rack2Pro:$PATH" ./build/test_presets ../presets/MINOTAUR
#include "preset_render.hpp"

#include <cstdio>
#include <cstring>
#include <filesystem>

using namespace minotaur;

static int failures = 0, checks = 0;
static void check(bool ok, const std::string& what) {
	checks++;
	if (!ok) failures++;
	std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
}

// 2.1: the engine settings as parameters (src/param_map.hpp), their macros and locks.
static void engineParamChecks() {
	// Settings -> parameters -> settings is exact.
	MenuSettings a;
	a.source[0] = SourceKind::Fm;
	a.source[1] = SourceKind::Modal;
	a.vaWave[0] = VaWave::Triangle;
	a.vaPw[1] = 0.21f;
	a.fm[0].algo = 3;
	a.fm[0].feedback = 0.37f;
	a.fm[0].ratio[2] = 5;
	a.fm[0].level[1] = 0.66f;
	a.fm[0].decay[3] = 0.12f;
	a.modal[1].material = 3;
	a.modal[1].modes = 24;
	a.modal[1].brightness = 0.8f;
	a.modal[1].stretch = 0.3f;
	a.wtPos[0] = 0.44f;
	a.character = Character::Worn;
	float k[pid::COUNT];
	for (int i = 0; i < pid::COUNT; i++) k[i] = paramDefault(i);
	knobsFromMenu(a, k);
	MenuSettings b;
	menuFromKnobs(k, b);
	bool same = b.character == a.character;
	for (int s = 0; s < 2; s++) {
		same = same && b.source[s] == a.source[s] && b.vaWave[s] == a.vaWave[s] && b.vaPw[s] == a.vaPw[s] && b.wtPos[s] == a.wtPos[s];
		same = same && b.fm[s].algo == a.fm[s].algo && b.fm[s].feedback == a.fm[s].feedback;
		for (int o = 0; o < 4; o++)
			same = same && b.fm[s].ratio[o] == a.fm[s].ratio[o] && b.fm[s].level[o] == a.fm[s].level[o] && b.fm[s].decay[o] == a.fm[s].decay[o];
		const ModalParams &x = a.modal[s], &y = b.modal[s];
		same = same && x.material == y.material && x.modes == y.modes && x.decay == y.decay && x.damping == y.damping &&
		       x.brightness == y.brightness && x.stretch == y.stretch;
	}
	check(same, "engine settings -> parameters -> settings is exact (both slots, every field)");

	// Defaults agree: a fresh module's parameters are a fresh MenuSettings.
	float d[pid::COUNT];
	for (int i = 0; i < pid::COUNT; i++) d[i] = paramDefault(i);
	MenuSettings fresh, fromDefaults;
	menuFromKnobs(d, fromDefaults);
	check(fromDefaults.source[0] == fresh.source[0] && fromDefaults.vaWave[1] == fresh.vaWave[1] &&
	          fromDefaults.fm[0].ratio[2] == fresh.fm[0].ratio[2] && fromDefaults.modal[1].modes == fresh.modal[1].modes &&
	          fromDefaults.character == fresh.character && d[engParam(0, eng::MACRO_A)] == 0.f,
	      "parameter defaults = a fresh MenuSettings, macros at 0");

	// Macros: 0 leaves every setting as stored; otherwise they move the named settings, clamped.
	auto voice = [&](const float* kk) {
		VoiceParams vp;
		voiceParamsFromKnobs(kk, fresh, vp);
		return vp;
	};
	const VoiceParams v0 = voice(k);
	check(v0.fm[0].feedback == a.fm[0].feedback && v0.fm[0].level[1] == a.fm[0].level[1] && v0.modal[1].brightness == a.modal[1].brightness &&
	          v0.wtPos[0] == a.wtPos[0] && v0.source[1] == SourceKind::Modal && v0.character == Character::Worn,
	      "macros at 0: the voice gets the stored settings");
	float km[pid::COUNT];
	std::memcpy(km, k, sizeof k);
	km[engParam(0, eng::MACRO_A)] = 0.25f; // FM: modulator index
	km[engParam(0, eng::MACRO_B)] = 1.f;   // FM: feedback
	km[engParam(1, eng::MACRO_A)] = -0.5f; // modal: brightness
	km[engParam(1, eng::MACRO_B)] = 0.2f;  // modal: decay
	const VoiceParams v1 = voice(km);
	const uint8_t carriers = kFmAlgos[a.fm[0].algo].carriers;
	bool mods = true;
	for (int o = 0; o < 4; o++) {
		const bool carrier = carriers & (1 << o);
		const float want = carrier ? v0.fm[0].level[o] : std::fmin(1.f, v0.fm[0].level[o] + 0.25f);
		mods = mods && std::fabs(v1.fm[0].level[o] - want) < 1e-6f;
	}
	check(mods, "FM macro A raises the modulators' index, carriers keep their level");
	check(v1.fm[0].feedback == 1.f, "FM macro B: feedback, clamped at 100 %");
	check(std::fabs(v1.modal[1].brightness - 0.3f) < 1e-6f && std::fabs(v1.modal[1].decay - (a.modal[1].decay + 0.2f)) < 1e-6f,
	      "modal macros: A brightness, B decay");
	check(v1.fm[1].feedback == v0.fm[1].feedback && v1.modal[0].decay == v0.modal[0].decay, "a macro moves only its own slot's engine");
	float kv[pid::COUNT];
	std::memcpy(kv, k, sizeof k);
	kv[engParam(0, eng::KIND)] = float(int(SourceKind::Va));
	kv[engParam(0, eng::VA_WAVE)] = float(int(VaWave::Sine));
	kv[engParam(0, eng::MACRO_A)] = -1.f;
	kv[engParam(0, eng::MACRO_B)] = 0.7f;
	const VoiceParams v2 = voice(kv);
	check(std::fabs(v2.vaPw[0] - 0.05f) < 1e-6f && v2.vaWave[0] == VaWave::Saw, "VA macros: A pulse width (clamped at 5 %), B steps the wave (sine + 2 = saw)");
	kv[engParam(0, eng::KIND)] = float(int(SourceKind::Wavetable));
	kv[engParam(0, eng::MACRO_A)] = 0.3f;
	const VoiceParams v3 = voice(kv);
	check(std::fabs(v3.wtPos[0] - (a.wtPos[0] + 0.3f)) < 1e-6f, "wavetable macro A: position");
	check(engineMacroName(SourceKind::Internal, 0)[0] == 0 && engineMacroName(SourceKind::Fm, 1) == std::string("Feedback"),
	      "macro names: none for the internal oscillator, Feedback for FM B");

	// Locks: the engine and the macros are lockable, over their full ranges.
	check(isLockable(engParam(1, eng::KIND)) && isLockable(engParam(0, eng::MACRO_B)) && !isLockable(engParam(0, eng::FM_FB)) &&
	          !isLockable(pid::TEMPO),
	      "engine and macros lockable; other engine settings and transport not");
	check(lockToValue(engParam(0, eng::KIND), 65535) == 6.f && lockToValue(engParam(0, eng::MACRO_A), 0) == -1.f,
	      "lock ranges: engine 0..6, macros -1..1");
	check(pid::COUNT < int(kNoLock), "every parameter ID fits a step's lock slot");
}

int main(int argc, char** argv) {
	const std::string dir = argc > 1 ? argv[1] : "../presets/MINOTAUR";
	engineParamChecks();
	int n = 0;
	for (const auto& e : std::filesystem::directory_iterator(dir)) {
		if (e.path().extension() != ".vcvm") continue;
		n++;
		const std::string name = e.path().filename().string();
		json_error_t err;
		json_t* j = json_load_file(e.path().string().c_str(), 0, &err);
		check(j != nullptr, name + ": valid JSON");
		if (!j) continue;
		const char* plugin = json_string_value(json_object_get(j, "plugin"));
		const char* model = json_string_value(json_object_get(j, "model"));
		check(plugin && model && !std::strcmp(plugin, "d0pelabs") && !std::strcmp(model, "MINOTAUR"), name + ": a MINOTAUR module preset of the d0pe.labs plugin");
		PresetRender r;
		const bool ok = renderPreset(j, 8.0, 48000.0, r);
		json_decref(j);
		check(ok, name + ": loads without warnings " + r.error);
		char line[200];
		std::snprintf(line, sizeof line, ": 8 s finite, peak %.2f V <= 6, rms %.3f V >= 0.1, %d + %d steps played", r.peak, r.rms,
		              r.triggers[0], r.triggers[1]);
		check(ok && r.nonFinite == 0 && r.peak <= 6.0 && r.rms >= 0.1 && r.triggers[0] + r.triggers[1] > 0, name + line);
	}
	check(n >= 8, "at least 8 factory presets");

	// A macro is heard: preset 03 with both sources on the FM engine, then with both MACRO A at
	// +40 % (more index), renders differently, still finite and inside the limiter.
	if (json_t* j = json_load_file((dir + "/03 FM bells.vcvm").c_str(), 0, nullptr)) {
		PresetRender plain, moved;
		plain.tweak = [](MenuSettings& m, float*) { m.source[0] = m.source[1] = SourceKind::Fm; };
		moved.tweak = [](MenuSettings& m, float* k) {
			m.source[0] = m.source[1] = SourceKind::Fm;
			k[engParam(0, eng::MACRO_A)] = 0.4f;
			k[engParam(1, eng::MACRO_A)] = 0.4f;
		};
		renderPreset(j, 4.0, 48000.0, plain);
		renderPreset(j, 4.0, 48000.0, moved);
		json_decref(j);
		double diff = 0.0;
		for (size_t i = 0; i < plain.main.size() && i < moved.main.size(); i++) diff = std::fmax(diff, std::fabs(plain.main[i] - moved.main[i]));
		char line[160];
		std::snprintf(line, sizeof line, "FM engine, MACRO A +40 %%: sounds different (max diff %.2f V), finite, peak %.2f V <= 6", diff, moved.peak);
		check(diff > 0.05 && moved.nonFinite == 0 && moved.peak <= 6.0, line);
	} else {
		check(false, "03 FM bells.vcvm loads");
	}
	std::printf("\n%d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
