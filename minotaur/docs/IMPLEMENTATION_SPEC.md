# MINOTAUR — Implementation Specification

**Version:** 0.1.0 · **Date:** 2026-12-19 · **Status:** normative engineering handoff / implementation target  
**Target:** VCV Rack 2.6.6 / C++17 / Rack SDK; Windows x64 primary.  
**Working definition:** a synthesis-agnostic, dual-register, patchable, semi-modular instrument. Preserve the *functional architecture and musical interaction* of the Moog Labyrinth, then extend the things that analog hardware and a fixed panel make inconvenient.  
**Not the goal:** an intentionally creepy synth, a DFAM variant, or an audio clone of undocumented Moog analog circuitry.

> **Directive to coding agents:** Do not substitute generic Euclidean sequencers, simple random-step CVs, a traditional subtractive synth, or a fixed oscillator pair for the specified model. Implement the sequencer/register behavior first. Preserve every feature tagged **[REF]** in Labyrinth-compatible operation; implement **[EXT]** features as independent opt-ins. Anything tagged **[MEASURE]** is not specified by the public manual sufficiently to claim electrical/sonic fidelity: do not invent hardware facts.

## 0. Evidence, notation, and scope control

- **[REF]** Published Moog Labyrinth functional behavior, as explicitly described in its 2024 user manual, pp. 10–11, 16–18, 25–47, 58–59. **Reference behavior** means functional equivalence, not hardware-equivalent analog transfer curves.
- **[EXT]** MINOTAUR's normative software behavior. These choices do not claim to be Moog features.
- **[MEASURE]** Source does not disclose exact ordering, RNG distribution/seed, pulse duration, curve, transfer function, quantizer intervals, or other numerical behavior; mark and resolve with a real-unit test if literal matching is required.
- **MUST** is release-blocking; **SHOULD** is required unless explicitly deferred in the issue tracker; **MAY** is optional.
- **All voltages** refer to VCV Rack conventions; audio level is nominally ±5 V at module connections unless specifically indicated. Frequencies are hertz, durations seconds, sample offsets integer samples, and MIDI note numbers 0–127.
- **Labyrinth-compatible** means the published patch topology, control interactions and state transitions match the manual. Do not claim a bit-exact replica of Moog's digital firmware or a circuit-accurate replica of its analog voice.
- Source references and pertinent sibling repositories appear in §18.

## 1. Product contract and explicit non-goals

MINOTAUR MUST operate in three roles, independently of source-engine selection:

1. **Self-contained voice:** its two source slots, mixer, processing paths, envelopes, and output make sound.
2. **Hybrid processor/instrument:** one or both internal sources are replaced with audio from other VCV modules; MINOTAUR's cross-modulation, mixing, filter, wavefolder, envelopes, sequencers and routing remain available.
3. **Sequencer / controller / audio processor:** both internal sources are OFF; external audio and/or the internal processing and exposed CV/gate outputs remain useful. Source DSP MUST genuinely stop computing when disabled, not merely be muted downstream.

The defining feature is **two interacting register sequencers with read/write heads, mutating stored gate and voltage data, and configurable control destinations**. The source engines are interchangeable modules behind common interfaces, not the identity of the product.

Hard exclusions for v1: polyphonic instrument allocation beyond one voice per source slot; running third-party VCV modules *inside* MINOTAUR; reverse-engineering or copying Moog firmware/circuit artwork; code generation from an LLM on the audio thread; hidden stochastic changes when mutation is zero; changing the core timing rules to suit a UI shortcut. VCV polyphonic *external jack handling* MAY be added later with an explicit channel policy.

## 2. Canonical functional reference: Moog Labyrinth

### 2.1 Two digital generative sequencers [REF]

- SEQ1 and SEQ2 each own **eight positions**, each with an enabled gate **bit** and an **associated stored CV**, not eight binary steps encoding one voltage. A position stores both fields independently.
- When a bit transitions OFF→ON via **BIT FLIP**, a new random CV in **[-5 V,+5 V]** is generated and stored. ON→OFF removes gate activation; the stored CV remains independently representable.
- Each sequencer has a **PLAY head** and **WRITE head**. At the factory-like default they align; their offset can be changed. Playing a gate-on position produces a trigger. The **CV output corresponds to the PLAY-head position** and is *not* conceptually the trigger value.
- **BIT SHIFT** rotates the *stored positions* by one within the active length, bringing gate and CV together. This is not the same operation as moving the heads or changing the write-head offset.
- **LENGTH** supports 1–8 per sequencer, wraparound; sequencers have individual clocks. **RESET** places play heads at position 1 without destroying write-head offsets; **ADVANCE** moves heads manually only when stopped.
- **CHAIN SEQ** creates **a shared 16-position sequence accessible to both play heads**. Their phase can be offset, and they may run on different clocks, use independent CV RANGE and independently address the shared sequence. This is **not** merely play SEQ1's eight and then let SEQ2 take over in a single-output 16-step sequence. In chained mode BIT SHIFT 1 rotates the shared sequence; BIT SHIFT 2 can offset SEQ2's play head.
- **CORRUPT** acts when WRITE heads pass positions: first mutation of stored CV, then additionally gate bits when turned beyond noon. The manual describes approximately **25% CV renewal around noon**, approximately **50% CV renewal at maximum**, and approximately **50% bit-flip probability at maximum**. At/below noon gates do not mutate through CORRUPT. Do **not** present the approximate percentages as decoded firmware constants.
- **CV RANGE occurs before quantization**. There are **16 modes: Unquantized + 15 named scales/tunings**. The source describes one global quantizer selection; compatibility mode MUST use shared scale selection for both sequencers. MIDI Note On can transpose the quantizer's root.
- **BUFFER** is a one-slot save/recall of sequencer state; the saved fields include bit states, lengths, quantization, write offsets and chain status. MINOTAUR will extend this rather than be limited to a single buffer.
- A gate-off position MUST NOT fire a trigger, but its stored CV MUST still be accessible at the play head. This follows the documented distinction between gate and CV; if original hardware's exact hold/step update behavior matters, verify it as **[MEASURE]**.

### 2.2 Default synthesis, controls and normalled connections [REF]

Reference architecture:

```text
                  SEQ1 CV -> VCO PITCH, VCW FOLD
                  SEQ2 CV -> MOD VCO PITCH, VCF CUTOFF
                  EG1     -> bipolar modulation of VCO/MOD VCO pitch,
                             wavefold depth and filter cutoff

VCO (sine; audio range) -----------+----------> RING MOD ----------+
                                  |                                |
MOD VCO (triangle; LFO->audio) ----+--(through-zero FM -> VCO)    |
                                  |                                |
NOISE (tone controllable) --------+------------- SATURATING MIXER<-+
                                                       |
                       +-------------------------------+-------------+
                       |                                             |
                       v                                             v
                 WAVEFOLDER (VCW)                               FILTER (VCF)
                  FOLD + BIAS                                  LP <-> BP; RES
                       |                                             |
                    VCW VCA                                       VCF VCA
                       |                                             |
                       +--------------- BLEND ---------------------+
                                             |
                                         VOLUME / OUT

ORDER modes (signals entering path processors, *prior* to each path VCA):
  PARALLEL:    VCW(MIX),      VCF(MIX)
  VCW -> VCF:  VCW(MIX),      VCF(VCW(MIX))
  VCF -> VCW:  VCW(VCF(MIX)), VCF(MIX)
```

Required reference details:

- Main VCO is sine and roughly 20 Hz–5 kHz; MOD VCO triangle ranges from low-frequency modulation to about 1.3 kHz. MOD→VCO frequency modulation is through-zero. VCO × MOD VCO produces ring-mod signal.
- Mixer inputs: VCO, MOD VCO, ring mod, variable-tone noise. VCO, MOD VCO and NOISE channels overdrive above their noon region; the ring channel explicitly does **not** use the same overdrive behavior.
- VCW is a smooth wavefolder with FOLD and bipolar BIAS. The precise diode/transistor transfer characteristic is proprietary/undocumented **[MEASURE]**.
- VCF is a resonant **two-pole state-variable** filter, mode continuously blending LP↔BP, ~20 Hz–20 kHz cutoff, resonance rising to near self-oscillation. Do not silently substitute a 24 dB ladder in reference mode.
- The three ORDER positions implement the graph shown above. The two signal paths each have a separate VCA; EG2 is *normalled* into both VCA controls. The final BLEND crossfades post-VCA signals.
- EG1/EG2 are no-attack decay envelopes, roughly 10 ms to >5 s; **EG TRIG MIX** weights triggers from SEQ1/SEQ2, affecting trigger velocity. The separate **EG2 TRIG** jack replaces the default shared triggering for EG2, while TRIGGER still addresses EG1.
- External patching overrides specific normalled connections, it does not merely add signal to a preexisting default: VCW IN and VCF IN replace the processor's input; FOLD / CUTOFF CV replace their normalled EG1 source; VCW/VCF VCA CV replace normalled EG2; U MIX 1 overrides ring-mod normalization. Separate dedicated SEQ1 and SEQ2 internal knob modulations remain active in the baseline.
- Original patchbay: 20 inputs and 12 outputs. Relevant 20 inputs are VCO 1V/OCT, M VCO SYNC, M VCO 1V/OCT, BLEND, VCW IN, FOLD, VCW VCA CV, VCF IN, CUTOFF, VCF VCA CV, U MIX 1 (RING), U MIX 2, EG2 TRIG, CLOCK 1, BIT FLIP 1, CLOCK 2, BIT FLIP 2, MIDI, TRIGGER, RESET. Outputs: VCA, M VCO, NOISE, MIXER, EG1, EG2, U MIX 1+2, SEQ1 CV, SEQ1 TRIG, SEQ2 CV, SEQ2 TRIG, CLOCK.
- Hardware's MIDI clock wins over its internal clock until 5 s silence; a patched external CLOCK overrides MIDI. MIDI Start resets+starts, Stop stops, Continue starts without reset, SPP=0 resets; other song positions ignored. The note-on transposition behavior is part of the baseline when quantization is enabled.

### 2.3 Precision boundaries [MEASURE]

These **must not** be asserted as hardware-correct solely from the manual: actual analog waveshaping curves, VCO thermal drift, exact trigger/clock pulse widths, probabilistic curve between knob landmarks, event ordering when READ and WRITE point to the same step, CV storage when a bit is disabled, exact timing of chained-mode rotations under simultaneous independent clocks, and numerical interval tables for the less-common tunings. MINOTAUR defines explicit deterministic policies for these in §3–§9; hardware tests can later refine its **REFERENCE** profile.

## 3. Operational modes and state representation

### 3.1 Modes

- `REFERENCE_8`: **two independent 8-position memories**, Labyrinth-like gate/CV behavior, control normals, global quantizer, original 3 ORDER settings, original source/profile as defaults. Expose a compatibility UI. This is the essential behavioral baseline.
- `REFERENCE_CHAIN_16`: concatenate **the two eight-position memories into one shared address space of 16**, with two play heads that can step under different clocks and offset independently. Each head reads the same addressable steps. Enforce reference chain/rotate/offset semantics as described above; treat undocumented edge details as defined in §4 and covered by tests.
- `MINOTAUR_16`: **two independent 16-position registers**, each independently clocked with independent read/write heads and mutation; 16 active positions maximum per register. Supports all enhanced data/destination features.
- `MINOTAUR_CHAIN_32`: optional for first release but required before declaring the 32-step architecture complete: concatenate both 16-step memories into one 32-position address space. Both read heads may traverse it independently, analogous to 16-step reference chaining. Do not conflate this with serial clocking one bank then the other.

Each mode has a distinct mode identifier, serialized explicitly; no state is destroyed on mode switch. Extend/reduce active views using non-destructive bank projection. UI shall warn when a mode change would hide data, not delete it.

### 3.2 Separate data from head state

```cpp
struct Step {
    bool gate = false;
    float storedCvV = 0.f;            // invariant: [-5, +5] before range/quantizer
    float triggerProbability = 1.f;   // EXT; independent of stored gate
    float glideSeconds = 0.f;         // EXT; 0 = instant
    uint8_t ratchetCount = 1;         // EXT; 1 = once
    uint8_t conditionId = 0;          // EXT; 0 = unconditional
    LockSet locks;                     // EXT; bounded, fixed capacity
};

struct RegisterBank {
    Step steps[16];                   // full extended backing store
    uint8_t length = 8;               // [1,8] REF or [1,16] EXT
    uint8_t rotation = 0;             // logical offset; no lossy array rewrites
};

struct Head {
    uint8_t playIndex = 0;            // index in selected address space
    uint8_t writeOffset = 0;          // modulo logical length
    uint8_t chainedPlayOffset = 0;    // head B's displacement in shared chain
};

struct SequencerState {
    RegisterBank banks[2];
    Head heads[2];
    ClockState clocks[2];
    MutationState mutations[2];
    QuantizerState quantizer;
    SequencerMode mode;
    uint64_t baseSeed;
    uint64_t stepCounter[2];
};
```

`writeIndex = (playIndex + writeOffset) mod activeAddressSpaceLength`, with chained offsets included in each head's effective play index. **Store offset, never just current write index.** `rotation` applies to the *positions* when addressing/readout; it must rotate gate, CV and associated locks as one logical tuple. Do not let UI pagination alter indices or clock phase.

### 3.3 Modes that differ from analog are tagged [EXT]

Extra step fields MUST remain ignored in `REFERENCE_*` modes unless a separate `referenceExtrasEnabled` setting is explicitly enabled. Source engine changes and patchpoint replacements are orthogonal to this: one should be able to run *reference-like sequencers driving external oscillators* without turning on advanced mutation.

## 4. Scheduling semantics: formal event order

All sequencer decisions are triggered by **sample-indexed events**, not UI frames or host wall-clock. Each source produces `ClockRise`, `ResetRise`, `FlipRise`, `ManualAdvance`, `Start`, `Stop`, or `TransportSeek` events with a monotonic sample position and source priority.

### 4.1 Deterministic reference-compatible tick

At each clock rising edge of head H, process in this exact order **[EXT implementation convention; simultaneous reference-hardware ordering is MEASURE]**:

1. Apply pending RESET for this sample (head to 0, write offset retained). Reset consumes this sample's clock edge only if `resetClockPolicy=CONSUME`; default `RESET_THEN_TICK` makes first triggered step position 0 on the reset edge. Never accidentally skip step 0.
2. Identify current addressed play position in the active bank/shared chain; select WRITE position from the explicit offset.
3. Apply an externally received BIT FLIP event for this tick (if edge-triggered); OFF→ON regenerates CV and keeps step-associated locks unless an explicit lock mutation command was requested.
4. Apply **CORRUPT** at the WRITE position using the fixed RNG stream. A gate mutation, CV regeneration and explicit write operation log which fields changed. In a separate policy `WRITE_BEFORE_READ` (default), the current read sees changes on the same sample; this policy MUST be unit tested and documented as *software-defined*, not a claim about Moog silicon.
5. Read the current PLAY position, compute raw CV → attenuator/range → quantizer → transposition → modulation output. Publish the CV even when gate is OFF.
6. If the stored gate is ON, evaluate extra probability/conditions (EXT only). For an accepted step, fire trigger event and apply step locks at the same sample. Gate OFF always suppresses the trigger independently of CV.
7. Schedule ratchets (EXT) at sample offsets within the known step interval. If external clock period is unknown or changes, schedule ratchet children against the last stable period and cancel/replan pending children at the next clock edge; no retroactive emission.
8. Compute NEXT head index modulo active length; **persist this next index separately from the just-rendered index**, preventing display/off-by-one ambiguity.

Where a mode has two simultaneous clocks, define stable order `SEQ1` then `SEQ2` for writes to shared memory; BOTH heads process their events, regardless of which one caused the first mutation. The order and mutation RNG tags go into the trace. A simultaneous head read can observe the updated shared memory under this canonical order; no data race is permitted.

### 4.2 External BIT FLIP input semantics

Use Schmitt rising-edge detection (`high=1.0V`, `low=0.2V` default; changeable calibration in test harness) so a held gate triggers **one flip per high interval**. The physical Labyrinth text calls the input a digital gate while the manual discusses a write-head flip when high; whether it flips once per high pulse or once per clock under held-high CV is **[MEASURE]**. Set explicit modes `EDGE_FLIP` (default) and `GATE_ON_WRITE_CLOCK` (alternative), and never make this accidental.

### 4.3 Preset/scene recall while running

State recall MUST be a bounded, atomic control-state transfer at a sample boundary. Provide `IMMEDIATE`, `NEXT_STEP`, `NEXT_BEAT`, `NEXT_BAR` scheduling, with the boundaries derived from the engine's active musical clock. In reference mode `BUFFER` recall is immediate on command. Snapshot recall must not block Rack's audio thread or deserialize JSON inside `process()`.

## 5. Mutation and deterministic randomness

### 5.1 Reference CORRUPT mapping

Let `c ∈ [0,1]` be the knob's normalized value. Define the following **software mapping matching published landmarks, not a decoded hardware curve**:

```text
pCv(c)   = c * 0.5                    if 0 <= c <= 0.5  (0 -> .25)
           0.25 + 0.5*(c-0.5)       if 0.5 < c <= 1   (.25 -> .50)

pGate(c) = 0                           if 0 <= c <= 0.5
           c-0.5                       if 0.5 < c <= 1   (0 -> .50)
```

Eligibility: CV renewal applies to positions whose gate is ON when CV mutation is evaluated; if a gate flips OFF→ON, generate its fresh CV exactly once that tick and do not redundantly regenerate it through CV-CORRUPT. A gate flipped ON→OFF emits no trigger at that step; it retains stored CV. The two probability decisions use separate RNG draws. Preserve `gate` and `storedCvV` across repeated ticks when `c=0`. Measured correlation/curve in hardware remains unresolved.

### 5.2 Random streams

Use named, separate deterministic PCG32 or xoroshiro128** PRNG streams (pick ONE algorithm, freeze version after first preset release). Streams: `init_cv`, `corrupt_cv_A`, `corrupt_gate_A`, `corrupt_cv_B`, `corrupt_gate_B`, `trigger_probability_A/B`, `ratchet_jitter`, `source_analog_A/B`, `modal_excitation_A/B`. Derive stream seeds with a documented stable 64-bit mixing function from `{baseSeed, streamTag}`; NEVER use `rand()`, clock time, pointer addresses, uncontrolled thread scheduling or host-global RNG.

All state that affects replay (seed, stream algorithm version, stream counters/states, pending ratchets, current heads, accumulated clock phase and pending recall) MUST serialize. Provide `FREEZE` = stop random writes but keep reading, `RESUME`, `REROLL_CV`, `REROLL_GATE`, `MUTATE_ONCE`, and `EVOLVE_N_TICKS` operations, each with undoable before/after state in the UI thread.

### 5.3 Extended mutation vocabulary

Distinct operations (not all synonyms for randomize): `FLIP` gate, `REWRITE_CV`, `DRIFT_CV` bounded displacement, `ROTATE` whole tuples, `SWAP` positions, `COPY` position/range, `INVERT_CV` sign, `REVERSE` order, `CROSSOVER` range between registers, `CONVERGE` move voltage towards a target, `DECAY` strength toward a target, `FOSSILIZE` current bank as a snapshot, `BREED` two snapshots into a new bank. Each operation names its target fields explicitly; default mutation does not modify parameter locks or engine definitions. Expose per-domain permissions (`GATE`, `CV`, `LOCKS`, `SOURCE`, `ROUTING`) so an evolving melody cannot accidentally mutate source topology when only note variation is enabled.

## 6. Clocking, transport, quantization

### 6.1 Clock sources

Each sequencer MUST select independently between `INTERNAL`, `EXTERNAL_CLOCK_A/B`, `HOST_TRANSPORT`, `MIDI_CLOCK` (where supported), and `CROSS_CLOCK` (trigger or clock from the other register). Source override must be explicit, not inferred from arbitrary CV fluctuations. In `REFERENCE_*` mode, reproduce Labyrinth precedence: patched CLOCK CV > active MIDI clock > internal tempo; MIDI timeout ~5 s. A shared chain does NOT force both heads to use the same clock.

Internal clock is a phase accumulator (double precision for long sessions): `phase += ticksPerSecond/sampleRate`, emit tick on integer crossings; clock never depends on screen refresh. External CV clocks are Schmitt rising edges. Support clock multiplication/division by rational ratios (e.g. 1/16, 1/8, 1/4, 1/2, 1, 2, 3, 4, 6, 8, 12, 16, 24, 32, 48, 96) in extended mode with bounded event scheduling; preserve phase across tempo edits. Reset and clock received on the same frame produce step 0 on that boundary, never step 1 by accident.

Each register has its own `run`, `length`, `division`, `direction` (forward default; reverse/pendulum/random are EXT), and `phaseOffset`. `START` resets if its source says reset; `CONTINUE` does not. `STOP` holds position and does not erase state. Manual ADVANCE is disabled in REFERENCE while running, but may be override-enabled in EXT.

### 6.2 Quantizer stage

The quantizer MUST follow **CV range scaling** and precede the downstream CV-output routing. In reference modes a *single* quantizer choice applies to both sequences. In MINOTAUR modes per-sequence quantizers and root offsets are allowed.

Original 16 choices, in documented order:

| ID | Name |
|--:|--|
| 0 | Unquantized |
| 1 | Chromatic |
| 2 | Major |
| 3 | Pentatonic |
| 4 | Melodic Minor |
| 5 | Harmonic Minor |
| 6 | Diminished 6th |
| 7 | Whole Tone |
| 8 | Hirajoshi Pentatonic |
| 9 | 7 Sus 4 (1 4 5 ♭7) |
| 10 | Major 7 (1 3 5 7) |
| 11 | Major 13 (1 3 5 6 7 9) |
| 12 | Minor 7 (1 ♭3 5 ♭7) |
| 13 | Minor 11 (1 ♭3 4 5 ♭7 9) |
| 14 | Hang Drum Tuning |
| 15 | Quads Tuning (minor thirds) |

Use a data-driven scale table with semitone offsets for standard equal-tempered scales; for nonstandard names, provide explicit chosen interval maps tagged `[EXT DEFAULT]` until verified against hardware or a published Moog interval specification. The manual gives names, **not all exact interval definitions or tuning reference frequencies**. Do not claim bit-for-bit quantizer equivalence. Quantizer rounding at exact tie must be deterministic (`lower` preferred), CV zero-reference is the root, and output is pitch CV (`semitones/12 V`). Recompute from stored *unquantized* CV each time the scale or range changes; NEVER destructively quantize the stored data.

Root control: `RootMidiNote` and optional `rootCents`; MIDI Note On updates root in reference mode only when quantization is enabled. Implement optional bipolar/unipolar CV output mode independently of stored raw voltage, documenting the chosen mapping. Quantization must not cause out-of-range or NaN outputs.

## 7. Source-engine architecture — **not a genre decision**

### 7.1 Two slots, interchangeable source implementations

Each of the two source slots supports `OFF`, `VA`, `WAVETABLE`, `FM`, `MODAL`, `EXTERNAL`. Slot 1 is the primary carrier role by default; slot 2 is the low-frequency/audio-rate modulation role by default, but these roles are **configuration**, not types. A slot in `EXTERNAL` mode reads its named audio jack and has no internal oscillator work. `OFF` produces zero source audio while leaving modulator, sequencer and processor outputs alive. **EXT IN may be used in both slots simultaneously.**

Each engine implements a common interface with typed parameter metadata, capability flags and a state snapshot:

```cpp
enum class SourceKind { Off, Va, Wavetable, Fm, Modal, External };
struct SourceCapabilities {
    bool tracksPitch;                 // 1 V/oct meaningful
    bool acceptsLinearFm;             // phase-controllable frequency generation
    bool acceptsPhaseModulation;
    bool acceptsHardSync;
    bool acceptsExternalExcitation;   // modal or other exciter-based source
    bool preservesTail;
};
struct SourceInputs {
    float pitchV, pitchHz;
    float linearFmHz, phaseModRadians;
    float syncPulse, excitationSample, externalAudio;
    float shapeCv, gate, velocity;
};
struct SourceOutputs { float audio, phaseOrZero, envOrZero; };
class ISourceEngine {
public:
    virtual SourceCapabilities caps() const noexcept = 0;
    virtual void prepare(float sampleRate, int maxOversample) = 0;
    virtual void reset(ResetKind kind) noexcept = 0;
    virtual SourceOutputs processSample(const SourceInputs&) noexcept = 0;
    virtual ~ISourceEngine() = default;
};
```

Do **not** actually use virtual dispatch per sample unless a profile demonstrates its cost is acceptable. Prefer a tagged union or compiled function table at source selection time; preallocate engine instances and swap `activeKind` at a control boundary. The interface above is a *semantic contract*, not mandated hot-path code.

### 7.2 Minimum engine requirements

- **VA:** sine, triangle, saw, pulse with PWM, hard sync when supported; BLEP/DPW or equivalent anti-aliased discontinuities; exponential 1V/oct pitch; optional sub-osc and analog imperfection controls disabled in reference mode. Default Labyrinth reference profile: slot 1 sine and slot 2 triangle.
- **WAVETABLE:** immutable, preprocessed mipmapped/bandlimited frames; user WAV and Serum-style multi-frame imports through UI/file thread; frame interpolation (inter-frame and intra-frame), pitch tracking and per-slot frame-position modulation. Missing files must fall back to embedded table while preserving path metadata and issuing a nonfatal warning. Reuse FDAM's proven table loader/anti-aliasing where licensed and compatible.
- **FM:** at least 2- and 4-operator configurations for first release, configurable carrier/modulator routing, feedback and per-operator envelopes. Algorithms identified by stable IDs and documented operator graphs, not opaque numbers. Distinguish **linear thru-zero FM**, **exponential FM**, and **phase modulation**. Any feedback graph must have a documented one-sample delay; parameters bounded for stable operation. Operators per slot are internal to that slot, not extra top-level sources.
- **MODAL:** a modal-resonator *source voice* with explicit excitation, mode count (8–32 initial), material/inharmonicity/damping controls and state persistence. `EXCITE_IN` accepts an external oscillator, impulse, noise or another Rack module. Trigger and continuous excitation modes are distinct; switching material changes pole parameters smoothly without blindly zeroing energy. Modal mode is optional as a processor in §8 too, but do not assume every patch must pass through it.
- **EXTERNAL:** exact pass-through of incoming Rack audio jack at unity, before configured slot gain and mix. Do not normalize silence to another internal source. No synthesizer sample is calculated. `SOURCE_1_EXT` and `SOURCE_2_EXT` jacks are independent.
- **OFF:** strictly zero internal audio and no hidden oscillator processing. `PROCESS_IN`/`VCA_AUDIO_IN` paths can still generate output; processors may still ring and generate tails.

### 7.3 Cross-modulation semantics

Cross-source interaction is a separate `InteractionProcessor` with `mode`, `amount`, `direction`, `preGain`, `postGain`, and capabilities. Modes: `NONE`, `LINEAR_FM`, `EXP_FM`, `PM`, `RING`, `AM`, `CROSSFOLD`, `SHAPE_MOD`, `SYNC`, `EXTERNAL_MOD`. Multiple modes MAY be combined through explicitly independent sends; never hide mandatory constraints behind an ambiguous single `MODE` knob.

**Important:** an imported external audio stream **cannot accept phase or frequency modulation the same way a phase-accumulating oscillator does**. An external stream CAN modulate an internal oscillator, serve as ring/AM operand, be folded/filtered, or feed a modal exciter. When both slots are EXTERNAL, FM/PM requiring phase control MUST present `NOT_APPLICABLE` and preserve audio via the selected mix/crossprocessor; no fake 'FM external waveform' implementation via arbitrary sample playback. A future granular/time-warp or pitch-shift processor is a separate feature, explicitly named.

## 8. Processing/routing graph

### 8.1 Source, mixer, and parallel processing

Keep these distinct: source generation, crossmodulation, noise, saturation/mixing, VCW (HORNS), VCF (MAW), optional modal BODY, path VCAs, BLEND, OUTPUT. Core default graph must reproduce reference §§2.2/2.3. **Source engine selection cannot silently change ORDER.**

- `MIX` accepts source 1, source 2, ring result and independently toned noise, with per-channel gain. Implement `REFERENCE_SAT` as a measured-to-be-calibrated overdrive model and `CLEAN`, `SOFT_CLIP`, `HARD_CLIP`, `TANH`, `ASYMMETRIC` extended selections. Reference ring input bypasses the other channels' per-channel overdrive.
- `HORNS` wavefolder has depth, DC bias, input gain and optional antialias oversampling. At depth zero it must be a level-matched clean bypass. Reference mode approximates the continuous analog FOLD/BIAS behavior; do not claim circuit match without measurements.
- `MAW` filter in reference mode: 2-pole SVF, morph continuously LP→BP, cutoff 20 Hz–20 kHz and resonant but bounded. Extended modes can add HP, notch, diode, ladder, comb etc. but are not reference substitutions.
- `BODY` modal resonator is *optional*, `OFF` by default, usable as independent postprocessor, parallel send, or source excitation. Preserve its tail on topology switching unless `TAIL_POLICY=CLEAR`.
- Two independent VCAs sit **after** their respective processing paths; reference default EG2 goes to both. External VCA CV input breaks normalled EG2 routing for that path. `BLEND` operates *after* these VCAs; final output VOLUME is applied once.
- `U MIX` is a distinct, DC-coupled utility mixer: channel 1 defaults to ring mod at adjustable level, channel 2 is unity, with output jack. It must not be conflated with the main audio mix.

### 8.2 Exact ORDER modes

Inputs `foldInput`, `filterInput` are independently externally overridable, after source mix:

```text
PARALLEL:
  folded   = HORNS(VCW_IN patched ? VCW_IN : MIX)
  filtered = MAW(VCF_IN patched ? VCF_IN : MIX)

FOLD_THEN_FILTER:
  folded   = HORNS(VCW_IN patched ? VCW_IN : MIX)
  filtered = MAW(VCF_IN patched ? VCF_IN : folded)

FILTER_THEN_FOLD:
  filtered = MAW(VCF_IN patched ? VCF_IN : MIX)
  folded   = HORNS(VCW_IN patched ? VCW_IN : filtered)

out = OUTPUT_GAIN * CROSSFADE(VCW_VCA(folded), VCF_VCA(filtered), blend)
```

The rules for **patched** processor inputs override serial normals just as patching a real jack does. This must be explicit: simply changing an ORDER parameter should not erase a deliberate external patch. Switching ORDER must NOT retrigger envelopes or reset a filter unless requested. Ramp between graphs over 2–10 ms (configurable) to suppress topology clicks; process both old and new graph during transition if necessary and account for CPU ceiling.

### 8.3 Extended patch graph

Add an optional bounded directed graph with named nodes and typed ports (`AUDIO`, `CV`, `GATE`, `EVENT`). It supports source→processor and processor→processor routing, sends, gains, and bypasses. Default graph is the reference ORDER graph. **No zero-delay directed audio cycles**. Cycles must be rejected during graph compilation or explicitly inserted through `Z1_FEEDBACK` with one-sample memory, bounded gain and output limiting. Parameter-locking an entire graph must change a precompiled routing profile, never rebuild heap objects on the audio thread. Maximum 8 preset compiled graph profiles in v1; increasing requires performance validation. Topology changes across presets crossfade; memory of resonators is retained unless state policy says otherwise.

### 8.4 Minimum VCV patchpoint contract

Provide logical ports (physical panel grouping may paginate UI):

**CV/clock/control IN:** `SEQ1_CLOCK`, `SEQ2_CLOCK`, `RESET`, `RUN`, `BIT_FLIP_1`, `BIT_FLIP_2`, `SEQ1_SEED_OR_MUTATE_CV`, `SEQ2_SEED_OR_MUTATE_CV`, `VCO1_PITCH`, `VCO2_PITCH`, `VCO2_SYNC`, `FOLD_CV`, `CUTOFF_CV`, `BLEND_CV`, `EG_TRIGGER`, `EG2_TRIGGER`, `VCW_VCA_CV`, `VCF_VCA_CV`, `BODY_EXCITE_CV`.

**Audio IN:** `SOURCE_1_EXT`, `SOURCE_2_EXT`, `PROCESS_IN`, `VCW_IN`, `VCF_IN`, `EXCITE_IN`, `FEEDBACK_IN`, `VCA_AUDIO_IN`. `PROCESS_IN` must have a documented bypass destination (default main mixer external channel). `VCA_AUDIO_IN` bypasses sources and processors into a selectable output VCA, not into a control CV input.

**OUT:** `MAIN_AUDIO`, `VCO1_AUDIO`, `VCO2_AUDIO`, `MIX_AUDIO`, `VCW_AUDIO`, `VCF_AUDIO`, `BODY_AUDIO`, `EG1_CV`, `EG2_CV`, `SEQ1_RAW_CV`, `SEQ1_QUANT_CV`, `SEQ1_TRIG`, `SEQ2_RAW_CV`, `SEQ2_QUANT_CV`, `SEQ2_TRIG`, `CLOCK`, `RESET`, `U_MIX_AUDIO_CV`. `RAW_CV` is the stored / range-scaled value as documented by its output name; distinguish `STORED_CV` if exposing unattenuated memory. Outputs should survive disabled internal audio sources.

**Input policy:** each port has `kind`, normalled source, unit/range, override or additive behavior, polarity, and Schmitt thresholds. Provide that contract as machine-readable metadata and in the manual. Never make a connection silently change more than its named normal.

## 9. Modulation, parameter locks and musical behavior

### 9.1 Modulation pipeline

Every controllable destination has a **stable parameter ID**, units, type, range, smoothing, audio-rate eligibility and persistence policy. Parameter evaluation order must be explicit:

1. preset/patch base value;
2. step-lock replacement if active;
3. summed bipolar CV inputs and routed modulation;
4. optional expression/velocity;
5. clamp or wrap to the destination's valid physical range;
6. type-specific smoothing / dezippering;
7. DSP evaluation.

An active lock overrides **base** but should not erase live external modulation unless `lockMode=ABSOLUTE`. Locks are defined on *discrete steps* and remain effective until the next accepted step or configured release boundary. Repeated gate-off steps update CV but do not activate locks by default; an `APPLY_LOCKS_ON_RESTS` flag is EXT and defaults OFF.

### 9.2 Lock data representation

For v1 cap 8 lock entries per step; one entry is `{paramStableId:uint32, normalizedValue:float, operation:REPLACE|ADD|MULTIPLY, transition:STEP|GLIDE}`. Allocate lock storage statically for `2 * 16 * 8` entries. Disallow locks targeting the clock's underlying samplerate, oscillator kind if that would allocate, module-count changes, loading a file, or anything else that cannot safely be switched in bounded time. Instead use preloaded `enginePresetSlot` or compiled `graphProfileId` selector locks.

### 9.3 Musical features that are additions, not reference substitutions

Probability, ratchets, glide, conditions, direction, per-step engine switches, graph profiles, mutation masks, and scene morphing are **[EXT]**. Each has a separate enable flag so a faithful eight-step sequence stays genuinely faithful. CV and gate must remain useful as independent outputs to arbitrary other Rack modules, even when MINOTAUR audio is completely OFF.

## 10. Envelopes, pitch and source behavior

Reference EG1 and EG2 use instant onset and an exponential or calibrated decay reaching silence. In the absence of an exact hardware measured curve choose `exp(-t/tau)` with `tau` calculated from the displayed decay time and a -60 dB endpoint; release at denormal threshold. Both react to per-step trigger strength from `EG_TRIG_MIX` at a sample-accurate position. Simultaneous SEQ1+SEQ2 triggers are combined by bounded sum with explicit saturation (or `MAX` selectable), not queued as two incoherent retriggers. `EG2_TRIGGER` external override must be independent of `EG_TRIGGER`; the reference normal follows §2.2. VCA levels use 0–8 V equivalent for envelope mapping in the reference path, converting to [0,1] gain with deterministic response.

Pitch: incoming `1V/oct`, base frequency (Hz), optional quantized CV, note root, EG pitch modulation and audio-rate FM all have a documented conversion and ordering. Use `f = f0 * 2^pitchV` for exponential pitch stage; add through-zero FM in hertz after exponential pitch in supported sources; oscillator phase increment is signed and permitted to cross zero for TZFM. High-frequency limiting is mode-aware, with anti-aliasing and stable phase wrapping. Pitch from a voice's own FM operator graph is separate from slot-to-slot modulation.

## 11. UI / ergonomics

Build a proper VCV Rack module, not a generic host shell. Goal: immediate performance access plus inspectable secondary pages. Suggested structure:

- **Central sequencer area:** SEQ A and B have gate/step positions 1–16, PLAY head indicator, WRITE head indicator, length and clock/rate, CV graph, gate/CV preview, separate `CORRUPT CV` and `CORRUPT GATE` optional advanced sliders; one combined CORRUPT knob in REFERENCE modes. 8-step reference display must not imply 16 independent bits are audible when only 8 are active.
- **Source area:** two equal source slots with type selectors `OFF/VA/WT/FM/MODAL/EXT`; frequency, shape, mod controls and visual confirmation when a selected algorithm does not support requested FM/PM/sync.
- **Processor area:** HORNS, MAW, BODY, VCAs, BLEND, ORDER, main output, normal-status indicators for overridden jacks.
- **Pages:** `PERFORM`, `SEQ-A`, `SEQ-B`, `LOCKS`, `SOURCES`, `ROUTING`, `MOD`, `STATE`. Switching UI page does not alter music, clock or saved control state.
- **Performance controls:** FREEZE, MUTATE ONCE, SNAPSHOT, RECALL, A/B compare, UNDO/REDO, SEED, RANDOMIZE DOMAIN, Panic/All Gates Low, source engine enable, current snapshot label. All one-shot destructive commands must be undoable where feasible.
- **Visual rules:** LED color conveys only discrete state (gate, read, write, pending mutation); never imply CV sign/scale from gate color. CV graph separately shows stored raw values vs post-range/quantizer. Pending recalls and locked/muted sources have explicit status. Disable unsupported controls rather than silently remapping them.
- **VCV conventions:** context-menu model selectors, copy/paste, parameter automation compatibility, CV mapping, tooltip units, visible input normal defaults, keyboard accessibility where practical, no resource-heavy full-panel redraw each sample.

Expose **every sequencer step field through a stable VCV parameter or a RackMCP adapter-accessible command**, including gates, stored CV, probability, ratchet, glide, each lock entry and its target. A discoverable schema must provide semantic parameter names rather than only VCV array indexes. Since RackMCP's generic adapter does not provide arbitrary opaque state edits, either expose these through ordinary parameters or author an explicit versioned `MINOTAUR` RackMCP adapter with validated transaction operations.

## 12. Real-time implementation architecture

### 12.1 Layers and threading

```text
Rack UI thread / agent RPC
  -> validated commands; files, snapshots, layout, model selection
  -> immutable PrecompiledConfig snapshot / SPSC command queue
  -> audio thread (Rack Module::process)
       SampleClock -> SequencerKernel (two head events)
       -> Mod/Lock evaluator -> 2 x Source DSP
       -> Interaction/Mixer -> HORNS / MAW / BODY -> VCAs -> Blend
       -> Rack outputs; bounded observability atomics
  -> small read-only seqlock/double-buffer telemetry snapshot
       -> UI and RackMCP Probe / agent analysis
```

No heap allocation, mutex, file IO, JSON, plugin discovery, SysEx or blocking logging in `process()`. No UI calls from DSP. Precompute wavetable mipmaps and compiled routing graphs off audio thread. Engine construction and source switching are UI-thread work or controlled crossfades between precreated instances. Audio sample time is the sole source of truth for event order; display and MCP polling may lag without changing events.

### 12.2 DSP fidelity and numerical constraints

- Stable at 44.1/48/88.2/96/192 kHz, with sample-rate changes while stopped or via supported engine reset. No inf/NaN propagation; soft limiter at the final output, with optional bypass for clean calibrated tests.
- Oversampling settings `OFF`, `NORMAL` (at least ~96 kHz internal target), `HIGH` (at least ~192 kHz internal target); run required nonlinear nodes together or at controlled resampling boundaries. Source anti-aliasing and global oversampling are distinct, documented components.
- **External audio** must not undergo a mystery 1/2 scaling merely because it enters a source slot; voltage conversion is explicit. Internal nominal oscillator output is ±5 V. A pass-through path at unity must test within floating-point tolerance.
- All time-based coefficients recompute from sample rate: decay, envelope, filters, smoothing, clock phase, pulse widths, delay lines and feedback taps.
- Parameter events: preloaded topology/engine changes perform a short, sample-domain clickless crossfade. An FM algorithm change and a source-engine change are distinct; algorithm changes may require phase transfer/reinitialization policy chosen by parameter.
- Control rate: at least per sample for pitch/gates/clock, FM/PM and externally injected audio; slower rate permissible only for declared slowly changing parameters, with interpolation. No 10 Hz MCP/control tick in the DSP timing path.
- Stability: clamp filter coefficients and feedback gain; modal poles must remain strictly inside the unit circle unless a consciously enabled, bounded self-excitation mode is provided. Handle denormals.

### 12.3 CPU goals and measurements

All are **acceptance targets**, not performance claims: on an ordinary modern x86 desktop at 48 kHz, stereo out, 128-sample host blocks, `REFERENCE_8` + VA/VA + wavefolder/filter should average **under 5% of one logical CPU core** and p99.9 per-block render must stay beneath **25% of block deadline** in the reproducible headless harness. Heavy `MODAL+FM+HIGH` should remain below 25% of one logical core in average execution; if not, report measured configurations, do not claim optimization succeeded. Benchmark against FDAM's existing standalone headless DSP harness; include no-op external-source mode as baseline. CPU behavior across host audio buffer sizes 32–1024 frames must be characterized.

## 13. Persistence, snapshots, reproducibility

The state is versioned JSON (Rack `dataToJson`/`dataFromJson` plus normal Rack params; never rely solely on UI-derived state), validated before modification and migrated on load. Required top-level contract:

```json
{
  "schema": "minotaur.patch",
  "version": 1,
  "mode": "MINOTAUR_16",
  "rng": { "algorithm": "pcg32-v1", "seed": "123456789", "streamStates": {} },
  "sequencers": [{ "length": 16, "steps": [], "playHead": 0, "writeOffset": 0, "rotation": 0 }],
  "quantizer": { "mode": 2, "rootMidi": 60, "perSequence": false },
  "sources": [{ "kind": "VA", "engineVersion": 1, "params": {} }],
  "interaction": { "mode": "LINEAR_FM", "amount": 0.0 },
  "routing": { "order": "PARALLEL", "graphProfile": 0 },
  "snapshots": [],
  "ui": { "page": "PERFORM" }
}
```

The literal example is abbreviated; formal v1 schema MUST require both registers, both source slots, envelope state, modulation connections, graph definitions, stable parameter IDs, step-lock objects, snapshot metadata, external asset paths + hashes, pending recall, and optional current transport state. Distinguish `PatchSavedState` (portable settings) from `RuntimeState` (current phase, pending ticks, envelope energy): provide a **reproducible checkpoint** format that captures both for exact offline replay, while normal user presets may intentionally restart ephemeral transport time.

Save/load requirements:

- A given seed + event input stream + patch + sample rate yields the same gate/CV traces and (within tolerance) floating-point audio across repeated renders on the same build. Stable versioned algorithm identity avoids silently changing old presets after RNG upgrades.
- Unknown parameters must be retained for forward compatibility where safe, rather than silently discarded. Migrations append defaults for newly introduced features.
- Missing wavetable files, unsupported engine IDs, NaN values and invalid graph cycles produce explicit diagnostics and a safe fallback, never a crash.
- A scene snapshot carries source type, params, both memories, CV/quantizer selection, graph/ORDER/VCAs and performance controls. `SNAPSHOT` is immutable once captured until explicitly overwritten. `UNDO` is state-based, bounded, and thread-safe.
- The host `.vcv` patch and exported MINOTAUR preset contain no absolute assumptions about local USB/MIDI device enumeration. External patch cables are VCV's responsibility; saving the internal graph must not change unrelated Rack modules.

## 14. Agent interface and sibling repository integration

**FDAM (`d0pe1/FDAM`):** reuse or adapt the portable DSP headers where appropriate: oscillators, wavetable loader, oversampling kernels, saturators, filter building blocks, headless harness patterns. **Do not copy its DFAM-style sequencer as a substitute** for Labyrinth's two register/write-head model. Respect FDAM's GPL-3.0-or-later code license when incorporating it; release MINOTAUR under compatible terms if code is reused.

**R'LYEH (`d0pe1/RLYEH`):** optional conceptual/algorithm source for modal exciters/resonators and state preservation; it is *not* the MINOTAUR engine's required aesthetic or global WORLD dependency. Check source-license compatibility and platform constraints before porting code.

**Rack MCP (`d0pe1/vcv-lab`, `lab/main`):** use the existing bridge for module creation, patch validation, parameter inspection, transaction-safe preset manipulation and deliberate Probe instrumentation. All state-editing operations beyond normal Rack parameters require a `MINOTAUR` adapter with explicit version/schema. Do not invent generic `set_module_data` or bypass the preview/confirm/rollback contract. Publish a machine-readable module manifest listing source kinds, oscillator algorithms, CV/gate outputs, parameter IDs, units, and capability dependencies.

**rackbridge (`d0pe1/rackbridge`):** Rack standalone ↔ Ableton Link clock, sample-stamped MIDI, and shared-memory audio enable sample-accurate or near-sample-accurate validation in the real rig. MINOTAUR itself MUST NOT depend on rackbridge to load or run. Provide test patches pairing MINOTAUR with `rackbridge LINK`, `VOICE`, `SEND` and `RECV`; measure actual onset against recorded Live grid with `tools/gridcheck.py` and Rack's Probe where applicable.

**LOM-MCP (`d0pe1/LOM-MCP`):** MINOTAUR should appear as an ordinary Rack module, manipulable through Rack MCP; Ableton agents route/arrange/play via existing device control surface. A preset/scene may be addressable by a common note-on or control event for performance but this is an optional adapter, not a separate transport dependency inside the DSP.

## 15. Test plan — pass/fail gates

Tests MUST be deterministic, runnable headless without opening the Rack GUI when they exercise only DSP/data, and identify the exact seed and event trace on failure. CI compiles all platform-independent kernels with sanitizers on supported toolchains, plus a VCV plugin build. The following cases are release gates:

| ID | Test | Required observable invariant |
|---|---|---|
| SEQ-001 | Reference init | Two banks, eight active positions, aligned heads, no unintended triggers or mutations |
| SEQ-002 | Flip off→on | Gate ON and generated stored CV ∈ [-5,+5]; deterministic by seed |
| SEQ-003 | Flip on→off→on | Last transition creates fresh CV; OFF gate produces no trigger |
| SEQ-004 | Playback over rest | CV updates to play-head position despite absent trigger |
| SEQ-005 | Write offset | Mutation occurs at displaced write head, read head output uses play position |
| SEQ-006 | Rotation | Gates, CVs and locks rotate together; length-limited wrap correct |
| SEQ-007 | Reset | Play head resets; write offset retained; first event at step 0 |
| SEQ-008 | Chain | Shared 16-address memory in REFERENCE_CHAIN_16, two independent heads, clocks, offsets and CV ranges |
| SEQ-009 | Extended length | Two independent 16-step banks, no aliasing or overwrite |
| SEQ-010 | Chain-32 | If implemented, both heads traverse shared 32 positions independently |
| MUT-001 | CORRUPT=0 | 10^6 ticks with no mutation; audio/CV reproducible |
| MUT-002 | CORRUPT noon | In seeded long-run stats CV change ≈25%, gate change exactly zero |
| MUT-003 | CORRUPT max | In seeded long-run stats CV renewal ≈50%, gate flips ≈50% per eligible tick, sampling error bounded |
| MUT-004 | RNG isolation | Enabling analog drift never changes gate/CV mutation traces |
| MUT-005 | Snapshot freeze | Freeze and recall restore exact gate/CV and RNG state |
| QTZ-001 | Range before quantizer | Same stored CV quantizes differently as range changes; stored value never overwritten |
| QTZ-002 | All 16 modes | Names/order correct; deterministic notes; mode-specific interval definitions tracked |
| QTZ-003 | Root | MIDI transpose changes quantized outputs without corrupting raw data |
| CLK-001 | Two clocks | 3:4 clock rate creates expected phase walk for independent heads |
| CLK-002 | Edge detector | Held-high external clock and flip gates trigger only per documented mode |
| CLK-003 | Transport | Start/reset vs Continue/Stop/Reset policies distinct; step 0 not skipped |
| CLK-004 | Changing tempo | No double tick or missed tick at a rate transition |
| DSP-001 | Reference graph | PARALLEL, FOLD→FILTER, FILTER→FOLD paths structurally match spec |
| DSP-002 | VCA normals | EG2 applies to both VCAs; external CV overrides only selected path |
| DSP-003 | Both sources OFF | No source compute; external audio still passes processing and outputs |
| DSP-004 | External source 1/2 | Correct external stream, no unintended oscillator generation/scaling |
| DSP-005 | Inapplicable interaction | External-source FM/PM refused/disabled explicitly, without corrupted audio |
| DSP-006 | TZFM | Negative instantaneous frequency supported for phase-capable sources, bounded output |
| DSP-007 | Modal tail | Resonance survives source excitation/material changes and source OFF when configured |
| DSP-008 | Wavetable | Proper mip levels, missing asset fallback, index bounds, stable preset |
| DSP-009 | Filter stability | Sweeps/near-self-oscillation under input extremes yield no nonfinite state |
| DSP-010 | Graph feedback | Combinational loops rejected; Z1 cycles bounded and repeatable |
| DSP-011 | Aliasing | Sweep VA/WT/FM/folder at 44.1/48/96k; automated spectrogram/alias metrics with documented targets |
| DSP-012 | Clicks | 1000 mode/ORDER/source switches at arbitrary sample offsets without unbounded impulses |
| RT-001 | Audio safety | Zero allocations/locks/logging/file I/O inside process during instrumentation |
| RT-002 | Workload | Runtime budget tests for 32/64/128/256/1024 sample blocks and 44.1–192kHz |
| SER-001 | Patch roundtrip | Save→load→save semantic state equality; unresolved files reported |
| SER-002 | Determinism | Same seed+events+version = identical control trace and bounded-float audio |
| SER-003 | Compatibility | Migrations and unknown params handled without destructive loss |
| AGT-001 | Rack MCP | Discover module, enumerate semantic params, create/modify/undo using standard transactions |
| AGT-002 | Live rig | Rackbridge clock/gates recorded against Live 145 BPM grid with measured offsets/jitter reported |

For statistical tests distinguish **eligible events** from all steps. Test CV renewal and bit flips with separate counters and do not compare a nominal 50% CV rate against a population where gates are mostly OFF. Provide a histogram and confidence bound rather than flaky exact-value probability assertions.

## 16. Repository layout, implementation order, and acceptance milestones

Proposed layout (C++17, with code reusable in standalone DSP harness):

```text
minotaur/
  README.md
  LICENSE
  docs/
    IMPLEMENTATION_SPEC.md        # this specification, versioned
    LABYRINTH_REFERENCE.md        # source-evidence ledger; REF/MEASURE
    CONTROL_CONTRACT.md           # every Rack param and jack with units
    DSP_GRAPH.md                  # normalled routing + topology profiles
    STATE_SCHEMA.md               # saved-state and checkpoint semantics
    TEST_MATRIX.md                # evidence and gate status
  dsp/include/minotaur/
    types.hpp  rng.hpp  clock.hpp  sequencer.hpp  quantizer.hpp
    modulation.hpp  source.hpp  va.hpp  wavetable.hpp  fm.hpp  modal.hpp
    interaction.hpp  mixer.hpp  wavefolder.hpp  filter.hpp  envelopes.hpp
    graph.hpp  runtime.hpp  state.hpp
  rack/
    src/plugin.cpp  src/Minotaur.cpp  src/MinotaurWidget.cpp
    res/  plugin.json  Makefile
  tests/
    test_seq.cpp  test_clock.cpp  test_mutation.cpp  test_quantizer.cpp
    test_reference_graph.cpp  test_external.cpp  test_sources.cpp
    test_state.cpp  test_realtime.cpp  test_spectral.cpp
  tools/
    bench.cpp  render.cpp  make_test_patch.py  analyze_aliasing.py
  presets/
    Reference Blank.vcvm
    Dual Independent.vcvm
    Shared Chain.vcvm
    External Processor.vcvm
    Source Disabled.vcvm
    FM Operator Graph.vcvm
    Modal Excitation.vcvm
    Live Performance.vcv
```

**Milestone M0 — Reference ledger (must finish before DSP design):** enumerate every original control, jack, normalled route, toggle, scale and transport command. Mark `[REF]`, `[EXT]`, `[MEASURE]`. Distinguish observed hardware facts from software-defined assumptions. Review and freeze testable acceptance criteria.

**M1 — Headless sequencer:** step tuple, two memory banks, play/write heads, independent clocks, bit flip, length, rotate, chain, CORRUPT, seeded randomness, global quantizer, buffer. All SEQ/MUT/QTZ/CLK tests green. Render CSV trace and annotated event log. **No Rack GUI dependency.**

**M2 — Reference signal graph:** sine/triangle, through-zero FM, ring, toned noise, asymmetric overdrive approximation, fold, 2-pole LP/BP SVF, dual decay EG, two VCAs, three ORDER modes, BLEND, utility mixer, complete normalization. Reference presets audibly usable. All DSP-001/002 green.

**M3 — VCV module:** panel layout, params, jacks, control-rate smoothing, native save/load, sample-rate changes, scope/LED UI, all reference inputs and outputs, basic Rack MCP discovery. Can use external audio as processor input while both sources are OFF. All RT and SER baseline tests green.

**M4 — Interchangeable engines:** VA enhanced, wavetable, FM algorithms, modal, OFF/EXTERNAL, capable interactions and explicit unsupported combinations. Add engine crossfade and preserve tails. DSP-003–012 green.

**M5 — Extended register workstation:** 16 steps × 2, shared 32 (if included), extended mutations, per-step locks, rich modulation assignments, graph profiles, snapshots, undo, determinism. All extended SEQ/MUT/SER tests green.

**M6 — Agent/live integration:** semantic RackMCP adapter, recipe examples, test patches with rackbridge/Live, telemetry, end-to-end measured timing. AGT tests green, README/manual describes all modes, limitations, and reproducible commands.

### Definition of done

MINOTAUR is not feature-complete merely because it produces audio. It is complete when **a headless golden trace proves the two register sequencers**, reference-mode normalled topology is independently testable, each source can be switched OFF or replaced by external audio, scene/state is versioned and reproducible, audio never depends on LLM/UI timing, and a RackMCP agent can discover and operate it through validated contracts.

## 17. Agent coding rules and non-negotiable review points

1. Read this spec, the Moog manual, and FDAM's portable DSP architecture **before coding**. Do not start by drawing a panel and backfill functionality.
2. Build testable pure sequencing and DSP libraries independently of Rack UI. The test binary must be able to simulate >100k ticks deterministically in seconds.
3. No arbitrary changes to original reference behavior for convenience. If a hardware behavior is unknown, open an issue titled `MEASURE-<topic>`, document current software convention, and provide test access.
4. Never confuse the original *bit-state plus stored CV* with an eight-bit DAC. Never confuse head rotation with buffer rotation. Never confuse single serial playback with Labyrinth's shared-memory chained mode.
5. `OFF` and `EXTERNAL` are first-class source modes. A module running 100% external audio is a successful use case.
6. Every algorithm selectable by context menu must expose stable ID, display name, valid parameters, capability flags, migration policy and automated tests.
7. Use explicit typed units and range checks. Validate input files on non-audio threads. Invariants must be assertable in offline tests.
8. Preserve working presets and patch-compatible parameter IDs. Never reorder Rack param/input/output indices after publishing without a migration and compatibility strategy.
9. Have agent edits go through RackMCP's preview/confirm/undo infrastructure; never inject arbitrary execution into Rack's audio thread.
10. Conclude each milestone with code, tests, benchmark artifacts, traces and a short factual report of what's tested, inferred and unresolved. No merely descriptive 'done' status.

## 18. References and provenance

**Primary authoritative reference:** Moog Music, *Labyrinth User Manual* (2024). Relevant printed pages: 10–11 (topology/sequencers), 16–18 (corruption, buffer, chaining), 25–34 (oscillators, mixer, wavefolder, filter, blend and envelopes), 35–38 (controls, combos, scales), 39–47 (patchbay, global and MIDI), 58–59 (signal flow). https://back.moogmusic.com/sites/default/files/2024-07/LABYRINTH-MANUAL%201.pdf

**Official overview:** https://www.moogmusic.com/synthesizers/labyrinth/

**Existing sibling codebase references:**

- `https://github.com/d0pe1/FDAM` — reference for reusable synth DSP, wavetable, model switching, oversampling, headless test architecture; first release `v2.0.0`, 2026-12-19.
- `https://github.com/d0pe1/vcv-lab` (default `lab/main`) — Rack MCP; transactional patch edits, parameter discovery, adapters, recipes, probes, corpus and benchmark infrastructure.
- `https://github.com/d0pe1/rackbridge` — Link-based clock, sample-stamped MIDI, bidirectional shared-memory audio; measured Live→Rack alignment and tool harness.
- `https://github.com/d0pe1/LOM-MCP` — Ableton Live control-plane, hardware capability descriptors, rig latency and performance-safe edit rules.
- `https://github.com/d0pe1/RLYEH` — optional conceptual/modal DSP reference; no dependency requirement.

**Intellectual-property boundary:** This is a specification for original code implementing *publicly described functional concepts*. Do not use Moog branding, panel artwork, copyrighted source code, or claim endorsement. The original wavefolder/VCF sound cannot be certified identical absent calibrated measurements. If reusing FDAM GPL-3.0-or-later source, enforce compatible distribution and attribution.
