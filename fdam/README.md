# FDAM: Fenomenal Drums Assortment Mother

A VCV Rack 2 percussion synthesizer: one analog-style drum voice with its own
16-step sequencer, grown well past its inspiration. One FDAM is one voice; two
side by side make a double (patch A's TRIG, VEL and PITCH outputs into B to
play both voices from one sequence).

The core follows the published functional topology of a well-known analog
percussion synthesizer (see `docs/DFAM-REFERENCE.md`). It is a functional
design from public documentation, not a circuit clone, and not affiliated
with or endorsed by Moog Music.

**Using FDAM? Read [the manual](docs/MANUAL.md).** This README is the technical
overview.

![FDAM panel](docs/img/panel.png)

## The voice

Signal flow, left to right on the panel. The orange names on the panel (the VCO
models under SHAPE, the 1>2 mode, the ABUSE algorithm and PRE/POST, the filter
model under CUTOFF) are switches: click one to step to the next mode. Each is a
parameter (as is *Character*, which has no panel switch), so MIDI-Map and Rack Pro's
host mapping learn the panel switches (click one while learning), a step can lock
them (below), presets keep them and an agent sets them like any knob. The
right-click entries set the same parameters.

- **Two oscillators**, each with FREQ (ten octaves), an EG amount from the
  shared VCO envelope (VCO DECAY, with CURVE from a sharp exponential to a late
  drop), and SHAPE. Each runs one of four **models** (right-click, *VCO n model*):
  - *Classic*: sine, triangle, saw, square, then the pulse narrows to 10 %
  - *Phase distortion*: a cosine bent from pure sine to a resonant sweep
  - *Wavefold*: a sine folded harder and harder
  - *Wavetable*: SHAPE scans the frames of a table, the 8 built-in ones or any
    WAV from your folders (below)
- **1>2 MOD** is the depth of the VCO 1 to VCO 2 **interaction** (right-click,
  *1 > 2 interaction*): linear FM (the original's), phase modulation, ring
  modulation, crossfold, audio-rate shape modulation, feedback FM. SYNC (VCO 2
  reset by VCO 1) combines with all of them.
- **Mixer**: VCO 1, noise (or EXT IN), VCO 2, saturating when pushed.
- **ABUSE** with **CHAR**acter: fold, rectify, decimate, bitcrush, a 0.3-20 ms
  comb and slew (right-click, *ABUSE algorithm*), before or after the filter
  (*ABUSE position*). At 0 it is out of the signal path entirely.
- **Filter**: LP, BP or HP (MODE) in one of three models (right-click,
  *Filter model*): a 24 dB transistor ladder, a 12 dB state-variable filter with
  clipping integrators, a 12 dB diode-clipped filter that screams. CUTOFF, RESO,
  its own envelope (VCF DECAY, VCF EG) and NOISE>VCF modulation. PARALLEL adds
  the unfiltered mix after it.
- **VCA**: envelope with fast or slow attack (ATK F/S), VCA DECAY, VOLUME.
- **Character** (right-click): *Analog* (new modules) gives each FDAM its own
  component tolerances and adds slow pitch drift and jitter, soft waveform
  corners and edges, an asymmetric mixer (even harmonics), per-stage ladder
  saturation, per-hit variation, darker noise, VCA thump and bleed. *Worn* is
  more of it. *Clean* is exact, and reproduces the earlier output bit for bit
  (a test checks it); patches saved before Character existed load Clean.

Velocity scales all three envelopes. **Anti-aliasing** (right-click): the
oscillators, interactions, mixer, ABUSE and filter run oversampled and are
decimated. *Normal* targets 96 kHz inside, *High* 192 kHz; FDAM oversamples
only as far as the session rate needs (at 48 kHz: 2x and 4x; at 96 kHz Normal
is 1x). Normal keeps aliasing far below audibility (wavefold at 3 kHz: -91 dB).

**Scopes** below the steps: VCO 1 and VCO 2 draw each oscillator's waveform as
set (model, SHAPE, wavetable frame); OUT draws the most recent hit over 0.3 s.
They are UI-only and cost no audio processing.

## The sequencer

16 steps, clocked by CLOCK (or the TEMPO knob when CLOCK is unpatched). RESET
arms step 1 for the next clock, so a bar reset never swallows the downbeat.
RUN starts and stops, ADV moves one step, TRIG fires the current step. LENGTH,
DIR (forward, backward, pendulum, random) and ADDRESS (clocked; direct, where
the ADDRESS input picks the step; offset; interpolated, where pitch and
velocity blend between steps) shape how it moves.

The **PAGE** button cycles what the 16 step knob pairs edit; the page is named
above it:

| Page | Top row | Bottom row |
|---|---|---|
| PITCH/VEL | pitch (-5..5 V, raw volts) | velocity (0..5 V) |
| PROB/RATCH | chance the step plays | 1-4 hits across the step |
| LOCK A/B | lock lane A | lock lane B |
| LOCK C/D | lock lane C | lock lane D |

The gate buttons switch steps on and off on every page. Red: the playing
step. Green: gate on. Blue: the step carries a lock.

**Parameter locks.** Each of the four lanes aims at one synth knob or mode
(right-click, *Lock lanes*; defaults: cutoff, VCO 2 shape, VCA decay, 1>2 depth).
A step's lock knob turned fully left is *off*; anywhere else it replaces the
target knob, across its whole range, while that step plays. Aimed at a mode
(VCO model, 1>2 mode, ABUSE algorithm or position, filter model), the lock knob
picks one, and its tooltip names it: one sequence can play a different drum on
every step. *Clear all locks* resets every lane.

## Wavetables

Right-click *VCO n wavetable* browses the built-in table and your wavetable
folders; picking a table switches that VCO to the Wavetable model. The Serum
table folders are found automatically; *Wavetable folders* adds or removes
others (saved in `FDAM.json` in the Rack user folder). WAV files of any common
format load: Serum's 2048-sample frames (its `clm` marker is read), 8 to 32-bit
PCM, float, stereo, single cycles, and tables longer than 64 frames (thinned
evenly). Every table is band-limited per octave, so it plays alias-free at any
pitch. Patches remember the table by its path and by its path below its
folder, so they still find it on another machine.

## Patch points

Inputs: TRIG (replaces the sequencer's), VEL, VCA CV, VCA/VCF/VCO DECAY CV,
EXT IN (replaces noise in the mixer), NOISE level, VCF MOD (replaces noise as
the filter modulator), VCO 1/2 CV (1 V/oct), FM (depth), TEMPO, CLOCK, RESET,
RUN, ADDRESS, SHAPE 1/2, ABUSE. Outputs: OUT, the three envelopes, VCO 1, VCO 2
(ahead of the mixer), TRIG, VEL, PITCH.

## Presets

Seven starting points (right-click, *Preset*): Classic Kick, Tom Solo, Metal Ring,
Neuro Hit, Comb Zap, Crushed Hats, Techno Perc. `tools/make_presets.py` builds them.

## For agents (rack-mcp)

Every step value is a parameter, so patterns, probabilities, ratchets and locks
are plain `set_parameter` operations. Since 2.1 the modes are parameters too:
179 VCO 1 model, 180 VCO 2 model, 181 1>2 interaction, 182 ABUSE algorithm,
183 ABUSE position, 184 filter model, 185 Character. Lock lane targets,
wavetables and anti-aliasing sit in the module's context menu, which rack-mcp's
`list_context_menu` / `invoke_context_menu` reach.

## Layout of this repository

- `dsp/include/fdam/`: the DSP, header-only, no Rack dependency
- `tests/test_dsp.cpp`: headless tests (137): the reference checklist,
  band-limiting, oversampling, models, wavetables, interactions, ABUSE,
  sequencer, CPU
- `src/`, `res/`, `presets/`, `plugin.json`, `Makefile`: the Rack plugin
- `tools/`: see `tools/tools.md`
- `docs/DFAM-REFERENCE.md`: the architecture research the voice is built on;
  `docs/RELEASE.md`: what a VCV Library release still needs

## Build and test

Most people get FDAM from the VCV Library inside Rack. To build it yourself you
need the [Rack SDK](https://vcvrack.com/manual/Building) and its toolchain (on
Windows, MSYS2 MINGW64):

```
g++ -std=c++17 -O2 -Wall -Wextra -Idsp/include tests/test_dsp.cpp -o build/test_dsp -static
./build/test_dsp
make RACK_DIR=<path to Rack-SDK>          # build
make RACK_DIR=<path to Rack-SDK> dist     # .vcvplugin package
make RACK_DIR=<path to Rack-SDK> install  # into your Rack user folder
```

The tests need only a C++17 compiler; the DSP headers have no Rack dependency.

## Bugs and ideas

[Open an issue](https://github.com/d0pe1/FDAM/issues/new/choose): the bug form asks
for what is needed to reproduce it. A small patch or preset that shows the problem
helps most.

## License

GPL-3.0-or-later.
