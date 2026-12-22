// Writes presets/GROOVER: one preset per factory swing (groover/factory.hpp), in the
// "data" format of Groover::dataToJson. Data only, no "params": loading one changes the
// groove and leaves the knobs alone.
// Build and run from the repo root:
//   g++ -std=c++17 -O2 -Igroover/dsp/include groover/tools/make_presets.cpp -o <scratch>/make_presets
//   <scratch>/make_presets presets/GROOVER
#include <cstdio>
#include <string>

#include "groover/factory.hpp"

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: make_presets <output folder>\n");
        return 2;
    }
    const std::string dir = argv[1];
    for (int i = 0; i < groover::kFactoryCount; ++i) {
        const groover::Groove g = groover::factoryGroove(i);
        char file[160];
        std::snprintf(file, sizeof file, "%s/%02d %s.vcvm", dir.c_str(), i + 1, g.name.c_str());
        FILE* f = std::fopen(file, "wb");
        if (!f) {
            std::fprintf(stderr, "cannot write %s\n", file);
            return 1;
        }
        std::fprintf(f, "{\n \"plugin\": \"d0pelabs\",\n \"model\": \"GROOVER\",\n \"data\": {\n  \"version\": 1,\n");
        std::fprintf(f, "  \"groove\": {\n   \"name\": \"%s\",\n   \"source\": \"factory\",\n   \"grid\": %d,\n",
                     g.name.c_str(), g.grid);
        std::fprintf(f, "   \"loopStart\": %.17g,\n   \"loopEnd\": %.17g,\n", g.loopStart, g.loopEnd);
        std::fprintf(f, "   \"timing\": %.17g,\n   \"random\": %.17g,\n   \"velocity\": %.17g,\n   \"quantize\": %.17g,\n",
                     g.timing, g.random, g.velocity, g.quantize);
        std::fprintf(f, "   \"notes\": [");
        for (std::size_t k = 0; k < g.notes.size(); ++k)
            std::fprintf(f, "%s[%.17g, %d]", k ? ", " : "", g.notes[k].time, g.notes[k].velocity);
        std::fprintf(f, "]\n  }\n }\n}\n");
        std::fclose(f);
        std::printf("%s\n", file);
    }
    return 0;
}
