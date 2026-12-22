# GROOVER

Groove from a clock, for VCV Rack 2, in the d0pe.labs plugin.

GROOVER takes a steady clock and a reset and gives you one grooved step stream: a trigger, a
gate and an accent voltage. The feel comes from an **Ableton groove file (.agr)** that you load
from your own disk, or from one of fourteen **swing grooves** built into the module. Three
amounts decide how much of the groove you hear: **TIMING**, **RANDOM** and **VELOCITY**.

Put it between your clock and anything that steps: a sequencer's CLOCK input, a drum voice's
trigger, an envelope. The clock stays straight; GROOVER moves the steps.

## First groove in one minute

1. Place **LINK** and, right of it, **CLOCKS** (both in d0pe.labs). Set one CLOCKS output to
   **x24**.
2. Patch that output into GROOVER's **CLOCK**, and LINK's **RESET** into GROOVER's **RESET**.
   The display says **WAITING FOR CLOCK** until the first pulse, then **RUNNING**.
3. Right-click GROOVER, **Factory swing → Swing 16 62%**.
4. Patch **TRIG** into a drum voice's trigger input (FDAM's, for example) or **GATE** into an
   envelope.
   Every second 16th now comes late.

Any steady clock works the same way; set **CLOCK IN** to its pulses per quarter note.

## Panel

### Display

| Line | Shows |
| --- | --- |
| 1 | The groove's name, or *no groove: straight steps*. |
| 2 | Its base grid, loop length in beats and number of notes. |
| 3 | What the last load did: **LOADED** (green), **LOADED, unknown grid: plays straight** (amber), or why a file was refused (red; see [Which .agr files work](#which-agr-files-work)). A refused file leaves the groove that was playing in place. |
| 4 | **WAITING FOR CLOCK** (amber) until the first pulse after power-up or a reset with no clock running; **RUNNING** after. |

### AMOUNTS

| Control | Range | What it does |
| --- | --- | --- |
| **TIMING** | 0-100 % | How far each step moves toward the groove's note. 0 % is the straight grid, 100 % lands exactly where the groove's note is. |
| **RANDOM** | 0-100 % | Random timing on top: each step moves by up to a quarter of the groove's base grid at 100 % (±31 ms for a 16th grid at 120 BPM). Small amounts are the fine looseness this is for. |
| **VELOCITY** | 0-100 % | How much the groove's note velocities shape **ACCENT**. 0 % gives every step a full accent (10 V); 100 % gives each step its groove note's velocity (127 = 10 V, 64 = 5 V). |
| **CV** under each | +10 % per volt | Added to the knob, the sum held to 0-100 %. |

No step ever moves more than half a step, so steps never swap order, whatever the amounts.
The groove file's own amounts are not used automatically: right-click, **Set the knobs to the
groove's own amounts** copies them onto the knobs (one undo step).

The *Quantize* amount that Ableton grooves carry is read and kept, but does nothing here, on
purpose. In Live it pulls notes that were played off the grid onto it before the groove
applies. GROOVER's steps come from a clock, so they are on the grid already and Quantize would
change nothing.

### STEPS

| Control | What it does |
| --- | --- |
| **CLOCK IN** (click to step) | Pulses per quarter note of the clock: 1, 2, 3, 4, 6, 8, 12, 16, 24, 32, 48, 64 or 96. These are the CLOCKS rates from x1 up. |
| **LENGTH** (click to step) | Step length: 1/4, 1/8, 1/8T, 1/16, 1/16T or 1/32. |
| **GATE** | Gate length, 1-100 % of a step. |

Changing CLOCK IN or LENGTH while running keeps your place: the next step is the one that was
coming, or the first step of the new length after it. Nothing is replayed and no steps burst
out.

### Jacks

| Jack | |
| --- | --- |
| **CLOCK** | Steady pulses (rising edge above 1 V). The module measures the time between pulses and predicts between them, so a step the groove pulls *earlier* than its grid point still comes early. |
| **RESET** | Beat 1: the next step is the groove's first. A clock pulse arriving with the reset, or within 1 ms after it (LINK sends both together), is the same downbeat. With no clock running, a reset only arms the module, and the next pulse is beat 1. |
| **TRIG** | 1 ms, 10 V trigger per step. |
| **GATE** | 10 V for GATE's share of the step. When one gate runs into the next step, the gate drops for one sample first, so the next module sees a new edge. |
| **ACCENT** | 0-10 V, set on each step and held until the next. |
| **WAIT** light | Waiting for the first pulse. |
| **STEP** light | Flashes on each step. |

If the clock stops for more than two and a half pulse periods, GROOVER closes the gate and
waits. When the clock comes back it carries on with the next step due, rather than firing the
steps it missed.

## Grooves

### Loading your own

Right-click, **Load groove (.agr)…**, and pick a file. Ableton Live keeps its library of
grooves in the *Grooves* folder of its Core Library (on Windows, for Live 12 Suite:
`C:\ProgramData\Ableton\Live 12 Suite\Resources\Core Library\Grooves\`). A groove you extract
from a clip in Live and save from the Groove Pool is an .agr file too.

**The patch keeps the groove itself, not the path to the file.** A patch you send to someone
plays the same, without the file. The file name is kept only to show where it came from.

### Which .agr files work

| File | Result |
| --- | --- |
| A text (XML) .agr, as Live 9 to 11 and many Live 12 grooves are | **LOADED** |
| An .agr whose base grid GROOVER does not know | **LOADED, unknown grid: plays straight**. Its velocities and amounts are kept; its timing cannot be placed. |
| A binary .agr (starts with the bytes `ab 1e 56 78`) | **UNSUPPORTED: binary .agr format**. This format is not published, and GROOVER does not read it. |
| A gzip-compressed .agr | **UNSUPPORTED: compressed .agr** |
| Anything else, or an .agr without notes | **PARSE ERROR: …** with the reason (*empty*, *not xml*, *no groove*, *no notes*) |
| A groove with more than 4096 notes or a loop longer than 4096 grid steps | **REJECTED: …** |

In the Live 12 Suite Core Library (checked 2026-12-22), 116 of the 219 grooves are text and
load; 103 are binary. All of *Swing/Basic*, *Swing/SP 1200* and most of *Style* and *Utility*
load; *Swing/Logic*, *Swing/Notator* and most of *Percussion* are binary; *Swing/MPC* is mixed
(14 of 23 load).

The grooves GROOVER can use are the ones made of a base grid (1/4 to 1/32, triplets included),
a loop and notes. Each step finds the groove note nearest to its grid point within half a grid
step, and moves toward it.

### Factory swing

Right-click, **Factory swing**: fourteen grooves, defined by nothing but their swing share.
The off-beat of each pair of steps sits at that share of the pair: 50 % is straight, 66.7 % is
triplet swing, 75 % is a dotted feel (the furthest a groove can move a step).

| | 50 % | 54 % | 58 % | 62 % | 66.7 % | 71 % | 75 % |
| --- | --- | --- | --- | --- | --- | --- | --- |
| **Swing 8** (8th grid) | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ |
| **Swing 16** (16th grid) | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ |

They are also in Rack's preset menu (right-click, **Preset**). These presets set the groove
only and leave the knobs alone.

**Clear (straight steps)** removes the groove; the steps are straight with full accent.

## Patches worth trying

- **Swing a whole rack from one place.** LINK → CLOCKS x24 → GROOVER (Swing 16 58%, LENGTH
  1/16) → TRIG into several drum voices. Turn TIMING from 0 to 100 % while it plays.
- **Groove from a drum machine.** Load one of Live's *Swing/SP 1200* or *Swing/MPC* grooves,
  VELOCITY 100 %, ACCENT into a VCA's CV or a drum voice's accent input.
- **Loose hats.** Swing 16 54%, RANDOM 15 %, TRIG into a hi-hat. A slow LFO into RANDOM's CV.
- **Eighths over a sixteenth groove.** LENGTH 1/8 with a 16th groove: each step reads the
  groove at its own position, so you hear the groove's feel at half the density.

## Under the hood

The engine is header-only C++ in `dsp/include/groover`: `agr.hpp` reads .agr files (numbers
parsed without the C locale), `analysis.hpp` samples a groove onto its grid, `engine.hpp` turns
pulses into grooved steps, `factory.hpp` builds the swing grooves and `limits.hpp` checks a
groove from outside before use; `src/groove_json.hpp` is the patch format. Files are read and
parsed on Rack's UI thread; the audio thread
takes the result over without allocating. The tests (`make test` from the repo root, or the
commands in the root Makefile) need no Rack and read no Ableton files.

## License

GPL-3.0-or-later, like the rest of d0pe.labs ([LICENSE](LICENSE)).

**No Ableton data is shipped.** GROOVER contains no groove files from Ableton and no data taken
from them. It reads the .agr files you already have, on your machine. The factory swing grooves
are computed from their swing percentage. Ableton and Live are trademarks of Ableton AG;
d0pe.labs is not affiliated with Ableton.
