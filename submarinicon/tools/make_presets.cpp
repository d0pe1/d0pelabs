// Writes presets/SUBMARINICON: the playable scenes from scenes.hpp as Rack presets (all
// parameters through panel.hpp, plus the timing settings the module keeps in its data).
// SPDX-License-Identifier: GPL-3.0-or-later
//
//   g++ -std=c++17 -O2 -Isubmarinicon/dsp/include -Ifdam/dsp/include submarinicon/tools/make_presets.cpp -o make_presets
//   make_presets presets/SUBMARINICON
#include <cstdio>
#include <string>

#include <submarinicon/panel.hpp>
#include <submarinicon/scenes.hpp>

using namespace submarinicon;
namespace P = submarinicon::panel;

static bool write(const std::string& dir, const char* name, const Params& p, int selected) {
	const std::string path = dir + "/" + name + ".vcvm";
	FILE* f = std::fopen(path.c_str(), "wb");
	if (!f) return false;
	float v[P::NUM_PARAMS] = {};
	P::fromParams(p, v);
	std::fprintf(f, "{\n \"plugin\": \"d0pelabs\",\n \"model\": \"SUBMARINICON\",\n \"version\": \"2.3.0\",\n \"params\": [\n");
	for (int i = 0; i < P::NUM_PARAMS; ++i)
		std::fprintf(f, "  {\n   \"value\": %.9g,\n   \"id\": %d\n  }%s\n", double(v[i]), i, i + 1 < P::NUM_PARAMS ? "," : "");
	std::fprintf(f, " ],\n \"data\": {\n  \"version\": 1,\n  \"selected\": %d,\n  \"accentRhythm\": %d,\n  \"meetMask\": %u,\n",
	             selected, p.accentRhythm, p.meetMask);
	std::fprintf(f, "  \"phase\": [%d, %d, %d, %d]\n }\n}\n", p.rhythmPhase[0], p.rhythmPhase[1], p.rhythmPhase[2], p.rhythmPhase[3]);
	std::fclose(f);
	std::printf("%s\n", path.c_str());
	return true;
}

int main(int argc, char** argv) {
	const std::string dir = argc > 1 ? argv[1] : "presets/SUBMARINICON";
	bool ok = true;
	ok &= write(dir, "01 Dub Techno Chord", dubTechnoScene(), 4);
	ok &= write(dir, "02 Minor 9 Wash", minorWashScene(), 4);
	ok &= write(dir, "03 Modal Chords", modalScene(), 4);
	ok &= write(dir, "04 PM Keys", pmScene(), 4);
	ok &= write(dir, "05 Reference Dividers", divideScene(), 1);
	return ok ? 0 : 1;
}
