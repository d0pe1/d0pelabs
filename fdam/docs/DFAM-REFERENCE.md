# Moog DFAM — Architecture & Signal Routing Reference

**Version:** 1.0, 18 December 2026  
**Scope:** Published functional topology, user-facing controls, patch-jack location, electrical ranges, normalled routes, sequencer behavior, and hardware limitations.  
**Evidence grading:** **M** = explicit Moog manual/specification; **B** = supported by Moog's published functional block diagram; **I** = engineering interpretation of published evidence; **U** = not established by accessible public documentation. The functional block diagram is **not** a component-level service schematic.

## Primary technical sources

1. Moog, *DFAM User's Manual*, especially pp. 6–7, 13–29, 32, 40: https://cdn.inmusicbrands.com/Moog/DFAM/DFAM_Manual.pdf
2. Moog, product specification: https://www.moogmusic.com/synthesizers/dfam/
3. Independent technical review, Sound on Sound: https://www.soundonsound.com/reviews/moog-dfam
4. Independent walkthrough, Peff: https://peff.com/journal/2017/05/28/moog-dfam-drummer-from-another-mother/

## Architecture in one sentence [M/B]

One analog percussion voice with two continuously running analog oscillators, white noise or an external audio source, three-channel mixer, switchable resonant 4-pole low-pass/high-pass ladder filter, output VCA, three independently decaying envelopes, an integrated clock, and two eight-step analog CV lanes controlling oscillator pitch and shared envelope velocity.

## Functional audio path [B]

```text
VCO1 core -> square/triangle select -> VCO1 direct output
                                  \-> VCO1 LEVEL ------------\
WHITE NOISE --[normal]--\                                   \
                        [noise/EXT audio selection]           +--> MIX -> VCF(LP/HP, resonance) -> VCA -> VOLUME --> VCA OUT (3.5mm)
EXT AUDIO ---------------/ -> NOISE/EXT LEVEL (VCA) ---------/                                    \-> rear 1/4in mono-line/headphones
VCO2 core -> square/triangle select -> VCO2 direct output     /
                                  \-> VCO2 LEVEL ------------/
```

**Important:** VCO 1's audio-level knob is not in the oscillator-to-FM or hard-sync control path. VCO1 may be inaudible in the mix yet drive VCO2. The white-noise generator also has a separately controlled VCF-modulation branch. Supplying EXT AUDIO replaces noise in the mixer channel; patching VCF MOD substitutes for white noise in the filter-modulation branch. The master VOLUME knob governs the final audio output, including the 3.5 mm VCA jack. [M/B]

## Modulation, trigger and clock graph [B/M]

```text
SEQUENCER CLOCK --normal--> TRIGGER IN -------> TRIGGER OUT (~1ms 5V)
                                |
                                +----> VCO EG trigger, VCF EG trigger, VCA EG trigger
SEQUENCER VELOCITY --normal--> VELOCITY IN ---> common envelope peak / velocity influence
                                   |
                                   +----> [three separate EGs]
VCO EG --bipolar VCO1 EG AMT--> VCO1 pitch-summing point
       --bipolar VCO2 EG AMT--> VCO2 pitch-summing point
VCF EG --bipolar VCF EG AMT--> VCF cutoff-summing point
VCA EG --summing with VCA CV--> VCA level

PITCH sequencer (±5V) --> PITCH OUT ALWAYS
   |-> switch VCO1&2 / OFF / VCO2 -> VCO pitch-summing inputs

VCO1 core -> HARD SYNC [ON/OFF] -> VCO2 oscillator phase reset
VCO1 core -> FM VCA -> VCO2 frequency mod input (linear FM)
                     ^
              1→2 FM AMT control + 1→2 FM AMT CV

NOISE generator ---normal---> VCF MOD [input overrides noise]
                                     -> NOISE/VCF MOD attenuator -> VCF cutoff modulation

INTERNAL CLOCK rate = TEMPO knob + TEMPO CV (1V/oct)
ADV/CLOCK external edge -> advance step; overrides local TEMPO clock.
RUN/STOP button or external RUN/STOP gate -> sequencer running state.
```

The published diagram does not reveal complete analog transfer curves, circuit component selection, clock edge conditioning, or the internal oscillator phase implementation. [U]

## Physical front panel [M]

### Upper-left oscillator controls
- **VCO DECAY:** VCO pitch envelope decay time (common envelope for VCO1 and VCO2).
- **SEQ PITCH MOD (three-position):** `VCO 1&2` / `OFF` / `VCO 2`. The PITCH patch output stays active with OFF.
- **VCO 1 EG AMOUNT (bipolar):** magnitude and sign of VCO envelope applied to VCO1 frequency; center = no modulation.
- **VCO 1 FREQUENCY:** oscillator base frequency across nominal ten-octave span.
- **VCO 1 WAVE:** triangle or square selection.
- **1→2 FM AMOUNT:** modulation gain for VCO1-to-VCO2 linear FM; this control is independently voltage-modulatable.
- **HARD SYNC:** VCO2 reset from VCO1 when ON.
- **VCO 2 EG AMOUNT (bipolar):** same shared VCO envelope, separately signed and scaled for VCO2.
- **VCO 2 FREQUENCY:** oscillator base frequency over ten octaves.
- **VCO 2 WAVE:** triangle or square selection.

### Vertical mixer strip
- **VCO 1 LEVEL:** VCO1 contribution to common mixer.
- **NOISE / EXT LEVEL:** mixer-level for internally generated noise OR patched external audio; also controlled by the separate NOISE LEVEL CV jack.
- **VCO 2 LEVEL:** VCO2 contribution to mixer.

### Filter and amplifier
- **VCF mode:** HP/LP 4-pole ladder mode.
- **CUTOFF:** nominal 20 Hz–20 kHz manual range.
- **RESONANCE:** filter output feedback; at high resonance in LP mode it can self-oscillate.
- **VCF DECAY:** VCF envelope decay; published 10 ms–10 s.
- **VCF EG AMOUNT:** bipolar attenuation of dedicated filter EG; center = none, negative sweeps downward, positive upward.
- **NOISE / VCF MOD:** filter-modulation amount for internally normalled white noise OR patched VCF MOD source. It is not a switch between noise and the VCF envelope; the EG and this modulation path both affect cutoff.
- **VCA EG FAST/SLOW:** attack time of the amplifier envelope; FAST = 1 ms, SLOW = 100 ms. VCO/VCF EG attacks are 1 ms.
- **VCA DECAY:** decay time of output amplifier envelope.
- **VOLUME:** final listening/output attenuation.

### Sequencer/performance
- **TEMPO:** internal voltage-controlled clock, 0.7–700 Hz manual range; accepts additional 1V/oct CV.
- **RUN/STOP button:** toggle transport; stopped at current step; resumes from current location.
- **ADVANCE button:** while stopped, move to next step without triggering envelopes.
- **TRIGGER button:** while stopped, fire envelopes for current step without advancing.
- **PITCH 1–8:** bipolar analog CV positions, approximately -5 to +5V each, roughly 10 octaves, not chromatically quantized by default.
- **VELOCITY 1–8:** unipolar analog CV positions 0 to +5V, normalled to all three envelope peak-amplitude control inputs; can also change observed decay behavior.
- **8 step LEDs** indicate sequence position. RUN/STOP has a separate status LED.

## Exact patchbay coordinate map [M]

Left to right, top to bottom. **IN** and **OUT** must be distinguished despite repeating TRIGGER and VELOCITY labels.

| Row | Left column | Middle column | Right column |
|---:|---|---|---|
| 1 | TRIGGER **IN** | VCA CV **IN** | VCA **OUT** |
| 2 | VELOCITY **IN** | VCA DECAY **IN** | VCA EG **OUT** |
| 3 | EXT AUDIO **IN** | VCF DECAY **IN** | VCF EG **OUT** |
| 4 | NOISE LEVEL **IN** | VCO DECAY **IN** | VCO EG **OUT** |
| 5 | VCF MOD **IN** | VCO 1 CV **IN** | VCO 1 **OUT** |
| 6 | 1→2 FM AMT **IN** | VCO 2 CV **IN** | VCO 2 **OUT** |
| 7 | TEMPO **IN** | RUN/STOP **IN** | ADV/CLOCK **IN** |
| 8 | TRIGGER **OUT** | VELOCITY **OUT** | PITCH **OUT** |

15 inputs, 9 outputs, all 3.5-mm jacks (TS unbalanced/mono for CV and audio). Moog indicates output jacks with reversed lettering.

## All 15 inputs: exact published electrical interface [M]

| Jack | Allowed/nominal signal | Function | Relationship to default route |
|---|---|---|---|
| TRIGGER (r1c1) | 0 to +5 V pulse/gate, +10 V tolerant | Fire all 3 EGs at current step velocity, without step advance | Normalled from sequencer clock; insertion replaces internal trigger source |
| VCA CV (r1c2) | 0 to +8 V CV | Changes gain of final VCA | Added to VCA envelope; clipping/saturation possible |
| VELOCITY (r2c1) | 0 to +5 V CV | Sets amplitude/velocity of all 3 EGs | Normalled from step VELOCITY; insertion overrides sequencer velocity |
| VCA DECAY (r2c2) | -5 to +5 V CV | Modulate VCA envelope decay time | Added to front-panel VCA DECAY knob |
| EXT AUDIO (r3c1) | 10 V peak-to-peak nominal audio | Replace white noise as third mixer audio input | Normal-break on noise audio branch; NOISE/EXT LEVEL still applies |
| VCF DECAY (r3c2) | -5 to +5 V CV | Modulate VCF envelope decay time | Added to front-panel VCF DECAY knob |
| NOISE LEVEL (r4c1) | 0 to +8 V CV | Modulate mixer noise/ext-audio VCA gain | Added to NOISE/EXT LEVEL knob; may clip internal VCA |
| VCO DECAY (r4c2) | -5 to +5 V CV | Modulate VCO envelope decay | Added to VCO DECAY knob |
| VCF MOD (r5c1) | -5 to +5 V CV | Inject direct filter cutoff modulation source | Replaces white-noise modulation; NOISE/VCF MOD amount still scales it |
| VCO 1 CV (r5c2) | -5 to +5 V, 1 V/oct | VCO1 exponential pitch CV | Added to oscillator FREQUENCY + VCO EG modulation + enabled step PITCH |
| 1→2 FM AMT (r6c1) | 0 to +8 V CV | Modulates VCO1-to-VCO2 **linear FM index/depth** | Added to 1→2 FM AMOUNT knob; not the VCO2 1V/oct input |
| VCO 2 CV (r6c2) | -5 to +5 V, 1 V/oct | VCO2 exponential pitch CV | Added to oscillator FREQUENCY + VCO EG modulation + enabled step PITCH |
| TEMPO (r7c1) | -5 to +5 V, 1 V/oct | Modulates internal clock VCO rate, even into audio rates | Added to TEMPO knob |
| RUN/STOP (r7c2) | 0 to +5 V gate, +10 V tolerant | High: run, low: stop | Gate determines sequencer transport; does NOT phase-lock its internal clock |
| ADV/CLOCK (r7c3) | 0 to +5 V clock, +10 V tolerant | Rising edge advances sequencer | External clock timing replaces internal tempo; slow edges may be ignored |

**CV-precision note:** The values above are Moog's documented input working ranges, not independently established destructive absolute maxima. The three gate/pulse inputs explicitly tolerate +10 V; do not extend that tolerance claim to the other CV inputs. Do not passively join two outputs together: use a mixer.

## All 9 outputs: exact published electrical interface [M]

| Jack | Published output | Signal |
|---|---|---|
| VCA (r1c3) | -5 to +5 V audio (typical Eurorack level) | Post-VCA output, affected by VOLUME |
| VCA EG (r2c3) | 0 to +8 V CV | Amplifier envelope, whose attack is FAST/SLOW and which responds to velocity and VCA DECAY |
| VCF EG (r3c3) | 0 to +8 V CV | Filter envelope, set by velocity and VCF DECAY |
| VCO EG (r4c3) | 0 to +8 V CV | Oscillator pitch envelope, set by velocity and VCO DECAY |
| VCO 1 (r5c3) | -5 to +5 V audio, 10 Vpp | Direct VCO1 waveform, upstream of its mixer LEVEL knob |
| VCO 2 (r6c3) | -5 to +5 V audio, 10 Vpp | Direct VCO2 waveform, upstream of its mixer LEVEL knob |
| TRIGGER (r8c1) | 0 to +5 V pulse, approximately 1 ms | Clock-derived trigger for each sequencer note, also internally delivered to EGs |
| VELOCITY (r8c2) | 0 to +5 V CV | Value of currently selected step's VELOCITY knob |
| PITCH (r8c3) | -5 to +5 V CV | Value of currently selected step's PITCH knob, even when SEQ PITCH MOD = OFF |

## Subsystem behavior / important edge cases [M/B]

1. **Oscillator CV has two distinct pathways.** Regular oscillator pitch control follows 1V/oct exponential scaling; VCO1-to-VCO2 FM is specified as **linear FM**, with a dedicated gain VCA. Do not model its depth input as if it were the same as VCO2's musical pitch input.
2. **Single common VCO envelope, separate signed depths.** VCO1 EG AMOUNT and VCO2 EG AMOUNT reference the same VCO EG. The decay of those two pitch envelopes cannot be independently adjusted on the unmodified DFAM.
3. **Filter modulation has two additive branches.** VCF EG AMOUNT can be positive or negative. Noise/VCF MOD supplies an additional signal with positive amount (from noise by default, from external VCF MOD jack when patched). There is no separate jack named `VCF CUTOFF`.
4. **Noise audio and noise modulation are different routes.** Changing NOISE/EXT LEVEL changes the mix contribution; not the dedicated noise modulation depth. Likewise plugging EXT AUDIO replaces the noise *mixer* channel rather than globally eliminating the hardware noise source. Patching VCF MOD replaces the noise *filter modulation* source independently.
5. **All three envelopes share trigger and velocity.** Trigger does not require step advance. Velocity is 0–5 V, controls their amplitude, and affects observed decay behavior. Three separate envelopes can have independent decay times; VCA attack alone is switchable between 1 ms and 100 ms.
6. **Hard sync is VCO1 master → VCO2 slave.** VCO2 resets in phase with VCO1; a low slave frequency relative to master can yield minimal output, particularly in square mode. Hard sync and linear FM can be enabled simultaneously.
7. **Mixer headroom is a timbral control.** High mixer levels can drive downstream stages into nonlinear/clipped sound, while lower levels provide greater headroom. There is no public numerical input/output transfer curve for that saturation.
8. **Filter resonance is a feedback path.** The ladder is 4-pole (24 dB/oct). LP self-oscillation is obtainable at high feedback; the resonant filter can act as a sine oscillator, separate from the two main VCOs.
9. **No 8-voice polyphony.** The sequencer advances CV and retriggers a common continuously operating voice. A long VCA envelope can blend the audio of subsequent steps, but this is not independent per-step voice allocation.
10. **Transport vs trigger vs advance:** `TRIGGER IN` fires current note with no advance; `ADV/CLOCK` advances on rising edges; `RUN/STOP` is an externally gated transport rather than a reliable clock-sync substitute. `ADVANCE` button moves while stopped without triggering; `TRIGGER` button retriggers while stopped without moving.
11. **Pitch path can be deliberately disconnected.** With SEQ PITCH MOD OFF, the PITCH output remains usable as an independent eight-step modulation source, but neither oscillator pitch receives the lane by default.
12. **No onboard MIDI, USB audio, independent clock reset input, per-step gate-length programming, per-step independent voices, or exposed filter audio output.** A separate MIDI-to-CV or clock converter is needed for MIDI integration.

## Default-connection truth table [M/B]

| Source / control | Default destination | Connecting a cable to input | With no cable |
|---|---|---|---|
| Sequencer clock trigger | Common EG trigger bus / TRIGGER OUT | TRIGGER IN replaces the clock-driven EG trigger path | EGs fire with sequence clock |
| Sequencer velocity row | Common EG velocity bus | VELOCITY IN replaces step velocity for the envelope engine | Step velocity controls all three EGs |
| White noise | Mixer third channel | EXT AUDIO IN replaces mixer noise source | Noise travels via NOISE/EXT LEVEL |
| White noise | Filter mod input | VCF MOD replaces mod source | Noise travels via NOISE/VCF MOD amount |
| Sequencer pitch | Oscillator pitch summing stage if assigned | Not a normalled input jack; switch selects destination | VCO1&2 / OFF / VCO2 as selected |
| VCO1 | VCO2 linear FM via FM VCA | FM AMT CV adds depth control | FM knob alone determines depth |
| VCO1 | VCO2 hard-sync path | Not user-remapped | HARD SYNC switch controls path |
| VCO1/VCO2/noise | Mixer → filter → VCA | External audio can replace noise mixer channel | Fixed voice audio topology |
| VCF EG | Filter cutoff via bipolar AMOUNT | VCF MOD does **not** replace VCF EG | Both possible filter mod branches remain |
| VCA EG | VCA level | VCA CV adds modulation; does not replace VCA EG | VCA EG shapes amplitude |

## Practical signal-flow equations for a software emulation [I]

The following are **topologically appropriate DSP abstractions**, *not recovered Moog transfer functions*. Coefficients and nonlinearities require measurement for true matching.

```text
pitchCV_1(t) = knobFreq1 + externalVco1CV(t)
            + routePitch1 * stepPitch(t) + amountVcoEG1 * envelopeVco(t)
pitchCV_2(t) = knobFreq2 + externalVco2CV(t)
            + routePitch2 * stepPitch(t) + amountVcoEG2 * envelopeVco(t)

f1(t) = Fref * 2 ^ pitchCV_1(t)
f2_exponential(t) = Fref * 2 ^ pitchCV_2(t)
f2_instant(t) = f2_exponential(t) + K_linFM * VCA_FM(vco1Core(t), fmKnob + fmAmountCV(t))

vco2Oscillator.resetPhase() on VCO1 hard-sync event if syncEnabled
mixer(t) = g1 * vco1Wave(t) + gN(t) * (externalAudio? extAudio(t): whiteNoise(t))
                              + g2 * vco2Wave(t)
filterCutoffCV(t) = cutoffKnob + amountVcfEG * vcfEG(t)
                   + amountNoiseVcfMod * (patchedVcfMod? extVcfMod(t): whiteNoise(t))
filterOut(t) = nonlinearLadder4Pole(mixer(t), cutoffCV(t), resonance)
vcaControl(t) = vcaEG(t) + vcaCV(t)
masterOut(t) = volume * outputVCA(filterOut(t), vcaControl(t))
```

**Notably unknown:** actual knob-to-volt conversion, VCO frequency reference, oscillator core waveform vs selected-wave treatment in FM, precise FM core linearity and wrap behavior, filter high-pass circuit realization and response under feedback, thermal drift, envelope curves and retrigger handling, saturating element locations/transfer functions, white-noise spectrum, output filtering/headroom, and analog comparator/clock timing. Filling in these blanks with mathematically plausible defaults is a recreation, not a component-exact reverse engineering.

## Implementation verification checklist [I]

- VCO1 audible level = zero, but VCO2 FM depth > zero: VCO2 must still change timbre.
- VCO1 silent, HARD SYNC on: VCO2 must still phase-lock to VCO1.
- VCO EG AMOUNT centered on both VCOs: VCO DECAY changes nothing audible through the pitch path.
- VCF EG AMOUNT centered: VCF DECAY does not modulate cutoff via envelope.
- SEQ PITCH MOD OFF: oscillator pitches not step-modulated; PITCH OUT still changes ±5V.
- VELOCITY IN patched 0V: all common EG amplitudes suppress regardless of sequencer VELOCITY settings.
- EXT AUDIO patched: replaces noise **audio** mix route; NOISE/VCF MOD may still provide internally normalled noise to filter.
- VCF MOD patched with external ±5V: noise filter modulation replaced; NOISE/VCF MOD still controls external modulation depth.
- VCA CV patched with EG active: controls sum; not a hard EG replacement. Saturation can occur.
- VCO CV 1V change: nominal frequency doubles/halves with other mod sources neutral.
- TEMPO CV 1V change: nominal internal clock frequency doubles/halves.
- RUN/STOP driven by gate: gated run period; not synced to gate transitions as a step clock.
- ADV/CLOCK driven by +5V rising-edge pulses: one step/edge, TEMPO ignored.
- TRIGGER IN pulse: all envelopes retrigger without changing step.
- Sequencer's default TRIGGER OUT: approx +5V, approx 1 ms per clock event.
- Filter resonance at high LP: can self-oscillate with audio mixer muted, still gated by VCA.
- VCA EG FAST vs SLOW: approximate 1ms vs 100ms attack transition.
- Oscillator outputs ±5V 10Vpp; mixed VCA jack ±5V max published typical output.

## Hardware and physical interface [M]

- Desktop semi-modular unit; Eurorack installation as 60 HP.
- Rear-panel 1/4-inch AUDIO OUT supports unbalanced TS to mixer/speaker or stereo headphones. Moog explicitly advises against balanced TRS cables for **line-output** operation due to phase cancellation/weak output. The analog rear output is not a balanced stereo line pair.
- Rear DC input: included 12 V DC adapter; no hardware power switch.
- Eurorack maximum draw: +12V **230 mA**, no -12V draw. Ten-pin Eurorack power header: 12V, ground, -12V pin physically present but not connected; observe polarity.
- Five patch cables included; use 3.5 mm patch TS cables. Standard Eurorack-level audio is louder than ordinary consumer line/headphone signals; EXT AUDIO nominal 10Vpp.

## Gaps requiring bench measurements or actual schematics [U]

1. Component-level VCO, FM VCA, waveform shaping, sync, noise source, ladder filter and EG circuits.
2. Whether the selected VCO1 waveform affects the internal FM input **exactly** as its public audio output does, or FM taps another oscillator-core node. The block diagram exposes multiple branches but not transistor-level access points.
3. True min/max decay ranges for VCO EG and VCA EG across control voltages; only the VCF EG's 10 ms–10 s is clearly specified in the cited manual.
4. Exact waveform transfer functions, oscillator tracking nonlinearity and temperature drift, oscillator phase-reset threshold, and FM VCA response.
5. Filter HP implementation and shape under high resonance; amplitude- and frequency-dependent nonlinearities.
6. EG curve shapes, voltage-to-time conversion, current-step velocity sample/hold behavior and envelope handling when a second trigger arrives before the first ends.
7. CV input impedances, jack insertion detect logic, time/level calibration details, anti-alias/output circuitry, and sequencer clock jitter.
8. Detailed rear-line-output gain conversion; published VCA patch output range should not automatically be applied to 1/4-inch line/headphone out.

The Moog diagram plus manual gives an excellent **functional replica specification**, but claiming a component-faithful analog circuit clone requires actual service schematics and/or a measured reference DFAM.
