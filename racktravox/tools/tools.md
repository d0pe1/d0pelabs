# racktravox tools

| Tool | Kind | What it does | Date |
|---|---|---|---|
| racktravox_sketch.py | reusable | The design study's offline model (NumPy, SciPy): checks 120 fixed filters and renders `Racktravox_145.wav`, seven passes at 145 BPM. Writes into the working directory; run it from a scratch folder. | 2026-12-22 |
| render_demo.cpp | reusable | Renders twelve two-bar passes at 145 BPM to a stereo WAV: 1-8 the reference instrument (program, carrier, direct, shift, rotate, HISS, HOLD across a chord change, resonance + LFO), 9-12 stage 4 (Late Metal TIME, ROUTE morph, Afterimage MEMORY, everything). Build line in the file header; write the WAV into racktravox/build/. | 2026-12-22 |
