# Spectravox → RACKTRAVOX

**d0pe.labs · VCV Rack 2 · Architecture study and implementation brief · 1.0 · 22 December 2026**

**Design decision.** Build a ten-band instrument first. Give it three independent controls over the same performance. **SHIFT** moves the filters. **ROUTE** changes which gesture opens which filter. **TIME** decides when that gesture arrives. A fourth control, **SOURCE**, chooses what actually vibrates in each band. None of these needs to retune the incoming oscillator.

A good first patch is a drum machine playing a sustained chord. Let the kick open the bottom of the chord, move the metallic hits into the mids, keep the low end in time and let only the upper envelopes answer one sixteenth later. Then stop the drum machine and play the captured shapes by hand.

This is a functional reconstruction of the production Spectravox, followed by a design for a new module. The reference sections describe observable behavior. The design sections specify choices a developer can implement and change. There are no measured hardware transfer functions in this document.

| Mark | Meaning |
|---|---|
| **M** | Moog production manual Rev B, printed pages cited inline. |
| **R** | Support notes, independent observations or repository evidence. |
| **U** | Unresolved on hardware. Includes conflicts between sources. |
| **D** | Proposed d0pe.labs behavior, coefficient, default or test. |

## Listening guide

The companion rendering is an original offline experiment at 145 BPM, 48 kHz. Each passage lasts two bars. The break and sustained detuned A minor add9 chord are synthesized for this test. No hardware recording, speech, FDAM sample or MINOTAUR sample is involved. Each passage has its own constant level trim, about −18 dBFS RMS. Compare **timing and colour** across passages. Use untrimmed data for gain comparisons.

| Start | Pass | What changes |
|---:|---|---|
| 0.000 s | PROGRAM alone | Kick, clap, hats and pitched metallic hits. These become the control signal. |
| 3.310 s | CARRIER alone | A steady chord with no programmed rhythm. |
| 6.621 s | Direct | Ten followers drive the corresponding ten filters, BUZZ topology. No dry drums in the output. |
| 9.931 s | Shift +9 semitones | Same envelopes and same chord. All synthesis frequencies multiply by 1.68179. |
| 13.241 s | Rotate +3 | Filter tuning returns to neutral. The bottom envelope opens band 4 and the top three wrap to the bottom. |
| 16.552 s | Play three captures | Take shapes 21 ms into a kick, metallic note and hat. Hold, then morph between them over eight beats. |
| 19.862 s | Staggered rhythm | Leave bands 1–2 on time, delay the others by 1–3 sixteenths, inject noise in 8–10 and pan the responses. |

The companion Python sketch uses fixed-coefficient filters within each passage. It demonstrates the signal math for those seven examples. It omits the live modulation, panel, switching, protection and persistence specified below.

---

# Part I · The production instrument

## 1. What the box actually contains [M, pp. 12–14, 22–28, 46–48]

The two audio inputs have different jobs. **PROGRAM** describes the motion of the sound. **CARRIER** supplies the material you hear. A third, independent path describes the loudness of the whole PROGRAM signal and can trigger a decay envelope. The main output gets the sum of ten synthesis channels through a final VCA.

Count the functional blocks before allocating DSP state.

| Section | Contents | What survives when you change modes |
|---|---|---|
| Analysis | Ten fixed filter responses, ten envelope followers, ten sample-and-holds | All ten control outputs still work in FILTER BANK. |
| Program dynamics | One extra wideband follower, activity indicator and trigger generation | Can articulate the final VCA even with the band normals disconnected. |
| Excitation | One saw-core VCO with pulse option, white noise, crossfader and external carrier substitution | An external carrier leaves the oscillator output and noise available. |
| Synthesis | Ten parallel movable filter responses, ten level controls and ten band VCAs | External controls can take over individual bands. |
| Motion | One triangle LFO, common shift and common resonance | The analysis frequencies stay fixed. |
| Articulation | Trigger logic, one decay EG, ON/EG selection, external VCA multiplier, volume | The EG is usable separately when the final VCA is open. |

### 1.1 Functional audio and control graph

Solid paths below carry audio. Dotted paths carry controls. The high-band selector and band routing are expanded separately in §§3–4. This is a functional drawing, with no assertion about the physical order of linear attenuators.

```mermaid
flowchart TD
    P["Program inputs"] --> G["Gain"]
    G --> A["10 fixed filters"]
    G --> PO["Program out"]
    G --> W["Wideband follower"]
    A --> E["10 followers"]
    E -.-> H["Sample and hold"]
    H -.-> EO["10 envelope outs"]
    H -.-> R["Mode and band overrides"]
    W -.-> T["Trigger logic"]
    T -.-> D["Decay EG"]
    O["VCO or external"] --> M["Carrier mix"]
    N["Noise"] --> M
    N --> S["High-band source select"]
    M --> S
    S --> F["10 movable filters"]
    L["Shift, LFO and resonance"] -.-> F
    F --> V["10 band VCAs"]
    R -.-> V
    V --> B["Sum"]
    B --> X["Final VCA"]
    D -.-> X
    X --> Y["Volume and outputs"]
```

**Diagnostic patch.** Set FILTER BANK, BUZZ, VCA ON, no program trigger. Run a drum loop into PROGRAM and a saw into CARRIER. The loop should appear as CV at ENV F even with the saw disconnected. With the saw present, no band CV patched and the level knobs fixed, the loop should leave the saw alone. Connect ENV F 1 to VCA CV 7. Only the seventh band should now follow the bottom of the loop. This is the whole instrument in miniature.

## 2. Frequency map [M, pp. 22–24, 27, 48]

Frequencies are in Hz. LP and HP figures denote nominal cutoffs, BP figures denote centres. Analysis stays at these values. The synthesis table is for SHIFT at noon, no external modulation, LFO amount zero. Numbering is one-based everywhere in this document unless code explicitly says otherwise.

| Band | Hz | Analysis | Synthesis BUZZ | Synthesis HISS | Default vocoder control in HISS |
|---:|---:|---|---|---|---|
| 1 | 230 | LP | LP | LP | Follower 1 |
| 2 | 320 | BP | BP | BP | Follower 2 |
| 3 | 560 | BP | BP | BP | Follower 3 |
| 4 | 830 | BP | BP | BP | Follower 4 |
| 5 | 1,200 | BP | BP | BP | Follower 5 |
| 6 | 1,700 | BP | BP | BP | Follower 6 |
| 7 | 2,300 | BP | BP | BP | Follower 7 |
| 8 | 3,200 | BP | BP | BP | Follower 8 |
| 9 | 4,500 | BP | BP | BP | Switched noise articulation |
| 10 | 5,400* | HP | BP* | HP | Switched noise articulation |

\* Page 23 explicitly describes BP in BUZZ, whereas the general table and block drawing show a top HP. Use the switch-specific text. **U** Moog gives no separate BP centre for BUZZ. Use 5,400 Hz provisionally and measure it. Alignment at noon refers to nominal frequencies, not identical shapes or phases. An alternate mirrored text contains contradictory octave wording. Rev B pp. 22 and 27 agree on the unshifted table.

**Do not generate these ten numbers from an equal log spacing.** For example, 320 → 560 is a ratio of 1.75, whereas 4,500 → 5,400 is only 1.2. Moving an envelope three indices has a different musical effect at each end. A fixed frequency ratio behaves differently again.

## 3. Signal normals and switches [M, pp. 18–28, 33, 46–47]

### 3.1 Carrier and program

| Condition | Result |
|---|---|
| CARRIER unpatched | The waveform selector chooses the oscillator side of CARRIER MIX. |
| CARRIER patched | External audio replaces that side only. You retain the crossfade to noise. The VCO output remains useful. |
| CARRIER MIX at noise | The ordinary bands receive noise even if a cable replaces the oscillator. |
| PROGRAM present | Post-gain audio feeds PROGRAM OUT, fixed analysis filters and the separate full-band detector. |
| PROGRAM silent | Once followers settle, ordinary unpatched VOCODER bands close. A held shape, external CV or other control source can keep them open. |
| PROGRAM as audible material | Explicitly patch PROGRAM OUT back into CARRIER with suitable level conversion. The normal connection contains no dry program feed to the main output. |

The front combo input accepts mic or line and supplies no phantom power. The small PROGRAM input reaches the same gain stage. The drawing shows a shared junction. **U** Check simultaneous source loading and relative gains before emulating the physical connectors in detail.

### 3.2 Which signal opens each band?

| Mode | High-band setting | Bands 1–8 | Bands 9–10 without CV cables |
|---|---|---|---|
| FILTER BANK | BUZZ | Carrier mix, manual levels | Carrier mix, manual levels. Band 10 BP. |
| FILTER BANK | HISS | Carrier mix, manual levels | Noise feed and HP at 10. **U** See ambiguity below for gain. |
| VOCODER | BUZZ | Carrier mix, corresponding continuous envelopes | Same rule for 9 and 10. Band 10 BP. |
| VOCODER | HISS | Carrier mix, corresponding continuous envelopes | Pure white noise through bands 9 and 10, driven by high-frequency activity as an on/off control. Band 10 HP. |

**HISS is three switches behind one label.** It changes the excitation, the top filter response and the dynamics. The raw continuous high-band envelope outputs remain accessible. Moog explicitly describes connecting them back to their own VCA inputs to keep noise but regain continuous control. This is a particularly useful regression test.

**U · HISS exceptions.** Page 23 describes switched high-band control. Page 24 says FILTER BANK disconnects the analysis controls. The drawing labels a gate, but doesn't establish its threshold, whether the two detectors share a decision, the exact tap relative to HOLD, or every interaction with the level knobs. For the first implementation give mode disconnection priority, keep the level trims, gate per lane only in VOCODER and document each as a replaceable policy. Test these decisions on a unit.

**Band CV override.** Treat a patched VCA CV as replacing the normal for that destination, leaving the level knob as an attenuator. This follows the rerouting and HISS examples. **U** Verify pot taper, gain at 8 V and whether the physical circuit changes pot scaling in any combination. A cable reading ENV F should be a passive tap in the virtual design.

### 3.3 HOLD, triggers and final articulation

- **HOLD** latches the ten analysis amplitudes. Keep sending a new chord through a captured vowel and it will articulate the new pitches. No audio buffer is captured. The independent wideband detector remains a separate path.
- **PROG TRIG → EG** enables threshold-derived triggering from the post-gain wideband envelope. GAIN therefore affects the band responses and whether a whole-program onset fires.
- **TRIGGER button**, external rising edge and enabled program trigger reach one decay EG. EG OUT is a separate signal. The program can trigger it in FILTER BANK.
- **ON** gives the final VCA a constant control. **EG** gives it the decay. In either case VCA CV multiplies that control. A sustained high TRIGGER is not an envelope sustain stage.
- **VOLUME** affects both the modular VCA output and the rear audio output. There is no separate ten-channel wet/dry control.

A useful distinction for percussion is that making DECAY longer cannot extend a vocoder band after that band's own control reaches zero. To stretch a hat, slow its follower or hold its amplitude. To cut every band short together, shorten the final decay.

## 4. Panel inventory [M, pp. 22–28]

| Group | Physical controls | Functional limits and behavior |
|---|---|---|
| PROGRAM | GAIN LEVEL, activity LED, HOLD, PROG TRIG → EG | Post-gain analysis, ten sample-and-holds, optional whole-program trigger. |
| Carrier | VCO FREQ, VCO WAVE, PULSE WIDTH, CARRIER MIX | Subaudio to about 2 kHz on the knob. Saw or pulse. Duty roughly 1–50%. Crossfade toward white noise. |
| Filter motion | SPECTRAL SHIFT, RESONANCE | Shared synthesis frequency displacement preserving relative placement. Resonance acts on the synthesis bank together. |
| Modulator | SHIFT LFO RATE, SHIFT LFO AMT | Triangle, approximately 0.05–500 Hz on the knob. Zero depth leaves the independent LFO output running. |
| Strips | Ten numbered level pots | Static gain in FILTER BANK, follower attenuation in VOCODER, with the high-band caveat above. |
| Routing | MODE, BANDS 9 & 10 | FILTER BANK / VOCODER and BUZZ / HISS are separate choices. |
| Output | TRIGGER, DECAY, VCA MODE, VOLUME | Immediate attack, approximately 1 ms to beyond 5 s decay. ON or EG, then master level. |

**U · Resonance.** The manual says it approaches oscillation at maximum. A Moog support article describes self-oscillation. The first target should ring and decay with no input. Establish autonomous oscillation experimentally before claiming it in a reference preset. [M p. 27, R1]

**U · Shift.** The direction, common movement and noon position are documented. Exact volts/octave, knob taper and endpoint behavior need measurements. A reviewer reports finite and asymmetric extremes [R2]. For example, the low end reported for band 1 gives 95/230 ≈ 0.413 while the one for band 10 gives 375/5400 ≈ 0.069. Those values cannot both describe one uniform minimum ratio. Do not fit a single transpose curve to those endpoints.

## 5. All 36 patch points [M, pp. 29–33]

Right bay, top to bottom. Coordinates refer to the instrument viewed from the front. The direction is relative to the instrument. The two bottom rows below the ten controls are a different group.

| Row | Left jack | Direction and range | Right jack | Direction and range |
|---:|---|---|---|---|
| 1 | PROGRAM | In, ±1.7 V line | VCA | Out, ±5 V final audio |
| 2 | CARRIER | In, ±1.7 V line | VCA CV | In, 0–8 V multiplier |
| 3 | 1V/OCT | In, ±5 V, added to tuning | VCO | Out, ±5 V |
| 4 | VCO PWM | In, ±5 V full sweep at knob centre | NOISE | Out, ±5 V |
| 5 | LFO RATE | In, ±5 V spans ten octaves | LFO | Out, ±5 V |
| 6 | TRIGGER | In, 0–10 V rising edge | EG | Out, 0–8 V |
| 7 | SHIFT | In, ±5 V, positive raises frequencies | HOLD GATE | In, 0–10 V, high near 2.5 V |
| 8 | PROGRAM | Out, ±5 V post gain | PROG ENV F | Out, 0–8 V wideband |

| Strip column | Upper jack, in 0–8 V | Lower jack, out 0–8 V |
|---:|---|---|
| 1 | 1 VCA CV | 1 ENV F |
| 2 | 2 VCA CV | 2 ENV F |
| 3 | 3 VCA CV | 3 ENV F |
| 4 | 4 VCA CV | 4 ENV F |
| 5 | 5 VCA CV | 5 ENV F |
| 6 | 6 VCA CV | 6 ENV F |
| 7 | 7 VCA CV | 7 ENV F |
| 8 | 8 VCA CV | 8 ENV F |
| 9 | 9 VCA CV | 9 ENV F |
| 10 | 10 VCA CV | 10 ENV F |

Check totals as 9 + 10 inputs and 7 + 10 outputs. The combo PROGRAM socket and rear line/headphone jack sit outside that count. The small LFO and PROG ENV F descriptions use input wording for the range in places. Their headings, signal graph and port summary identify both as outputs. The manual's ±1.7 V is a line-level reference, not a measured hard-clipping threshold.

## 6. Hardware characterization plan [U → measurable]

Use one recorded interface clock, note the hardware revision, warm-up, sample rate, line calibration, knob positions and cable states. Record the direct stimulus in parallel. Use DC-coupled acquisition for CV, or use a known VCA and continuous probe tone as an indirect readout. Save raw files, a calibration tone and results per unit.

| Experiment | Procedure | Value to extract |
|---|---|---|
| Synthesis transfer | BUZZ, FILTER BANK, ON, external source, no noise. Isolate each band, sweep a quiet sine, record complex output relative to the input. Repeat for five resonance settings. | Actual peak, skirts, LP/HP corner, gain, phase, inversion, ringing and overlap. Compare all-open sum to complex sum of solos. |
| Shift tracking | Repeat at knob minimum, quarter, noon, three quarters and maximum. At noon step SHIFT CV through −5, −2.5, 0, 2.5, 5 V. | Plot log2(f/f0) per band. Detect common scaling, per-band limits and saturation. |
| Fixed analysis | Step through stationary tones at constant amplitude. Wait for followers to settle. Read ENV F 1–10 while sweeping synthesis SHIFT. | Analysis bandwidth, leakage, detector gain, floor and independence. CV magnitude alone cannot identify filter phase. |
| Dynamics | Use gated carrier bursts at each nominal band, then 6 dB level steps at several levels. Repeat on PROG ENV F. | Separate filter ring-down from detector release. Fit attack, release, compression and ripple. |
| HISS | Excite 9 and 10 separately and together. Try silence, both modes, high-band trims at 0/50/100%, HOLD, then self-patch ENV F. Average noise spectra over repetitions. | Shared vs separate gate, threshold, hysteresis, level-pot role, raw vs held decision and top-band type. |
| CV and gate law | Sweep band CV and VCA CV separately at multiple pot values. Hold a trigger while sending another source. Change program under HOLD. | Replace/add/multiply semantics, reset behavior, coincidence logic, hold release and possible droop. |
| Resonance | End a burst, then terminate the carrier input with silence and watch the decay at high Q. Compare against input noise floor. | Decaying resonance, noise-sustained ringing or true self-oscillation. |
| Gain staging | Compare VCO OUT, NOISE, PROGRAM OUT and VCA. Increase carrier drive at fixed band gain, then increase summed gain separately. | Source trim, mix law, saturation placement, headroom and bleed. |

No fixed filter order, circuit family, saturation polynomial, envelope times or analog component tolerances can be recovered uniquely from the user manual. Keep the measurements independent of the model that will eventually fit them.

---

# Part II · RACKTRAVOX [D]

## 7. What software buys us

The original already has a movable bank, a working freeze and one patch pair per band. Their digital successors should let musicians compose **relationships between bands over time**. The first release should work without opening an editor.

| Physical constraint | Digital extension | Audible consequence |
|---|---|---|
| One hardwired set of analysis frequencies | Independent analysis tuning, bandwidth and follower response | Focus the detector on a kick or a narrow metallic strike without moving the audible filter. |
| One common shift | Pivoted spread, per-band tune and optional pitch tracking | Preserve a formant while the other bands spread into a chord. |
| Ten patch pairs plus external utilities for mixing | Two recallable routing matrices with continuous interpolation | Turn a diagonal vocoder into an inverted one over a fill. |
| One hold state | Addressable envelope memories, masks and interpolation | Play captured vowels from a sequencer after unplugging the mic. |
| Common carrier except HISS | Per-band A/B/noise choice and external per-band excitation | Low end from a bass oscillator, midrange from a chord, attacks from hats. |
| Immediate control path | Per-destination control delay, externally clocked | Move a rhythm between registers without echoing or pitch-shifting any audio. |
| One summed output | Stereo placement, band stems and separate analysis and gain buses | Process only the middle bands externally, or use the rhythm as modulation elsewhere. |

### 7.1 Three controls that must sound different

Take a narrow 320 Hz PROGRAM tone. Feed broadband noise to CARRIER. Solo the dominant analysis contribution, leaving all synthesis destinations enabled. Compare:

| Action | Detector | Active destination | Nominal output region |
|---|---|---|---:|
| Direct | 2 | 2 | 320 Hz |
| SHIFT +1 octave | 2 | 2 | 640 Hz |
| ROUTE +1 lane, SHIFT zero | 2 | 3 | 560 Hz |
| ROUTE +1, SHIFT +1 octave | 2 | 3 | 1,120 Hz |
| TIME +1 sixteenth at 145 BPM | Same upstream choices | Same destination | Same frequency, about 103.45 ms later |

With a narrow carrier the target region may contain very little sound. Show separate **envelope** and **post-filter audio** meters. A bright CV meter and a dark audio meter tell you why a band is silent. Raising the program gain will not create missing carrier harmonics.

## 8. Two starting patches, one signal graph

**Reference 10** loads the table in §2, BUZZ, FILTER BANK, ON, all levels 0.7, internal saw, no noise or LFO depth, 0 shift, continuous envelopes, identity routing, no delays, no stereo spread. Both banks run from the first sample. One switch gives the reference vocoder. The first patch makes sound with only the output connected.

**Studio 10** starts from the same frequencies with the regular vocoder normal, saw plus 10% noise, ON, 2 ms attack and 45 ms release. A second carrier can enter on B. ROUTE blends identity toward a three-lane rotation. TIME introduces the staggered control rhythm. MEMORY can replace or blend with live analysis. Save these settings as ordinary presets so users can see exactly what changed.

Keep **Character** independent of routing, as in the sibling modules. Clean is deterministic with a saved seed. Analog can add repeatable tolerance, input colour and gain variation. Worn can add slow drift and VCA bleed. Never add jitter to the event path. Leave the latter two modes out of a release until the differences have been auditioned at matched level.

## 9. Audio-rate engine

### 9.1 Inputs and sources

Use normalized floating point internally. For native Rack audio, 5 V peak maps to 1.0. Add an optional line sensitivity for each external input where 1.7 V maps to 1.0. Map 0–8 V to unit gain for reference controls. Offer a single, visible 0–10 V option for the envelope and gain buses. Keep 1 V/oct pitch invariant. Select defaults so a roughly ±4 V FDAM signal needs no utility module.

- PROGRAM trim −24 to +36 dB, default 0. Run the independent detector and the band bank post trim. No silent fallback from a missing PROGRAM to CARRIER. Add a visible **SELF** control to take the pre-bank A mix as PROGRAM instead.
- Oscillator frequency knob 0.1–2,000 Hz logarithmic, initial C4. Apply pitch as a multiplier of `2^V`. Cap the generated fundamental at 0.45 Fs. Use a band-limited saw and variable pulse with DC compensation. Maintain phase through waveform changes. Duty is `0.01 + 0.49 × clamp(width + PWM/10, 0, 1)`.
- The A socket substitutes for the oscillator before the linear noise crossfade. Patched silence is silence. Keep VCO OUT and NOISE OUT alive. **OFF** disables the internal pitched source. A separate noise amount still works. With both internal sources muted and no external excitation the settled output must be zero in Clean.
- For each destination j, drive the filter with `a[j] × A_mix + b[j] × B + n[j] × white`. Store nonnegative weights with sum ≤ 1. A direct individual source bus lane replaces that sum. Unpatched B is silence. Classic HISS sets the upper weights to (0,0,1). Use one common white source for the classic graph.
- Separate **source**, **filter type** and **dynamics** for 9–10 in the advanced editor. A single classic HISS/BUZZ switch writes the three defaults. Show a CUSTOM indicator if they diverge.

### 9.2 Filter prototype and tuning

Start with independent trapezoidal state-variable filters [D1]. This is a practical modulated model. The Moog circuit order is unknown. Use one two-state section for each analysis lane and each synthesis lane, with independent state per stereo side when needed. Define Fs as the sample rate at which the section runs.

```text
g = tan(pi * f / Fs)
k = 1 / Q
a = 1 / (1 + g * (g + k))
b = g * a
c = g * b
v3 = input - s2
v1 = a * s1 + b * v3
v2 = s2 + b * s1 + c * v3
s1 = 2 * v1 - s1
s2 = 2 * v2 - s2
LP = v2
BP = k * v1
HP = input - k * v1 - v2
```

BP here is unity at centre. Increasing Q alone narrows it. To make resonance audibly increase the BP peak, add an explicit peak factor `min(3, sqrt(Q/Qbase))` on synthesis BP in the live model. LP/HP already gain near cutoff. The offline sketch omits the extra BP factor and uses fixed Qs. If a hardware sweep calls for steeper skirts, test a cascade with refit Q and matched gain. Never share integrator states between banks.

| Quantity | First implementation value |
|---|---|
| Analysis Q | 2.5 BP, 0.7071 LP/HP. |
| Synthesis Q | For r = RESONANCE in [0,1], use Qbase × (18/Qbase)^r. Qbase 2.5 BP, 0.85 LP/HP. Per-lane offset in octaves, final Q clamped 0.5–18. |
| Shift | Panel ±2 octaves. External SHIFT default 0.4 octave/V with attenuverter. LFO amount 0–2 octaves. These are digital settings. |
| LFO | Continuous triangle ±1. Knob 0.05–500 Hz, multiply by 2^(RATE CV in volts), bound to 0.001–min(2,000, Fs/16) Hz. |
| Spread | 0.25–2 around a 1,200 Hz pivot. 1 preserves spacing. Per-band offsets ±24 semitones. |
| Detector tuning | Fixed in Reference. In Edit, separate pivot, shift and spread, with independent per-band offsets. |

For a nominal frequency F[j], pivot p and shift s in octaves, calculate the synthesis target below. Apply the same mapping with separate controls to the analysis bank only when explicitly enabled.

```text
s = panelShift + depthCV * shiftVolts + lfoAmount * triangle
fTarget[j] = p * 2^(spread * log2(F[j]/p) + s + tuningSemis[j]/12)
```

Keep strip identity constant if frequencies cross. Clamp the coefficient frequency to [10 Hz, 0.45 Fs]. To avoid stacking peaks at Nyquist, fade BP/HP outputs from unity at 0.40 Fs to zero at 0.45 Fs using the unclamped target. For LP above that interval blend toward dry input. Mirror the rule at 10–20 Hz with HP passing low-cut targets and LP/BP fading away. Flag limited bands in the editor.

Smooth manual offsets in log frequency over 5 ms. Evaluate triangle and SHIFT CV every sample. Recompute the synthesis coefficients at audio rate when moving. Cache fixed analysis coefficients. Do not smooth away the 500 Hz modulation range. Crossfade LP/BP/HP taps for 3 ms when changing type. Keep a plain scalar implementation for comparison with SIMD.

### 9.3 Extract a control vector and keep it available

Use full-wave rectification with an asymmetric one-pole follower. Each time parameter is a 63% time constant. Use a separate state for the whole-program detector. The single-band default is 2 ms attack and 45 ms release. Expose 0.1–100 ms attack, 2–2,000 ms release, plus per-band multipliers. For very low tones offer slower release to suppress cycle ripple.

```text
u = abs(filteredProgram[i])
tau = attack if u > e[i] else release
e[i] += (1 - exp(-1 / (Fs*tau))) * (u - e[i])
live[i] = clamp(sensitivity[i] * e[i], 0, 1)
```

Use sensitivity 4 initially, including in the example render. For the wide detector start at sensitivity 1, 1 ms attack, 35 ms release. Give its comparator a 0.10 high threshold and 0.06 low in normalized amplitude. Emit a trigger only on an upward crossing. This sets a reproducible starting point for the program LED and EG calibration.

On rising HOLD capture the current sample's `live` after follower updates. Internally the detectors keep running. While held, ENV F outputs show the latched values. On release the jacks return to live. Blend the **internal audible path** back over 2 ms. Use panel OR external gate. An external high remains asserted until falling below 2.0 V after crossing 2.5 V. Use 0.1/1 V Schmitt thresholds on ordinary Rack trigger inputs [V1].

### 9.4 Route the amplitudes

Represent all envelopes as a column vector. **Columns are sources. Rows are destinations.** Draw them that way in the editor. The following definitions operate on zero-based indices for N lanes.

```text
identity       M[j,i] = 1 if i == j
mirror         M[j,i] = 1 if i == N-1-j
rotate(k)      M[j,i] = 1 if i == (j-k) mod N
split          M[0,0] = 1, M[5,0] = 1, M[9,0] = 1    # one source, three destinations
blend          M[4,0] = 0.25, M[4,8] = 0.75         # two sources, one destination
```

Unspecified cells are zero. Use nonnegative weights, divide each row by `max(1, rowSum)` when editing ends. This preserves intentional attenuation and silent rows. Identity is gain-neutral. A split can increase total audio power even though no control exceeds one. Provide a one-touch reset to identity, row clear, undo and solo analysis contribution. Do not convert an empty row back to a normal.

Compute both routes from the same source frame and interpolate their results. For CV-addressed fractional rotation interpolate the two adjacent wrapped permutations. A morph between distant integer rotations crossfades endpoints. A **scan** walks across every intervening lane. Make these two gestures distinct.

```text
source    = lerp(heldOrLive, memoryFrame, memoryMix)
routed    = lerp(MA * source, MB * source, routeMorph)
timed[j]  = delay_j(routed[j])
normal[j] = 1 if FILTER_BANK else timed[j]
if VOCODER and gatePolicy[j]: normal[j] = schmitt(timed[j], low=.10, high=.18)
ctrl[j]   = individualCV[j] else connectedBusLane[j] else normal[j]
gain[j]   = trim[j] * clamp(ctrl[j], 0, 1)
stem[j]   = synthesisFilter[j](excitation[j]) * gain[j]
```

The two CV choices above test **connectivity**. A patched 0 V wins. In the reference graph the matrices are identities, memory mix and delays zero. Keep the 9/10 continuous outputs ahead of HISS gate conversion. Use a 0.5 ms ramp for internal on/off gains. External band CV is continuous and audio-rate. Turning on FILTER BANK bypasses internal envelope gains while every detector and analysis output continues.

### 9.5 Delay the control, keep the carrier in the present

Place the delay **after routing and before the band VCAs**. If a kick occurs while the chord is A minor, and the chord changes to F minor before the delayed mids open, the answer contains F minor. An audio delay would replay the old chord. Make this a listening test.

- Free mode 0–500 ms per lane. Sync mode uses 0–4 sixteenths with a hard 500 ms cap and an indicator. Default external clock is quarter notes. Select 1, 4 or 24 PPQN. Multiply the measured clock period by PPQN to derive a beat. Use 120 BPM before lock and hold the last tempo on clock loss. TIME scales all unlocked lane delay targets from 0 to 100%. For each of ROUTE, MEM and TIME add attenuverted CV divided by 10 V to the panel value and clamp to [0,1]. For SPREAD, ±5 V adds ±1 to the panel value before clamping.
- Use 32-bit sample rings and interpolated reads. Write before reading so zero means zero. Change taps with a 10 ms crossfade to avoid sweeping the envelope timeline during tempo jumps. Compute `delaySamples = Fs × 60 × sixteenths / (4 × BPM)`. At 145 BPM and 48 kHz one sixteenth is 4,965.517 samples.
- For 16 lanes at 96 kHz the delay stores roughly 3.07 MB plus guards. Allocate outside process. A reset clears logical history immediately with valid-length counters. No audio lookahead and no extra host latency for the zero-delay path.
- A per-lane **LOCK** flag excludes that lane from the TIME macro. Initialize locks on 1–2 in the staggered preset. External CV patched directly to a destination deliberately bypasses its delay.

### 9.6 Memory, masks and playback

Store 16 snapshots of **continuous envelope amplitudes**. Slot 1 can be a kick and slot 2 a vowel from a different session. No pitch, source samples, matrix settings or filter states belong to a frame.

| Operation | Exact result |
|---|---|
| CAPTURE edge | Write current live vector to selected slot. A mask updates only chosen components. Initialize unwritten components of a new slot to zero. |
| HOLD | Temporary latch only. CAPTURE still samples live. Show LIVE on the capture control. |
| ADDRESS | 0–10 V maps to slots 1–16 inclusively. Stepped mode rounds to nearest. Scan mode interpolates adjacent vectors. Clamp at the last slot. |
| Empty slot | Returns zeros with a visible empty indicator. Initialized silence is a valid captured frame. |
| MEMORY MIX | Linear amplitude interpolation from held/live to addressed frame. At 100% a disconnected program still plays stored shapes. |
| GATE / EG | A memory change alone never retriggers the master EG. Patch a trigger or set ON to hear it. |
| Clear | Explicit operation, undoable. Transport reset leaves saved frames intact. |

Add separate STORE and RECALL for whole instrument presets through ordinary Rack facilities. Physically separate CAPTURE from preset actions. Make **which item will be overwritten** visible before the musician presses the button.

### 9.7 Summing and the master

Sum after per-band control. Give the mono reference one centre bus. For stereo position p in [−1,1], use `sqrt(1-p)` left and `sqrt(1+p)` right, so centre is unity on each output. When R is absent, L emits the half-sum of both buses. A later true-stereo carrier option uses independent filter states and shared envelopes. Panning one mono signal across bands already works without that cost.

Trigger from the union of edge events, resetting EG to 1 once per sample. For an explicit decay time T to −60 dB, multiply by `exp(log(0.001)/(Fs*T))` after output, flush negligible tails. Use T = 1 ms–8 s. The front decay knob does not set detector release.

```text
master = volume * (EG if EG_MODE else 1) * (connected ? clamp(vcaCV/8,0,1) : 1)
outVolts = 5 * sumTrim * master * sum(stems)
```

Use the selected control scale instead of 8 if the 10 V option is active. Start with sumTrim 0.35, expose ±18 dB output trim, provide an overload LED before optional soft protection. Set protection off for response measurements. In Clean, avoid automatic gain control. Zero and clear only the offending lane on nonfinite state. Never allow a failed lane to poison the bus.

## 10. Rack panel and patch contract [D]

**Working name RACKTRAVOX.** Target a first 52–56 HP layout in the existing d0pe.labs visual language. Confirm with a physical-size panel render. Protect ten permanently labelled strips. Each has a real gain control, a detector bar, a post-VCA activity dot, a CV input and an ENV output. The upper area puts Program, Carrier, Shift, Route, Time, Memory and Output within reach. Give HOLD and CAPTURE different shapes. Make HISS and MODE legible with cables in place.

One editor serves ten lanes. Select a lane to edit attack, release, tune, Q, source, pan, delay and lock. Show actual Hz and delay in ms while turning controls. The matrix view must show source columns and destination rows, including a distinct indicator for every destination overridden by a cable. Matrix operations should be usable without a mouse drag, via presets and CV.

### 10.1 Compact I/O beyond the reference ports

Preserve the functions of all 36 reference patch points, using the Rack PROGRAM input for the hardware's shared preamp path. Expose L/MONO as the VCA output. Add these ports with distinct labels.

| Port | Direction | Contract |
|---|---|---|
| B, R | In, out respectively | Secondary mono carrier and right output. Neither is a polyphonic voice bus. |
| ENV POLY | Out | N continuous analysis values after HOLD, before memory, matrix and gates. |
| CTRL POLY | In | Band VCA replacement vector. Individual cables take priority. |
| GAIN POLY | Out | N final band gains after routing, external control and trim. |
| EXCITE POLY | In | One replacement audio source per present lane, before its synthesis filter. |
| STEM POLY | Out | After each band VCA, before panning, sum trim and final articulation. |
| CAP, ADDRESS, MEM | In | Capture edge, frame selection and live/memory blend. |
| ROUTE, SPREAD, TIME | In | Matrix interpolation, pivot width and timing macro. Use attenuverters. |
| CLOCK, RESET | In | Clock for timing, reset for history and phase. A reset wins over a simultaneous clock. |
| PROG TRIG | Out | 10 V for 1 ms when broadband detection fires, independent of the internal EG switch. |

**One poly channel equals one band** on the labelled buses. Ten channels in the first release. Zero-channel cable means absent. A shorter vector overrides the present lanes only. A 1-channel bus replaces lane 1 only. Give a deliberate BROADCAST option for applying a single cable to all. Ordinary mono ports accept channel 1, with no silent summing of a chord into a pitch or gate. Dedicated band vectors are a data format. Avoid advertising sixteen independent instrument voices.

For a separate **16-band** configuration, retain the two outer frequencies and interpolate the ten log-frequency anchors at equally spaced *indices* across 16 positions. A selectable strip page gives access to 11–16, while the ten physical jack pairs stay on 1–10. Put HISS on the highest two locations. Keep independent memory and matrix banks for each N, preventing old patches from acquiring a different response. Rack caps a cable at 16 channels [V2]. If a 24/32-band edition earns its CPU cost, give it two numbered buses or a dedicated expander. More bands should follow listening tests, not precede them.

### 10.2 A genuinely different second instrument

After the first release, try **TUNED** as a bank template. Let a polyphonic pitch cable choose the centre frequency of each destination. Use `261.6256 × 2^V[j]` Hz before global transposition. Make each a BP with stable, high resonance. Give it a shared noise burst or the raw percussion signal as excitation. A microphone or unrelated drum loop chooses which notes emerge. Keep the analysis layout independent. Add a PING button that excites the bank with a short, band-limited pulse.

Tune the first four filters to A2, C3, E3 and B3. Map kick energy to A2, the clap to E3 and hats to the upper note. Swap the matrix without transposing the filters. The same beat now plays a different bass phrase. A resonator needs energy to ring, so retain EXCITE, display input energy and keep the high-Q decay independent of the amplitude mask. For audible tails, add **STRIKE** routing that moves each lane's gain multiplier *before* its filter. This distinction matters most at high Q.

| Placement | Computation | When a short control closes |
|---|---|---|
| Classic post-filter | gain × filter(audio) | The band goes quiet even if the internal filter is ringing. |
| STRIKE pre-filter | filter(gain × audio) | Stored filter energy continues to ring. |
| Split, optional | sqrt(gain) × filter(sqrt(gain) × audio) | Same gain at steady state, partial damping during fades, full mute at zero. |

Use pre-filter placement with the final VCA ON for the pitched patch. The classic mode keeps post-filter VCAs. Crossfade two independent states when changing placement. For sharper pitches or specified long ring times evaluate a dedicated resonator later. Q=18 alone will not deliver seconds of decay at high frequencies.

## 11. Implementation in the existing plugin [R3, D]

The inspected combined repository declares plugin slug `d0pelabs`, version 2.1.1 and separate module trees. Add one model without renaming sibling slugs. Keep all audio tests buildable without the Rack SDK.

| File or directory | Responsibility |
|---|---|
| `racktravox/dsp/include/racktravox/filter.hpp` | SVF scalar reference, limits, frequency layout and response tests. |
| `analysis.hpp`, `routes.hpp`, `memory.hpp` in the same directory | Detectors, masks, capture, matrix operations and control delays. |
| `source.hpp`, `instrument.hpp` | Exciters, master envelope, stereo routing and sample order. |
| `racktravox/src/Racktravox.cpp` | Rack adapter, fixed IDs, CV scaling, patch state and panel widget. |
| `racktravox/res/`, `presets/RACKTRAVOX/` | Original panel and testable factory patches. |
| `racktravox/tests/`, `racktravox/docs/` | Headless tests, comparison scripts, reference ledger and public manual. |
| Root `Makefile`, `src/plugin.hpp`, `src/plugin.cpp`, `plugin.json` | Include path, source and resources, tests, declare/register model and manifest entry in the same order. |

### 11.1 Sample order and ownership

1. Read ports and parameters. Apply coherent pending edits. Sanitize values. Resolve connectivity before normalization. On RESET flush delay history and restart the LFO. Ignore clock edges for 1 ms after reset, following Rack guidance.
2. Advance the oscillator, noise source and LFO once. Compute any current-sample coefficient changes. Update program path, wideband follower and ten band followers.
3. Apply HOLD and CAPTURE edges against this sample. A simultaneous capture and read sees the newly written frame. Resolve stored-frame interpolation and routes.
4. Write and read delay lines. Evaluate HISS decisions, mode and replacement controls. Generate one EG edge if any enabled trigger fired.
5. Process each filter exactly once per active signal path. Apply gains, publish stems, sum, apply final control and emit audio. Advance the decay for the next sample.
6. Publish decimated meter snapshots to the UI. Never skip the analysis path because the main output happens to be unplugged.

Use C++17, fixed maximum lane storage and an immutable editing snapshot or bounded single-producer queue between UI and DSP. Use fixed IDs for every automatable performance control. Keep the 256 matrix cells per scene in versioned state and automate the morph. Keep file access, JSON, widget calls, logging, allocation and locks outside the sample callback. Allocate large delay memory before audio begins. Cache fixed filter terms. Benchmark dense morphs and audio-rate shift separately. Two dense 10×10 transforms at 48 kHz cost 9.6 million coefficient products per second before optimization. Identity and permutations need only copies or indexed reads.

### 11.2 What comes back with a patch?

- Persist schema version, layout, two matrices, per-lane edits and locks, 16 vectors with validity bits, selected slot, active hold frame, seed, calibration profile and all panel settings. Store normalized linear amplitudes, never screen coordinates or voltages dependent on a later scale preference.
- Restore saved hold data before processing the first sample. A restored active latch survives initialization. Clear live filter states, history, EG and clock lock on ordinary load. A patch recalls timbre and captured shapes. It does not resume a running transient sample-for-sample.
- Reject nonfinite or malformed entries. Use identity for a missing matrix, silence for a deliberately empty row. Preserve saved layouts across later defaults. Save a version-1 fixture and reload it in every subsequent release.
- Sample-rate changes preserve snapshots, routes and trim values. Reset history, rederive coefficients and time constants, and fade the output back over 5 ms. Ensure no stale coefficients hit the first new-rate sample.

## 12. Five patches worth shipping [D]

| Patch | Cable plan and controls | What the musician gets |
|---|---|---|
| **Borrowed Hands** | FDAM OUT → PROGRAM. MINOTAUR MIXER → CARRIER. VOCODER, BUZZ, ON. Hold the MINOTAUR source open. Then connect ENV F 1 → 7 VCA CV. | A kick animates the chord's bass and adds a narrow 2.3 kHz accent. |
| **Two Jobs** | Voice → PROGRAM. MINOTAUR VCW → CARRIER. FILTER BANK, BUZZ. Send ENV F 4 to an external attenuator and then FDAM VCF MOD. | Filter the synth manually while speech animates a different instrument. No speech in the main output. |
| **Consonants** | Voice → PROGRAM. Pulse oscillator at 25% duty. VOCODER, HISS. Connect 9 and 10 ENV F back to their matching VCA inputs one at a time. | Compare switched articulation against proportional noise without changing the excitation. |
| **Afterimage** | Capture kick, short metal and open hat to frames 1–3. Disconnect PROGRAM. Set MEM full and ON. Scale a sequencer to 0, 0.667 and 1.333 V at ADDRESS in stepped mode. Feed a new chord into A. | Three percussive timbres played as a sequence on an unrelated source. |
| **Late Metal** | RackBridge LINK at 1 PPQN → CLOCK. FDAM OUT → PROGRAM. MINOTAUR MIXER → A. Keep 1–2 undelayed. Set 3–10 to 1,2,3,1,2,3,1,2 sixteenths. Feed 8–10 with noise and offset upper pans. | A centred bass pulse and a stereo reply. Change the chord just before a delayed hit. |

## 13. Implementation gates [D]

| Stage | Deliverable | Acceptance test |
|---|---|---|
| 0 | Reference ledger | Every port, band and switch maps to §1–5. HISS edge cases and measurement gaps stay named. |
| 1 | Headless mono core | Sweep all bands at 44.1, 48, 96 kHz. At neutral tune, BP centres within 1% in the model. Compare LP/HP against the designed transfer, including Q. Keep fixed analysis unchanged during shift. |
| 2 | Routing and normals | For each basis vector verify identity, mirror twice, rotate by N, row attenuation and zero rows. One zero-volt CV mutes only the selected destination. A connected carrier cannot silence VCO OUT. |
| 3 | Reference instrument | Recreate the diagnostic patch and HISS self-patch. HOLD freezes all ten outputs while PROG ENV F follows a new input. Changing SHIFT during HOLD moves synthesis only. EG mode at half external gain gives half amplitude in the linear region. |
| 4 | Digital features | Save, close and reload the three-shape patch with no PROGRAM. Test time interpolation with a unit impulse and verify the fractional-delay centroid within 0.01 sample. Confirm the new chord plays at the delayed opening. |
| 5 | Rack integration | Test native presets, overrides, channel counts, unplugged main output, 0 V cables, reset, undo, sample-rate changes and external automation. Compare unpatched identity in both preset families at matched settings. |
| 6 | Release | Sweep both modulation extremes with maximum resonance for 60 s at each rate. Require finite samples, decay to silence in Clean after excitation ends at fixed settings, bounded memory access and zero callback allocations. Log CPU on target systems at idle, full audio-rate modulation and worst routing. Listen level-matched. |

### What the offline sketch establishes

At 48 kHz, compare 4,096 samples of an impulse through each of ten nominal frequencies, four Q values (0.7071, 2.5, 4 and 18) and three response types. The per-sample equations and static direct-form implementation agree within 3.65 × 10⁻¹⁴ maximum absolute error in the checked double-precision run. This checks 120 fixed-filter cases only. There is no hardware fit, real-time benchmark or completed Rack build in that result.

Run `python racktravox_sketch.py` with NumPy and SciPy installed to repeat the checks and generate the WAV in the current directory. The script regenerates the same named WAV on each run. Its rotation, capture, excitation and delay choices are visible in the audition function.

**Build order.** Stop after stage 3 for the first musical evaluation. Then prioritize ROUTE, TIME and playable memory over increasing band count. The decisive test is whether a performer can turn a drum pattern into a second, independently playable part while keeping the original kick exactly where it belongs.

---

## Sources and scope

- **M** · [Moog Spectravox User’s Manual, Rev B](https://cdn.inmusicbrands.com/Moog/Spectravox/Spectravox_Manual_RevB.pdf). Printed pp. 12–21 for operating examples, 22–28 for panel behavior, 29–33 for jacks, 46–47 for signal flow, 48 for specifications. [Moog product page](https://www.moogmusic.com/synthesizers/spectravox/). [Alternate manual text](https://images.equipboard.com/uploads/item/manual/115832/moog-spectravox-manual.pdf#page=27) for the discrepancy in §2.
- **R1** · [Moog support, Utilizing the Spectral Shift](https://moogmusic-help.freshdesk.com/en/support/solutions/articles/69000877951-moog-spectravox-utilizing-the-spectral-shift). Useful for the eleven VCAs and comparison with the manual's resonance language.
- **R2** · [AMAZONA, Moog Spectravox test](https://www.amazona.de/test-moog-spectravox-analoger-spektralprozessor/) for reported shift endpoints. [Sound On Sound, Moog Spectravox](https://www.soundonsound.com/reviews/moog-spectravox) for a listening perspective on the non-flat summed response.
- **R3** · [d0pe1/d0pelabs](https://github.com/d0pe1/d0pelabs), especially the [manifest](https://github.com/d0pe1/d0pelabs/blob/main/plugin.json), [build](https://github.com/d0pe1/d0pelabs/blob/main/Makefile), [FDAM manual](https://github.com/d0pe1/d0pelabs/blob/main/fdam/docs/MANUAL.md), [MINOTAUR adapter](https://github.com/d0pe1/d0pelabs/blob/main/minotaur/src/Minotaur.cpp) and [RackBridge manual](https://github.com/d0pe1/d0pelabs/blob/main/rackbridge/docs/MANUAL.md). The new module and its identifiers are proposals.
- **D1** · [Andrew Simper, Linear Trapezoidal Integrated State Variable Filter](https://www.cytomic.com/files/dsp/SvfLinearTrapOptimised.pdf). Digital filter modeling reference only.
- **V1, V2** · VCV Rack [voltage standards](https://vcvrack.com/manual/VoltageStandards) and [polyphony](https://vcvrack.com/manual/Polyphony). The band-vector conventions and reference voltage scale are specific to this proposed design.
