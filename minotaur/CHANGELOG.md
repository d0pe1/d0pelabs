# Changelog

## d0pe.labs 2.1.1 (2026-12-22)

- The 20 jack columns of the patchbay spread evenly under the sections above, and the
  strip behind the outputs is centred on its jacks.

## d0pe.labs 2.1.0 (2026-12-21)

No sound changes: every patch and preset plays as before (all eight presets and every
engine render bit for bit as in 2.0).

- **Engines are parameters.** Each source slot's engine and all its settings (VA wave and
  pulse width; FM algorithm, feedback, ratios, levels, decays; modal material, modes,
  decay, damping, brightness, inharmonicity; wavetable position) and CHARACTER are
  parameters 50-102: presets and agents reach them, and MIDI-Map and host mapping learn the
  panel controls (engine switches, macros). The right-click entries set the same parameters.
- **ENGINE column** (panel now 56 HP): per source, the engine name as a click switch and
  two macro knobs with CV jacks (1A / 1B / 2A / 2B CV). The macros are offsets that follow
  the engine: VA pulse width / wave, FM modulator index / feedback, modal brightness /
  decay, wavetable position.
- **Locks** can hold either source's engine and both macros per step.
- The patch still stores the settings as before, so d0pe.labs 2.0 opens a 2.1 patch; a 2.0
  patch loads its settings into the new parameters.

## d0pe.labs 2.0.0 (2026-12-20)

- **MIDI input** (right-click): clock, Start / Continue / Stop, song position 0, note-on
  as the quantizer root, with the Labyrinth's precedence (CLOCK jack > MIDI > TEMPO).
- Fix: the RUN button was written into the run state every sample, so MIDI Start was
  undone at once. The button now acts when pressed and follows MIDI transport.

## 2.1.0 (2026-12-20)

Four new source engines, chosen per slot in the right-click Source menus (old patches keep
their sources and sound the same):

- **VA**: sine, triangle, saw and pulse with pulse width; saw and pulse band-limited with
  PolyBLEP whose corrections follow the phase in either direction, so thru-zero FM stays
  clean. At the default 2x oversampling a 3.5 kHz saw's audible alias is at −89 dB.
- **FM**: 4 operators in 6 algorithms (stable IDs), feedback on the top operator through a
  one-sample delay, and per operator a ratio, a level or index, and a decay that every
  played step restarts. Thru-zero FM from MOD reaches every operator.
- **Modal**: 8–32 resonators shaped as a string, bar, membrane, bell or glass, with decay,
  damping of the high modes, brightness and inharmonicity. Every played step strikes it;
  the slot's EXT jack excites it continuously.
- **Wavetable**: FDAM's band-limited banks: 8 built-in frames or a WAV / Serum table you
  load, with a frame position. A missing file plays the built-in table and keeps its path.

Fixes: an FM operator set to "held" after its envelope had died stayed silent until the
next step.

## 2.0.0 (2026-12-20, first release)

Rack 2 plugins number their versions 2.x.y, so the first release is 2.0.0.

- **MINOTAUR**: a dual-register generative instrument. It starts from the functional
  architecture of the Moog Labyrinth and adds what an analog box can't.
- Two sequencers whose steps each hold a gate and a stored voltage, with separate play and
  write heads, CORRUPT mutation, BIT FLIP, rotation, a write-head offset, CHAIN into one
  shared memory (32 steps), the BUFFER, a 16-scale quantizer and MIDI-style root transpose.
  *Classic* mode behaves like the Labyrinth (8 steps, chain 16); MINOTAUR mode (16 / 32
  steps) is the default.
- Per step (MINOTAUR mode): probability, ratchets 1–4, glide, conditions (A:B, first, not
  first) and up to 8 parameter locks on the sound knobs. Right-click a step to edit it.
- Freeze, mutate once, reverse, invert, drift; 8 snapshot slots with recall now, on the next
  step or on the next bar; every edit is one Ctrl+Z undo step.
- Voice: a sine VCO and a triangle MOD oscillator with thru-zero FM, ring modulation, noise,
  an overdriving mixer, a wavefolder and a state-variable filter in three orders (crossfaded
  on change), two decay envelopes, a VCA per path, a blend and a limiter. Sources can be
  switched off or replaced by external audio.
- CHARACTER: Clean (exact), Analog and Worn (per-unit tolerances, drift, rounded waveforms,
  coloured noise, an asymmetric mixer, envelope rise, VCA bleed).
- 8 factory presets.
- Everything on the panel and in the menus is reachable from agents through RackMCP's
  context-menu tools.
- Checked on Windows (Rack Pro 2.6.6, standalone, live over RackMCP) and on Linux (Ubuntu
  24.04, gcc 13, Rack 2.6.6 Free: builds without warnings, all 202 checks pass with the same
  golden sequencer trace as Windows, Rack loads the module and a preset). macOS is untested.
