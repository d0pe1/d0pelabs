# Changelog

## d0pe.labs 2.1.1 (2026-12-22)

- The patchbay jacks are centred on their panel areas (they sat up to 1.2 mm right), and
  the last row clears the bottom edge of the panel.

## d0pe.labs 2.1.0 (2026-12-21)

No sound changes: every patch and preset plays as before.

- The modes are parameters: VCO 1 and 2 model, 1>2 interaction, ABUSE algorithm and
  position, filter model and Character (IDs 179-185). MIDI-Map and host mapping learn the
  panel switches; agents and presets reach all seven; the right-click entries set the same parameters.
- The orange mode names on the panel are switches: click to step through the modes.
- Lock lanes can aim at a mode, so a step can change the VCO model, the 1>2 mode, the
  ABUSE algorithm or position, or the filter model.
- The patch keeps writing the old mode keys too, so d0pe.labs 2.0 still opens a 2.1
  patch; a 2.0 patch loads its modes into the new parameters.

## 2.0.2 (2026-12-19)

No sound changes. The brand is now "d0pe.labs", so FDAM sits next to the other
d0pe.labs plugins in Rack's module browser. Patches are unaffected (the plugin
and module slugs stay `FDAM`).

## 2.0.1 (2026-12-19)

No sound changes.

- The plugin builds from the repository root (`make dist`), as the VCV Library
  build server expects.
- Checked on Linux (Ubuntu 24.04, gcc 13, Rack 2.6.6 Free): builds without
  warnings, the DSP tests pass, Rack loads the module. Developed and tested on
  Windows; macOS is untested so far.
- The Clean fingerprint test runs only with MinGW, where it was recorded: other
  C libraries round `tanh` and `exp` differently in the last bit.

## 2.0.0 (2026-12-19, first release)

Rack 2 plugins number their versions 2.x.y, so the first release is 2.0.0.


- FDAM: an analog-style percussion voice with a 16-step sequencer.
- Two oscillators, each with four models: Classic (sine to narrow pulse),
  Phase distortion, Wavefold, Wavetable (8 built-in frames or WAV tables from
  your folders, Serum's format included).
- Six VCO 1 to VCO 2 interactions: linear FM, phase modulation, ring
  modulation, crossfold, audio-rate shape modulation, feedback FM; hard sync.
- Mixer with noise or external input; LP/BP/HP filter in three models (24 dB
  ladder, 12 dB state variable, 12 dB diode); three decay envelopes scaled by
  velocity; VCA with fast or slow attack.
- Character: Analog (default for new modules) and Worn add per-unit component
  tolerances, pitch drift and jitter, soft waveforms, even-harmonic mixer
  saturation, per-stage ladder saturation, per-hit variation, darker noise,
  VCA thump and bleed. Clean is exact.
- ABUSE stage: fold, rectify, decimate, bitcrush, comb, slew; before or after
  the filter.
- Anti-aliasing by oversampling (off, normal, high).
- Sequencer: 16 steps, length, four directions, four address modes, per-step
  gate, probability and ratchets, four parameter-lock lanes.
- Scopes: each oscillator's waveform and the most recent hit at OUT.
- Seven factory presets.

Left out on purpose: a stack of two sequencers in one module. One FDAM is one
voice with one sequence; for two, patch two FDAMs (manual, section 8). At about 2 % of a
core each, that costs little.
