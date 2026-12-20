# Labyrinth reference ledger (M0)

Every control, jack, normal, scale and transport command of the Moog Labyrinth that
MINOTAUR's reference modes reproduce, with where the manual says it.

**Source:** Moog Music, *Labyrinth User Manual* (2024), the official PDF linked in
[IMPLEMENTATION_SPEC.md §18](IMPLEMENTATION_SPEC.md). Page numbers below are the printed
page numbers. Signal flow figures: p. 58 (control) and p. 59 (audio).

Tags:

- **[REF p.N]**: stated in the manual on page N (or drawn in a figure there).
- **[MEASURE]**: the manual does not say; a real unit would settle it. MINOTAUR's choice is
  written next to it and marked **[EXT DEFAULT]**: a software decision, not a hardware fact.
- **[EXT]**: MINOTAUR-only behaviour, off in reference modes.

Nothing here is decoded from firmware or circuits. Labyrinth-compatible means the same
topology, controls and state transitions, not the same analog curves.

**Scope.** This ledger describes the starting point and MINOTAUR's *Classic* modes. It is
not MINOTAUR's target: where the hardware is limited, or the manual is silent, MINOTAUR's
own modes (the default) design the better digital behaviour and offer it as an option. The
[MEASURE] items below matter only for Classic mode.

## 1. Corrections to the implementation spec

Reading the manual and its figures against IMPLEMENTATION_SPEC.md v0.1.0 found these. The
code follows this ledger where they differ.

| # | Spec says | Manual shows | MINOTAUR does |
| --- | --- | --- | --- |
| C1 | §4.2: BIT FLIP jack default `EDGE_FLIP` (one flip per high interval) | p. 43/44: "flips the state of the current bit located at the write head **if input is high**". p. 15: holding the BIT FLIP *button* while running "will flip every on bit off and every off bit on". p. 58: `NEW BIT = LAST BIT XOR (BIT FLIP button OR BIT FLIP jack OR corrupt)`, a level combined at the write. | Default `LEVEL_AT_WRITE`: the jack is sampled (Schmitt) at every write-head step; while it is high every step flips. `EDGE_FLIP` stays as an option. |
| C2 | §4.1 steps 3–4: apply BIT FLIP, then CORRUPT, separately | p. 58: the flip request and CORRUPT's random bit are ORed into **one** XOR | A manual/jack flip and a CORRUPT bit flip on the same step flip the bit **once** (they don't cancel). |
| C3 | §6.2 table numbers scales 0–15 with no LED mapping | p. 38 + p. 15 ("set to the scale of bit number 3 in SEQ1, which indicates a major scale") + preset notes p. 48–53 ("#1 Unquantized", "#4 Pentatonic", "#9 Hirajoshi", "#12 Maj13", "#13 Minor 7th", "#15 Hang Drum") | Unquantized is mode **#1 on SEQ1 bit 1**; Quads is #16 on SEQ2 bit 8. The p. 38 table *prints* Unquantized without a bit and a blank "2, 8"; the text extraction shifts it, the cross-references don't. MINOTAUR's ID = manual number − 1, so the spec's 0–15 order stands. |
| C4 | §2.1: BUFFER saves "bit states, lengths, quantization, write offsets and chain status" | p. 35 lists exactly those; **stored CVs and rotation are not listed**. p. 17: recall "instantly reload[s] the sequence". | BUFFER also saves the stored CVs and the rotation (otherwise recall can't give back the melody). [MEASURE] whether hardware keeps CVs. |
| C5 | (not in spec) | p. 46: global setting "RESET IN also recalls the BUFFER" | Option `resetRecallsBuffer` (default off, like the hardware's red default). |
| C6 | (not in spec) | p. 47: Note On while the sequencers are stopped **also fires a trigger** (play it like a keyboard) | Implemented (M3, MIDI). |

## 2. Sequencers [REF pp. 11, 13–18, 35–38]

### 2.1 Data

| Item | Fact | Ref |
| --- | --- | --- |
| Positions | 8 per sequencer ("bits"), each ON (red LED) or OFF | p. 11 |
| Stored CV | When a bit flips ON, a new random voltage in −5…+5 V is stored at it | p. 11, 14, 36 |
| OFF→ON again | Makes a **new** voltage; other bits keep theirs | p. 15 |
| OFF bit's CV | Not stated whether it is kept | [MEASURE] — kept (stored, not output as trigger) [EXT DEFAULT] |
| Random distribution | "completely random voltage between −5 and +5 volts" | p. 15; distribution/resolution [MEASURE] — uniform float [EXT DEFAULT] |
| Factory content | Sequencers ship pre-populated | p. 13; content [MEASURE] |

### 2.2 Heads and transport

| Item | Fact | Ref |
| --- | --- | --- |
| Play head | Green LED; a trigger is output when it reaches an ON bit | p. 11 |
| CV out | The voltage stored at the **play head** bit, × CV RANGE, then quantized | p. 44 |
| Write head | Red LED flashing with the clock; same position as the play head by default | p. 11 |
| Write offset | BIT SHIFT + ADVANCE moves the write head +1 relative to the play head; BIT SHIFT + ADVANCE + RESET returns it to the play head | p. 37 |
| RESET (button and jack, summed) | Play heads to bit 1; the write head keeps its offset | p. 36, 45, 58 |
| ADVANCE | Moves play **and** write heads of both SEQs one bit; disabled while running | p. 36 |
| RUN/STOP | Starts/stops both; **no reset** on stop or start | p. 34 |
| After RESET, first clock | Not stated | [MEASURE] — plays bit 1 (never skips it) [EXT DEFAULT] |
| After ADVANCE (stopped), first clock | Not stated | [MEASURE] — plays the bit the head stands on [EXT DEFAULT] |
| LENGTH | Each press −1: 8→7→…→1→8; LENGTH + RESET = 8 | p. 15, 35, 37 |
| BIT SHIFT | Rotates the sequence one bit to the right inside LENGTH; bit LENGTH wraps to bit 1 | p. 15, 35 |
| BIT SHIFT + RESET | Rotates back to the original positions | p. 15, 37 |
| Rotate-back after LENGTH changed | Not stated | [MEASURE] — rotation history restarts at each length change [EXT DEFAULT] |
| BIT FLIP button | Flips the bit at the write head (ON→OFF or OFF→ON) | p. 35 |
| BIT FLIP held while running | Every bit the write head passes flips | p. 15 |
| Button pressed between clocks while running | Not stated | [MEASURE] — latched, applied at the next write step [EXT DEFAULT] |
| BIT FLIP jack (0…10 V) | Flips the write-head bit "if input is high" | p. 43–44, see C1 |
| Jack threshold | Not stated | [MEASURE] — Schmitt 1.0 V / 0.2 V [EXT DEFAULT] |
| Trigger / clock pulse widths | SEQ TRIG 0…+5 V, CLOCK out 0…+5 V; widths not stated | p. 44–45; widths [MEASURE] — 1 ms [EXT DEFAULT] |

### 2.3 CORRUPT

| Item | Fact | Ref |
| --- | --- | --- |
| Where | At the write head as it passes (each step) | p. 11, 16, 36 |
| Fully CCW | Nothing changes; the sequence loops | p. 11, 36 |
| CCW → noon | Only stored CVs change, probability rising to "around 25%"; **only bits that are ON** | p. 16 |
| Noon → CW | CV change 25% → "about 50%"; bit flips 0% → "near 50%" | p. 16 |
| Curve between landmarks | Not stated | [MEASURE] — piecewise linear through the landmarks (spec §5.1) [EXT DEFAULT] |
| Bit flipped ON by CORRUPT | Gets a new voltage (any OFF→ON does) | p. 11 |
| Bit + CV in the same step | Not stated | [MEASURE] — a bit that flips does not also take a CV renewal; independent draws [EXT DEFAULT] |
| Read vs write same step | Not stated | [MEASURE] — write before read: the play head sees the change on the same step [EXT DEFAULT] |

### 2.4 CHAIN SEQ

| Item | Fact | Ref |
| --- | --- | --- |
| What | One shared sequence of up to 16 steps; both play heads traverse it | p. 18, 35 |
| On chaining | Play heads are set in phase | p. 18 |
| Independence | Separate CLOCK inputs, separate CV RANGE, offsettable heads: "two 16-step sequencers that share steps" | p. 18 |
| BIT SHIFT 1 (chained) | Rotates all SEQ1+2 bits together | p. 35 |
| BIT SHIFT 2 (chained) | Moves the SEQ2 play head once (changes the offset) | p. 35, 37 |
| BIT SHIFT 2 + RESET (chained) | Snaps SEQ2's play head to SEQ1's | p. 37 |
| Chained length | Not stated (only "up to 16") | [MEASURE] — LENGTH1 + LENGTH2 [EXT DEFAULT] |
| Write heads in the chain | Not stated | [MEASURE] — each head keeps its own write offset and CORRUPT; on a shared sample SEQ1 writes first (spec §4.1) [EXT DEFAULT] |

### 2.5 BUFFER

| Item | Fact | Ref |
| --- | --- | --- |
| Save | Hold ~1 s, all LEDs flash green | p. 17, 35 |
| Recall | Short press, immediate | p. 17 |
| Slots | One; holds both SEQs | p. 17 |
| Contents | Bit states, quantization mode, write offsets, lengths, CHAIN status | p. 35, 37; see C4 |
| Clear | Hold BUFFER + RESET 1 s: clears bit states, quantization mode and write offsets | p. 13, 37; whether the quantizer goes to Unquantized or the factory Major [MEASURE] — Unquantized [EXT DEFAULT] |

### 2.6 Quantizer [REF pp. 11, 16, 36, 38, 47]

One global setting for both SEQs. CV RANGE attenuates **before** the quantizer (p. 11, 36).
Changed with SEQ1 BIT SHIFT + BIT FLIP (+1) / + LENGTH (−1), shown as a red LED among the
16 (p. 16, 37). Factory: Major (p. 16). Each voltage "is mapped to the closest note in
that scale" (p. 16).

| ID | Manual # | LED | Name | Intervals used | Basis |
| --: | --: | --- | --- | --- | --- |
| 0 | 1 | SEQ1 bit 1 | Unquantized | — | REF |
| 1 | 2 | SEQ1 bit 2 | Chromatic | 0 1 2 3 4 5 6 7 8 9 10 11 | REF (standard) |
| 2 | 3 | SEQ1 bit 3 | Major | 0 2 4 5 7 9 11 | REF (standard) |
| 3 | 4 | SEQ1 bit 4 | Pentatonic | 0 2 4 7 9 | major pentatonic [EXT DEFAULT] |
| 4 | 5 | SEQ1 bit 5 | Melodic Minor | 0 2 3 5 7 9 11 | REF (standard, ascending form) |
| 5 | 6 | SEQ1 bit 6 | Harmonic Minor | 0 2 3 5 7 8 11 | REF (standard) |
| 6 | 7 | SEQ1 bit 7 | Diminished 6th | 0 2 4 5 7 8 9 11 | Barry Harris major 6th-diminished [EXT DEFAULT] |
| 7 | 8 | SEQ1 bit 8 | Whole Tone | 0 2 4 6 8 10 | REF (standard) |
| 8 | 9 | SEQ2 bit 1 | Hirajoshi Pentatonic | 0 2 3 7 8 | one of several published forms [EXT DEFAULT] |
| 9 | 10 | SEQ2 bit 2 | 7 Sus 4 (1 4 5 ♭7) | 0 5 7 10 | REF (degrees printed) |
| 10 | 11 | SEQ2 bit 3 | Major 7th (1 3 5 7) | 0 4 7 11 | REF |
| 11 | 12 | SEQ2 bit 4 | Major 13th (1 3 5 6 7 9) | 0 2 4 7 9 11 | REF degrees; 9 folded into the octave [EXT DEFAULT] |
| 12 | 13 | SEQ2 bit 5 | Minor 7th (1 ♭3 5 ♭7) | 0 3 7 10 | REF |
| 13 | 14 | SEQ2 bit 6 | Minor 11th (1 ♭3 4 5 ♭7 9) | 0 2 3 5 7 10 | REF degrees; 9 folded [EXT DEFAULT] |
| 14 | 15 | SEQ2 bit 7 | Hang Drum Tuning | 0 2 3 5 7 8 10 | D "Kurd"/Integral hang pitch classes [EXT DEFAULT] |
| 15 | 16 | SEQ2 bit 8 | Quads Tuning (Minor 3rds) | 0 3 6 9 | REF |

[MEASURE]: tuning reference, whether 9ths sound an octave up, tie rounding (MINOTAUR: the
lower note), and whether 0 V maps to the root (MINOTAUR: yes; manual p. 15: with CV RANGE
at zero the VCO plays its FREQUENCY setting, "the root note … in the center").

**Root (MIDI):** Note On on Labyrinth's channel transposes the root of both quantized CVs
when the quantizer is not Unquantized (p. 47). MINOTAUR: output += (note − 60)/12 V
(note 60 = no transpose) [EXT DEFAULT].

## 3. Clock and MIDI [REF pp. 34, 43–47, 58]

| Item | Fact | Ref |
| --- | --- | --- |
| Internal clock | TEMPO; clocks both SEQs | p. 35 |
| TEMPO range | Not stated | [MEASURE] |
| CLOCK 1 jack | SEQ1 clock; internal (or MIDI) clock normalled to it | p. 43 |
| CLOCK 2 jack | SEQ2 clock; **the CLOCK 1 jack's signal** is normalled to it | p. 44 |
| Precedence | Patched CLOCK jack > MIDI clock > internal | p. 47 |
| MIDI clock | Any clock pulse switches the master clock to MIDI; back to internal after 5 s without one | p. 45, 47 |
| MIDI clock division | 24 PPQN in; division 1–16 set by SEQ2 BIT SHIFT + BIT FLIP/LENGTH | p. 37, 47; what each division value means [MEASURE] |
| MIDI Start | Resets and starts | p. 47 |
| MIDI Stop | Stops | p. 47 |
| MIDI Continue | Starts without reset | p. 47 |
| Song Position | Only 0:00 is honoured: resets | p. 47 |
| MIDI channel | Boot with CHAIN SEQ held; OMNI default | p. 37 |
| CLOCK out | The internal clock, or MIDI clock if present | p. 45 |
| RESET jack | Rising edge; global option: also recalls BUFFER | p. 45, 46 |
| CV out polarity | Global option: bipolar ±5 V (default) or unipolar 0…+5 V | p. 46; unipolar mapping [MEASURE] — (v + 5)/2 [EXT DEFAULT] |

## 4. Voice [REF pp. 25–34, 58–59]

| Block | Fact | Ref |
| --- | --- | --- |
| VCO | Sine, ~20 Hz–~5 kHz; FREQUENCY + EG1 AMT (bipolar) + SEQ1 AMT (full = follows the quantized SEQ1 at 1 V/oct, "QTZ") + 1V/OCT jack (summed) | p. 25, 39 |
| MOD VCO | Triangle, low frequencies to ~1.3 kHz; FREQUENCY + EG1 AMT + SEQ2 AMT + 1V/OCT jack | p. 26, 40 |
| MOD VCO FM AMT | MOD VCO → VCO **thru-zero** FM, keeps the VCO's pitch centre | p. 19, 26 |
| M VCO SYNC | Resets the MOD VCO "when the gate is high" (0…5 V) | p. 39; edge vs hold-in-reset [MEASURE] |
| RING MOD | VCO × MOD VCO | p. 27 |
| NOISE | Variable tone (dark ↔ bright) | p. 28 |
| MIXER | VCO, MOD VCO, NOISE channels overdrive above noon; **RING does not** | p. 19, 27–28 |
| VCW | Diode-transistor hybrid, smoothed breakpoints; FOLD (CCW = clean) + EG1/CV AMT + SEQ1 AMT (post range and quantizer) + BIAS (bipolar DC) | p. 28–30 |
| VCF | 2-pole state variable; CUTOFF ~20 Hz–~20 kHz + EG1/CV AMT + SEQ2 AMT; RESONANCE to near self-oscillation, does **not** thin the lows; FILTER MODE crossfades LP → BP | p. 22, 30–31 |
| ORDER | PARALLEL: both from MIXER. VCW>VCF: VCF fed from VCW. VCF>VCW: VCW fed from VCF. The serial feed is taken **before** the VCAs. | p. 33, 59 |
| VCW IN / VCF IN | Jacks sit **after** the ORDER switch: a patched jack replaces whatever ORDER would feed that processor | p. 59 |
| VCAs | One per path, both normalled to EG2; VCW VCA CV / VCF VCA CV (0…+8 V) each break their own normal | p. 33, 41–42 |
| BLEND | Crossfades VCW-path VCA ↔ VCF-path VCA; BLEND jack sums with the knob | p. 32, 40 |
| VOLUME | Sets both the ¼" out and the VCA jack (±5 V) | p. 32, 40 |
| EG1, EG2 | Decay only, no attack, ~10 ms to >5 s; outputs 0…+8 V | p. 34, 41–42; curve [MEASURE] |
| EG TRIG MIX | CCW: SEQ1 triggers at 100% velocity, SEQ2 suppressed; CW the reverse; noon equal | p. 34; levels in between and at noon [MEASURE] — each side min(1, 2·share), both 100% at noon [EXT DEFAULT] |
| TRIGGER (button + jack, summed) | Triggers EG1 and EG2 | p. 34, 45, 58 |
| EG2 TRIG jack | Rising edge triggers EG2; once patched, TRIGGER and the SEQ mix only reach EG1 | p. 43, 45, 58 |
| FOLD jack | Breaks the EG1 normal; EG1/CV AMT then scales the jack; SEQ1 AMT keeps working | p. 21, 41 |
| CUTOFF jack | Same for the VCF: breaks EG1, EG1/CV AMT scales it, SEQ2 AMT keeps working | p. 22, 42 |
| U MIX | Separate, DC-coupled: U MIX 1 (normal: RING MOD) × U MIX 1 LVL + U MIX 2 at unity → U MIX 1+2. Patching U MIX 1 does **not** change the mixer's ring channel. | p. 32, 42–43, 59 |
| Analog curves (fold, filter cell, overdrive, ring non-idealities, EG curvature) | Not published | [MEASURE] — never claimed |

## 5. Patch bay: 20 inputs, 12 outputs [REF pp. 39–45]

Inputs: VCO 1V/OCT (±5 V), M VCO SYNC (0…5 V), M VCO 1V/OCT (±5 V), BLEND (±5 V), VCW IN
(±5 V audio), FOLD (±5 V), VCW VCA CV (0…8 V), VCF IN (±5 V audio), CUTOFF (±5 V), VCF VCA
CV (0…8 V), U MIX 1 (RING) (±5 V), U MIX 2 (±5 V), EG2 TRIG (0…10 V), CLOCK 1 (0…10 V),
BIT FLIP 1 (0…10 V), CLOCK 2 (0…10 V), BIT FLIP 2 (0…10 V), MIDI (TRS type A), TRIGGER
(0…10 V), RESET (0…10 V).

Outputs: VCA (±5 V), M VCO (±5 V), NOISE (±5 V), MIXER (±5 V), EG1 (0…8 V), EG2 (0…8 V),
U MIX 1+2 (±5 V), SEQ1 CV (±5 V), SEQ1 TRIG (0…5 V), SEQ2 CV (±5 V), SEQ2 TRIG (0…5 V),
CLOCK (0…5 V).

## 6. Status

M0 frozen 2026-12-20. The sequencer rows (§2–3) are what M1 implements and tests; the voice
rows (§4) are M2's. Test IDs and their state: [TEST_MATRIX.md](TEST_MATRIX.md).
