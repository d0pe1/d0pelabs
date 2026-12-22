# MAMA64

A monophonic bass synthesizer and 64-step sequencer for VCV Rack 2, in the d0pe.labs plugin.

![MAMA64 playing its demo bassline into VCV's Scope](docs/img/playing.gif)

**One bassline, several ways of playing it.** Write a sixteen-note figure, then let the
*articulation* of another pattern play it (which steps are short, which slide, which hit
twice), move the accents on their own cycle, change the colour of each note from a voltage.
When the groove clicks, press **PRINT**: the last steps you heard become an ordinary pattern
you can edit and store.

The voice keeps the one-oscillator path of the hardware it starts from: saw and pulse from one
phase, noise or an external input in the mixer, a four-pole ladder, one contour, accent, an LFO,
and the patchbay's 32 functions. The sequencer adds what that hardware cannot do:

| | What it changes | What stays |
| --- | --- | --- |
| **Four read positions** | PITCH, ART (articulation), ACC (accent) and TONE (colour) each pick their own step: follow the master step, run free at their own length and rate, or follow a voltage | one note at a time, one gate |
| **Borrowing** | any lane can read another of the 64 patterns | the pattern you play |
| **Locks** | up to eight knob settings per step (cutoff, wave, resonance, ...) | the live knobs on every other step |
| **PRINT 64** | the last 8 / 16 / 32 / 64 steps as played become a pattern | the bank, until you STORE |

MAMA64 starts from the published functional description of the Moog Mother-32. It is not
affiliated with or endorsed by Moog Music; no Moog code, firmware, circuits or artwork are used,
and nothing here was measured on hardware. The design study is in [docs/DESIGN.md](docs/DESIGN.md);
which choices replace unknowns is in [docs/LEDGER.md](docs/LEDGER.md).

## First sound in one minute

1. Add **MAMA64** and patch **VCA** (bottom right) to your audio output. It plays at once: RUN is
   on and pattern **A1** holds the design study's A-minor bassline.
2. Turn **CUTOFF**, **RES** and the VCF **AMT**. Try the presets (right-click → *Preset*).
3. Load the lane preset *11 Lanes - Borrowed Hands*: ART now reads pattern A2 (seven
   articulations) and ACC reads A3 (five accents) while PITCH keeps A1's sixteen notes. The same
   notes land differently on every pass; the four coloured marks under the steps show where each
   lane read.
4. When you like what you hear, press **PRINT**, switch **AUDITION** on to hear the print, pick
   a slot with **INTO** and press **STORE**.

## Panel

### Voice (top row)

| Control | Notes |
| --- | --- |
| VCO: FREQ, WAVE, PW | ±1 octave; SAW or PULSE (locks can blend between them); pulse width 2–98 % |
| VCO MOD: EG/LFO, FREQ/PW, AMT | the EG side is replaced by the **VCO MOD** jack when patched; up to 2 octaves |
| LFO: RATE, WAVE | 0.1–350 Hz, about 600 Hz with CV (1 V/oct); TRI or SQ feeds both mod selectors |
| MIX | VCO ↔ noise; **EXT AUDIO** replaces the noise side only (the NOISE jack keeps running) |
| VCF: CUTOFF, RES, MODE | 20 Hz–20 kHz, ladder; LP self-oscillates near the top; CLASSIC HP brings bass back with resonance (how much: HP RET), CLEAN HP rejects it |
| VCF MOD: EG/LFO, −/+, AMT | independent of the VCO modulation |
| EG: ATTACK, DECAY, SUSTAIN | 0.5 ms–8 s; SUSTAIN ON holds while the gate is high and releases with DECAY |
| VCA, VOLUME | EG or ON (a drone; the EG stays free for modulation) |
| GLIDE | the slide time for steps marked *glide* (0–2 s) |
| VC MIX | the DC utility crossfader: MIX 1 (normal 0 V) → MIX 2 (normal +5 V) |
| DRIVE | how hard the ladder is driven |
| ACCENT →VCF, →VCA | accent reaches brightness and level separately (42 ms) |

### Time and transport (second row)

| Control | Notes |
| --- | --- |
| BPM | 20–300; the **TEMPO** jack adds to it when its role is TEMPO CV |
| STEP, PAIR, SWING | step length and swing pairs, each from 2/1 to 1/64 in straight, dotted (.) and triplet (T) lengths; SWING is the share of the pair given to its first half (50 % straight). A new STEP resets PAIR to it |
| ORDER | forward, reverse, pendulum (no doubled ends), random |
| TEMPO JACK | TEMPO CV, ADVANCE (each edge plays a step), CLOCK (pulses per quarter), ADDRESS (the voltage picks the step) |
| CLOCK IN / OUT | the **CLOCK** jack as PPQN or ADVANCE, its PPQN (1–14, 24, 48); clock out PPQN, swung or straight. The light shows WAIT when an external clock stops |
| RUN, RESET, HOLD, MUTE | RUN/STOP and RESET also as jacks; the latest action wins. HOLD repeats the current step; MUTE keeps advancing silently |
| TRANSP | ±24 semitones, never written into the pattern |
| TEMPLATE | MAMA64, or REFERENCE 32: one linked row, 32 steps, 4 hits at most (switching back restores everything) |
| PATTERN, CHANGE | 64 patterns A1–H8; a change happens AT ONCE or AT END of the pattern |

Clock priority: a patched **ADDRESS** jack wins over a patched **CLOCK** jack, which wins over
the TEMPO jack's role; with nothing patched, BPM runs the sequencer.

### Lanes

Each lane row: **SOURCE** (SELF or another pattern), **READER** (FOLLOW the master step, or FREE
on its own count), **LEN** (0 = the pattern's length), **ROT** (rotation), **RATE** (FREE only:
1/1, 1/2, 2/1, 3/2, ...) and **FREEZE**. Patching a lane's **ADR** jack replaces its reader: the
voltage (±5 V) is read once per step. **RESTS**: KEEP RESTS takes the rests from the master row
even while ART is borrowed; FROM ART takes them from the articulation.

A lane reads its source pattern's own steps, never that pattern's lanes, so two patterns can
borrow from each other. With every lane on SELF / FOLLOW, MAMA64 plays exactly one row.

### PRINT 64

**PRINT** (button or jack) keeps the last 8 / 16 / 32 / 64 steps (**LAST**) exactly as they
played: the note after transpose, rests after conditions and probability, the articulation, the
accent and the locks. The print has no donors left, every lane linked.

- **AUDITION** plays the print instead of the pattern; the bank and the history stay as they are.
- **INTO** picks a slot, **STORE** writes it. An occupied slot asks for a second STORE within
  three seconds. **UNDO** restores the slot as it was (one step).
- By default the first printed step attacks fresh and the last does not tie into the first.
  Right-click to keep the first step's slide (*pickup*) or a wrap-around tie.
- The read-out says when the tempo or swing changed inside the printed window.

### Step editor

Sixteen steps of the selected pattern; click a row of the overview on the left to edit steps
1–16, 17–32, 33–48 or 49–64. Editing never moves playback.

| Gesture | Does |
| --- | --- |
| drag up / down | changes what **DRAG EDITS** says: NOTE, GATE (eighths), HITS (1–8), ACCENT, PROB |
| click | rest on / off |
| Shift-click | tie into the next step (the tie belongs to the step it leaves) |
| Ctrl-click | glide into this step (the glide belongs to the step it enters) |
| Alt-click | the pattern ends here |
| right-click | all of the above, conditions (A:B), and the step's locks |

Each step shows the note, the gate bar (amber when tied), the accent along its top, `/` for glide
in, `>` for tie out, `x3` for hits, conditions and probability, a teal dot per lock, and four
coloured marks where PITCH / ART / ACC / TONE read on the latest step. Every edit is one undo
step in Rack's history.

**Locks** (right-click a step): *Lock X here* stores the knob as it is now, for this step only;
*Cutoff lock offset* sets octaves up or down. Locked steps glide to their values over 3 ms and
the live knob comes back on the next unlocked step.

### Jacks

The 32 functions of the hardware plus timing and lane jacks.

In: EXT AUDIO, MIX CV, VCA CV (adds), CUTOFF, RES, 1V/OCT (adds to the sequence, not to KB),
LIN FM (100 Hz/V), VCO MOD, LFO RATE, MIX 1, MIX 2, VC MIX CTRL, MULT, GATE (fires the contour),
TEMPO, RUN/STOP (high runs), RESET, HOLD, CLOCK, ADDRESS, PRINT, PITCH / ART / ACC / TONE ADR.

Out: VCA, VCF (before the VCA), NOISE, SAW, PULSE, LFO TRI, LFO SQ, VC MIX, MULT 1, MULT 2,
EG (0–7.5 V), KB (pitch with glide), GATE (5 V, or 10 V from the right-click menu), STEP and
END (10 V, 1 ms), CLOCK, ASSIGN 1–4 and the **ASSIGN▪** bus.

**ASSIGN**: click the label above each ASSIGN jack to choose its signal: ACCENT, CLOCK, CLK/2,
CLK/4, RAMP UP, RAMP DN (stepped across ±5 V over the pattern), TRIANGLE (up one pass, down the
next), RANDOM (new value per step), STEP 1. VEL, PRESS, BEND and CC1/2/4/7 come from MIDI on the
hardware; MAMA64 has no MIDI input yet, so they are 0 V. The **ASSIGN▪** cable carries all
sixteen in that order. Right-click → *Accent: CV only* removes the internal accent while ASSIGN 1
is ACCENT, so the accent only leaves through the jack.

## Patches worth trying

- **Borrowed hands.** The lane preset of the same name, then rotate ART (ROT) a step at a time
  and listen through the bar line. PRINT when it clicks; turn the borrowing off in the stored copy
  and fix one bad transition by hand.
- **MINOTAUR picks the colours.** MINOTAUR SEQ2 CV → TONE ADR; TONE's SOURCE on A4 (eight
  cutoff and wave variants). The register scrambles the sound without changing one bass note.
- **FDAM through the ladder.** FDAM OUT → EXT AUDIO, MIX clockwise, VCA ON. FDAM TRIG → GATE: the
  drummer and the filter player are now separate.
- **One clock, two feels.** rackbridge LINK at 4 PPQN → CLOCK (PPQN, 4); swing 61 % on 1/8T
  pairs; CLOCK OUT straight to a percussion module. Leave the once-per-bar RESET out for free
  four-bar phrases.
- **Into RACKTRAVOX.** VCF → RACKTRAVOX's A, FDAM → its PROGRAM, VCA EG; a ramp from ASSIGN into
  RACKTRAVOX's SLOT.

## Under the hood

- **Timing**: every boundary (steps, ratchet hits, gate ends) is placed once from absolute score
  time through the swing map W(x), so rounding never accumulates; onsets land within half a
  sample of the exact time at 44.1, 48 and 96 kHz for every step and swing length. External
  clocks are integrated between pulses and never run backwards; a step on a pulse waits for that
  pulse, and a stopped clock closes the gate after 2.5 periods.
- **Voice**: one phase with a polyBLEP saw and a pulse of any width, 2× oversampled through FDAM's
  ladder and half-band decimator; contour segments snap to their target after their time.
- **The design study reproduces**: the four passes of the design study (straight, swing, borrowed
  articulation, CV colour) come out of the real engine with the same events, sample for sample.
- CPU: about 2.5 % of one core at 48 kHz with the cutoff moving every sample, resonance up and
  locks active.
- Tests run without Rack: `make RACK_DIR=<Rack-SDK> test` (timing 15292 checks, voice 49, lanes
  24, PRINT 27, instrument 23). `tools/render_demo.cpp` renders the study's passes through the
  whole instrument; `tools/mama64_study.cpp` is the original study.

## License

GPL-3.0-or-later, like the rest of the plugin.
