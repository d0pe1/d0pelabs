# MAMA64 tools

| Tool | Kind | What it does or measured | Date |
| --- | --- | --- | --- |
| mama64_study.cpp | reusable | Nico's offline design study (DESIGN.md Part III): four 4-bar passes at 145 BPM through FDAM's oscillator, ladder and decimator, with address/swing/tie/ratchet checks and a print-and-replay check. 2026-12-22: rebuilt at 1740708 with MSYS2 GCC 16, the WAV is bit-identical to Nico's MAMA64_145.wav and the CSV identical apart from line endings. Build from the repo root: `g++ -std=c++17 -O2 -Ifdam/dsp/include mama64/tools/mama64_study.cpp`; it writes into the working directory | 2026-12-22 |
| render_demo.cpp | reusable | Renders the study's four passes (straight, swing, borrowed articulation, CV colour) through the whole instrument (transport, lanes, locks, voice) at 145 BPM, 48 kHz, same layout and lengths as MAMA64_145.wav. 2026-12-22: pass starts identical to the study, envelope correlation with the study 0.87 / 0.88 / 0.88 / 0.77, no clipping | 2026-12-22 |
| make_presets.py | reusable | Writes presets/MAMA64: six sound presets (voice params 0-25 only) and five lane presets (params 44-68 only); no data, so patterns and transport stay. `py -3 -I mama64/tools/make_presets.py` from the repo root | 2026-12-22 |
