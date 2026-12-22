# racktravox tools

| Tool | Kind | What it does | Date |
|---|---|---|---|
| racktravox_sketch.py | reusable | The design study's offline model (NumPy, SciPy): checks 120 fixed filters and renders `Racktravox_145.wav`, seven passes at 145 BPM. Writes into the working directory; run it from a scratch folder. | 2026-12-22 |
| render_demo.cpp | reusable | Renders twelve two-bar passes at 145 BPM to a stereo WAV: 1-8 the reference instrument (program, carrier, direct, shift, rotate, HISS, HOLD across a chord change, resonance + LFO), 9-12 stage 4 (Late Metal TIME, ROUTE morph, Afterimage MEMORY, everything). Build line in the file header; write the WAV into racktravox/build/. | 2026-12-22 |
| make_presets.py | reusable | Writes the factory presets `presets/RACKTRAVOX/*.vcvm` (knobs only, no data, so loading one never clears MEMORY). Run from the repo root after changing a preset or a parameter. 2026-12-22: 10 presets, 83 parameters each | 2026-12-22 |
