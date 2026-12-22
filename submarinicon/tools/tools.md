# SUBMARINICON tools

| Tool | Kind | What it does or measured | Date |
| --- | --- | --- | --- |
| render_demo.cpp | reusable | Renders the study's five 145 BPM passes through the instrument in render.js's layout (64 ticks each, RMS trim 0.115, the fifth with a 3 s tail) and compares 10 ms envelopes with the kit's SUBMARINICON_145.wav. 2026-12-22: same frame count (1 732 965), correlation 0.868 / 0.970 / 0.970 / 0.869 / 0.849. Build from the repo root: `g++ -std=c++17 -O2 -Isubmarinicon/dsp/include -Ifdam/dsp/include submarinicon/tools/render_demo.cpp -o render_demo`, run `render_demo out.wav [SUBMARINICON_145.wav]` | 2026-12-22 |
| make_presets.cpp | reusable | Writes presets/SUBMARINICON from the playable scenes in scenes.hpp (all 267 parameters via panel.hpp, plus the timing settings in the data). 2026-12-22: five presets; each plays (6 s probe: 0.27-0.63 V RMS, peaks under 3.3 V, finite). Build from the repo root: `g++ -std=c++17 -O2 -Isubmarinicon/dsp/include -Ifdam/dsp/include submarinicon/tools/make_presets.cpp -o make_presets`, run `make_presets presets/SUBMARINICON` | 2026-12-22 |

The study kit itself (Nico's JS engine, renders, the C++ verifier) is in `../study/`; its
`verify.cpp` passes against `../tests/fixtures/events_145.csv` (320 clocks, 570 pitches).
