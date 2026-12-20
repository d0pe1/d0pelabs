# MOOG LABYRINTH — Architecture Reconstruction & VCV Rack Successor Design

**Version:** 1.0, research compiled 2026-12-19  
**Purpose:** Implementation-oriented technical handoff to a CLI / VCV Rack MCP agent.  
**Scope:** Documented hardware operation, signal routing, panel functions, patch jacks, sequencer algorithm, proposed DSP architecture and optional digital enhancements.  
**Evidence policy:** `DOC` = explicitly in Moog manual; `INFER` = follows functionally from published signal graph but exact circuit unspecified; `PROPOSED` = new virtual-only feature. Do not equate proposed features with hardware facts.

**Primary source:** [Moog Labyrinth User Manual, official PDF](https://cdn.inmusicbrands.com/Moog/Labyrinth/LABYRINTH-MANUAL%201.pdf) — esp. printed pp. 8–11, 25–47, 58–60. [Moog product page](https://www.moogmusic.com/synthesizers/labyrinth/). PDF figure p. 58 illustrates clock/generation/synthesis control, p. 59 illustrates detailed audio signal routing.

---

## 1. Architectural identity [DOC]

- **This is not two self-contained polysynth voices.** Two analog oscillators feed a shared four-source saturating mixer. Its audio then feeds two processing paths, each with its own VCA; these paths can run independently in parallel or cascaded in either order.
- Oscillator 1: main sine-wave VCO, approximately 20 Hz–5 kHz.
- Oscillator 2: lower-range triangle MOD VCO, from subaudio to approximately 1.3 kHz.
- MOD VCO applies **through-zero FM** to main sine VCO, preserving pitch center through frequency sign changes.
- A ring modulator receives both oscillators; variable-tone noise is a fourth audio source.
- Wavefolder is voltage-controlled diode-transistor hybrid, with bipolar DC BIAS, and a smoothed continuously controllable fold response.
- Filter is a **two-pole state-variable filter**, morphing LP to BP. **Not a classic four-pole ladder.**
- Processing chain switch: PARALLEL, VCW→VCF, VCF→VCW.
- Two separately gain-controlled post-processing VCAs are *both* EG2-normalled, then blended with CV-controllable crossfader.
- EG1 is a decay modulation envelope; EG2 is decay amplitude envelope. Both approx. 10 ms to greater than 5 s; triggers mixed between Seq 1 and Seq 2.
- Dual digital generative sequencers: each 8 binary steps + stored per-step CV, independent clocks; may be chained; quantized CV; corruption/rewrite and write-head address offsets.
- Patchbay: 8 rows × 4 columns, 32 jacks = 20 inputs + 12 outputs; one jack is TRS Type A MIDI input.

## 2. Default audio graph [DOC except where marked]

```text
Main SINE VCO ────────────────────────────┐
      ▲                                   │  mixer level, driven >12 o'clock
      │                                   ▼
      │             MOD VCO TRI ─────► 4-SOURCE SATURATING MIXER
      │                 │                  ▲
      ├── through-zero FM ◄──┘            │
      │                 │                  │
      └─ (main x mod) ─ RING MOD ──────────┤
                        VARIABLE NOISE ──┘
                                           │
                                     MIXER OUT jack
                                           │
                      ┌────────────────────┴────────────────────┐
                      ▼                                         ▼
                VC WAVEFOLDER                           STATE VARIABLE VCF
                FOLD + BIAS                                   LP↔BP
                      │                                         │
                      └──── ORDER (PARALLEL / VCW>VCF / VCF>VCW)
                                           │
                            ┌──────────────┴──────────────┐
                            ▼                             ▼
                       VCW-path VCA                  VCF-path VCA
                        EG2 normal                    EG2 normal
                            └──────────────┬──────────────┘
                                           ▼
                                     CV BLEND
                                           ▼
                                         VOLUME
                                           ▼
                           VCA OUT and rear audio/headphones
```

**Accurate ORDER interpretation:**

- `PARALLEL`: `MIXER→VCW→VCA_W` **and** `MIXER→VCF→VCA_F`; BLEND crossfades between VCW and VCF branches.
- `VCW→VCF`: `MIXER→VCW`, with the VCW output feeding the VCF. BLEND crossfades *VCW output* against *VCW→VCF output*, after the branch VCAs.
- `VCF→VCW`: `MIXER→VCF`, with the VCF output feeding VCW. BLEND crossfades *VCF→VCW output* against *VCF output*, after branch VCAs.
- VCW IN and VCF IN can change the input of their processor independently via patching. Verify their exact switching/normal effects against the printed p. 59 signal flow before claiming module-level circuit equivalence.
- Utility mixer is *separate* from this main audio chain: `U MIX 1 (RING normal) → adjustable attenuation + U MIX 2 (unity) → U MIX 1+2 OUT`; patch it back into a voice path to influence synthesis.

**Critical differences from DFAM:** main oscillator is sine (not triangle/square switch), second is triangle, FM is through-zero from MOD→main, filter is a 2-pole SVF, wavefolder is central, and generative sequencers store random CV rather than providing eight manual CV pots.

## 3. Modulation/control normalizations [DOC]

| Modulation destination | Source without patch | Control | With external patch |
|---|---|---|---|
| Main VCO pitch | Main FREQUENCY + SEQ1 (scaled) + EG1 (bipolar) | SEQ1 AMT, EG1 AMT | Main 1V/OCT CV adds to base pitch |
| MOD VCO pitch | MOD FREQUENCY + SEQ2 (scaled) + EG1 (bipolar) | SEQ2 AMT, EG1 AMT | M VCO 1V/OCT CV adds to base pitch |
| Main VCO through-zero FM | MOD VCO waveform | MOD→VCO FM AMT | No explicit dedicated FM patch input |
| VCW FOLD | FOLD knob + EG1 normalled + SEQ1 CV | EG1/CV AMT attenuverter, SEQ1 AMT | FOLD jack replaces *EG1 normal*; scaled by EG1/CV AMT; added to fold knob and SEQ1 |
| VCF CUTOFF | CUTOFF knob + EG1 normalled + SEQ2 CV | EG1/CV AMT attenuverter, SEQ2 AMT | CUTOFF jack replaces *EG1 normal*; scaled by EG1/CV AMT; added to cutoff knob and SEQ2 |
| VCW-path VCA gain | EG2 normalled | VCA control from EG2 | VCW VCA CV jack **replaces** EG2 normal |
| VCF-path VCA gain | EG2 normalled | VCA control from EG2 | VCF VCA CV jack **replaces** EG2 normal |
| BLEND | BLEND knob | Blend | BLEND CV jack **adds** to knob |
| U MIX input 1 | Ring modulator output | U MIX 1 LVL | U MIX 1 jack **replaces** ring-mod normal |
| U MIX input 2 | No normal signal | Unity gain | U MIX 2 jack takes signal |
| Clock 1 | Internal tempo clock; MIDI takes over when active | Tempo / MIDI div | CLOCK 1 patched gate replaces internal clock normal |
| Clock 2 | Clock 1 jack signal normalled | Clock | CLOCK 2 patched gate replaces CLOCK 1 normal |
| EG2 trigger | Shared TRIGGER / sequencer EG TRIG MIX | EG TRIG MIX | Inserting EG2 TRIG independently triggers EG2 and disconnects common TRIGGER input from EG2 (TRIGGER IN then triggers EG1) |

**Notes:** A plugged source and a summed source are not the same. In particular, EG1 normalled to FOLD and CUTOFF is interrupted by inserting external CV; SEQ1/SEQ2 modulation remains. Do not implement as naive global summing.

## 4. Every patch jack: physical row-major inventory [DOC]

Patchbay has 4 columns × 8 rows. Labels below reflect the printed panel and manual; `IN` / `OUT` refer to direction. `±5V` means -5V to +5V.

| Row | Column 1 | Column 2 | Column 3 | Column 4 |
|---|---|---|---|---|
| 1 | VCO 1V/OCT **IN** | M VCO SYNC **IN** | M VCO 1V/OCT **IN** | VCA **OUT** |
| 2 | BLEND **IN** | M VCO **OUT** | NOISE **OUT** | MIXER **OUT** |
| 3 | VCW IN **IN** | FOLD **IN** | VCW VCA CV **IN** | EG1 **OUT** |
| 4 | VCF IN **IN** | CUTOFF **IN** | VCF VCA CV **IN** | EG2 **OUT** |
| 5 | U MIX 1 (RING) **IN** | U MIX 2 **IN** | U MIX 1+2 **OUT** | EG2 TRIG **IN** |
| 6 | CLOCK 1 **IN** | BIT FLIP 1 **IN** | SEQ1 CV **OUT** | SEQ1 TRIG **OUT** |
| 7 | CLOCK 2 **IN** | BIT FLIP 2 **IN** | SEQ2 CV **OUT** | SEQ2 TRIG **OUT** |
| 8 | MIDI **IN** | TRIGGER **IN** | RESET **IN** | CLOCK **OUT** |

### Inputs (20)

| Input | Electrical range | Function / note |
|---|---|---|
| VCO 1V/OCT | ±5V | Calibrated 1 V/oct main sine VCO pitch; added to front-panel FREQUENCY |
| M VCO SYNC | 0…+5V | High gate resets modulation VCO (verify gate high behavior in test) |
| M VCO 1V/OCT | ±5V | Calibrated 1 V/oct triangle MOD VCO pitch |
| BLEND | ±5V | Added to front-panel crossfade position |
| VCW IN | ±5V audio | Audio input to wavefolder section |
| FOLD | ±5V | Summed with VCW FOLD knob via bipolar EG1/CV AMT; interrupts EG1 normal |
| VCW VCA CV | 0…+8V | Replaces EG2 as wavefolder-path VCA gain control |
| VCF IN | ±5V audio | Audio input to filter section |
| CUTOFF | ±5V | Summed with VCF CUTOFF knob via bipolar EG1/CV AMT; interrupts EG1 normal |
| VCF VCA CV | 0…+8V | Replaces EG2 as filter-path VCA gain control |
| U MIX 1 (RING) | ±5V audio/CV | DC-coupled utility input 1; attenuated by U MIX 1 LVL; replaces ring modulation normal |
| U MIX 2 | ±5V audio/CV | DC-coupled utility input 2, unity gain |
| EG2 TRIG | 0…+10V | Rising edge triggers EG2 independently; common TRIGGER IN then drives only EG1 |
| CLOCK 1 | 0…+10V | SEQ1 clock; internal/MIDI clock normalled |
| BIT FLIP 1 | 0…+10V | Digital bit inversion command at SEQ1 *write head* when high |
| CLOCK 2 | 0…+10V | SEQ2 clock; CLOCK 1 normalled |
| BIT FLIP 2 | 0…+10V | Digital bit inversion command at SEQ2 *write head* when high |
| MIDI | Type A 3.5mm TRS | MIDI RX: Clock, Note On, Start/Stop/Continue (MIDI is not a CV jack) |
| TRIGGER | 0…+10V | Rising edge triggers both EGs by default; only EG1 if EG2 TRIG inserted |
| RESET | 0…+10V | Rising edge resets playhead to step 1 preserving relative writehead offset |

### Outputs (12)

| Output | Electrical range | Source |
|---|---|---|
| VCA | ±5V audio, 10 Vpp | Final post-volume audio |
| M VCO | ±5V audio/CV | Triangle MOD VCO |
| NOISE | ±5V audio | Variable tone noise |
| MIXER | ±5V audio | Four-source saturating premix |
| EG1 | 0…+8V CV | Modulation decay envelope |
| EG2 | 0…+8V CV | Amplitude decay envelope |
| U MIX 1+2 | ±5V audio/CV | Attenuated input 1 plus unity input 2 |
| SEQ1 CV | ±5V CV (default bipolar) | Current playhead stored voltage × CV RANGE, then quantization |
| SEQ1 TRIG | 0…+5V CV | Pulse when SEQ1 current bit is ON |
| SEQ2 CV | ±5V CV (default bipolar) | Current playhead stored voltage × CV RANGE, then quantization |
| SEQ2 TRIG | 0…+5V CV | Pulse when SEQ2 current bit is ON |
| CLOCK | 0…+5V CV | Current master clock output, internal or MIDI |

Manual pp. 39–45 are authoritative for this table. The user-editable global setting can change sequencer CV output polarity to unipolar 0…+5V. Beware treating MIDI as a regular TS cable jack.

## 5. Panel controls [DOC]

### Oscillator and source section
- `VCO FREQUENCY` (~20 Hz…~5 kHz), `EG1 AMT` bipolar, `SEQ1 AMT` (at full QTZ)
- `MOD VCO FREQUENCY` (subaudio…~1.3 kHz), `EG1 AMT` bipolar, `SEQ2 AMT` (at full QTZ)
- `MOD→VCO FM AMT` through-zero FM depth
- `VCO LVL`, `MOD VCO LVL`, `RING MOD LVL`, `NOISE LVL` (VCO, MOD and noise saturate above noon; ring-mod channel does **not** overdrive above noon)
- `NOISE TONE` dark/low-frequency ↔ bright/high-frequency

### Audio processing / gain section
- `VCW FOLD`, `VCW EG1/CV AMT` bipolar, `VCW SEQ1 AMT`, `VCW BIAS` bipolar
- `VCF CUTOFF` approx. 20 Hz…20 kHz, `VCF EG1/CV AMT` bipolar, `VCF SEQ2 AMT`, `RESONANCE` near self-oscillation, `FILTER MODE` LP↔BP
- `ORDER` 3-position switch: VCW→VCF / PARALLEL / VCF→VCW
- `BLEND` voltage-controlled crossfade; `VOLUME` final level
- `U MIX 1 LVL` attenuator of ring-mod-normalled utility input
- `EG TRIG MIX` seq1/seq2 trigger contribution/velocity
- `EG1 DECAY`, `EG2 (VCA) DECAY` each ~10 ms to >5 s, essentially zero attack

### Sequencing/control section
- `TEMPO`, `TRIGGER`, `RUN/STOP`, `BUFFER`, `RESET`, `ADVANCE`, `CHAIN SEQ`
- For EACH sequencer: `LENGTH`, `BIT SHIFT`, `BIT FLIP`, `CORRUPT`, `SEQ CV RANGE`, eight bit-position LEDs (play/write/status feedback).

## 6. Sequencer: actual algorithmic state model [DOC]

**Do not turn this into a traditional 8-pot sequencer.** Its fundamental data unit is a *bit state PLUS its stored bipolar CV voltage*, and it has separate read/play and write positions.

```cpp
struct LabyrinthStep {
    bool active;           // bit ON -> trigger on playhead arrival
    float storedVoltage;   // random value drawn in [-5, +5] V when bit turns ON
};
struct LabyrinthSequence {
    LabyrinthStep steps[8];
    int length;            // 1..8
    int playHead;          // current read address
    int writeOffset;       // relative to playhead, preserved across reset
    float corrupt;        // voltage replacement and optional bit mutation
    float cvRange;        // attenuate raw voltages before quantizer
    // shared/global quantizer mode, clock routing, chain mode
};
```

- Default clock is internally generated and feeds Clock 1, which normals to Clock 2. Sequencers can instead receive independent external clocks. MIDI clock can drive the master timing.
- At each active step, the sequencer issues a trigger, and current stored CV is sent to its pitch/modulation destinations. OFF steps do not issue a trigger.
- `BIT FLIP` changes current **write-head** bit. When turned ON, a random bipolar CV is generated and stored for that position. Turning off removes the trigger; avoid inventing how the stored CV is handled when off until measured/documented.
- `BIT SHIFT`: rotate stored bit states (and associated CV data, by functional meaning) around current length, end wrapping to beginning; external test should check both gate and CV move together.
- `LENGTH`: cycles 8→7→...→1→8. `RESET` returns playhead to first step, preserving write offset.
- Write head normally tracks playhead; `BIT SHIFT+ADVANCE` increments its relative offset, letting mutation happen ahead of/behind playback.
- `CORRUPT` below noon updates stored CV values probabilistically but preserves note-on bit/gate pattern. Approx. zero→25% probability from min to noon (manual example). Above noon, stored CV mutation rises toward ~50% while bit flips independently increase from 0% toward ~50% at maximum. Exact knob curve remains unprovided.
- `SEQ CV RANGE` attenuates the raw [-5,+5] V voltage **before quantization**. Range zero collapses toward root; large range spans broader intervals.
- Sequencer quantization includes unquantized + 15 named scales; one global quantizer setting can be changed through button combos. See table below.
- `BUFFER` holds one snapshot of both sequences, including bit states and setup (manual specifically lists bit states, quantization, write offsets, lengths, chain setting); verify whether *stored random voltages* are serialized in actual hardware if exact emulation matters. The performance workflow is SAVE → CORRUPT → RECALL.
- `CHAIN SEQ` uses up to 16 steps by combining sequences; playheads remain offsetable, clocks can differ. Moog explains that this allows two 16-step control streams sharing the same step storage but with distinct scale/phase/clock. Do **not** confuse 'two independent 16-step registers' with 'two 16-step readers over shared/chained storage.'

### Quantization modes [DOC]

1. Unquantized
2. Chromatic
3. Major
4. Pentatonic
5. Melodic Minor
6. Harmonic Minor
7. Diminished 6th
8. Whole Tone
9. Hirajoshi Pentatonic
10. 7 Sus 4 (1,4,5,b7)
11. Major 7th (1,3,5,7)
12. Major 13th (1,3,5,6,7,9)
13. Minor 7th (1,b3,5,b7)
14. Minor 11th (1,b3,4,5,b7,9)
15. Hang Drum tuning
16. Quads tuning / minor thirds

### Key commands [DOC]

- `LENGTH+RESET`: restore length to 8.
- `BIT SHIFT+RESET`: undo rotation to original position.
- `BIT SHIFT+ADVANCE`: writehead offset +1; plus RESET: writehead offset reset.
- `SEQ1 BIT SHIFT + BIT FLIP/LENGTH`: quantizer mode +/-.
- Chained `SEQ2 BIT SHIFT`: phase-offset reader 2; with RESET: realign.
- `BUFFER` hold ~1 second: save; short press: recall.
- `BUFFER+RESET` hold: clear sequence.
- `SEQ2 BIT SHIFT + BIT FLIP/LENGTH`: MIDI clock division +/-.

### Trigger and envelope routing [DOC]

```
SEQ1 bit ON → SEQ1 TRIG ──┐
                          ├→ EG TRIG MIX → common EG1 + EG2 trigger bus
SEQ2 bit ON → SEQ2 TRIG ──┘
                               ▲
MANUAL / EXT TRIGGER ──────────┘

external EG2 TRIG inserted: independent EG2 trigger and TRIGGER IN then only EG1
EG1 → main+mod pitch, FOLD, CUTOFF (via attenuverters)
EG2 → VCW VCA and VCF VCA (normally)
```

EG TRIG MIX is not merely OR: it sets relative trigger level/velocity. Extremes suppress one sequence, center equal level. Recreating amplitude response is part of behavioral validation.

### Clock and MIDI [DOC]
- MIDI TRS Type A, responds to MIDI clock, Note On, Start/Stop/Continue, Song Position 0.
- 24 PPQN MIDI clock, adjustable division (button combo).
- MIDI clock activity switches master timing to MIDI; if no MIDI clock for 5s, reverts to internal clock; patched external clocks take priority.
- MIDI Note On transposes sequencer quantized CV root when quantization is enabled; when transport is stopped also triggers sound.
- MIDI Start resets and starts; Stop halts; Continue resumes without resetting.
- Global settings: RESET IN can optionally also restore BUFFER, CV OUT can be ±5V or 0…+5V.

## 7. Control graph for an implementation [INFER aligned to manual diagram]

```text
masterClock = externalMidiClockIfActiveElseInternalTempo
clock1 = jack(CLOCK1) ? extClock1 : masterClock
clock2 = jack(CLOCK2) ? extClock2 : clock1

on clock1 rising edge: seq1.advancePlayWrite(); seq1.mutateAtWriteHead()
on clock2 rising edge: seq2.advancePlayWrite(); seq2.mutateAtWriteHead()

seq1CV = quantizer(seq1.currentStoredCV * seq1.range, rootTranspose)
seq2CV = quantizer(seq2.currentStoredCV * seq2.range, rootTranspose)
seq1Trig = seq1.currentBitActive && edge1
seq2Trig = seq2.currentBitActive && edge2

EG_TRIG = weightedTriggerMix(seq1Trig, seq2Trig, triggerMixAmount)
EG1.trigger(EG_TRIG || manualTrigger || externalTrigger)
EG2.trigger(EG_TRIG || manualTrigger || externalTrigger, unless EG2_TRIG plugged)

mainOscPitch = mainFreq + mainEG1Amount*EG1 + mainSEQAmount*seq1CV + main1voct
modOscPitch  = modFreq + modEG1Amount*EG1 + modSEQAmount*seq2CV + mod1voct
mainSample = mainSineOsc.withThruZeroFM(modTriangleSample, fmDepth)
ringSample = ringMod(mainSample, modTriangleSample)
sourceMix = saturatingMixer(mainSample, modTriangleSample, ringSample, toneNoiseSample)

fold = foldKnob + foldEG1OrExternalCV*foldCVAmount + seq1CV*seq1FoldAmount
cut  = cutKnob + cutoffEG1OrExternalCV*cutoffCVAmount + seq2CV*seq2CutAmount

if order == PARALLEL:  a=Wavefold(sourceMix,fold,bias); b=SVF(sourceMix,cut,res,mode)
if order == FOLD_FILTER: a=Wavefold(sourceMix,fold,bias); b=SVF(a,cut,res,mode)
if order == FILTER_FOLD: b=SVF(sourceMix,cut,res,mode); a=Wavefold(b,fold,bias)

ampA = VCA(a, jack(VCWVCA) ? extCV : EG2)
ampB = VCA(b, jack(VCFVCA) ? extCV : EG2)
output = volume * Crossfade(ampA,ampB,blendKnob+blendCV)
```

**Warning:** This is a behavioral pseudocode model, not an analog circuit simulation. Trigger edge ordering, phase update ordering, transfer curves, and normalization switching deserve tests. Audio feedback through Rack cables includes the host's scheduling and cable delays.

## 8. Proposed virtual successor: LABYRINTH² [PROPOSED]

**Design intention:** Preserve the original 'chance + recurrence + time-varying harmonic complexity' experience. Avoid turning it into a generic all-purpose digital polyphonic synth. Keep patch discoveries easy and preserve 'freeze the interesting state' as a first-class operation.

### A. Generative sequencer extensions (cheap CPU, high musical value)
1. Keep the original `bitOn + storedCV + playHead + writeHead + CORRUPT` engine as **CLASSIC** mode.
2. Expand each register to 1–32 or optionally 64 steps, without adding one knob per step.
3. Independent clock, clock division, reset, direction, swing and clock probabilities.
4. **Addressable playhead input:** 0–10V or normalized index selects read address; mode CLOCK / DIRECT / OFFSET / XOR / INTERPOLATE. Define gates only for discrete addressed steps; interpolation affects CV only.
5. **Addressable writehead input:** separate controls for where mutations are written; can be driven by other register or LFO.
6. **Cross corruption:** seq A's CV influences seq B's write probability; seq B's bitmask XORs with A's; or A's gates become B's mutation clock.
7. Introduce 3 separate mutation dimensions: `P(value rewrite)`, `P(bit flip)`, `P(address displacement)` instead of coupling all to one knob. Provide `CORRUPT` macro for performance.
8. Allow `mutateOn` Writehead arrival / Trigger / External gate / Clock divider / Pattern loop.
9. Pattern genealogy: 8 snapshots, undo/redo of mutation, fork/merge two stored bit and CV patterns; deterministic RNG seed per snapshot.
10. Independent quantizer scale, root, microtonal scale selection and note-range attenuation *after* or *before* quantizer. Default original order remains range→quantize.
11. Per-step additional modulation-lane values (2–4 lanes), generated and corrupted separately from gate+pitch.
12. Expose sequence CV and gates as Rack polyphonic channels, with per-lane destinations.
13. Length per lane and polymetric relations; implement state machine in fixed arrays to avoid audio-thread allocations.

### B. Synthesis upgrades (free in virtual, retain Labyrinth identity)
1. Keep main sine + triangle MOD VCO + TZFM as the default. Add alternate oscillator models as *slots*: VA, wavetable, phase-distortion, modal resonator and phase-modulation operator, limited to models with meaningful tonal differences.
2. Add **secondary injection / cross-mix** between oscillator pairs, but retain default original ring modulation for authenticity.
3. Wavefolder models: smoothed diode approximation (reference), Chebyshev polynomial folding, Buchla-inspired fold, asymmetrical fold, phase-fold and chaotic nonlinear fold. Control `FOLD`, `BIAS`, `SYMMETRY`, `DYNAMICS`.
4. Filter models: reference 2-pole LP↔BP SVF, HP/notch extensions, resonator bank, comb/feedback, nonlinear ladder as a *bonus*, not a substitute for the original filter.
5. ORDER as a **routing scene** with PARALLEL / FOLD→VCF / VCF→FOLD / FEEDBACK / CROSSFEED. Switching can occur at step boundaries; optionally equal-power crossfade among topology outputs.
6. Flexible VCAs: independent EG2, EG1, sequencer gate, or dedicated contour; stereo processing path output optional.
7. Utility mixer evolves to a small audio/CV matrix capable of VCA gain, inverting, rectifying, wave-shaping CV and feedback with safe saturation.
8. Rate-aware DSP: fixed-rate event sequencer, audio-rate FM/filter/fold, oversampling near hard nonlinearities (configurable 1×/2×/4×); no allocations in Rack `process()`.

### C. The signature virtual-only feature: GRAPH LOCKS

- Per active step, store one **routing-state ID**, alongside gate/CV. The ID selects which synthesis graph is active.
- Graph scenes can differ in processor order, filter model, fold curve, FM routing, mod-matrix assignments, and whether the two path VCAs are linked.
- Graph changes should be scheduled on an explicit event boundary, not arbitrary asynchronous UI callback. For topology changes use temporary dual rendering and short crossfade; for smoothed coefficients, smooth the parameter rather than switching complete graphs.
- This realizes 'sequencing the architecture itself' with deterministic transitions rather than unpredictable clicks.

### D. PERFORMANCE MACROS
- `DRIFT`: conditional mutations of note CV and gate pattern, preserving rhythmic identity at low settings.
- `ENTANGLE`: bidirectional sequence cross-addressing, clock influence, and mutually weighted mutation.
- `FOLD`: maps main/secondary stage wavefold, bias and output mix.
- `TOPOLOGY`: morphs between programmed routing scenes (optionally at step boundaries).
- `RECALL`: return to one of 8 snapshots while preserving clock phase if selected.

### E. Suggested Rack packaging
- **LABYRINTH² CORE:** original-grade oscillator, waveform FM, mixer, wavefolder, 2-pole SVF, dual VCA+blend, 2× generative sequences, 32 patch points as practical. Performance-friendly primary panel; sensible normals.
- **LABYRINTH² MATRIX (expander):** in-depth assignment/graph scenes, additional CV outputs, per-step lock editing, cross-feedback diagnostics, pattern genealogy.
- DSP core independent of Rack widgets, with headless rendering/benchmarks and state snapshot export through MCP. Rack expander data exchanged safely using standard double-buffer messages.

## 9. Implementation milestones [PROPOSED]

P0 — **Reference reconstruction.** Model the stock signal flow and patch normalizations; build a reference Rack patch through the MCP; verify audio order modes, envelope normals, two clocks, 8-bit mutation, quantization, read/write offset, TRIGGER vs EG2 TRIG.

P1 — **Native DSP.** Move tested oscillator/mod oscillator/ring/noise/mixer/fold/filter/VCA behavior into a reusable C++ DSP core. Avoid overclaiming circuit equivalence. Bench at 44.1/48/96 kHz.

P2 — **Register mutation engine.** Strongly typed state structures, independent seeded RNG, legacy mode, 32-step extension, independent address inputs, cross-sequencer routing and snapshotted generation. Tests for deterministic replay.

P3 — **Instrument personality.** Add 2–3 extra fold algorithms, phase-distortion and wavetable oscillators, graph locks, routing scenes and per-step modulation parameter locks. Optimize artifacts and switch handling.

P4 — **Live reliability.** CPU benchmarks, anti-aliasing, modulation stability, headless audio render, lock-free Rack state handoff, serialization/migration of project states, preset compatibility, focus on 145 BPM electro patterns.

## 10. Verification / non-invention checklist

- [ ] Main VCO vs MOD VCO frequency range and waveform accurately represented.
- [ ] MOD→main thru-zero FM sign and depth behavior measured; do not silently substitute ordinary exponential FM.
- [ ] Mixer ring channel behaves differently than other saturation channels.
- [ ] ORDER modes and intermediate/final blend states match Moog signal graph.
- [ ] VCW FOLD input removes EG1 normal, but SEQ1 modulation continues.
- [ ] CUTOFF input removes EG1 normal, but SEQ2 modulation continues.
- [ ] VCW VCA CV and VCF VCA CV independently replace EG2 normals.
- [ ] EG2 TRIG insertion decouples EG2 from common TRIGGER input.
- [ ] Clock2 is normalled from Clock1, Clock1 from internal/MIDI.
- [ ] BIT FLIP modifies WRITE head, not invariably PLAY head.
- [ ] CORRUPT below noon does not change bit ON/OFF pattern.
- [ ] CV RANGE attenuation occurs before quantization.
- [ ] All sequencer outputs remain valid in different quantizer modes and unipolar setting.
- [ ] Buffer preserves sufficient state for reproducible recall (verify exact stored-CV behavior by experiment).
- [ ] Cross-sequencer modulation that creates cycles has explicit scheduling/delay semantics.
- [ ] Graph transitions either crossfade or otherwise eliminate unwanted clicks.
- [ ] DSP outputs are finite, denormal-safe, and spectrally appropriate across sample rates.

## 11. Sources and uncertainties

### Direct documentation
- [Official Moog Labyrinth User Manual PDF](https://cdn.inmusicbrands.com/Moog/Labyrinth/LABYRINTH-MANUAL%201.pdf), 60 printed pages. Signal-flow diagrams pp. 58–59; patchbay pp. 39–45; sequencer pp. 11–18, 35–38; MIDI pp. 46–47.
- [Moog Labyrinth product page](https://www.moogmusic.com/synthesizers/labyrinth/)
- [Moog quantization modes support article](https://moogmusic-help.freshdesk.com/en/support/solutions/articles/69000872878-moog-labyrinth-setting-quantization-modes)
- [Moog official video: Sequencers Playing Sequencers](https://www.youtube.com/watch?v=2YYsApRPG2U)
- [Moog official video: Labyrinth as a Drum Machine](https://www.youtube.com/watch?v=vKyw0MNVnJM)

### Implementation details NOT proved from public functional diagram
- Precise analog wavefolder components, transistor/diode topology, breakpoint smoothing and transfer function.
- Exact state-variable filter cell, resonance feedback transfer curve and response to modulation beyond documented conceptual behavior.
- Through-zero analog oscillator frequency integration mechanism and audio-rate alias/feedback behavior.
- Mixer overdrive transfer curves and ring modulation circuit non-idealities.
- EG's decay curvature and retrigger from non-zero amplitude.
- Exact probability curve of CORRUPT and mutation ordering when writehead and playhead coincide.
- Random-number generator quality, seed persistence, full buffer serialization details.
- Voltage threshold hysteresis, pulse width, timing jitter, and clock reset edge ordering.

**Agent policy:** Never 'fill in' any of these with supposed Moog circuit facts. State the algorithmic substitute as a design choice and test the behavior with a physical unit if accuracy matters.
