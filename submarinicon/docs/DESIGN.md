# SUBMARINICON

## Subharmonicon architecture and a dub chord instrument for d0pe.labs

**Design 1.0 · 22 December 2026 · Rack 2 · C++17**  
**Included** · Playable Web Audio study, two stereo renders, shared JS DSP and tests, cross-checked native timing and pitch code.

A 55 Hz A stays in the centre. Above it, a minor ninth hits on one rhythm and a suspended voicing answers on another. Open the filter on one hit, send it to the delay and pull the chord fader down. The answer still moves between the speakers while the bass keeps its place.

That is the first patch. Build toward that performance gesture. Keep the two parent frequencies, their integer divisions and the clocks that made the original interesting. Give the player control over **what each division sounds like, which notes speak together, and which of those events survive in the echoes**.

### Play it now

Open `SUBMARINICON.html` locally in a desktop browser with Web Audio. Start at a comfortable volume. The page has no external assets, build step or network requests.

1. Choose **1 Dividers** and press **Play**. The first stab contains 110, 132 and 165 Hz. The offbeat bass is 55 Hz. Listen through a full four-step cycle.
2. Select **2 Minor 9**. The bass supplies the root. The upper notes become C3, G3, B3 and E4 on the first step. Try Register → Lift 1, then return to Original.
3. Choose **3 Wavetable**, then **4 Unison**. Position chooses the resting spectrum. Sweep Env scan through zero and listen to which part of the stab gets bright. Width and Detune act on the upper voices.
4. Choose **5 Dub sends** and set R3 chord to **Sus 9**. Switch Logic to **One**. On a shared tick both clocks now leave a hole for the return. Select **Any** to fill it again.
5. Turn **Auto** off. Tap **Throw** just before a stab, then pull **Dry stab** to zero. Change the chord. The old chord continues in the delay. Hold T for several sends, or tap T then S to throw a manual stab. SPACE toggles playback.

Scene selection resets the event pattern and recalls its sound, preserving tempo, master level and the existing delay audio. Stop lets the echo decay. Reset returns the next clock to the first step. The five-pass comparison file starts each pass fresh. The recorded arrangement plays about 6 LU louder than the isolated comparison. The browser patch is a playable subset. Part III specifies the larger Rack implementation.

| Label | Reading rule |
|---|---|
| M | Production Subharmonicon manual, printed pages in the text. |
| F | Moog firmware update PDF for 1.1.1, including its 1.1.0 notes. Overrides older descriptions. |
| P | Moog’s Patching With Intention guide, especially the jack chart. |
| U | Measurement or more specific documentation needed. A proposed default never counts as a measurement. |
| D | SUBMARINICON design decision. All proposed panel names and numeric defaults in Parts II and III are D. |
| S | Implemented and exercised study behavior. Its precise scope is listed in Part IV. |

# Part I · Reference instrument

## 1. Two kinds of division [M 6–17, 18–30, 58]

The circuit has six sound sources with two independent parent pitches. Each parent controls two subharmonic pitches. An independent time system divides one stream of ticks into four rhythms. Any rhythm can feed either sequencer or both. A sequencer changes a parent pitch, one or both integer divisors, or a combination. The four rhythm settings and the four pitch divisors are independent in the reference instrument.

This is why a plain octave-down switch loses so much. At parent frequency 660 Hz, the following set is possible across the two groups tuned in unison.

| Denominator | Frequency | Relative to 110 Hz | Musical function |
|---:|---:|---:|---|
| 12 | 55 Hz | 1/2 | A1 bass |
| 6 | 110 Hz | 1 | A2 |
| 5 | 132 Hz | 6/5 | Pure minor third, about 15.64 cents sharp of ET C3 |
| 4 | 165 Hz | 3/2 | Pure fifth, about 1.96 cents sharp of ET E3 |

The upper structure has frequency proportions 10, 12, 15. Two sub outputs from one group alone cannot supply all three divisions simultaneously. Use the other group or an expanded chord slot. Muting the parents in the mixer preserves the tuning reference. For this example tune both parents to **660.000 Hz**, with quantization off. An equal-tempered E5 at A440 is approximately 659.255 Hz.

### 1.1 Audio path

```mermaid
flowchart TD
  A["Parent A phase"] --> A0["A waveform"]
  A --> AD["A1 and A2 dividers"]
  AD --> AW["A sub waves"]
  AD -->|"A1 saw in middle mode"| A0
  B["Parent B phase"] --> B0["B waveform"]
  B --> BD["B1 and B2 dividers"]
  BD --> BW["B sub waves"]
  BD -->|"B1 saw in middle mode"| B0
  A0 --> MIX["Six level controls and mixer"]
  AW --> MIX
  B0 --> MIX
  BW --> MIX
  MIX --> LP["Resonant ladder LP4"]
  F["VCF contour + cutoff CV"] --> LP
  LP --> VCA["Shared VCA"]
  V["VCA contour + level CV"] --> VCA
  VCA --> OUT["VCA out"]
```

Individual wave outputs tap the sources before their mix levels. A sub at zero level can still have a dramatic effect on the parent. Test that before judging the oscillator model.

| Control | Reference behavior | Consequence for a port |
|---|---|---|
| Parent FREQ | Nominal four octaves, middle C to highest piano C, about 262–4186 Hz. Internal sequencer pitch runs into a practical ceiling near 10 kHz. | The ceiling is an approximate analog limitation. Provide a defined digital limit. |
| SUB 1/2 FREQ | Select integer 16 at full CCW through 1 at full CW. Each pitch is parent frequency divided by that integer. | Raising the knob lowers the denominator. Preserve the actual number in tooltips. |
| WAVE up | Parent and both subs square. | External PWM controls pulse width for the square sources. |
| WAVE middle | Parent pulse, both subs saw. First sub saw modulates parent pulse width by default. | Take modulation before the level pot. Inserting a PWM cable breaks this normal, even at 0 V. |
| WAVE down | All three saw. | External PWM has no audible square source here. |
| Six levels | One level per source. Pushing the mix can saturate it. | Do not automatically compensate for the number of open pots in reference mode. |
| Cutoff and resonance | Low-pass ladder, four poles, nominal 20 Hz–20 kHz, capable of self-oscillation. | One loop sees the entire mix, so high levels interact. Calibrate onset separately. |
| Volume | Master output level. | Measure rear output vs front-panel VCA scaling and dependence on Volume before claiming equivalence [U]. |

### 1.2 Envelopes [M 23–25, 28–30, 35, F 5]

There are two independent attack–decay state machines. Each attack spans 1 ms–10 s, each decay 5 ms–10 s. The filter depth is bipolar with zero at centre. The amplifier has its own contour. A trigger completes the attack and starts decay. A continuing gate sustains the peak until release. **Each envelope refuses new triggers during its own attack.** A slow filter swell can continue across many short amplitude articulations.

For a concrete test, set filter attack to 300 ms and amplitude attack to 2 ms. Apply 1 ms triggers 100 ms apart. At 100 and 200 ms, the amp may articulate again while the filter is still rising. A shared retrigger inhibit would lose both attacks. Behavior precisely on the boundary and the shape of an attack restarted during decay require measurement [U].

| EG state | Sequencer | Button and jack |
|---|---|---|
| ON | Accepted sequencer events request both contours. | Manual or external triggers also enter the trigger bus. The manual button acts as a trigger. |
| OFF | Sequencer keeps moving. Steps do not request the contours. | Manual button acts as a gate. External triggers and manual requests remain available at TRIGGER OUT. |
| HELD | Both contours rise and hold at peak. Leaving HELD releases them. | Firmware 1.1.0 ignores the trigger button and jack in this mode. The exact pulse routing to TRIGGER OUT during latch needs a scope [U]. |

### 1.3 Sequencer and pitch [M 17–21, 26–28, 36, 41]

Each four-step lane has bipolar values with centre meaning zero. Both lanes share one octave range selector and one quantizer. Three toggles per lane apply its value to the corresponding parent, first divisor and second divisor independently. All eight routing combinations are useful. A parent-only melody carries its children in fixed proportion. Assigning only SUB 1 changes a denominator with the parent fixed. Assigning both can change the chord colour on every root movement.

- **SEQ OCT** spans ±1, ±2 or ±5 octaves. Long press can force the two output jacks to full ±5 V while the internal routes continue to follow the selected range.
- **QUANTIZE** cycles through free, chromatic equal temperament, diatonic equal temperament, chromatic just intonation and diatonic just intonation. The two “8” indications refer to a diatonic octave including its endpoint. Long press can free both SEQ outputs from quantization while the oscillators remain quantized.
- **FINE TUNE** adjusts the global offset by up to ±50 cents. Hold both OSC assignments to enter, use TEMPO, then exit with QUANTIZE. Persist it. Expose a direct Rack quantity.
- Summed CV lets a slower lane transpose a faster one. VCO 1 pitch input also reaches VCO 2 unless VCO 2 pitch is patched. Only the external cable voltage normals across. Sequencer assignment stays local.
- The example major scale on p. 17 gives ratios 1, 9/8, 5/4, 4/3, 3/2, 5/3, 15/8, 2. That illustration does not settle the chromatic JI table, the 8-mode tonic, tie rounding, or where each contribution is quantized [U].

## 2. Time, clock combination and transport [M 25–30, 34–37, 44, F 1, 4–5]

```mermaid
flowchart TD
  M["MIDI clock"] --> SELECT["Select master"]
  C["Clock jack"] --> SELECT
  T["Tempo"] --> SELECT
  SELECT --> DIV["Four integer dividers"]
  DIV --> A["Routed events for A"]
  DIV --> B["Routed events for B"]
  A --> SA["A step and CLK"]
  B --> SB["B step and CLK"]
  SA --> AG["EG mode and trigger bus"]
  SB --> AG
  H["Button or external trigger"] --> AG
  AG --> F["Filter attack arbiter"]
  AG --> V["Amp attack arbiter"]
```

Master priority is incoming MIDI clock, then the analog clock input, then the internal tempo. The internal knob covers roughly 0.333–50 ticks/s, labelled 20–3000 BPM at one pulse per quarter. MIDI operation yields four master ticks per quarter. MIDI timing clock carries 24 messages per quarter, hence one such master tick per six messages. Keep the source rate and the musical division visible. A raw analog pulse is one tick.

Each RHYTHM knob sets a division from 16 down to 1 as it turns clockwise. Each has two separate routing buttons. A rhythm can be running yet unassigned. The four divisions are parallel. A divided clock can trigger more than one lane on the same tick.

**CC 113** selects OR for values 0–63 and XOR for 64–127. The manual illustrates two simultaneous sources. Exactly one and odd parity differ when three sources coincide. Use an explicit policy and bench-test three and four before labelling either measured behavior. Count clock events on the master tick, never samples spent high on a 1 ms output.

| Gesture | Behavior to preserve |
|---|---|
| PLAY | Start/stop rhythm generators and sequencers. Stop suppresses CLOCK OUT. A rising PLAY jack edge starts, a falling edge stops. The manual button can override the existing gate state. |
| RESET tap | Select step 1 on both, reset rhythm phase, preserve run state. Resume on the next clock if playing. |
| RESET held | Hold step position while assigned rhythms continue requesting articulation. NEXT chooses another held step. Reset the rhythm phase on entry only. |
| NEXT | Manually advance both lanes, normally silent. The manual calls out held reset as an exception. Verify exact manual trigger and CLK behavior there [U]. |
| TRIGGER | Request articulation without advancing, subject to EG state and the individual attacks. |
| Stop, then resume | Keep sequence position. Distinguish a paused clock from a new reset [D for exact phase and first pulse]. |

### 2.1 MIDI and firmware ledger

The reference target is the documented 1.1.1 behavior. Keep the 2020 manual and the 2022 addendum together. Older demonstrations can have a sequencer clock one tick late.

| Message | Meaning | Implementation notes |
|---|---|---|
| Note, running | Transpose active sequence from 1.1.0 onward | Measure note-zero reference, release policy and transpose limits. |
| Note, paused | Play via MIDI | Preserve direct play and pitch bend. Check whether each note transition retriggers [U]. |
| Pitch bend | Added in 1.1.0 | Range unspecified in the release document. Offer ±2 st initially [D]. |
| CC 91 | 0–42 low, 43–85 high, 86–127 last note, last is default | Use the three bands from the release table. Persist priority. |
| CC 4/36, 12/44 | MSB/LSB additive pitch offset for A, B | M 42 gives ±2.5 octaves, distinct from the faceplate span. Verify neutral and exact endpoints. |
| CC 103, 104, 105, 106 | A1, A2, B1, B2 divisor replacements | `16 − floor(value / 8)`. Moving the affected knob reclaims it. |
| CC 23/55, 24/56 | Filter attack and decay | MSB/LSB replacement, return control to the moved knob. |
| CC 28/60, 29/61 | Amp attack and decay | Same takeover rule. |
| CC 113 | Rhythm combination | As above. |
| Channel, transport enable | Configured on hardware via SysEx | Use visible Rack settings. No update protocol required. |

Firmware 1.1.0 also brought sequencer state retention, clock-output alignment, the HELD fix and a top unquantized note of C. 1.1.1 addresses MIDI clock errors, reception on channel ALL and a startup issue with some patches. Do not model those historical faults.

## 3. Complete patch matrix [M 31–37, P 12–15]

Coordinates follow the front panel from top left. The patch guide places CUTOFF at **R4 C4**. The flow of headings in the older manual can mislead here. Each column below is a physical column. I means input and O means output.

| Row | 1 | 2 | 3 | 4 |
|---|---|---|---|---|
| 1 | I VCO 1 | I VCO 1 SUB | I VCO 1 PWM | O VCA |
| 2 | O VCO 1 | O VCO 1 SUB 1 | O VCO 1 SUB 2 | I VCA |
| 3 | I VCO 2 | I VCO 2 SUB | I VCO 2 PWM | O VCA EG |
| 4 | O VCO 2 | O VCO 2 SUB 1 | O VCO 2 SUB 2 | I CUTOFF |
| 5 | I PLAY | I RESET | I TRIGGER | O VCF EG |
| 6 | I RHYTHM 1 | I RHYTHM 2 | I RHYTHM 3 | I RHYTHM 4 |
| 7 | O SEQ 1 | O SEQ 1 CLK | O SEQ 2 | O SEQ 2 CLK |
| 8 | I MIDI IN | I CLOCK | O CLOCK | O TRIGGER |

| Group | Physical reference | Normal or rule |
|---|---|---|
| VCO 1/2 | ±5 V, 1 V/oct | Sum locally. Jack 2 inherits jack 1 until patched, including when a 0 V cable replaces it. |
| SUB | ±5 V | Controls both divisors in that group relative to their own knobs. Measure boundaries, sign and hysteresis. |
| PWM | ±5 V, nominal 1–99% | Overrides first-sub modulation. Apply only to pulse sources. |
| VCA IN | 0–8 V | Adds to the VCA envelope. |
| CUTOFF | ±5 V | Up to ±5 octaves with centred control. |
| PLAY, RESET, TRIGGER, CLOCK inputs | 0–10 V | PLAY reads both edges, RESET uses rising edge and level, TRIGGER and CLOCK detect rises. |
| RHYTHM 1–4 | ±5 V | One voltage per integer selector. |
| MIDI | Type A TRS | In Rack substitute a MIDI device/channel selector with status indication. |
| Six source outs and VCA | Nominal 10 V peak-to-peak | Keep raw wave taps and the final VCA separate. |
| VCF EG, VCA EG | 0–8 V | Positive shapes. Filter polarity acts at its destination. |
| SEQ 1/2 | Within ±5 V | Apply both output exceptions independently. |
| SEQ clocks | 0–5 V | Mark each lane’s events. Width and manual NEXT behavior need measurement. |
| CLOCK | 0–10 V | Selected master, while playing. |
| TRIGGER | 0–5 V, 1 ms | Combined trigger stream subject to EG mode. |

The count is 17 inputs including MIDI and 15 outputs. The rear line/headphone connector is outside these 32. The original matrix has no dedicated external audio input to the mixer. That is a useful addition in Rack.

## 4. Bench questions before making a fidelity claim [U]

Record firmware, sample rate, cable polarity, parent pitch and knob positions. Start with a low resonance, open filter and unpatched inputs. Capture clocks and audio together. Direct levels and spectra need gain calibration. No physical unit was measured for this brief.

| Probe | Record | Separates |
|---|---|---|
| Route /2, /3, /5 to A, then add /7. Switch CC 113. | Compare SEQ A CLK and TRIGGER at two-, three- and four-way coincidences. | Exactly-one vs odd parity, and trigger vs step clock. |
| Pulse RESET at −2, −1, 0, +1, +2 samples relative to an edge. Then hold for six clocks and press NEXT. | Step LEDs, both sequence CVs and clocks, trigger. | First edge, hold, step 1 and manual events. |
| Sweep SUB CV with both knobs centred, then opposite. Repeat while assigning the lane to SUB only. | Frequency plateaux, transitions, hysteresis, out-of-range behavior. | Index offsets vs voltage-to-period conversion. |
| Quantize two small offsets separately and together. Try a negative step either side of C. | Main pitch, sequence jack and both children. | Quantizer order, tonic and lookup tables. |
| Middle waveform, SUB 1 level zero. Patch zero into PWM, then ±2 V. Change /3 to /5 midcycle. | Duty and phase against the raw sub. | Normal depth, polarity, divider phase, latching time. |
| Repeat triggers during two unequal attacks, reattack mid-decay and enter HELD. | Both EG outputs plus trigger jack. | Continuous vs zero restart, ignored pulses, post-latch behavior. |
| Feed centered CC pairs, single MSB then LSB, held chords and bend. Stop and resume MIDI with analog clock present. | Both parents, CLOCK and SEQ CLK with timestamps. | Offset encoding, takeover, note and clock timeout semantics. |
| Six at unity vs one at unity, then close all sources and raise resonance. | VCA out RMS, fundamental, harmonics and onset of self-oscillation. | Mixer gain, feedback, DC offsets and noise floor. |

# Part II · Synthesis first [D]

## 5. Turn each tap into an instrument

The six mixer knobs are the enduring performance interface. Behind each is a slot with an anchor frequency, a note set, a sound engine, an articulation source and a destination. Editing a chord must remain as immediate as moving the old SUB control. Keep the two parent frequencies and four denominators exposed even when a slot is silent.

| Slot | Anchor in DIVIDE | Example in the first dub preset |
|---|---|---|
| A0 | Parent A | Muted. Pitch reference for A1 and A2. |
| A1 | A / 12 | 55 Hz mono bass, independent decay, no sends |
| A2 | A / 5 | Muted in chord scene. Pure minor third in the raw comparison. |
| B0 | Parent B | Muted. With a little level, adds a high attack. |
| B1 | B / 6 | 110 Hz chord root, root omitted from the played contour. Five copies of each of four tones. |
| B2 | B / 4 | Raw fifth in comparison. Optional short auxiliary note or external input. |

**Three top-level presets of the same model**

- **DIVIDE** starts with single notes at all six anchors, one unison copy each, original three-position wave switches, shared EG pair, one driven ladder and one VCA. The four rhythm routes and the six sequence assignments remain visible. Saturation is the sum of the levels. No stereo widening or sends.
- **ENSEMBLE** enables the editors for each slot, two additional contour pairs, local expression and independent upper and low buses. The reference topology remains available as a destination for unexpanded slots.
- **DUB** loads an editable ENSEMBLE preset, with A1 centred, B1 voiced, A and B articulating independently and the stereo delay on an auxiliary send. Offer a one-click **Dry reference** preset and Rack Undo. Preset selection never silently overwrites a user's saved scene.

The special feature is that **a clock can choose the voicing as well as the instant**. A short stab on R2 can put a third above the bass. R3 can replace it with a fourth, still in the same rhythmic phrase. When both arrive together, the performer decides whether to hear a stronger chord, another shape, or the space left by a missing hit.

### 5.1 Keep the musical quantities separate

Each group has a continuous parent pitch in octaves, two integer child denominators and a sequence voltage. Each slot then has its own post-division transpose, cent offset, optional register folding and chord. Calculate these in a fixed order.

1. Read the raw step position `s ∈ [−1,1]` and current range `r ∈ {1,2,5}`. Let `v = s × r`. Keep the raw value. A range change never rewrites the pattern.
2. Build the pitch jack value with `jackA = patchedA ? voltsA : 0` and `jackB = patchedB ? voltsB : jackA`. Apply the jack after panel quantization for unstepped external FM. With a centre offset of 0 V at C4, use `f = 261.625565 × 2^(Q(panel) + assignParent × Qstep(v) + jack + midi + fine/1200)`. Provide the alternate Q-after-sum rule only for bench comparison. Qstep is rooted at zero interval. Q(panel) can use a transposed grid.
3. For each child compute `u = clamp(knob + 0.1 × (SUB_CV + assignSub × v), 0, 1)`. Take `d = 16 − min(15, floor(16u))`. Full CCW maps to 16. The exact centre maps to 8. Use 0.003 of normalized travel as hysteresis on either side of an interior boundary. Host changes to an explicit integer bypass hysteresis. These are engineering defaults for boundaries the manual leaves unspecified.
4. In DIVIDE use `anchor = f / d`. An expanded ratio panel also supports `f × n/d` with n,d from 1 to 32. Simplify the display of equal ratios without moving either knob. Reciprocal flips n and d. A selectable harmonic mode sets d to 1. In Free, use a local 1 V/oct pitch and ignore the parent’s pitch modulation. Save mode per slot.
5. Apply global musical transpose only once. Apply any selected post-division sequence offset to the slot. Apply optional octave fold to the **anchor**, then choose the intervals and unison. For a lower bound L Hz, fold into [L, 2L) with `f × 2^(−floor(log2(f/L)))`. A register change moves every member of that chord together. No automatic folding in DIVIDE.
6. Clamp the main reference parent to a documented model range of 1–10,000 Hz. Evaluate expanded notes as requested in the pitch bus. For audio, fade partial voices between 0.40 and 0.45 times the host rate, mute above this, and keep advancing a finite phase. A sub-audio output can still modulate something else. Provide an optional 12 Hz blocker on the main mix only.

The two SEQ outputs use `outV = (force5 ? 5 : r) × s`, quantized as an interval if enabled for jacks, bounded to ±5 V. They ignore parent pitch, manual MIDI transpose, assign switches, voicing, post transpose and unison. Give them separate raw and processed readings in the editor.

### 5.2 Quantization without losing the undertone series

Represent scales as strictly increasing log2 ratios within one octave plus a wrap endpoint at 1. Search both neighbours with floor-based negative octave handling. Ties choose the lower pitch. Use 2 cents of hysteresis for continuous panel movement, none on new steps. Mute or module reset clears quantizer memory. Never quantize each derived pitch incidentally when the parent is quantized.

| Grid | Proposed entries before octave repetition |
|---|---|
| Free | Identity |
| 12-ET | 0 through 11 semitones |
| 8-ET | 0, 2, 4, 5, 7, 9, 11 semitones |
| 8-JI | 1, 9/8, 5/4, 4/3, 3/2, 5/3, 15/8 |
| 12-JI | 1, 16/15, 9/8, 6/5, 5/4, 4/3, 45/32, 3/2, 8/5, 5/3, 9/5, 15/8 |
| User | 1–64 ascending ratios normalized to an octave, import and validate outside the audio thread |

Treat the JI grids as explicit Rack choices until the bench table is complete. An independent **Tune chord** setting can snap a deliberately selected chord after expansion. Default off. If snapping collapses voices, merge identical snapped notes and retain the strongest level. Preserve unison copies. Show discarded duplicates.

## 6. Chords, inversions and voice leading

Each slot stores a local bank of eight voicings. Each voicing contains 1–8 ordered tones, each with a log2 interval, octave displacement, gain, pan offset, table offset, strum order and optional delay-send weight. Store the original fraction or semitone entry alongside its compiled representation. Keep the anchor as a reference even when no tone at zero is played.

### 6.1 Factory vocabulary

The following browser choices also define Rack fixtures. Semitones are relative to the sounding anchor, including when that anchor is omitted. All interval sets can be edited. A slash in a name is chord nomenclature. Ratios in the last row are literal.

| Shape | Intervals | At A2 |
|---|---|---|
| Single | 0 | A2 |
| Fifth | 0, 7, 12 | A2 E3 A3 |
| Minor 9 | 3, 10, 14, 19 | C3 G3 B3 E4 |
| Minor 11 | 3, 10, 14, 17, 19 | C3 G3 B3 D4 E4 |
| Major 9 | 4, 11, 14, 19 | C♯3 G♯3 B3 E4 |
| Sus 9 | 5, 10, 14, 19 | D3 G3 B3 E4 |
| Minor 6/9 | 3, 9, 14, 19 | C3 F♯3 B3 E4 |
| Dominant 9 | 4, 10, 14, 19 | C♯3 G3 B3 E4 |
| Just minor 9 | 6/5, 9/5, 9/4, 3 | 132, 198, 247.5, 330 Hz |

The musician can change minor 9 to sus 9 with **one voice moving two semitones**. G3, B3 and E4 can continue unaffected. That is a stronger test of the feature than an arbitrary change between dense chords. Changing ET minor 9 to the specified just voicing gives four much smaller shifts. Compare them with Detune at zero before adding width.

**Three voicing operations must stay distinct.**

- **Lift** removes the lowest pitch, adds octaves until it is strictly above the former highest, and inserts it at the top. Repeat for the selected count. On the open minor ninth, C3 must pass E4, so the first lift is C5. This operation is in the study.
- **Invert** raises the bottom pitch by exactly one octave and re-sorts. In the same example C3 becomes C4, between B3 and E4. Negative inversions work from the top. Preserve the tone’s level and table identity with it.
- **Open** adds 0–2 octaves to the odd ranks of the sorted notes, counting from zero. Apply before automatic voice leading. **Drop 2** lowers the second highest by an octave. Display the resulting notes. Never quietly move the bass slot.

### 6.2 Answering by rhythm

For each slot, choose a source for its strike, plus one shape selector. Sources include A, B, an individual R1–R4, the shared trigger bus, external gate, or silent. The selector can follow the panel, per-step memory, a sampled 0–10 V index, or the hit mask of the routed rhythms.

- In the shipped DUB patch, R2 chooses shape 1 (minor ninth). R3 optionally chooses shape 2 (sus ninth). A collision selects R3 once. In ONE mode neither is played on that collision. BOTH selects just the coincidences. This changes rhythm and voicing with no new pitch sequence.
- Expanded editor order is explicit step lock → patched shape address → exact mask match → priority R4 through R1 → slot default. Priority considers only routed, firing bits. Empty entries fall through. A shape address is `min(7, floor(clamp(V,0,10) × 0.8))`. A patched zero actively chooses shape 1.
- The previous shape remains until a successful strike. An advanced rest updates the sequence jack and leaves the decaying voice alone. A gate tie can optionally accept pitch changes without retrigger. Expose a separate **Live edit** option for immediate audition.
- **Learn** samples a polyphonic pitch cable on an edge. In Relative mode subtract the selected anchor voltage. In Lowest mode subtract the lowest valid pitch and store it as zero. Sort, deduplicate within one cent, keep the first eight, report overflow, and leave the previous chord on empty input. Capture the stack before smoothing and detune. Store intervals so transposition remains musical.

### 6.3 Two ways to change shape

**Hit** chooses the whole next chord on its onset. **Lead** retains nearby notes, with an optional 0–250 ms logarithmic glide. Delay playback and any explicitly ringing release voices keep the pitches at which they were recorded.

For Lead, precompute each target note’s candidate octaves within the slot’s range, initially ±1 octave around the explicit voicing. Enforce the low bound above the bass if Bass protect is on. For each old voice and target pick the best candidate by absolute distance in semitones plus 0.35 per octave moved from the explicit register, then 0.10 for a tone-ID change. Exact shared pitches win first. Choose a minimum-cost distinct assignment with deterministic ties by lower old ID, then lower target ID, then lower register. Eight tones permit a bitmask dynamic program with fixed storage. For unequal counts add dummy births or deaths to the shorter side. Keep one distinct target identity per new voice. Restrict exact duplicate targets during validation. Never reorder unison copies independently.

A matched voice keeps phase and modulation state. A birth ramps in for 2 ms. A death uses a bounded 5 ms fade. If the assignment changes while that fade runs, retire the quietest old release first. Chord changes are never allowed to allocate memory in the audio callback.

**Common tones** optionally spares matched notes within one cent from retriggering their local VCA. Their phase continues. A per-voice VCA is required for this. A shared amp envelope will necessarily rearticulate the whole chord. Default to full re-strike for dub stabs. Offer common-tone legato for long washes.

## 7. Sound per slot

In the two groups, A0/A1/A2 and B0/B1/B2 refer to parents and their two children. All six can use different engines. A parent’s pitch and phase state outlive its audio generator, so A0 can be muted or replaced without taking A1 and A2 with it.

| Engine | Pitch contract | First set of controls |
|---|---|---|
| Divide VA | Free-running master, pitch increments divided by the current integer. Respect group wave switch and first-sub PWM. | Wave, PWM source, modulation depth, polarity |
| VA | Per-tone anti-aliased oscillator, independent of reference waveform switch | Sine, triangle, saw, pulse, width, phase restart, sync |
| Wavetable | One bank per slot, per-tone read phase and level-of-detail selection | Table, position, contour depth, note-rank offset, velocity, scan speed |
| PM / FM | Two operators per rendered tone, modulator at ratio or fixed Hz. Use phase modulation for the first implementation. | Ratio, index in radians, index decay, feedback, key scaling |
| Modal | One pitched resonator bank per tone, struck on assignment, optionally excited by external input | Material, strike position, inharmonicity, decay, damping |
| External | Incoming audio already has its pitch. The divider remains available at pitch out and for rhythm. | Mono through, poly voices in, trim, articulation, dry/send |
| Off | No audio. Clock, pitch, modulation and patch outputs that do not depend on generated audio continue. | Set slot level to zero for a pre-mixer raw tap, Off for actual silence. |

Implement Divide VA, VA, wavetable, off and external in the first Rack instrument. Keep PM and modal as additional engine IDs and deliver them after their tests pass. No concept requires forcing a user through a particular synthesis engine.

### 7.1 Waveform and phase

At oversampled rate F, let `δ = f_parent / F`. For constant d a reference child can be represented by `frac((masterCycle mod d + masterPhase)/d)` when initialized together. For live d changes integrate `δ/d` instead, preserving child phase. Follow the same parent increment even under rapid FM. Never compute `frac(masterPhase/d)` in isolation. That repeats only the first fraction of a cycle.

Use double phase, wrap via subtraction of floor, keep state per rendered oscillator and integrate pitch in log2 before converting to Hz. A MIDI note, step or oscillator mute never resets phase in DIVIDE. In DUB, offer Free, Fixed and Seeded restart. Restart newly struck bank voices only. A 2 ms entry ramp prevents discontinuities and a separate phase seed per tone avoids identical unison starts. Keep PRNG streams independent of rhythm probability.

Saw at phase p is `2p − 1` with BLEP correction at wrap. Pulse compares p with duty and corrects both edges. For the middle shape compute the sub saw before the parent pulse. Start at `duty = clamp(0.5 + 0.39 × subSaw, 0.01, 0.99)` internally and `clamp(0.5 + 0.098 × PWMvolts, 0.01, 0.99)` externally. Measure internal depth and phase [U]. A moving duty crossing can create an extra edge. Evaluate the signed phase-minus-duty trajectory at substeps, insert bandlimited edge corrections at actual crossing times, and test downward as well as upward motion.

### 7.2 Wavetable as a chord instrument

The chord has **one macro position and multiple locations in the table**. For sorted tone i of N, use `rank = N == 1 ? 0 : 2i/(N−1) − 1`. In normalized frames,

```text
scan  = position + 0.1 × cvDepth × positionVolts + envAmount × voiceEnvelope
frame = clamp(scan + rank × spread + toneOffset[i] + copyOffset[j], 0, 1)
```

Neutral spread uses the same spectrum everywhere. At positive spread, darken the lowest note and give the upper extensions more partials. A snappy positive envelope can start on a hollow metallic frame and fall into a soft organ. At negative scan the attack is soft and the upper chord blooms during the decay. Leave the low slot at a stable spectrum.

Use a cyclic frame bank with wrap guard, interpolate samples in phase, then frames, then band limits. For a table with H maximum harmonics, choose `level = clamp(1 + log2(H × |f| / (0.44 Fs)), 0, L−1)` as a conservative starting policy. Interpolate with its coarser neighbour, duplicating the last level at the end. Use host Fs for the destination band edge even in an oversampled path. Restrict fast position modulation near Nyquist and test sidebands with a moving scan. Mip selection alone cannot bandlimit every cross-modulation product.

Reuse FDAM’s WAV import and mip construction. Build from immutable input on a worker. Swap only validated banks with preallocated retirement on the audio thread. Avoid a last shared reference deleting a bank in process. Fade between old and new banks for 5 ms. Store a portable reference, frame length and content hash. On missing files retain pitches and substitute a named built-in wave with a visible warning.

### 7.3 Unison belongs above the bass

Use odd counts 1, 3, 5, 7 per chord tone. For copy j, `x = 0` at one copy, otherwise `x = 2j/(U−1) − 1`. Detune is the outer deviation in cents. Compute `f_j = f_i × 2^(x × detune/1200)`. The middle copy is exact. Use `pan = clamp(tonePan + width × x, −1, 1)` and constant-power gains `sqrt(1−pan)` and `sqrt(1+pan)` with unity at centre.

- Start U=5, width 0.78, spread ±8 cents. Keep the A1 bass at U=1, pan 0, fixed fundamental. A new copy inherits the tone's envelope and begins at a deterministic phase offset.
- Normalize by the square root of the sum of squared per-copy weights and trim for a correlated peak. When detune and per-copy offsets are zero, use a single coherent copy for centred playback to avoid phase cancellation. Width alone must not make a nearly identical signal vanish in mono.
- Use Bass protect on the chosen bass **slot**. If it is disabled, allow all six slots to unison. A separate optional mono crossover acts only in the main output path. Never high-pass low-rate pitch, source or CV buses.
- A sensible first stack is 1 bass oscillator and 4 × 5 upper oscillators. Expanding everything to 6 × 8 × 7 is 336 oscillators per instance before polyphony or oversampling. Use the capacity rule in section 11.2. Store requested and effective copy counts separately in the display.

### 7.4 Other engines and external oscillators

**PM.** Begin with `sin(2πp + I × sin(2πm + b × previousMod))`, ratio from 1/8 to 16, I from 0 to 8 radians, b from 0 to 0.8, 1–2000 ms index decay. Oversample, limit index as high sidebands approach the passband and expose the reduction. Modulation index and amplitude are independent. First patch uses 2.01 times the tone, index 2.2 dropping toward 0.15 over 65 ms. Keep the bass clean.

**Modal.** Reuse the resonator design in MINOTAUR after extracting the smallest dependency. Start with eight partials per note, each centre below 0.42 Fs, with pole radius `exp(−ln(1000)/(Fs × T60))`. Use a short noise burst, filtered impulse or audio exciter. Keep decay and filter release separate. Give the shortest strike to the high voices and let resonators ring through a change in harmony if the allocation budget allows.

**External.** When selected, the external input replaces the slot source. No cable produces silence. A mono feed sounds once and passes through the chosen VCA and send. Duplicating it at different CVs cannot make it a chord. For true external chord generation send the slot’s poly pitches and gates to a polyphonic oscillator, then return its aligned channels on EXT POLY. Pad missing returns with silence. Offer a dry post-filter audio tap and avoid a mandatory audio-rate pitch tracker. In Modal, a separate Excite mode treats incoming audio as energy for the pitched modes. These are distinct operations.

# Part III · Rack implementation [D]

## 8. Signal flow for the dub instrument

```mermaid
flowchart TD
  N["Six slot outputs"] --> X["Choose destination per slot"]
  X --> C["Shared mixer, LP4 and VCA"]
  X --> B["Bass contour and mono filter"]
  X --> S["Per-tone VCAs and stereo stab filter"]
  S --> D["Dry fader"]
  S --> T["Event send before dry"]
  T --> E["Stereo delay"]
  E --> F["HP, LP, crossfeed and saturation"]
  F --> E
  F --> W["Return fader"]
  C --> M["Main bus"]
  B --> M
  D --> M
  W --> M
  M --> O["L and R"]
```

Keep the original mixer and ladder path as a warm mono option. In the dub preset, the bass has its own VCA and the upper chord has a stereo filter pair with linked cutoff and independent channel states. The dry fader follows the send tap. The bass has no connection to the dub input unless deliberately routed there. The reference VCA jack remains a tap of the shared path. Label that jack CLASSIC VCA in expanded mode so silence there makes sense.

### 8.1 Reference filter and envelopes

Use FDAM’s `Ladder` and half-band decimator as a starting point, as MAMA64 does. First calibration point at 2× with gains in normalized ±1 units. Sweep 4× at difficult PWM and feedback settings. Use a matched delay for parallel paths, including a clean bypass. Character off removes random variation, leaving the intended nonlinear mixer.

- Proposed `mix = tanh(0.42 × drive × Σ(level_i × wave_i))`. Start at drive 1.0, allow 0.25–4. Keep raw taps clean. A user turning up five sources should hear the sixth enter a bus that is already saturating.
- `fc = clamp(baseHz × 2^(cutoffV + 5 × signedDepth × filterEG), 20, min(20000,0.42 Fs))`, with a normalized unipolar EG. Begin at ladder feedback `k = 4.25 × resonance²`, stage saturation 0.14 and input trim 0.56. Use the existing solver. Check stability, tuning and resonance onset before locking these values. A controlled very small excitation can start self-oscillation in a silent digital circuit. Make it seedable and disable for silence tests.
- `amp = clamp(ampEG + VCAin/8, 0, 1.5)`. Multiply filtered output by amp and volume. Contour jacks use the unscaled normalized EG × 8 V. Modulating the depth must not change an EG jack.
- Use log-time mapping across the input ranges. For the starter, attack ramps from the current level to 1 in A rounded samples. A trigger in Attack is consumed. Hold while the gate is active, then decay toward 0 by 60 dB in D samples and snap to zero. A fresh trigger during decay restarts at the current level. The two state machines accept or reject requests independently. Button/jack merge occurs before the state machines. No delayed retrigger queue.
- Keep output onset and the effective delay of the chosen decimator in a measurement table. Expose a matched pulse delay as a separate Rack option only if needed. The event trace records scheduling time.

### 8.2 Stab transient and dub articulation

Give each assigned voice its own short amplitude contour and a common filter gesture per hit. Start with a low-pass filter opening from 350 Hz to about 3.5 kHz and falling in 75 ms, amplitude attack 1–3 ms, decay 180–360 ms. Let velocity scale filter movement more strongly than level. The chord should be intelligible at low volume.

In DUB the **Strike** option restarts an upper contour from its current value on every accepted strike. The **Classic** option obeys the attack inhibit. Do not lose events because of a long shared filter attack. Make VCA decay a separate quantity from filter decay. Send eligibility is sampled at note onset. A silent step consumes neither a manual throw nor an accent that was queued for the next sounding note.

**Tone spread** offsets the upper tone onsets over 0–32 ms, ascending, descending or outside-in. Spread applies to ranks before unison. All copies of one tone begin together. Cache an immutable note, shape and send value with the scheduled strike so a knob edit cannot rewrite a partly played strum. On replacement of a bank, invalidate its pending starts by generation ID. Keep old sounding releases under the steal policy.

### 8.3 THROW and return

**Dry test.** Turn Return to zero. The timing, pitch and dry level must remain unchanged when THROW is pressed. **Wet test.** Pull Dry to zero, disable Auto, arm one hit. Silence the next chord and turn its root up an octave. The earlier audio should come back at its original pitch.

| Control | Contract |
|---|---|
| THROW button or rising edge | Arm the next accepted stab. A short tap survives release until consumed. While held, also send later hits. If no eligible hit arrives, a second short tap cancels the arm in the proposed Rack module. |
| AUTO | OR a programmable rhythm mask with manual eligibility. In the demo use R3, even when R2 is coincident. Send once per accepted hit. |
| SEND | Sample amount at note-on. In local-voice mode apply weights per tone. Dry has no effect on the aux input. |
| TIME | Default 3/16 at project BPM. Sync choices 1–8 sixteenths plus dotted and triplet variants. Free 5–2000 ms. Show both division and actual ms. |
| FEEDBACK | 0–0.88, default 0.64. Crossfade same-side to cross-channel feedback. Bound the total absolute gain per row to ≤0.88. |
| COLOUR | High-pass 80–600 Hz then low-pass 0.8–12 kHz in the return loop. Begin at 205 Hz and 3.9 kHz. Keep high-pass below low-pass. |
| RETURN | Continuous stereo return level. A return mute closes only the wet output. CLEAR invalidates delay history and resets its filters with a short de-click. |
| CUT | Momentary ramp on upper dry only, 3 ms edges. Bass, captured return and the event send remain live. |
| External loop | SEND L/R always available. A patched RETURN L substitutes for internal wet, normal R to L. Keep SEND pre-return to avoid an implicit feedback path. |

One sixteenth lasts `15/BPM` seconds. Thus 3/16 at 145 is **310.345 ms**, and at 132 it is **340.909 ms**. Delay time follows the master quarter, never the irregular interval between two chord stabs. With only a raw external clock, choose how many source pulses form that quarter. Estimate the period from valid clock edges and retain the last stable estimate across clock loss.

Proposed stereo loop per sample, with interpolated reads prior to writes. Let `z` denote the stereo delay outputs and `m` crossfeed. All filters have persistent per-channel states.

```text
w     = LP(HP(z))
cross = (1−m) × w + m × swap(w)
write = softclip(stereoSend × stab + feedback × cross)
main  = centredBass + classic + dry × stab + return × w
```

The send's initial left/right weights can differ so that even a mono chord produces alternating returns. Keep unity gain for the centre of the output pan law. Use a dual-read-head crossfade over 15–40 ms for a clean time switch. **Tape** instead slews a fractional read head, making pitch movement intentional. The web study uses the latter. Retuning a chord affects future writes only.

Reserve for the maximum time outside process. At 60 BPM, eight dotted sixteenths occupy 3 s. Bound the digital tempo for sync sizing or clamp to 3 s at lower BPM with a visible limit. Preallocate `ceil(3 × Fs) + 4` floats per side, about 1.15 MB total at 48 kHz. Logical clear is O(1) with a valid-history count. Clear DC and tone states too. Do not serialize audio history, and do not clear a live echo on a transport pause.

**One later extension worth building.** A parallel **Re-strike** return can store events instead of samples. Each echo can play the original chord, the live answer or the next inversion at a lower velocity. This is a separate instrument path. Re-strikes bypass their own send by default, have a generation limit of four, and stop scheduling instantly on STOP. The audio return above keeps ringing. Make the two easy to identify by ear.

## 9. Rhythm and performance contract

### 9.1 Source, tick and phase

The model has one integer master tick t and a four-bit firing mask. In DIVIDE use one tick per selected master edge. In the dub preset internal tempo is project BPM with four ticks per quarter. Run an internal origin plus accumulated double sample position, or an exact integer phase accumulator. Quantize **absolute** targets to nearest sample once. For integral tempo with first tick at zero, `sample(t) = round(t × Fs × 60 / (BPM × ticksPerQuarter))`. A tempo change preserves musical phase. No repeated addition of rounded intervals.

- For the direct jack, each accepted rise is one tick. PPQN in this mode describes the relation to quarter notes for effects, not an instruction to multiply cable edges. Offer PPQN conversion as a separate sync mode. Use the 24-to-4 MIDI conversion when appropriate.
- For a jack carrying 24 PPQN to a four-tick grid, accept source indices 0, 6, 12, 18, etc. Subdivision to faster rates needs prediction. In the first release enable multiplication only on the internal clock or a locked interpolated clock. Do not silently invent ticks on a sparse ADVANCE input.
- Use a Schmitt rising threshold of 1 V and re-arm below 0.1 V. Track cable state even while stopped. With external selected and no edges, wait. Never launch into the internal oscillator after a stopped set. MIDI clock dropout freezes MIDI ticks after 2.5 estimated source periods, with a 100 ms minimum, and waits for a new edge or explicit selection. FLAG WAIT. On change of source invalidate the interval estimator and old scheduled repeats.
- Digital expansion may add four further rhythm generators on page 2. Only R1–4 are needed for the first release. Keep a versioned width for the event mask. The prototype and fixtures use four.

For each i accept the clock if `t mod dᵢ = phaseᵢ mod dᵢ`, where d is 1–16 and phase defaults to 0. Latch incoming divisor CV at the tick. Use normalized CV scaling as in the pitch denominator rule, with an independent control. Keep the master index running across divider edits. This keeps future coincidences legible. The hardware’s exact dynamic division rule remains a bench item.

Per lane let `m = rawMask & routeMask` and `k = popcount(m)`. Zero routed bits never fire. ANY accepts k≥1. ONE accepts k=1. ALL requires nonzero routeMask and m=routeMask. Optional PARITY accepts odd k. Collisions produce at most one advance per lane and one merged classic trigger. The two logical lane events remain available individually.

| R2 ÷3 and R3 ÷5, t from 0 to 15 | Accepted tick indices | Count |
|---|---|---:|
| ANY | 0, 3, 5, 6, 9, 10, 12, 15 | 8 |
| ONE | 3, 5, 6, 9, 10, 12 | 6 |
| ALL | 0, 15 | 2 |

At four ticks per quarter those two divisors meet every **15 sixteenths**. Each meeting lands one sixteenth earlier in the next 16-step frame. With no bar resets they realign with the barline at tick 240, after **15 bars**. In the study the 15-tick interval contains seven ANY events, so the four-step pitch read head advances by three places modulo four per interval. Its own combined cycle is 60 ticks. The four-bar demo isolates one excerpt. The first 15 bars in uninterrupted playback expose the full relation with the metrical grid, assuming static settings.

### 9.2 PAIR and MEET

**PAIR** is the digital connection from a child denominator to its matching rhythm. A1→R1, A2→R2, B1→R3, B2→R4. Add an editable mapping later. The source of truth is the committed effective denominator from the previous tick. Display it on both controls while linked. Unlink restores the untouched rhythm knob. Allow either pitch only or time only to remain free.

If a rhythm advances the step which changes its own divisor, read the previous denominator for this tick and commit the new one for next time. Use the newly chosen pitch immediately for the note. Never feed an event back into its own mask calculation. Freeze the denominator passed to time when the voice uses a continuous ratio morph. Update it only at a discrete selected ratio.

**MEET** emits a 10 V, 1 ms pulse when all enabled members of a nonempty selected mask fire together, before probability, gate or tie. Display a bar-relative time to the next meeting using the last committed settings. For constant integer phases scan at most 256 future ticks on configuration change outside the audio thread. Show “>256” if absent in that window. If two residues disagree modulo the gcd of their periods there is no solution, so show “never”. With moving CV mark the preview conditional. No forecast drives audio.

Try linked denominators 6, 5, 4 off parents at 660 Hz. The pitches are 110, 132, 165 Hz. In 60 ticks the lines hit 10, 12, 15 times. The exact frequency *ratios* become exact event-count ratios on a much slower time scale. Patch MEET to THROW and a fourth, unrelated rhythm to the chord. MEET arms the next eligible hit, even if the chord source is not itself part of the mask.

### 9.3 Per-sample order

1. Read panel and cable values into one bounded snapshot. Apply validated edits. Resolve master source and transport requests. With coincident events Stop wins over Play. MIDI Start arms step 1 and zero phase. Continue preserves phase. Update Schmitt states even if blocked.
2. On RESET rising, set t=0, both positions 0 and first flags true. Select step 1 CV immediately. Clear queued repeats, strums and event echoes. For Rack clock/reset jacks suppress coincident external clock edges during a configurable 1 ms guard. Use 0 ms only for explicitly sample-aligned sources. In that case reset first, evaluate tick 0 once. An internal Start creates no phantom extra edge.
3. STOP suppresses derived clocks and cancels all future sequenced onsets, including a strum or ratchet waiting only one sample. Freeze tick and positions. Drop interval samples across pauses. Let initiated AD releases and delay audio continue. Keep manual audition possible. A pause followed by Continue before a queued onset must not resurrect it.
4. Sample the rhythm CV and previous PAIR values. Build one mask for all heads. Compute both routes before touching the pattern. Increment t exactly once on an accepted master edge. With no edge leave it alone.
5. On a due event, first=true selects index 0 and clears first. Otherwise advance modulo active length. Held RESET suppresses movement and SEQ clock in this design, keeps the due event and consumes first. NEXT advances once independently of clock, with no ordinary EG request. If NEXT and a clock coincide use NEXT for movement and the incoming clock for articulation. Record this as a testable digital choice.
6. Read both steps, including CV, before updating any destination. Evaluate gate, probability, ties, locks and shape selectors. Gate-off or failed probability still advances and emits the sequence clock. Resolve denominator changes for next time. Cancel any unplayed repeats belonging to a replaced step.
7. Process manual trigger, MEET and THROW eligibility before voices fire. Merge shared requests once. Apply target pitch, engine parameters, local envelopes and send tags on the onset sample. Record any delayed tones relative to that sample. Emit event jacks from decisions, never from whether an envelope happened to reach a threshold.
8. Render audio and auxiliary memory. Publish decimated scope/UI snapshots. Increment counters. All same-tick feedback from downstream events into clock selection takes effect no earlier than the next master tick.

### 9.4 Step memory

Two lanes, each 4 steps by default, 1–16 independently in expanded mode. Keep four physical knobs per lane on page one. The editor shows the other pages with the play position still visible. Each step stores raw bipolar pitch, gate, probability, tie, velocity, glide, shape override, 1–4 hits and up to four typed locks. Initial locks target denominator, cutoff, decay, table position, width, engine macro or send. A lock expires at the next accepted lane step, including a rest. Keep sequence CV continuous in reference mode. A digital **Latch** preference samples it at step entry.

Use a distinct seed per lane and cycle. Draw probability once per scheduled step before dividing its hits. An eligible tie carries the previous gate, changes no send tag and does not create an extra hit. A tie from silence behaves as a normal attack. Glide operates in log frequency, preserving child ratios until they explicitly change.

For ratchets on an irregular union of clocks use the next predicted accepted tick distance with the current settings. If a valid sample period is unavailable, emit the first hit only. Place hit j at `round(onset + j × predictedDuration / hits)`. Suppress duplicate sample indices. A new accepted step or Stop cancels everything still pending for that lane. Do not use the duration of a transport pause as a step length. Output pulses may merge at very high rates, but event counts and voice decisions stay distinct.


## 10. Rack surface and signal contracts

Start the layout at 60 HP. Prototype in mm against a 304.8 mm × 128.5 mm panel with real Rack cables and labels. Leave the six levels, four divisors, four rhythm rates, eight rhythm-to-lane buttons, eight step knobs and transport accessible simultaneously. The high-frequency live gestures are **cutoff, decay, dry, throw and return**. They need obvious positions and host parameter IDs. A selected-slot editor can hold slower tuning and synthesis choices. Do not hide the proportions of the chord when a cable crosses the display.

| Area | Suggested width | Content and interaction |
|---|---:|---|
| A and B | 75 mm | Two rows with parent pitch, division pair, three levels, wave switch, sequence destinations. Select a slot by its illuminated name. |
| Timing | 72 mm | Four rhythm rates with two assignments each. Both lanes with four visible step knobs, LEDs, logic, length and page. Clock source and run/reset/next. |
| Voice editor | 60 mm | Selected slot, engine, intervals and played note names. Tabs for pitch, source, stack, gate, routes. Learn, chord memory, lift and answer. |
| Mix and dub | 47 mm | Cutoff, resonance, EGs, delay time, feedback, throw, dry, return, volume, cut. Large momentary throw with armed/active indications. |
| Patch field | 50.8 mm | Four columns by eight rows for the original matrix with MIDI selector. Use remaining vertical room and dedicated lower rows under the left sections for the additional buses. |

This is a width budget to validate with a paper layout. If a cable and a label compete, move the extended buses to a companion expander or widen the module before shrinking knob targets. Try 100% and 75% zoom with all four sequence cables patched. Use distinct shape, text and colour cues for armed, currently sent and automatic selection.

### 10.1 Additional jacks

Preserve the 32 reference functions above. Add these ports for the full build. A single Rack channel here is one logical tone before unison unless marked otherwise. Do not multiply a cable's channel count by the unison count.

| Port | Direction and range | Behavior |
|---|---|---|
| A/B PITCH, A/B GATE | Four poly outputs, 1 V/oct and 10 V | Each group exposes up to eight tones of a persistently selected slot, by default A1 and B1. Stable voice IDs in Lead. Publish pitch before gate on the same host frame. Unused gates low. |
| EXT A, EXT B | Poly audio in, nominal ±5 V | Route each return to the chosen group slot. The slot selection is independent of panel focus. |
| SHAPE A/B | 0–10 V in | Sample on strike, 8 bins, one per local chord memory. |
| STRIKE A/B | 10 V trigger in | A cable replaces that group's default articulation source. Pitch clocks remain active. |
| DIVISIONS | Four-channel output, 10 V pulses | Raw R1–R4 independently of lane assignment. |
| MEET | 10 V pulse out | Coincidences across selected nonempty rhythm set. |
| POSITION, WIDTH, DETUNE | ±5 V with bipolar depth | Modulate the designated slot via stored routing. For depth one, ±5 V spans ±0.5 of the normalized range. |
| THROW, CUT | Trigger and gate in | Trigger arms one send. Gate behavior as in 8.3. |
| STEREO SEND, RETURN | Two outputs and two inputs, nominal ±5 V | Upper aux before feedback, optional external return. |
| BASS, STAB L/R, ECHO L/R | Audio out | Independent bass, upper after dry gain, stereo wet after return gain. |
| MAIN L/R | Audio out | Unpatched R gives L = 0.5 × (left + right). With R patched, preserve stereo. |

Active raw outputs for expanded internal slots give the pre-level mono sum of that slot. Keep 1 V/oct channels in C4 convention, `V = log2(f/261.625565)`. Offer reference 5 V sequencer trigger levels or Rack 10 V, with 1 ms pulses by default. Stereo stems use matched gains so their sum with the shared path reproduces the signal before final soft limiting. Block DC only on audio buses. No callbacks to Rack graphics from the DSP.

### 10.2 A ready-to-wire d0pe.labs patch

1. Set rackbridge LINK CLOCK or MAMA64 CLOCK OUT to 4 PPQN, straight. Feed CLOCK in direct mode and set 4 pulses per quarter for echo sync. For this phrase the clock already supplies sixteenths.
2. Keep A1 at 55 Hz. Feed the B PITCH/GATE pair to a polyphonic oscillator plus envelopes if desired. Set B1 to External and return the oscillator bus to EXT B. Pick a single envelope owner to avoid double chopping.
3. Patch MEET from /3 and /5 to an FDAM trigger for punctuation. With R2/R3 at ONE use the coincidence as a percussion answer on the empty chord hit. To keep the 15-bar relative cycle, reset only at a section boundary.
4. Send STAB L or the mono blend to RACKTRAVOX carrier A, FDAM sound to PROGRAM, and use modest envelope delays. Take its stereo output back to the mixer. Alternatively, return it to the external loop and let the effect replace the internal delay.
5. For a live set, map one controller row to B1 position, scan, voice spread, decay, feedback and return. Put momentary THROW and CUT on adjacent pads. Let feedback, return and clock persist across chord changes. Snapshot only the chord and tone settings when that is all the gesture should change.

## 11. Engineering handoff

The implementation target is `d0pe1/d0pelabs` at revision `fe651d4bf84ed5bcd90235cdc8d679f3e7333091`, manifest 2.3.0. The proposed integration below is deliberately separate from the included study code.

| Existing source | Reuse decision |
|---|---|
| [MAMA64 timing](https://github.com/d0pe1/d0pelabs/blob/fe651d4bf84ed5bcd90235cdc8d679f3e7333091/mama64/dsp/include/mama64/timing.hpp) | Borrow absolute musical-time conversion and swing conventions. Apply swing to master boundaries once. Do not warp an already swung cable again. |
| [MAMA64 voice](https://github.com/d0pe1/d0pelabs/blob/fe651d4bf84ed5bcd90235cdc8d679f3e7333091/mama64/dsp/include/mama64/voice.hpp) | Model for the oversampled path and Rack volt scaling. The two-contour attack rule needs separate code. |
| [FDAM parts](https://github.com/d0pe1/d0pelabs/blob/fe651d4bf84ed5bcd90235cdc8d679f3e7333091/fdam/dsp/include/fdam/parts.hpp) and [decimation](https://github.com/d0pe1/d0pelabs/blob/fe651d4bf84ed5bcd90235cdc8d679f3e7333091/fdam/dsp/include/fdam/oversample.hpp) | Share the ladder and half-band helpers. Compare response and self-oscillation under the different mixer drive. |
| [FDAM wavetables](https://github.com/d0pe1/d0pelabs/blob/fe651d4bf84ed5bcd90235cdc8d679f3e7333091/fdam/dsp/include/fdam/wavetable.hpp) | 2048 samples, 10 levels, 512 maximum harmonics, up to 64 frames in this revision. One immutable bank can serve many voices. |
| [MINOTAUR voice](https://github.com/d0pe1/d0pelabs/blob/fe651d4bf84ed5bcd90235cdc8d679f3e7333091/minotaur/dsp/include/minotaur/voice.hpp) | Inspect source selection, table reader, FM and modal code. Extract neutral helpers alongside tests if sharing across families. Do not embed a complete MINOTAUR voice per copy. |
| [MINOTAUR quantizer](https://github.com/d0pe1/d0pelabs/blob/fe651d4bf84ed5bcd90235cdc8d679f3e7333091/minotaur/dsp/include/minotaur/quantizer.hpp) | Retain non-destructive raw pitch handling. A twelve-bit pitch-class mask alone cannot express JI. |
| [Root Makefile](https://github.com/d0pe1/d0pelabs/blob/fe651d4bf84ed5bcd90235cdc8d679f3e7333091/Makefile) | Add the family include path, adapter source, panel resources and headless tests in the same pattern as MAMA64. |

### 11.1 Proposed source split

| Location under `submarinicon/` | Responsibility |
|---|---|
| `dsp/include/submarinicon/clock.hpp` | Source, Schmitt edges, transport, tick mask, lane clocks, PAIR and MEET |
| `pitch.hpp`, `voicing.hpp` in that include directory | Temperament, denominator selection, ratio fold, chord memory, matching and voice IDs |
| `source.hpp`, `envelopes.hpp` | Phase, engine adapters, copy spread, contours |
| `mixer.hpp`, `dub.hpp` | Gain staging, stereo filter pairs, sends, delay memory and transitions |
| `instrument.hpp` | One bounded sample function, typed inputs and outputs, no Rack headers |
| `src/Submarinicon.cpp` | Rack adapter, MIDI port, display snapshot, controls and serialization |
| `tests/` and `tools/` | Deterministic fixtures from the study, timing, pitch, safety, recall and audio measurements |

Use model slug `SUBMARINICON`, factory symbol `modelSubmarinicon`. Register in `src/plugin.hpp` and `src/plugin.cpp`, append to `plugin.json`, add the manual and include the module in issue form choices. Keep enum values append-only. Group actual parameters by purpose. Never use a single “currently edited” automation target whose meaning changes when a musician clicks a different slot. Give each slot stable addressable parameters. For edits to variable chord data use module history, typed deltas and an undoable transaction.

### 11.2 Capacity and state

- Default 96 oscillator equivalents, switchable to 48 or 192 after profiling. One VA or table copy costs one, PM two, modal four with an eight-mode cap. These are scheduling weights to profile. External does not spend oscillator copies. Reserve up to eight short retiring copies separately. Avoid multiplying the whole machine by an incoming cable width.
- First reserve one centre copy per enabled note. At overflow reserve protected bass, then the first tone of each enabled slot, then remaining ranks lowest to highest across slots in A0, A1, A2, B0, B1, B2 order. Distribute symmetric pairs only when all sounding notes of that slot can receive the pair. Prioritize B1, A1, B2, A2, B0, A0 for extra pairs. Report effective note and copy counts. Never drop a voice because its waveform happens to be quiet.
- Allocate delay, lookup tables, bank buffers, tone arrays, pending starts and matcher workspace outside process. A maximum of 6 × 8 × 4 onset records covers one four-hit step per slot when unison copies share starts. Use generation IDs. No disk, mutex, allocation, JSON or logging inside process.
- Gate, reset, trigger, pitch, PWM and clock paths run at sample rate. Read ordinary knobs at least every 16 samples, smooth gains and positive cutoff in the appropriate domain over 2–10 ms. Recompute the voice plan only when an event or relevant edit requires it. Publish meters at 30–60 Hz.
- Treat non-finite CV as zero. Bound user tables, pitch conversions, cutoff and rates before indexing. Reset an affected filter if it becomes non-finite and record a diagnostic counter. Silence bypassed trigger outputs. Keep left/right states independent.
- Version 1 stores panel controls in Rack params. JSON stores route masks, banks, raw steps, locks, tuning ratios, engine-specific settings, seeds, clock policy, table identity and output options. Store the transport cursor only when Resume is enabled. Never restore an active note, queued throw, held MIDI stack, effect buffer, pending ratchet or high gate on ordinary load.
- On ordinary load, commit validated configuration in one operation before audio. Clear previous live state even when loading into a running instance. On rate change preserve pitch phases and musical tick position, rederive coefficients and remaining contour time, flush old delay samples and fade in over 5 ms. On Stop retain the delay. On Clear only flush the delay. On Initialize restore factory settings. These are four separate transitions.

### 11.3 Delivery order and release checks

| Stage | Acceptance criterion |
|---|---|
| 1 · Timing and pitch | Verify the supplied trace, logic truth table and step positions. Add sessions with stopped clocks, held reset, source switch, and external 150 BPM while the knob reads 120. Test a Stop/Continue gap shorter than a ratchet. No ghost starts. |
| 2 · Reference voice | Six independent levels, normalled PWM despite muted SUB 1, all three switch positions, one ladder, two separate attacks and all patch normals. Verify divider tuning over a fixed 10 s span from a phase trace. |
| 3 · Dub voice | 55 Hz mono bass plus 20 upper table oscillators, independent stabs, dual voicing, lift vs inversion, pre-fader sends and bounded stereo delay. The five-pass audio study defines musical events. Do not demand sample identity from a different filter. |
| 4 · Rack panel | Validate patch reload, Undo, Initialize, clock source changes, module duplication, missing tables, user table swaps, cable zeros, output widths and both stereo normals. Test a newly patched zero into VCO 2 and PWM. |
| 5 · Expansion | Per-slot engines, PAIR and MEET, learned chords, voice leading and poly returns. Add PM and modal only with CPU and alias data. |
| 6 · Shipping | Root build and all family tests. Render 44.1/48/96 kHz, sweep controls, run a ten-minute feedback test, inspect mono sum, measure CPU at 1/21/96 oscillator equivalents. Report processor, compiler, sample rate, median and worst processing block. Document presets and deliberate deviations. |

One-minute constant-tempo trace target is ≤0.5 sample from absolute rounding at every scheduled tick. For the hardware-like pitch path, fixed parent and integer divisions should agree with theoretical phase advance within 0.1 cent away from defined limits. Verify return onset within one sample of the specified delay on a constant grid. For the pre-fader send test, compare the isolated wet bus with dry at 0 and 1, using identical state. Compare delay buffers for bass at 0 and 1. Both pairs should null before master nonlinearities. Check action during filter attack with amplitude attack both longer and shorter. Report alias products during PWM and high chord sweeps against a higher-rate reference before choosing production oversampling.

# Part IV · Executable study [S]

## 12. What ships with this brief

There are two different listening tests. **Pressure Return** is the musical example. **The 145 BPM study** is the controlled comparison. Use the first to decide whether to build the instrument and the second to decide which knobs deserve panel space.

### 12.1 Pressure Return · 132 BPM

The 24-bar arrangement has a four-second tail. It uses the same JS voice as the live page, plus generated kick, hats, snare, short tuned taps, filtered air, a little percussion ambience, ducking and final mix saturation. There are no sampled records or third-party loops. The percussion and mix are part of the arrangement script. A dry Rack instance is not expected to produce drums.

| Start | Bars | Listen for |
|---|---|---|
| 0.00 s | 1–4 | Echo comes in ahead of the dry chord. The answer uses a suspended ninth. |
| 7.27 s | 5–8 | Kick and offbeat low root enter. Upper events use exact-one logic. |
| 14.55 s | 9–12 | Moving upper pitches, additional hats and a missing kick at the end of bar 12. |
| 21.82 s | 13–16 | Bass and main drums drop out. Longer chords, rising cutoff and more feedback expose the return. |
| 29.09 s | 17–20 | The answer becomes a minor eleventh. ANY restores the coincident hits. |
| 36.36 s | 21–24 | Back to ONE. Dry stabs and automatic throws fall away, then the kick drops out. |
| 43.64 s | Tail | Four seconds for the delay and percussion to decay. |

### 12.2 Five matched passes · 145 BPM

Each pass plays 64 sixteenth ticks. At 48 kHz it contains 317,793 frames. Each starts from the same clock, phase seed and four step offsets [0, 0, +5, −2]. R1 fires at tick 2 modulo 4 for the 55 Hz bass. The upper stab uses the union of /3 and /5, and R4 accents tick 0 modulo 8 when a stab is due. There are 16 bass hits and 30 stabs per pass. The fifth sends 13 of those stabs to the delay. Only the fifth retains a three-second tail.

| Start | New control under test | What stays audible |
|---|---|---|
| 0.000 s | Raw ratios on VA saw | Upper 110, 132, 165 Hz at step 1. The step offset scales all three together. |
| 6.621 s | Rootless minor 9 | C3 G3 B3 E4, still VA, one copy each. |
| 13.241 s | Scanned wavetable | Same pitch targets. Six fixed spectra scanned by the filter gesture. |
| 19.862 s | Five copies per tone | ±8 cents, 78% spread. Bass stays fixed in the centre. |
| 26.483 s | R3-selective send | 3/16 delay, 64% feedback, 66% return, 205 Hz high-pass and 3.9 kHz low-pass. |

The first four passes use per-pass RMS trim to 0.115 linear over their window and short edge fades. The fifth keeps the fourth's trim. This makes changes in timbre easier to compare. Perceptual loudness is not guaranteed identical. The musical arrangement uses separate mixing. Both files are 48 kHz, stereo, 16-bit PCM.

Measured file levels with FFmpeg EBU R128 and true-peak analysis

| Render | Duration | Integrated | True peak |
|---|---:|---:|---:|
| Pressure Return | 47.636 s | −11.3 LUFS | −1.2 dBTP |
| Five passes | 36.103 s | −17.7 LUFS | −4.4 dBTP |

### 12.3 Study DSP and differences from the proposed module

- The JS implementation integrates the selected frequencies directly. Parent references are fixed at 660 Hz before transpose. The raw comparison voices are B1, A2 and B2 with a common upper transpose. A1 is a centred 55 Hz shaped sine with a short second harmonic. The main parents are silent. In chord mode the B1 anchor supplies the upper stack alone.
- Eight chord voicings plus the raw comparison, two lift amounts, R3 answer memory, 1/3/5/7 copies, up to 35 upper oscillators. The study has one live upper bank, immediate edits and no allocation crossfades. A radical engine or stack edit mid-note can click. A repeated note keeps its oscillator phase. The panel's waveform is a representative source display, not an output scope.
- The table uses six procedurally constructed harmonic frames, 2048 phase samples and eight mip levels from 128 harmonics down to one. The alternative saw uses polyBLEP. Stereo TPT two-pole low-pass follows a soft drive. Contours use a fast attack smoother plus exponential decays. This study does not emulate Moog's measured response, four-pole ladder, hardware attack lockouts or MIDI.
- Web Audio uses the browser's actual sample rate. The Node renders use 48 kHz. The worklet can start from a local file in the tested Chromium build. Use a desktop browser capable of AudioWorklet. If a preview disables audio or script execution, download the file and open it directly.
- The web clock and delay run internally. The study has immediate tempo changes on the next scheduled interval and tape-style read-head movement. THROW sets one pending manual flag. It can also be held. A second tap before the next note leaves it armed. Stop clears the flag. The full Rack design adds explicit cancellation, independent gate sources, gradual edit transitions, six independent engines, MIDI, CV, external audio, PAIR, MEET, per-tone strums and state recall.

### 12.4 Reproduce and inspect

In the source kit directory, with Node.js, Python 3 and a C++17 compiler available, run

```sh
node test.js
node render.js
node pressure.js
python3 build.py
g++ -std=c++17 -O2 -Wall -Wextra -pedantic verify.cpp -o verify
./verify events.csv
```

Rendering recreates the two WAV files in that directory and replaces the local event trace. Building the page inlines the same engine into the template. No package install is required for these commands. The C++ header is standalone control code. Its verifier consumes the JS trace and separately checks rhythm logic, stopped clocks, held reset, pitch, phase and the example envelopes. It does not generate the audio.

**Results recorded for this handoff.** 13 JS test groups passed including a 35-oscillator upper stack, delay-only routing, stop and retune, three sample rates, irregular blocks and mono bass isolation. The C++17 verifier matched 320 clock rows and 570 pre-unison pitch values to the CSV precision, and checked 768 combinations of mask, routing and logic. The trace's mask is an integer with R1 at bit 0. The sample columns are zero-based. The pass and step numbers start at one. `send` is an onset flag. An empty pitch column means there was no new upper attack.

The JS and C++ clocks share the same musical input data. They are separate code paths. The verifier uses the fixture's hard-coded 145 BPM, 48 kHz and 64 ticks. It is intentionally strict about those constants. Add a new fixture for different music instead of changing the old expected values to match a regression.

## 13. Source ledger

| Key | Material and scope |
|---|---|
| M | [Moog Subharmonicon Manual, original manufacturer PDF](https://cdn.inmusicbrands.com/Moog/Subharmonicon/Subharmonicon_Manual%20AMZ.pdf) · 58 PDF pages, printed page references above. The last specification page is printed 58. |
| F | [Moog 1.1.1 firmware package](https://cdn.inmusicbrands.com/Moog/Subharmonicon/Subharmonicon_Firmware_v1_1_1.zip) · `Subharmonicon_Firmware_Update_1.1.1.pdf` pp. 1, 4–5. Read for the 1.1.0 and 1.1.1 changes. |
| P | [Moog Patching With Intention](https://api.moogmusic.com/sites/default/files/2022-03/Subharmonicon-Patching-With-Intention%20%281%29.pdf) · also included in F. Pages 5–10 cover interactions, pp. 12–15 list the physical patch order. |
| Rack | [VCV voltage standards](https://vcvrack.com/manual/VoltageStandards) · scaling, pitch, Schmitt inputs, reset guard, gate and pulse conventions. |
| Project | [d0pe.labs snapshot](https://github.com/d0pe1/d0pelabs/tree/fe651d4bf84ed5bcd90235cdc8d679f3e7333091) · [MAMA64 manual](https://github.com/d0pe1/d0pelabs/blob/fe651d4bf84ed5bcd90235cdc8d679f3e7333091/mama64/README.md), [rackbridge manual](https://github.com/d0pe1/d0pelabs/blob/fe651d4bf84ed5bcd90235cdc8d679f3e7333091/rackbridge/docs/MANUAL.md) and source links in Part III. |

The architecture is reconstructed from documented functions. All expanded controls, signal-processing defaults, patch names and source code in the study are proposals for d0pe.labs. No hardware capture or Rack binary is included.

