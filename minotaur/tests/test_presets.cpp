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

int main(int argc, char** argv) {
	const std::string dir = argc > 1 ? argv[1] : "../presets/MINOTAUR";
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
	std::printf("\n%d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
