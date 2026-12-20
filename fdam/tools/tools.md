# Tools

| Tool | Kind | What it does | Date |
|---|---|---|---|
| `tools/wtscan.cpp` (`build/wtscan.exe`) | reusable | `wtscan [--threads 4] FOLDER...`: loads every .wav below the folders as an FDAM wavetable (the plugin's own loader), reports failures with reasons, frame counts, non-finite samples and load times. Run it below-normal priority. Measured 2026-12-19 on both Serum table folders: 9096/9096 load, 0 non-finite, median 100 ms per table (4 threads) | 2026-12-19 |
| `tools/make_presets.py` | reusable | `defaults SNAPSHOT.json` keeps every FDAM parameter (id, name, default, range) from a rack-mcp snapshot in `tools/fdam_defaults.json`; `build` writes the factory presets to `presets/FDAM/*.vcvm`, overriding by parameter name. 2026-12-19: 6 presets, 179 parameters each | 2026-12-19 |
| `tools/bench_voice.cpp` (`build/bench_voice.exe`) | reusable | Times one voice at 2x for each filter model (ladder, SVF, diode) and analog character (clean, analog, worn). Measured 2026-12-19: ladder 350/358/356 ns per sample, SVF and diode about 300 ns; the analog layer costs about 2 % | 2026-12-19 |
| `tools/fdam-buildvm.ps1` (+ `tools/qcow2_to_vhd.py`) | reusable | `-Action create -ImageDir SCRATCH` builds a throwaway Ubuntu 24.04 Hyper-V VM `fdam-build` (SSH `fdam@10.78.0.2`, key `~/.ssh/id_ed25519_fdambld`) for Linux builds; `-Action remove` deletes it with switch, firewall rule and key. Elevated PowerShell. Adapted from the DN2 corpus's dn2-sandbox.ps1 | 2026-12-19 |
