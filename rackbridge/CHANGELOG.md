# Changelog

## d0pe.labs 2.2.0 (2026-12-22)

- **VOICE is polyphonic** ([#2](https://github.com/d0pe1/d0pelabs/issues/2)): right-click
  **Polyphony** 1-16 and **Polyphony mode** Rotate / Reuse / Reset / MPE, as in VCV's
  MIDI-CV, plus Low → high and High → low (voices sorted by pitch, for big chords). Above 1 voice, V/OCT, GATE, RETRIG, VEL and AT are poly cables (PB too in MPE);
  sustain pedal supported. Polyphony 1 is the mono legato voice as before, so existing
  patches play unchanged.

## d0pe.labs 2.1.1 (2026-12-22)

- **DAW plug-ins have a window.** Receive, Send, I/O and MIDI open a small editor: a
  dropdown per setting, Margin as a slider, the read-only values updating live, a line of
  help. Before, they relied on the host drawing a generic view, which FL Studio does not do
  for VST3 ([#1](https://github.com/d0pe1/d0pelabs/issues/1)). Plain Win32, no new
  dependencies; settings, state and sound are unchanged, and saved sets load as before.

## 2.0.0 (first release)

Rack 2 plugins number their versions 2.x.y, so the first release is 2.0.0.

- **SEND** / **RECV**: audio between Rack and a DAW on the same computer through
  shared memory, 16 one-way buses each way, 16 channels per bus, continuous
  drift-compensating resampling, auto safety margin.
- **VOICE**: one MIDI channel from the rackbridge MIDI plug-in as V/OCT, gate,
  retrigger, velocity, aftertouch, pitch bend and four CCs, each event on the exact
  sample the DAW scheduled it.
- **LINK**: Ableton Link clock (clock at 1-48 PPQN, reset, run, beat and bar ramps,
  tempo CV in and out, start/stop), with an AUTO offset learned from what a
  rackbridge Receive measures, so Rack's beat lands on the DAW's grid.
- **CLOCKS**: LINK expander, eight clocks from /16 to x96 per beat, straight from the
  Link beat line.
- VST3 plug-ins (Windows): **rackbridge Receive**, **Send**, **MIDI** and **I/O**, all
  reporting zero latency to the host.
- Builds and loads on Linux (Rack side); macOS untested.
