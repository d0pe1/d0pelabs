# RACKTRAVOX reference ledger (stage 0)

Every port, band and switch of the reference instrument (DESIGN.md §1–5), what RACKTRAVOX does
with it, and where that is implemented and tested. **U** marks a hardware unknown we settle by
policy instead of measurement. No hardware unit has been measured; there are no measured
transfer functions here.

Status: **1** = stage-1 core in `dsp/include/racktravox/`, tested by `tests/test_engine.cpp`;
**3** = stage-3 reference instrument in `instrument.hpp`, tested by `tests/test_instrument.cpp`
(routing algebra and normals: `routes.hpp`); **4** = digital features (TIME `delay.hpp`, MEMORY
`memory.hpp`, ROUTE morph, lane sources, stereo, CTRL/EXCITE buses), tested by `tests/test_stage4.cpp`;
**5** = Rack adapter `src/Racktravox.cpp` (56 HP panel `res/Racktravox.svg`), checked in a sandbox Rack.

## Bands (§2)

| Band | Hz | Analysis | Synthesis BUZZ | Synthesis HISS | Status |
|---:|---:|---|---|---|---|
| 1 | 230 | LP Q 0.707 | LP | LP | 1 |
| 2–8 | 320 … 3,200 | BP Q 2.5 | BP | BP | 1 |
| 9 | 4,500 | BP Q 2.5 | BP | BP, noise, switched | 1 (filters), 3 (HISS) |
| 10 | 5,400 | HP Q 0.707 | BP at 5,400 (**U** provisional centre) | HP | 1 (filters), 3 (HISS) |

Table in `filter.hpp` (`kNominal`), never generated from a log spacing.

## Switches and controls (§3–4)

| Hardware | RACKTRAVOX | Status |
|---|---|---|
| MODE: FILTER BANK / VOCODER | `EngineParams::vocoder`; FILTER BANK gives control 1, detectors keep running | 1 |
| BANDS 9 & 10: BUZZ / HISS | one switch writing three per-band defaults (source, type, dynamics) | 3 |
| GAIN LEVEL | PROGRAM trim −24…+36 dB, before analysis and wideband detector | 3 |
| HOLD (button + gate) | `Analyzer` latch, captures the live vector of the same sample | 1 (latch), 5 (gate 2.5/2.0 V) |
| PROG TRIG → EG | wideband Schmitt 0.10 / 0.06 → EG | 1 (comparator), 3 (EG) |
| VCO FREQ, WAVE, PULSE WIDTH | band-limited saw / pulse, 0.1–2,000 Hz | 3 |
| CARRIER MIX | linear crossfade oscillator-or-A ↔ white noise | 3 |
| SPECTRAL SHIFT | panel ±2 oct, 5 ms log glide | 1 |
| RESONANCE | Q = Qbase·(18/Qbase)^r, BP peak factor min(3, √(Q/Qbase)) | 1 |
| SHIFT LFO RATE / AMT | triangle 0.05–500 Hz, 0–2 oct | 1 |
| Ten level pots | static gain (FILTER BANK) or envelope attenuator (VOCODER) | 1 |
| TRIGGER, DECAY, VCA MODE, VOLUME | decay EG 1 ms–8 s to −60 dB, ON/EG, master | 3 |

## The 36 patch points (§5)

| Hardware jack | Rack port | Scale | Status |
|---|---|---|---|
| PROGRAM in | PROGRAM | 5 V = 1 (line option 1.7 V = 1) | 1 (normalized input) |
| CARRIER in | A | as PROGRAM; replaces the oscillator side of CARRIER MIX only | 3 |
| 1V/OCT in | V/OCT | 2^V | 3 |
| VCO PWM in | PWM | duty 0.01 + 0.49·clamp(w + V/10) | 3 |
| LFO RATE in | LFO RATE | ×2^V | 1 |
| TRIGGER in | TRIG | Schmitt 0.1 / 1 V | 3 |
| SHIFT in | SHIFT | 0.4 oct/V with attenuverter | 1 |
| HOLD GATE in | HOLD | high ≥ 2.5 V, low < 2.0 V | 5 |
| VCA CV in | VCA CV | 0–8 V → 0–1 multiplier | 3 |
| VCA out | L/MONO | final audio | 3 |
| VCO out | VCO | always live, even with A patched | 3 |
| NOISE out | NOISE | | 3 |
| LFO out | LFO | ±5 V (`Engine::lfo`) | 1 |
| EG out | EG | 0–8 V | 3 |
| PROGRAM out | PROGRAM OUT | post gain | 3 |
| PROG ENV F out | PROG ENV | 0–8 V (`Analyzer::wide`) | 1 |
| 1–10 VCA CV in | CV 1–10 | 0–8 V; a patched cable replaces the normal, the level knob attenuates; 0 V wins | 3 |
| 1–10 ENV F out | ENV 1–10 | 0–8 V, held values under HOLD (`Analyzer::env`) | 1 |

Count: 9 + 10 inputs, 7 + 10 outputs. The rear line/headphone output and combo socket are not modelled.

## Unknowns settled by policy

| U | Policy (replaceable) | Where |
|---|---|---|
| Band 10 BP centre in BUZZ | 5,400 Hz, same Q law as other BPs | `filter.hpp` |
| Filter order and circuit | one trapezoidal SVF per lane; analysis and synthesis never share state | `filter.hpp` |
| Shift law and endpoints | uniform octaves, ±2 panel, 0.4 oct/V; no fitted asymmetric extremes | `engine.hpp` |
| Self-oscillation | Q capped at 18: rings and decays to silence (tested), never self-oscillates | `test_engine.cpp` |
| HISS gate | per-lane Schmitt 0.10 / 0.18 in VOCODER only; mode disconnection wins; level trims kept | stage 3 |
| HISS 9/10 continuous outputs | ENV 9/10 stay continuous, ahead of the gate (self-patch test) | stage 3 |
| Band CV law | replace the normal, level knob attenuates, 8 V = 1 | stage 3 |
| Detector times | 2 ms / 45 ms per band, 1 ms / 35 ms wideband, sensitivity 4 / 1 | `analysis.hpp` |
| Hold droop | none | `analysis.hpp` |
