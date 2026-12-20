# Tools

| Name | Kind | What it does | Date |
| --- | --- | --- | --- |
| render_trace.cpp | reusable | Headless sequencer run → CSV (one row per step) + annotated mutation log; deterministic per seed | 2026-12-20 |
| render_audio.cpp | reusable | Headless instrument (sequencer + voice) → 48 kHz float WAV; three demo patches, Clean/Analog/Worn | 2026-12-20 |
| wavstats.cpp | reusable | Per-second RMS / peak / non-finite report of a float or 16-bit WAV (used on rackhost renders) | 2026-12-20 |
| ../tests/rack/smoke.vcv.json | reusable | Rack smoke patch: Core DAW audio fed by MINOTAUR MAIN, "melody" settings, 4+3 steps. Copy it as `template-plugin.vcv` into a vcv-lab sandbox and render with rackhost `--offline --wav --state-out` (2026-12-20: loads, 20 s at rms 0.053 FS, no non-finite; state reload continues 159 → 318 steps with heads where the lengths predict) | 2026-12-20 |
| make_presets.cpp | reusable | Generates the factory presets `presets/MINOTAUR/*.vcvm` from code (knobs, settings, composed sequences, locks), written with the module's own JSON writer; rerun after changing a preset | 2026-12-20 |
| render_preset.cpp | reusable | Renders one `.vcvm` headless exactly as the module plays it (shared knob mapping `src/param_map.hpp`, locks included) → level, trigger counts, optional float WAV | 2026-12-20 |
| preset_render.hpp | reusable | The loader/renderer behind render_preset and `tests/test_presets.cpp` | 2026-12-20 |
| midi_clock.cpp | reusable | Windows: makes its own virtual MIDI port "MINOTAUR test" (teVirtualMIDI; loopMIDI's ports untouched) and plays Start, 24 ppqn clock at a tempo, a note-on, Stop: end-to-end test of the MIDI input in Rack | 2026-12-20 |
| profile_dsp.cpp | reusable | Times the DSP exactly as the module runs it (preset_render.hpp), per 128-sample block, best of 5 runs per block so OS noise drops out: mean / p99 / worst as % of the block budget, for every preset, every engine at 1x/2x/4x, and stopped tails (denormal check). 2026-12-20: worst block 22 % (FM in both slots at 4x), no spikes | 2026-12-20 |
