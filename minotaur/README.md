# MINOTAUR

A dual-register generative instrument for VCV Rack (d0pe.labs). It starts from the
functional architecture of the Moog Labyrinth and goes where an analog box can't: two
sequencers whose steps each hold a gate bit **and** a stored voltage, with separate play
and write heads, CORRUPT mutation, chaining into a shared memory, 16 or 32 steps, and a
parallel wavefolder/filter voice whose sources can be swapped, switched off or replaced by
external audio.

The DSP is designed digital-first. **CHARACTER** adds what analog hardware does, as in
FDAM: *Clean* (exact, repeatable), *Analog* and *Worn* (per-unit tolerances, drifting
pitch, rounded waveforms, coloured noise, an asymmetric mixer, a filter that sings and
self-oscillates, envelope rise time, VCA bleed). *Classic* sequencer modes behave like the
Labyrinth for anyone who wants that; MINOTAUR's own modes are the default.

Not affiliated with or endorsed by Moog Music. "Labyrinth" is named only to say what is
being referenced; no Moog code, firmware, circuits or artwork are used.

## Status

| Milestone | State |
| --- | --- |
| M0 reference ledger | done: [docs/LABYRINTH_REFERENCE.md](docs/LABYRINTH_REFERENCE.md) |
| M1 headless sequencer | done: `dsp/include/minotaur/{rng,quantizer,sequencer,clock}.hpp`, 74 checks green |
| M2 signal graph + CHARACTER | done: `voice.hpp`, `instrument.hpp`, 40 checks green, ~2.5 % of a core |
| M3 VCV module | done: 56 HP panel (52 until 2.1, which added the ENGINE column), clickable step grid, 103 params / 29 inputs / 15 outputs (50 / 25 / 15 before 2.1), saves and reloads exactly; checked in Rack Pro 2.6.6 (sandbox) |
| M5 workstation | done: per-step probability, ratchets, glide, conditions, up to 8 parameter locks; step editor; freeze, mutate, reverse, invert, drift; 8 snapshots with recall now / next step / next bar; undo |
| M4 engines | done: VA (sine, triangle, PolyBLEP saw and pulse with PWM, thru-zero safe), FM (4 operators, 6 algorithms, feedback, per-operator decay), modal (8–32 resonators, 5 materials, struck by steps, EXT jack excites), wavetable (FDAM's band-limited banks: 8 built-in frames or your WAV / Serum tables, frame position) |
| M6 agent/live | done: RackMCP adapter and two recipes in vcv-lab (`minotaur_link_clocked`, `minotaur_to_live`), agent test 17/17, triggers exactly 1 sample after a LINK clock (AGT-001/002 in the test matrix) |

![MINOTAUR panel](docs/img/panel.png)

Running into VCV's Scope (MAIN on channel 1, SEQ1's voltage on channel 2): the two
sequencers walk their steps and mutate as they go.

![MINOTAUR playing](docs/img/playing.gif)

Gate status per test ID: [docs/TEST_MATRIX.md](docs/TEST_MATRIX.md).

## Documents

- [docs/IMPLEMENTATION_SPEC.md](docs/IMPLEMENTATION_SPEC.md): the engineering spec (v0.1.0).
  Where it and the ledger disagree, the ledger's §1 "Corrections" wins: it is checked
  against the manual's text and figures.
- [docs/LABYRINTH_REFERENCE.md](docs/LABYRINTH_REFERENCE.md): every control, jack, normal,
  scale and transport rule with its manual page, and what MINOTAUR does where the manual
  is silent.
- [docs/research/](docs/research/): the research notes the spec was written from.

## Build and test

C++17, header-only DSP, no dependencies. Windows: MSYS2 MINGW64.

```sh
g++ -std=c++17 -O2 -Wall -Wextra -Idsp/include tests/test_seq.cpp -o build/test_seq -static
./build/test_seq

g++ -std=c++17 -O2 -Wall -Wextra -Idsp/include tests/test_voice.cpp -o build/test_voice -static
./build/test_voice

g++ -std=c++17 -O2 -Idsp/include tools/render_trace.cpp -o build/render_trace -static
./build/render_trace 1 16 0.6 0.3 0 trace.csv trace.log   # seed, seconds, CORRUPT 1/2, chain

g++ -std=c++17 -O2 -Idsp/include tools/render_audio.cpp -o build/render_audio -static
./build/render_audio demo.wav 0 1 20                      # patch 0..2, character 0..2, seconds
```

**Rack plugin** (at the repository root, where the VCV Library builds it; needs the
[Rack SDK](https://vcvrack.com/manual/Building)):

```sh
make RACK_DIR=<path to Rack-SDK>          # build
make RACK_DIR=<path to Rack-SDK> dist     # dist/MINOTAUR-<version>-<platform>.vcvplugin
```

**State tests** link jansson from Rack: add `-Isrc -I<Rack-SDK>/dep/include` and
`-L<Rack-SDK> -lRack`, and run with Rack's folder on `PATH` (see `tests/test_state.cpp`).

Tools: [tools/tools.md](tools/tools.md).

## Using it

- **Grid**: two rows of 16 steps. Red = gate on, the amber bar = the stored voltage, green
  frame = SEQ1's play head, cyan = SEQ2's, triangles = write heads. Click a step to toggle
  it (a new voltage is drawn when it turns on). A new module starts with a random pattern
  (about half the steps on), so it plays as soon as RUN is on; Rack's *Randomize* rolls a
  new pattern and a new future. CORRUPT below noon only renews the voltages of steps that
  are on; above noon it also turns steps on and off.
- **Per sequencer**: CORRUPT, CV RANGE (up to ±2 V, i.e. ±2 octaves; ±5 V with *Full CV
  range*), LENGTH (1–16), WRITE (write-head offset), FLIP and SHIFT buttons. **CHAIN**
  joins both memories into one (32 steps; 16 in Classic).
- **Pitch**: VCO 7 Hz – 1.76 kHz with noon at 110 Hz (A2). MOD has three ranges
  (right-click): *Audio* (default, the same as the VCO, so FM at equal knobs is 1:1), *LFO*
  (0.05 Hz – 1.3 kHz, the Labyrinth's) and *Wide* (to 5 kHz). The Labyrinth's own ranges
  put noon at ~316 Hz with an 8 Hz MOD, which made the default patch squeal.
- **ORDER** changes crossfade over 15 ms between separate VCW/VCF pairs, so switching never
  clicks, even when it switches again mid-fade.
- **Transport**: TEMPO, RUN, RESET, ADVANCE, SAVE / RECALL (the buffer), TRIG.
- **Step editor** (right-click a step, or right-click the module → *Edit steps*): gate,
  stored voltage, **probability** (white bar under the step), **ratchets** 1–4 (dots on
  top: the step fires 2–4 times, evenly over its length), **glide** (a slope: the CV slides
  in over a quarter, half or a whole step, set under *Glide time*). These play in MINOTAUR
  mode; Classic ignores them and stays the Labyrinth. Probability draws from its own seeded
  stream, so a patch plays the same way every time and CORRUPT is not affected by it.
  **Conditions** (cyan mark): play on the A-th of every B loops (1:2 … 4:4), only the first
  loop after RESET, or every loop but the first. **Locks** (bronze mark): up to 8 sound
  knobs per step take their own values while that step is the last one its sequencer
  played; the knob itself never moves. Add a lock from the step menu (it starts at the
  knob's value), then move its slider.
- **Workstation** (right-click): *Freeze* (CORRUPT writes nothing, BIT FLIP still does),
  *Mutate* per sequencer (mutate once gentle / strong, reverse, invert voltages, drift),
  *Snapshots* (8 slots saved with the patch, besides the BUFFER; recall now, on the next
  step or on the next bar, when SEQ1 is back at step 1). Every step edit, mutation,
  clear and recall is one **Ctrl+Z** undo step; undo restores the sequence without moving
  the play heads.
- **ENGINE column** (2.1): per source, the engine name (click it to step through Off,
  Internal, External, VA, FM, Modal, Wavetable) and two **macro** knobs with CV jacks below
  in the patchbay (1A / 1B / 2A / 2B CV, 5 V = the whole swing, added to the knob). A macro
  is an offset on the stored setting; at 0 the engine plays exactly as set in the menu. The
  label under each knob names what it moves on that engine:

  | Engine | MACRO A | MACRO B |
  | --- | --- | --- |
  | VA | pulse width (±45 %) | wave (steps sine, triangle, saw, pulse) |
  | FM | modulator index (the operators that are not carriers) | feedback |
  | Modal | brightness | decay |
  | Wavetable | position | (nothing) |

  Every engine setting (wave, pulse width, FM algorithm, feedback, ratios, levels and
  decays, modal material, modes, decay, damping, brightness, inharmonicity, wavetable
  position) and CHARACTER are parameters, so presets and agents reach them; MIDI-Map
  and host mapping learn the panel controls (engine switches, macros). A step can lock
  either source's engine and both macros (*Add lock*), so one sequence can switch a slot
  from FM to modal on a single step. The patch still stores the settings as 2.0 did, so
  d0pe.labs 2.0 opens a 2.1 patch and a 2.0 patch loads into the new parameters.
- **Right-click**: sequencer mode (MINOTAUR / Classic), BIT FLIP jack behaviour, unipolar
  CV, sources (the same parameters as the ENGINE column; Off / Internal / External / **VA**: sine, triangle, band-limited saw or pulse
  with pulse width; **FM**: 4 operators A–D in 6 algorithms with feedback on the top one,
  each with a ratio, a level or index, and a decay restarted by every step; per slot, and
  thru-zero FM from MOD still reaches a VA or FM slot 1; **Modal**: 8–32 resonators shaped
  as a string, bar, membrane, bell or glass, with decay, damping of the highs, brightness
  and inharmonicity, struck by every played step; its EXT jack excites it continuously, so
  another module can make it sing; **Wavetable**: 8 built-in frames or a WAV / Serum table
  you load, band-limited per octave, with a frame position; the built-in frames are
  cosine-phased and peak-normalised as in FDAM, so a spiky frame such as Square plays
  quieter than the sine), CHARACTER (Clean /
  Analog / Worn), a new analog
  unit, oversampling, mixer curve, folder model, FM tracking, MOD range, full CV range,
  filter on to high-pass, equal-power blend, limiter, clear, reseed.
- **Factory presets** (right-click → Preset): 01 Bass line, 02 Folded lead, 03 FM bells, 04 Noise
  kit (a drum kit from one voice: snare and hat steps lock the levels, tone and decay),
  05 Labyrinth classic (Classic mode, LFO-range MOD, full CV range), 06 Slow drift, 07 Locked
  groove (a cutoff lock on every step), 08 Ring chaos (CHAIN, CORRUPT above noon). They load
  their own sequence, not the random future: each copy mutates its own way. Generated by
  `tools/make_presets.cpp`, checked by `tests/test_presets.cpp`.
- **Agents (RackMCP)**: vcv-lab ships a MINOTAUR adapter (every knob, jack and switch with its meaning) and the recipes `minotaur_link_clocked` and `minotaur_to_live`. Engines are plain `set_parameter` operations since 2.1: source 1's block starts at paramId 50 (50 engine, 51/52 macros A/B, then VA, FM, modal and wavetable settings), source 2's at 76, CHARACTER is 102. Steps are edited through the menu by path, e.g. `Edit steps` > `SEQ1 (top row)` > `Step 5` > `Gate`, `Stored voltage`, `Probability`, `Ratchets`, `Locks`; each change is one undo step.
- **MIDI input** (right-click → MIDI input: driver, device, channel): MIDI clock drives the
  steps (6 pulses per step) while it runs and for 5 s after it stops, a patched CLOCK jack
  still wins; Start resets and runs, Continue runs, Stop stops (the RUN button follows);
  song position 0 resets; a note-on sets the quantizer root.

## License

GPL-3.0-or-later.
