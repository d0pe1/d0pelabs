# GROOVER changelog

## Unreleased

First version, not yet in a d0pe.labs release.

### Built in stages

- **The .agr reader**: text .agr grooves (base grid, loop, notes, amounts), numbers read without
  the C locale; binary and gzip .agr reported as unsupported, not misread. A swing fit and a
  per-grid-step profile for measuring grooves.
- **The engine**: a pulse-anchored beat clock (any PPQN), steps of any length moved by the
  groove's Timing, Random and Velocity amounts, look-ahead for steps pulled early, reset on the
  downbeat, clock-stop timeout without catch-up bursts. Quantize is read and deliberately not
  applied.
- **The Rack module**: 12 HP panel; CLOCK, RESET, TRIG, GATE, ACCENT; Timing, Random, Velocity
  with CV; clock PPQN 1-96, step length 1/4-1/32 with triplets, gate length. Grooves load from
  .agr files on the UI thread and reach the audio thread without allocation; patches save the
  parsed groove, not the file's path. Fourteen factory swing grooves (8ths and 16ths, 50-75 %),
  computed from their swing share, in the context menu and as presets.
- Fixed while building the module: changing the step length or the clock's PPQN while running
  burst out the steps between the old and new beat position (the engine kept the step index
  and re-read pulses from zero at the new rate). The pending step and the beat position now
  stay where they were.
