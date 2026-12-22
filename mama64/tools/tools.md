# MAMA64 tools

| Tool | Kind | What it does or measured | Date |
| --- | --- | --- | --- |
| mama64_study.cpp | reusable | Nico's offline design study (DESIGN.md Part III): four 4-bar passes at 145 BPM through FDAM's oscillator, ladder and decimator, with address/swing/tie/ratchet checks and a print-and-replay check. 2026-12-22: rebuilt at 1740708 with MSYS2 GCC 16, the WAV is bit-identical to Nico's MAMA64_145.wav and the CSV identical apart from line endings. Build from the repo root: `g++ -std=c++17 -O2 -Ifdam/dsp/include mama64/tools/mama64_study.cpp`; it writes into the working directory | 2026-12-22 |
