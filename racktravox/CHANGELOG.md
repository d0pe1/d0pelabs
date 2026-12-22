# Changelog

## d0pe.labs 2.2.0 (2026-12-22)

First version of RACKTRAVOX, built in stages from docs/DESIGN.md §13:

- **Stage 0**: reference ledger (docs/LEDGER.md): every band, switch and jack of the reference
  instrument, with the policies that replace hardware unknowns.
- **Stage 1**: headless mono core: fixed analysis bank, followers, HOLD, wideband trigger;
  movable synthesis bank with SHIFT, CV, LFO, resonance, spread and band-edge fades.
- **Stage 2–3**: routing matrices and the reference instrument: carrier oscillator and noise,
  HISS with per-band gates, band CV replacement, decay EG, final VCA.
- **Stage 4**: per-band control delays synced to a clock (TIME, LOCK), sixteen captured
  envelope shapes (MEMORY), route morph, per-band sources (A / B / noise), stereo placement,
  CTRL / EXCITE / ENV / GAIN / STEM poly buses.
- **Stage 5**: the 56 HP Rack module, with three starting points in the right-click menu.
- Ten factory presets (knobs only: loading one never clears captured shapes).
- Manual: animated pictures of three patches recorded in Rack, with the patches to download.
