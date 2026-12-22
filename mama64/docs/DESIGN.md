# MAMA64
## Mother-32 architecture and a digital successor for d0pe.labs

**Design 1.0 · 22 December 2026 · Rack 2 · C++17**

**One bassline, several ways of playing it.** Keep one clear monophonic signal path. Let the player take a good sixteen-note figure, borrow the articulation of another pattern, change the accents with CV, then keep the last four bars as an ordinary editable sequence. The performance control is **PRINT 64**.

The working name is Nico's. The proposed meaning of 64 is **64 steps per pattern, 64 pattern memories and an always-running 64-step history**. The Mother-32 already has 64 memories. Its patterns hold up to 32 steps.

| Evidence | Meaning |
|---|---|
| M | Production Mother-32 user manual, printed page numbers in Part I. |
| F | Moog firmware 2.0 addendum, used especially for timing, storage and MIDI. |
| R | Existing d0pe.labs code at the pinned revision in §14. |
| U | Hardware behavior that needs a bench test or a more specific source. |
| D | New MAMA64 design choice. All of Part II is D unless marked otherwise. |
| P | Code actually exercised in the accompanying offline study, described in Part III. |

This brief defines a new instrument from published behavior. It makes no claim of circuit equivalence. Numeric DSP defaults in Part II are starting points for listening and measurement.

### Start with the sound [P]

Listen to **MAMA64_145.wav**. Four dry mono passes, four bars each, 145 BPM, 48 kHz. The pitch pattern and rests stay the same. No accompanying drums or effects.

| Start | Pass | Listen for |
|---:|---|---|
| 0.000 s | A · Straight | A sixteen-step A-minor bass figure. A saw, two tied slides, short notes and a double hit. |
| 6.621 s | B · Swing | Same events. Sixteenth notes now travel through a swing grid based on eighth-note triplets, with 61% of each pair given to the first half. |
| 13.241 s | C · Separate articulation | Seven gate/glide/ratchet positions and five accent positions move under the same sixteen pitches. The same note lands differently on each pass. |
| 19.862 s | D · Addressed colour | A sampled sine scans eight settings for cutoff and saw/pulse mix. The pitch, onset times and note lengths match C. |

For a useful A/B, put C and D on two tracks at the same origin. Switch between them. The tone address never gets a vote on the timing.

---

# Part I · Reference architecture

## 1. The default instrument [M pp. 10–22, 46–53, 70]

One oscillator produces two simultaneous waveforms. The wave switch selects one for the main crossfade. White noise occupies its other side until an audio cable takes that place. A four-pole ladder, a VCA and a level attenuator complete the path. Separate taps make it possible to steal either waveform, the noise, or the filtered signal before the note envelope closes the final VCA.

The keyboard, MIDI input and sequencer share a pitch and gate path. Glide and bend are already present at the KB jack. External exponential pitch enters farther downstream. A single envelope can move several destinations, but the fixed accent path reaches brightness and loudness independently. A second mixer can generate a voltage even when nothing is connected to it.

### 1.1 Audio and modulation

Solid lines carry audio. Dotted lines indicate controls. Each box describes behavior, not a component-level circuit.

```mermaid
flowchart TD
    K["KB, sequencer, MIDI"] -.-> P["Glide and bend"]
    P -.-> O["One VCO"]
    X["1 V/oct and linear FM"] -.-> O
    O --> S["Saw and pulse taps"]
    S --> W["Wave switch"]
    N["Noise"] --> J["EXT AUDIO normal"]
    W --> M["AC audio mix"]
    J --> M
    M --> F["LP or HP ladder"]
    F --> FO["VCF out"]
    F --> A["Output VCA"]
    A --> V["Volume and VCA out"]
    K -.-> E["Gate and envelope"]
    E -.-> A
    E -.-> D["Modulation selectors"]
    L["Triangle or square LFO"] -.-> D
    D -.-> O
    D -.-> F
    T["Accent"] -.-> F
    T -.-> A
```

### 1.2 What breaks a default connection?

| Action | Expected result | Common implementation mistake |
|---|---|---|
| Patch EXT AUDIO | Replaces the noise side of MIX. The oscillator side stays present. NOISE is still available at its own jack. | Replacing the whole mix or silencing the oscillator taps. |
| Patch VCO MOD | Replaces EG on the EG/VCO MOD branch. LFO remains the other source. Amount and destination still apply. | Summing another modulator after the selector. |
| Patch VCO 1V/OCT | Adds pitch at the oscillator. The keyboard/sequence pitch remains part of the sum. | Overwriting KB or feeding the added pitch back to KB OUT. |
| Patch VCA CV | Adds control to the ON or EG operating point. | Reusing a multiplicative velocity input from another instrument. |
| Patch MIX 1 / MIX 2 | Replaces the respective 0 V / +5 V utility normals. | Treating the utility as another stage in the main audio path. |
| Select ASSIGN = Accent | Produces a separate pulse. The CV-only option can remove both internal accent destinations while this assignment is active. | Disabling internal accents whenever a cable is detected. |
| Patch GATE IN | Triggers the envelope. GATE OUT reports played notes. | Assuming an external trigger is automatically echoing at GATE OUT. Exact interaction is U. |

**Two quick proofs.** Choose saw and plug PULSE OUT into EXT AUDIO. MIX now blends two phase-related waves from the same oscillator. Then leave both utility inputs unplugged, turn VC MIX and watch its output go from zero to a nominal five volts. A single control marked MIX cannot perform both jobs simultaneously.

## 2. Panel behavior [M pp. 11–22]

| Block | Controls | Behavior to preserve |
|---|---|---|
| VCO | Frequency, wave, pulse width | Approximately ±1 octave of manual tuning. Saw and pulse coexist. Width roughly 2–98% by hand with 50% at centre. Modulation can reach 0 or 100% and remove audible pulses. |
| VCO modulation | Source, depth, destination | Select EG/external or LFO. Apply depth, then send to frequency or pulse width. The dedicated linear FM input remains available. |
| LFO | Rate, wave | About 0.1–350 Hz manually, up to about 600 Hz with CV. Selected triangle or square feeds both modulation selectors. Both wave jacks remain live. |
| Audio mixer | MIX | AC-coupled crossfade from oscillator to noise or external audio. |
| Ladder | Cutoff, resonance, LP/HP | Nominal 20 Hz–20 kHz. The specified four-pole responses have 24 dB/octave slopes. High LP resonance can self-oscillate. See §3. |
| VCF modulation | Source, depth, polarity | Select EG or LFO independently of VCO choice. Positive or negative movement relative to base cutoff. |
| EG | Attack, sustain switch, decay | Sustain on holds the peak while gated, decay follows release. Sustain off decays on completing attack or earlier release. Overlapping keyboard/MIDI notes retrigger with sustain off and play legato with it on. |
| Output | VCA ON/EG, volume | ON gives a drone. Choosing ON leaves the envelope available for modulation. Volume controls the VCA jack and rear output, while VCF OUT is earlier. |
| Performance | Glide, 13 keys, octave buttons, eight position LEDs | Eight octave selections. The global knob sets glide time. Sequence steps store whether glide applies. |
| Utility | VC MIX | Independent, DC-coupled, two-input crossfader. Useful as a constant offset, attenuator, VCA or audio mixer. |

## 3. The high-pass trap [M pp. 13–14, U]

The manual calls the high-pass response non-resonant. Turning up the ordinary resonance control brings low end back. Moog suggests feeding VCF OUT to EXT AUDIO with resonance down and using MIX to introduce feedback. Raising MIX simultaneously reduces the oscillator feed. A dedicated digital feedback amount could keep the excitation constant.

Do not infer the analog HP circuit from a mathematically convenient combination of LP taps. Measure HP with resonance down, then repeat at increasing resonance. Compare response below cutoff, around cutoff and above it. Keep the externally patched feedback experiment separate. For a useful first approximation expose **Classic HP** with adjustable low-frequency return and **Clean HP** with predictable rejection. Mark the return law provisional.

## 4. All 32 jacks [M pp. 22, 46–56, 70]

Front view. I means input, O means output. The layout has 18 inputs and 14 outputs. MIDI DIN and rear audio are outside this count.

| Row | Column 1 | Column 2 | Column 3 | Column 4 |
|---:|---|---|---|---|
| 1 | EXT AUDIO · I | MIX CV · I | VCA CV · I | VCA · O |
| 2 | NOISE · O | VCF CUTOFF · I | VCF RES · I | VCF · O |
| 3 | VCO 1V/OCT · I | VCO LIN FM · I | VCO SAW · O | VCO PULSE · O |
| 4 | VCO MOD · I | LFO RATE · I | LFO TRI · O | LFO SQ · O |
| 5 | MIX 1 · I | MIX 2 · I | VC MIX CTRL · I | VC MIX · O |
| 6 | MULT · I | MULT 1 · O | MULT 2 · O | ASSIGN · O |
| 7 | GATE · I | EG · O | KB · O | GATE · O |
| 8 | TEMPO · I | RUN/STOP · I | RESET · I | HOLD · I |

### 4.1 Scaling and patch tests

| Port(s) | Published behavior or range |
|---|---|
| EXT AUDIO, MIX CV | Unity external input at nominal 10 Vpp. With MIX centred, ±5 V sweeps the crossfade. |
| VCA CV, VCA | Additive, described as 0…8 V with EG and ±5 V with ON. Audio out typically ±5 V after volume. No exact gain transfer is published. |
| NOISE, VCF | White noise typically ±5 V. Filter output up to approximately ±5 V depending on excitation and tuning. |
| VCF CUTOFF, VCF RES | With knobs centred and cutoff modulation off, ±5 V sweeps the stated frequency range or full resonance range. |
| VCO 1V/OCT, LIN FM, MOD | Exponential ±5 V spans about 8 Hz to 8 kHz at zero offsets. Linear input accepts ±5 V. MOD is the switched substitution input. Its sensitivity is U. |
| VCO SAW/PULSE, LFO TRI/SQ | Four independent taps, nominally ±5 V. |
| LFO RATE | Panel and CV sum. With panel centred, ±5 V gives roughly 0.18–190 Hz. |
| MIX 1, MIX 2, VC MIX CTRL, VC MIX | Signal inputs ±5 V. Centred control plus ±5 V selects the extremes. Typical output ±5 V. |
| MULT, MULT 1/2 | Buffered one-to-two copies. No source mixing. |
| ASSIGN | Sixteen choices, detailed below. |
| GATE IN, EG | Nominal 5 V gate, 10 V tolerated. Envelope output 0…7.5 V. |
| KB, GATE OUT | KB ±5 V at 1 V/oct including glide and bend. Gate is +5 V while a note is active. |
| TEMPO | Select bipolar ±5 V or unipolar 0…5 V. Interpretation depends on mode. |
| RUN/STOP, RESET, HOLD | The hardware describes approximately 3.2 V logic threshold and +5 V nominal operation. These are level-sensitive controls. |

### 4.2 ASSIGN [M pp. 52, 59–60, F pp. 10–12]

| ID | Signal | Nominal output |
|---:|---|---|
| 1 | Accent | Filtered 0…5 V pulse on accented steps |
| 2, 3, 4 | Clock, half, quarter | 0…5 V pulse trains. Ratchets leave these alone in firmware 2. |
| 5, 6 | Rising and falling step ramps | Stepped across −5…+5 V over a pattern |
| 7 | Triangle | One rising pass then one falling pass. A full cycle takes two pattern runs. |
| 8 | Random | New ±5 V value per running step |
| 9 | Step one | 0…5 V pulse on step 1 |
| 10, 11, 12 | MIDI velocity, channel pressure, bend | Bipolar ±5 V mapping. KB bend depth is a separate setting. |
| 13, 14, 15, 16 | MIDI CC 1, 2, 4, 7 respectively | Bipolar ±5 V mapping |

**U.** Clock mode 2 is described as one pulse per step in the jack overview. Firmware 2 gives the output its own PPQN setting. They coincide at default sixteenths and 4 PPQN. Test with eighth notes and 24 PPQN before promising matching behavior. Likewise, address-mode ramp indexing, divided-clock phase, random repeats, width of clock pulses and the exact behavior of the triangle under reverse playback need measurement.

## 5. Sequencer behavior [M pp. 17–45, F pp. 3–8]

### 5.1 Pattern and performance

- Eight banks × eight locations. One active monophonic pattern, 1–32 positions. Four hardware pages of eight. Reducing the end step preserves previously entered notes. Extending into untouched positions gives −1 V and half length.
- **KB** supports playing, live transposition and sequential recording. New notes and rests advance entry. Gate length carries forward. Overlapping the next key during entry can encode a tie. **STEP** toggles positions and permits editing a particular position while playing. Selecting a page can suspend automatic page following.
- A step contains pitch, rest, gate length in eighths of the step, accent, glide enable and 1–4 total hits. The highest gate setting ties into the next position. A ratchet value of two means two hits total.
- **A tie belongs to the source. Glide belongs to the destination.** Give A a full gate and B glide. The A→B transition changes pitch without a gate gap. A tied repeated pitch can be one long note. Do not assign both flags to A.
- Accent briefly brightens and raises level. Momentary accent, mute and ratchet override are performance operations. Live mute leaves the sequencer advancing. Live transpose does not rewrite the stored pitch row.
- Forward, reverse, pendulum and random orders. HOLD keeps firing the current position. RESET forces the first position and repeats it while asserted. RUN/STOP high plays from the current location, low pauses. The latest button or jack action wins. Pulses on RUN do not establish clock synchronization.
- Manual save requires a commit. Auto save preserves the original for restore until switching. Write protect permits temporary changes. Restore reloads a stored pattern. Initialize changes the working copy. Pattern change can be immediate or queued to the end. Loading the saved division, swing amount and swing interval is independently selectable.

### 5.2 Clock sources and the four roles of TEMPO

| Setting | Reference behavior |
|---|---|
| Tempo CV | Adds to internal tempo. At centre, the bipolar range spans 20–300 BPM. |
| Single advance, default | Each sufficiently fast rising edge plays one step. The manual specifies a slope above 1 V/ms. A regular clock permits ratchet prediction. TEMPO knob is ignored during external advance. |
| Analog clock | Interpret pulses as a musical timebase with configurable PPQN, then apply step division. A detected analog clock wins over MIDI clock, which wins over internal. |
| Step address | Divide the chosen voltage range into as many regions as active steps. Crossing into a different region plays that step. Movement within a region does nothing. RUN can resume normal playback until the address changes again. |

The supported input and output PPQN menus each contain 1 through 14, then 24 and 48. Both default to 4. External arming waits for the next clock or advance edge. RESET after arming locates the start. MIDI clock follow and transport follow are separate switches. Clock-out swing can be disabled independently.

Clock division and swing interval each span two whole notes down to a sixty-fourth, eight powers of two in three families, straight, dotted and triplet. Choosing a new division resets swing interval to that division. Set an independent interval afterwards. The swing phase may turn over **inside one step**. Implement a continuous score-time mapping, not a delay applied to odd-numbered events.

### 5.3 MIDI [M pp. 56–60, F p. 12]

| Input | Effect |
|---|---|
| Notes | Channel 1 by default. Notes 0…120 map to −5…+5 V with 60 at zero. Notes 121…127 repeat 109…115. During step entry they set pitch. With playback they transpose. Firmware 2 also supports pre-start transposition. |
| Velocity | At record/edit, 96 or above sets accent, lower velocities clear it. Interpret MIDI note-on with zero velocity as release before applying this rule. |
| Pitch bend | Default ±12 semitones, adjustable from 0 to 12 using RPN 0. The output of KB includes bend. |
| CC | 5 controls glide time, 65 glide switch, 64 sustain. CC 1/2/4/7 and channel pressure can feed ASSIGN. |
| Program change | Manual labels 1–64 select patterns and 71–86 select ASSIGN. Confirm the displayed versus wire numbering before committing a MIDI mapping. |
| Transport | Start from step 1. Stop retains the current step. Continue on the next active step. A note-off during playback must not shorten the sequencer's note. |

### 5.4 Bench work [U]

Use one audio clock for stimulus and recording. Capture KB, EG, gate and audio simultaneously using DC-capable acquisition for CV. Log panel settings and firmware build. A measured curve always belongs to a named unit and setup.

1. Sweep LP and HP at several resonance settings. Level-match at the passband. Measure the bottom end returning in HP and the self-oscillation boundary in LP. Separately test the physical output-to-input loop.
2. Measure the VCO MOD pitch law against direct LIN FM, PWM endpoints, tracking, phase polarity and glide on a semitone versus an octave. Test whether the time or the slope stays constant.
3. Sweep gate widths shorter than attack. Repeat with sustain on/off, overlapping notes and an external gate during a sequencer tie. Inspect EG OUT and GATE OUT separately.
4. Isolate accent by recording the same sequence with internal accent enabled and CV-only engaged. Record VCF OUT as well as VCA OUT to separate brightness from gain.
5. Probe repeated endpoints in pendulum, an end-of-pattern tie into a rest, four ratchets on a tied step, HOLD with ratchets, external address jumps, missing clock edges and clock assignment at unequal PPQN/division. Keep these out of the verified hardware claims until measured.

---

# Part II · MAMA64 design [D]

## 6. The musical reason to build this one

FDAM handles percussion. MINOTAUR can generate evolving note material. MAMA64 should excel at **writing a deliberate line, trying different ways to play it and keeping the best take**. The first page should feel like a bass synth. Never require programming a matrix to get a note.

| Constraint on the hardware | Proposed extension | What to do with it |
|---|---|---|
| One address selects the whole step | Independent pitch, articulation, accent and colour read positions | Keep a bassline anchored while another rhythm changes how notes speak. |
| One active pattern carries the whole phrase | Borrow any lane from any of the 64 memories | Audition the articulation pattern from B06 over the notes of A01. |
| A good combination can disappear on the next cycle | Rolling history of resolved steps, printable into a new pattern | Keep the last four bars after hearing them. |
| One switchable ASSIGN port | Four assignable jacks and a 16-channel bus | Send the accent to FDAM, clock to another sequencer, and a ramp to a spectral processor at once. |
| One envelope and a few switched routes | Keep shared-envelope mode, add optional independent filter contour, continuous accent depth and routable modulation | Shape filter attacks without moving the note lengths. |
| Hardware re-patching during a live set | Two recallable routing states with a crossfade | Keep changing the sound while the phrase keeps playing. |

**Two templates, one engine.** Reference 32 links every lane to the same position, uses 32 maximum active steps, eighth-based gates, four maximum hits, classic source and one shared contour. MAMA64 enables 64 steps, eight hits, independent lane settings, CV addressing, parameter locks and history. Switching templates never truncates stored data. Save the previous active length and restore it on return.

## 7. A single pattern with four read positions

```mermaid
flowchart TD
    C["Clock or step trigger"] --> T["One visit"]
    T --> P["Pitch address"]
    T --> G["Articulation address"]
    T --> A["Accent address"]
    T --> S["Colour address"]
    P --> V["Resolved step"]
    G --> V
    A --> V
    S --> V
    V --> E["Gate and glide scheduler"]
    V --> H["64-step history"]
    H --> B["Print to a pattern"]
    E --> O["Mono voice and CV"]
```

All four lane values are sampled atomically on one visit. There is one gate owner and one oscillator pitch. Advancing a colour lane faster never starts another note.

| Lane | Data | Default | Independent example |
|---|---|---|---|
| PITCH | Note and fine offset | Follow master | 16 positions forward |
| ART | Rest, gate fraction, tie, destination glide, hit count, condition and probability | Follow master | 7 positions plus a rest mask, or borrow the entire articulation row |
| ACC | Accent intensity 0…1 | Follow master | Five positions with emphasis on 1 and 4 |
| COLOUR | Up to eight typed locks on voice parameters | Follow master | Eight combinations selected from a sampled CV |

For the listening study the 16-step rest mask is preserved while gate/glide/hit count move independently. Implement **KEEP RESTS** as a switch that takes rest from the master row even while borrowing ART. Make it visible next to the ART source. The locks in the study are cutoff offset and wave blend.

### 7.1 Lane descriptor

Store source pattern ID or SELF, first cell, length, signed rotation, order, follow/free/sample-CV mode, rate numerator and denominator, plus seed. Range-check before publishing. Number cells 1–64 on the panel, 0–63 internally. Each reference is to the donor's raw cells. A donor never follows its own borrowed lane when another pattern reads it. This makes mutual borrowing well-defined.

- FOLLOW uses the master cell with optional rotation. FREE uses the visit count k. At unit rate it advances one location per visit. A 3/2 rate scans indices 0,1,3,4,6… and never generates intermediate triggers. Use integer arithmetic `floor(k*num/den)`.
- Forward and reverse wrap inside the active window. For pendulum, fold an index over period `2*(length-1)` without duplicate endpoints. Length one has index zero. RANDOM uses a deterministic draw per visit and may repeat.
- In sampled address mode use `u = clamp((V-low)/(high-low),0,1)` and `j = min(L-1,floor(u*L))`. The top rail always maps to the last cell. Apply rotation with positive modulo, then add the window origin. Set bounds so origin + L ≤ 64.
- **Direct address** is a separate master transport mode inherited from the hardware. A region crossing generates one visit at the destination, even across a jump of thirty cells. A lane address is only sampled during a visit. Keep those two semantics on separate labelled sockets.
- With all lanes linked, the result must match reading one row. An unpatched address socket falls back to the configured internal reader. A patched zero volt is data.
- A per-lane FREEZE holds its index. Transport HOLD repeats the last resolved row with fresh onset scheduling, while the visit counters stay still. The history still records each repeat. A performance mute advances through the material and writes rests into history.

**Period.** 16 × 7 × 5 pairwise coprime positions produce a 560-step joint cycle, or 35 bars of sixteenths in 4/4. It wraps after about 57.93 s at 145 BPM. A 64-step capture extracts four bars from that longer performance. Its new loop seam is a musical edit. Indicate the seam and let the user rotate the window before storing it.

### 7.2 PRINT 64

Keep a preallocated ring of resolved steps. On each visit record final pitch, rest, gate, tie, glide, accent, hits, applied locks and the timing metadata needed to explain the visit. Use no memory allocation. Keep the last master position and source indices for the inspector. A ratchet never consumes another history slot.

1. PRINT snapshots the completed visit records in chronological order, including the current step once its decisions are resolved. When PRINT coincides with a tick, include that tick. If fewer than 64 exist, show the available count.
2. Default to the last 64 visits. Offer 8, 16, 32, 64 or an editable subrange. Let the player audition a frozen copy while the live bank and history remain intact.
3. Flatten conditions and probability to audible hits or rests, bake the resulting pitches, copy the resolved locks. Remove donor references, rotation offsets and generators. Set playback to forward with all lanes linked. Preserve a tie at the end only if the player enables a wrap tie and the first note sounds. A capture starting mid-slide needs a choice of new attack or an explicit pickup.
4. Save to an empty destination or a confirmed replacement. One undo restores the prior slot and working state. Preserve any unsaved donor edits. Never overwrite the source merely because PRINT was pressed.
5. The default instrument stores **musical events**. Continuous cutoff modulation, external audio, oscillator phase, analog drift, arbitrary transport changes and the actual preceding slide are not recoverable from a row. If clock division, swing or tempo changed during capture, identify the timing change. Offer a single-grid edit or preserve explicit onset offsets in a later take format. Never promise sample-identical replay for arbitrary live input.
6. Pattern history is transient. A printed pattern and its stored relative locks are ordinary patch state. Save a pending print audition in the patch if the user has selected a range but has yet to store it.

## 8. Timing and execution contract

### 8.1 Exact swing model

Define x as score time in quarter notes. The base durations are 8, 4, 2, 1, 1/2, 1/4, 1/8 and 1/16 quarters. Multiply by 1, 3/2 or 2/3 for straight, dotted or triplet. Keep step length D and swing half-pair length I independent. Use a single phase origin across pattern repeats until an explicit reset.

Let a be the fraction of a pair given to the first half, with 0.5 straight. Use x ≥ 0 and I > 0.

```text
pair = 2*I * floor(x / (2*I))
r    = x - pair
W(x) = pair + 2*a*min(r,I) + 2*(1-a)*max(0,r-I)
sample(x) = origin + round(W(x) * 60 * sampleRate / bpm)
```

This piecewise-linear mapping is a functional interpretation of the published swing behavior. It handles boundaries inside a note. Apply it to every start, ratchet and gate end in score time. Quantize absolute boundaries once. Do not accumulate rounded step durations. A moving host tempo needs an integrated beat clock or a piecewise tempo map instead of the constant-BPM final line.

At 145 BPM, 48 kHz, D = 1/4, I = 1/3 and a = 0.61, the third step starts at W(0.5) = 0.5366667 quarters. That is sample 10,659 after rounding. At straight timing it starts at 9,931. The difference is about 15.17 ms. After 8 steps both clocks coincide again. Keep the absolute timing origin at the start of the take.

Use a 5–95% share range initially. At exact extremes the hardware tutorial describes disappearance of one phase. This needs a dedicated collapse policy and tests to prevent infinite zero-length advancement. Reject impossible gate widths before scheduling. Display the bounded value.

### 8.2 Edge priorities and clock domains

1. Read the panel snapshot, MIDI events and CV, detect edges and resolve cable presence. Use Rack Schmitt thresholds of 0.1/1 V for digital triggers. Preserve the reference tempo-CV ranges. Expose a hardware-style slope gate for single advance as an option.
2. Apply STOP/panic before new note triggers. Cancel all scheduled offspring from an obsolete visit. RESET while stopped locates step 1 without sounding it. When running, RESET plays step 1 once and suppresses duplicate clock edges in the next 1 ms. A sustained high RESET repeats step 1 on subsequent valid visits. An armed, stopped transport waits for the first eligible clock.
3. Resolve the current master source. Direct address and single advance treat incoming changes as authoritative. Analog PPQN overrides MIDI clock, then internal clock. Keep independent MIDI start/stop and MIDI clock enables. MIDI Start begins at 1, Continue advances from the retained location. Enforce one visit per sample unless a deliberate sub-sample scheduler exists.
4. At a boundary, apply any due bank/pattern switch before reading new content. Immediate change cancels old ratchets. End-of-pattern change waits for a traversal boundary. For random order use L visits, for pendulum one full folded period. For direct address use an explicit COMMIT or a visit to cell 1.
5. Resolve HOLD, lane addresses, condition, probability, momentary overrides and transpose. Use a counter-indexed seed for random step order, probability and random CV separately. A new random output must not change the notes.
6. Decide tie continuity before closing an old gate. Emit pitch, velocity/accent and gate in that order on the same Rack frame. Update PRINT history once per visit. Run the voice and publish outputs.
7. Emit the clock independently of note and ratchet logic. Settings 2/3/4 follow the configured PPQN pulse stream and its divided versions. Provide a separate STEP output to avoid confusing a pulse with a visit. RESET also resets divider phase.

For Single Advance, use the median of the last three valid periods to estimate ratchet time. Before a second edge, use the previous internal period. Cancel any unsent ratchets when the next edge arrives early. Never invent another main step on a late clock. In direct address mode disable ratchets by default and use the panel tempo as the provisional gate duration. In PPQN mode integrate beat time between edges, correct phase without reversing it, and enter a visible waiting state on timeout. A suitable initial timeout is 2.5 estimated pulse intervals. Never silently switch a live patch to free run.

### 8.3 Notes, gates and locks

Gate width h is a fraction of a hit. For R hits in one visit at x, hit j starts at `x+j*D/R` and ends at `x+(j+h)*D/R`. Warp both. Reserve at least one low sample between interior hits. In reference mode 8/8 implies an outgoing tie. If a step has both a tie and multiple hits, only its final subgate can connect forward. Mark this choice provisional.

| Transition | Gate and pitch result |
|---|---|
| Tie → sounded note | Keep gate high. In sustain mode do not retrigger. Apply incoming pitch and destination glide flag. |
| Tie → rest, failed condition or mute | Drop gate at the boundary, retain most recent pitch. |
| Untied → glide | Retrigger the contour and slew pitch if the destination allows it. |
| Reset or bank cut | Cancel pending hits and terminate old ties. |
| HOLD a rest | Silence remains. Clocks continue. |
| Accent on a ratchet | Fire the accent once per visit. Per-hit accents can be a later switch. |

Locks override the step's parameter base, then live CV applies. On an unlocked step the latest live knob value returns. Never write temporary lock values into Rack parameters. Support eight typed records `{stableTargetId, operation, value}` per cell. Use absolute discrete choices for models, additive octaves for cutoff offsets, normalized absolute levels for crossfades. Reject unknown targets safely. Smooth continuous locks over roughly 3 ms, preserve pitch articulation, and crossfade discontinuous engine changes. Clock source, transport and save destinations cannot be step locks.

## 9. Voice architecture

Keep the one-oscillator experience intact. Let the player turn it into a processing strip or choose another source without losing the phrase.

| Stage | First implementation | Extensions after the core plays correctly |
|---|---|---|
| Source | Phase-coherent saw and variable pulse, both available. Noise and external normal. | OFF, phase distortion, wavetable, FM or modal from sibling engines. Each engine has two explicit timbre macros. |
| Mix | AC crossfade of selected oscillator and noise/external. | Simultaneous saw/pulse blend before MIX. Separate dedicated feedback return with drive and polarity. |
| Filter | Ladder LP and both HP behaviors in §3. Publish pre-VCA audio. | Continuous LP/BP/HP tap mix, optional key tracking, audio-rate cutoff FM. |
| Modulators | Triangle and square taps, shared AD/ASD contour, fixed accent. | Optional second EG, independently variable filter and amp accent depths, tempo-sync LFO. |
| Utility | DC VC MIX, buffered mult, all ASSIGN signals. | Four selectable ASSIGN outs and one 16-channel bus with fixed source order. |
| Output | EG/ON, additive external CV, volume. | Dry monitor of external signal, optional limiter and explicit drive. |

### 9.1 Starting transfer functions

All frequency terms below are design choices where a circuit law is absent. Use volts at the Rack boundary. Use ±1 internally for nominal ±5 V audio. Never confuse raw pitch volts with normalized audio.

```text
kbV      = glide((foldedMidi - 60 + transposeSemitones)/12) + bendV
pitchV   = kbV + tuneOctaves + extOctV + pitchModOct
freqHz   = 261.625565 * 2^pitchV + linFmHzPerVolt * linFmV
duty     = clamp(0.02 + 0.96*width + pwmDepth, 0, 1)
mix      = clamp(mixKnob + mixCV/10, 0, 1)
main     = AC(lerp(selectedWave, externalConnected ? external : noise, mix))
vcMix    = lerp(normal(in1,0V), normal(in2,5V), clamp(vcKnob + vcCV/10,0,1))
cutHz    = 20 * 1000^clamp(cutKnob + cutoffCV/10 + modNorm + accentNorm, 0, 1)
res      = clamp(resKnob + resCV/10, 0, 1)
amp      = clamp((on ? 1 : env) + vcaCV/(on ? 5 : 8) + ampAccent, 0, 1.5)
outV     = 5 * volume * amp * filtered
```

- Expose direct FM sensitivity, initially 100 Hz/V. Clamp negative frequency in Reference pending a hardware test. Offer signed through-zero increments as a digital option. Keep the ordinary VCO MOD pitch branch distinct from LIN FM. Give each a diagnostic solo.
- Start glide with a one-pole law and adjustable 0–2 s time constant. Set a new target before rendering the first sample. Never reset oscillator phase on a legato step. With glide disabled, land immediately. A zero-time glide is exactly direct.
- Attack and decay times can initially range from 0.5 ms to 8 s. For a finite endpoint, move toward the target with coefficient `1-exp(-ln(1000)/(Fs*T))`, then snap after T seconds. If gate drops during attack, decay immediately from current value. The offline sketch instead uses continuous 1 ms attack and 35 ms release time constants.
- For accent use one triggered, exponentially decaying control, initially 42 ms time constant. Route it separately to VCF and VCA and expose its voltage before changing either depth. Keep gain headroom for an accented sustained note. In CV-only mode the external pulse must remain available.
- Change resonance and cutoff at audio rate inside the processing bandwidth. Start with FDAM's ladder and decimator at 2×, compare 1× and 4×. Clamp cutoff below 0.45 of the actual processing rate. Add a deterministic tiny excitation for a silent digital filter to begin self-oscillating only where enabled. Bound any additional feedback loop and explicitly delay it by a sample at its own rate.
- When the source is OFF and MIX is fully external, the instrument can process any Rack voice. When BOTH sources are disabled, silence is expected after stored energy drains, except for intentional self-oscillation. Keep EG, LFO and sequencer outputs alive with audio muted.

### 9.2 A useful second use for the oscillator jacks

Preserve the reference raw saw and pulse outputs in classic mode. When a different engine is active, use a small independent phase accumulator to supply those utility waves at the same fundamental, or deliberately switch them off in OFF mode. Label the behavior. A patch depending on the square tap must never receive an unrelated wavetable because the source engine changed.

## 10. Rack panel and integration

Target approximately 52–56 HP and validate at 100% Rack zoom. Top row contains pitch, glide, PWM, MIX, cutoff, resonance, envelope, volume. Put waveform and filter switches next to their knobs. A dedicated lower strip contains 16 tactile step targets with a 4 × 16 overview. Editing one page must not move playback. Show the tie leaving the current cell and glide entering the destination. Four small row cursors explain which note borrowed which articulation.

Reserve one obvious PRINT button, a length selection, an audition switch and a target bank display. A single button should recover the last phrase without interrupting playback. Require a second action before replacing an occupied destination. Never hide RUN, REST, TIE or GLIDE behind a general settings page.

| Area | Rack contract |
|---|---|
| Original ports | Keep §4's 32 functions. Preserve two different gate labels and clearly distinguish VC MIX from main MIX. |
| Additional timing | STEP, END, dedicated CLOCK, dedicated master ADDRESS, PRINT trigger. If dedicated inputs are patched they take priority over a matching multiplexed TEMPO role. |
| Lane inputs | PITCH ADDR, ART ADDR, ACC ADDR, TONE ADDR. Per-jack bipolar or unipolar range, sampled at visit start. |
| Performance outputs | Four mono ASSIGN selectors, first one doubles as the original. A 16-channel poly cable always mirrors §4.2 in numeric order. Set explicitly which selector controls the CV-only accent exception. Use selector 1. |
| Rack voltage policy | 1 V/oct pitch, nominal ±5 V audio, 0.1/1 V Schmitt, 10 V 1 ms extra triggers. Default original gate/clock ports to 5 V in Reference and selectable 10 V in Rack mode. Take cable presence from connectivity. |
| Automation | Publish sound modes, performance macros and lane lengths as stable parameters, matching the approach in d0pe.labs 2.1. Use discrete quantities for enums. Keep bank content in structured state. |

## 11. Performance recipes

**Bassline with borrowed hands.** Write sixteen notes. Keep rests. Set ART to length seven and ACC to five. Listen through the bar line. When the groove clicks, hit PRINT and audition the last 64 steps. Turn off borrowing in the printed copy and edit one bad transition by hand.

**MINOTAUR as a timbre selector.** Clock MAMA64 normally. Patch MINOTAUR SEQ2 CV through a suitable offset/scale into TONE ADDR. Store eight cutoff and pulse-width variants. The independent register can scramble the sound without changing one bass note. PRINT makes that particular movement editable.

**FDAM through the ladder.** FDAM OUT → EXT AUDIO, MIX clockwise, VCA ON. Sequence accents and the cutoff. Patch FDAM TRIG to GATE IN for independent envelope motion. Then try VCA EG. The drummer and filter player are now separate.

**One clock, different swing.** RackBridge LINK at 4 PPQN → analog CLOCK at 4 PPQN. Use quarter-note tempo 145, step sixteenth, swing interval eighth triplet. Turn clock-out swing off and drive a straight percussion row from ASSIGN. For a four-bar free phrase leave the once-per-bar RESET cable out. A reset on every downbeat would repeatedly return the phrase to bar one.

**From bass to spectrally animated carrier.** Send VCF OUT to a spectral processor's carrier and FDAM OUT to its program. Set VCA EG on MAMA64, take a little of its own VCA OUT for the dry bass. The carrier keeps sounding between dry notes. Patch a slowly changing ASSIGN ramp to a spectral memory address through a level converter.

## 12. Storage, tests and milestones

Persist schema version, 64 pattern memories, dirty working copies, lane references, locks, active/pending pattern, setup flags, tuning, seeds and routing states. Preserve unsaved edits inside the Rack patch even when the instrument's manual bank mode is selected. On restore start gates low and transport stopped unless the host explicitly starts it. Restore held audition data without writing the bank. Include migrations for missing fields and unrecognized enums.

Keep DSP header-only where practical, with a thin Rack adapter. Fixed-size arrays for active rows, history and scheduled subevents. Send editor changes as bounded commands or immutable snapshots. No file reads, mutex waits, JSON parsing, logger calls or heap allocations inside process. Emit decimated visual state without handing the UI live pointers into the sequencer.

| Stage | Acceptance gate |
|---|---|
| M0 · Reference | 32 jacks, 16 ASSIGN choices, four tempo modes, unsolved behaviors isolated in §5.4. |
| M1 · Timing | At 44.1/48/96 kHz check all 24 × 24 step and swing intervals. Check whole-pair conservation and absolute onset error ≤0.5 sample with fixed BPM. Test early clock, held RESET, delayed clock, switch and disappearance. |
| M2 · Voice | Verify raw taps, substitutions, DC utility output, CV addition, PWM silence, legato, release during attack and independent accent destinations. Run hot modulation and zero-input recovery tests. |
| M3 · Expression | Link all rows and compare against a single-address reader. Reproduce the 560-step cycle. Test crossed donor references, 64th cell, full-scale input, address jumps, probability reproducibility and muted steps. |
| M4 · Print | Capture over a ring wrap, audition backwards in the editor, save to a new slot and reload. With constant timing and identical start state, resolved traces match. Exercise first-step pickup and final tie policies separately. |
| M5 · Rack | Verify no state loss on undo, reload and sample-rate changes. Test VCV automation and panel legibility with cables. Add headless tests to the root build and measure CPU with audio-rate modulation. |

---

# Part III · Working study and integration notes

## 13. What runs today [P]

**mama64_study.cpp** is an offline C++17 program. It uses the actual FDAM oscillator, ladder and decimator headers from the combined repository. It generates four passes from in-memory rows using a single pitch trajectory, saw and pulse wave generators in phase, 2× processing, a smoothed low-pass voice and a simple held envelope. The audition file has AC coupling, short edge fades and one common peak trim. The oscillator components are two DSP instances advanced in lockstep to make two taps. A production voice can share one phase.

The study checks voltage-address limits and bin centres for lengths 1–64, swing pair boundaries across 24 intervals at five shares, a mid-step swing crossing, tie/glide, rest and ratchet gaps. For each pass it records the resolved rows to a 64-cell array, schedules the array again, and checks both event equality and sample equality from fresh voice state. This is the flat playback part of PRINT. There is no live rolling buffer, arbitrary donor editor, complete hardware model or Rack module in the study.

| Pass | Start frame | Events including tied destinations | RMS after trim |
|---|---:|---:|---:|
| A | 0 | 52 | −14.58 dBFS |
| B | 317,793 | 52 | −14.64 dBFS |
| C | 635,586 | 55 | −13.82 dBFS |
| D | 953,379 | 55 | −13.31 dBFS |

Each clip rounds its own four-bar duration to the nearest sample. Treat this as a listening comparison, not a phase-locked sixteen-bar loop. Checks passed with GCC 14.2 at -O2 and with address and undefined behavior sanitizers. Leak detection was disabled because the sandbox tracer prevents LeakSanitizer from running. The two builds produced identical WAV and CSV files in this environment.

### Reproduce

Place the source in a checkout of the combined d0pelabs repository, or use its absolute location on the command line. From the repository root on Linux or MSYS2, run the commands below. The program writes **MAMA64_145.wav** and **MAMA64_events.csv** in its working directory, overwriting files of those names. It uses the existing FDAM headers and needs no Rack SDK.

```sh
g++ -std=c++17 -O2 -Wall -Wextra -pedantic -Ifdam/dsp/include mama64_study.cpp -o mama64_study
./mama64_study
```

The CSV uses absolute zero-based start and exclusive end frames. Joined destinations are separate rows without a drop in gate. Cutoff is an additive octave offset and MIX here is the study's saw-to-pulse blend. The WAV and event data are generated assets. The prototype deliberately avoids measuring its own resemblance to an instrument that was never sampled.

## 14. Repository fit and sources

**R · Baseline.** [d0pe1/d0pelabs at eee0e4fc](https://github.com/d0pe1/d0pelabs/tree/eee0e4fcba93544533fc4d98eda219b93ef3b299). See [FDAM oscillator](https://github.com/d0pe1/d0pelabs/blob/eee0e4fc/fdam/dsp/include/fdam/osc.hpp), [ladder](https://github.com/d0pe1/d0pelabs/blob/eee0e4fc/fdam/dsp/include/fdam/parts.hpp), [oversampling](https://github.com/d0pe1/d0pelabs/blob/eee0e4fc/fdam/dsp/include/fdam/oversample.hpp) and [MINOTAUR timing](https://github.com/d0pe1/d0pelabs/blob/eee0e4fc/minotaur/dsp/include/minotaur/clock.hpp). FDAM's classic pulse morph covers a narrower duty range than Mother-32. The study uses that subset. For production extend a shared primitive or implement full variable duty locally. Do not quietly change FDAM's saved sounds.

Add `mama64/dsp/include/mama64/` for the engine, `mama64/src/Mama64.cpp` for the adapter, `mama64/tests/` for headless tests, `mama64/res/` for original artwork and `presets/MAMA64/` for examples. Register a new `MAMA64` model through the combined plugin's manifest, plugin header, init and Makefile. Keep existing identifiers untouched. Check the actual integration branch before editing. The study was built separately without a repository change.

**M.** [Moog Mother-32 User’s Manual](https://cdn.inmusicbrands.com/Moog/Mother32/Mother_32_Users_Manual.pdf). In particular [voice](https://cdn.inmusicbrands.com/Moog/Mother32/Mother_32_Users_Manual.pdf#page=11), [sequencer](https://cdn.inmusicbrands.com/Moog/Mother32/Mother_32_Users_Manual.pdf#page=23), [jacks and routing](https://cdn.inmusicbrands.com/Moog/Mother32/Mother_32_Users_Manual.pdf#page=47), [MIDI and setup](https://cdn.inmusicbrands.com/Moog/Mother32/Mother_32_Users_Manual.pdf#page=56).

**F.** [Moog Mother-32 firmware 2.0 addendum](https://cdn.inmusicbrands.com/Moog/Mother32/Mother-32_Firmware_Update_V2.0.pdf), especially pp. 3–6 and 10–12. The reference targets the documented 2.0 feature set. No claim is made about undocumented revisions.

**Rack.** [VCV Rack voltage standards](https://vcvrack.com/manual/VoltageStandards), covering gate/trigger conventions, pitch, and reset/clock alignment. All extended controls and preset names in Part II are proposals for d0pe.labs.
