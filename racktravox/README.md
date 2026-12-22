# RACKTRAVOX

A ten-band vocoder and filter bank for VCV Rack 2, in the d0pe.labs plugin.

![RACKTRAVOX panel](docs/img/panel.png)

One signal, **PROGRAM**, decides *how things move*: ten fixed filters and envelope followers
turn it into ten control voltages. A second signal, the **carrier**, decides *what you hear*:
it plays through ten movable filters, and each band's level follows its envelope. Feed a drum
loop into PROGRAM and a chord into A, and the drums play the chord.

Four controls act on that idea, and each sounds different:

| Control | What it changes | What stays |
| --- | --- | --- |
| **SHIFT** | moves all ten synthesis filters up or down | which envelope opens which band |
| **ROUTE** | which envelope opens which band (rotate, mirror, morph between two routes) | the filter frequencies |
| **TIME** | *when* each band's envelope arrives: 0–4 sixteenths late, per band | the carrier: a late band plays the chord that sounds *then* |
| **MEMORY** | replaces the live envelopes with up to 16 captured shapes | everything else |

RACKTRAVOX starts from the published functional description of a hardware spectral vocoder
(the Moog Spectravox). It is not affiliated with or endorsed by Moog Music; no Moog code,
circuits or artwork are used, and nothing here was measured on hardware. The design study and
its open questions are in [docs/DESIGN.md](docs/DESIGN.md); how each hardware function maps
to the module, and which choices replace unknowns, is in [docs/LEDGER.md](docs/LEDGER.md).

## First sound in one minute

1. Patch **L/MONO** (and **R** for stereo) to your audio output. With nothing else patched
   you hear the default, *Reference 10*: the internal saw through all ten bands (FILTER BANK).
2. Patch a drum loop into **PROGRAM** and click **FILTER BANK** so it reads **VOCODER**. The
   saw now follows the drums.
3. Patch a chord (a poly-summed oscillator, a pad) into **A**. The drums play the chord.
4. Turn **SHIFT**. Then set **ROUTE B** to ROT +3 and turn **A→B**. Then raise a few strips'
   **DLY** knobs and patch a clock into **CLOCK**.

Right-click the panel for three starting points: *Reference 10*, *Studio 10* (vocoder, saw +
10% noise) and *Late Metal* (bands 3–10 answer 1–3 sixteenths late, panned, noise on top).
They set knobs only; captured shapes stay.

The preset menu (right-click → *Preset*) holds ten factory presets: Reference 10, Studio 10,
Late Metal, Kick Plays the Chord (LOW→ALL), Mirror Choir, Rotating Formants, Hiss Consonants,
Afterimage (capture first), Resonant Drift and Stereo Spread Delays. Like the starting points,
they never touch your captured shapes.

## Panel

### Program, carrier, mode

| Control | Range | Notes |
| --- | --- | --- |
| GAIN | −24…+36 dB | before the analysis; PROG out carries the result |
| HOLD | latch | freezes the ten envelopes; the detectors keep listening, and P.ENV keeps moving |
| TRIG→EG | off / on | the whole-program detector fires the EG on each onset |
| FREQ, WAVE, PW | 0.1–2000 Hz; SAW / PULSE / OFF; 1–50% | the internal oscillator; V/OCT and PWM jacks |
| MIX→NOISE | 0–100% | crossfade from the oscillator (or A) to white noise |
| MODE | FILTER BANK / VOCODER | FILTER BANK: bands at their LEVEL, envelopes only on the ENV jacks |
| 9&10 | BUZZ / HISS | HISS: bands 9–10 play pure noise, switched on and off by their envelopes, band 10 high-pass |

### Motion and output

| Control | Range | Notes |
| --- | --- | --- |
| SHIFT, CV | ±2 oct; CV depth ±0.4 oct/V | moves the synthesis bank only; analysis never moves |
| RES | 0–100% | Q 2.5 → 18; rings and decays, never self-oscillates |
| LFO, DEPTH | 0.05–500 Hz; 0–2 oct | triangle on SHIFT; the LFO jack outputs it |
| SPREAD, CV | 0.25–2× around 1200 Hz | below 1 squeezes the bands together, above 1 spreads them |
| TRIG, DECAY, VCA | button; 1 ms–8 s; ON / EG | EG mode articulates the output with a decay; the VCA jack multiplies (0–8 V) |
| VOLUME | 0–100% | |

### Route, time, memory

- **ROUTE A, ROUTE B, A→B (CV).** Two routes and a crossfade between them. DIRECT is the classic
  vocoder (band n opens band n); MIRROR turns the spectrum upside down; ROT +k sends band n's
  envelope to band n+k (the top wraps to the bottom); LOW→ALL lets band 1 (the kick) open every
  band. Changing a route does not retune anything.
- **TIME (CV), SYNC/FREE, PPQN.** Each strip's **DLY** knob delays *that band's envelope*, never
  the audio: 0–4 sixteenths of the clock in SYNC (1, 4 or 24 PPQN; 120 BPM until a clock
  arrives, the last tempo is held when it stops), or 0–500 ms in FREE. TIME scales every
  unlocked strip's delay from 0 to 100%; **LOCK** keeps a strip at its own delay (lock the kick
  bands and sweep TIME). RESET clears the delay history and restarts the LFO.
- **MEM (CV), SLOT (CV), CAPTURE, STEP/SCAN.** CAPTURE writes the ten *live* envelopes into the
  slot shown (even while HOLD is on). MEM crossfades from live to the stored shape: at 100% the
  drums can be unplugged and the shapes keep playing. SLOT 0–10 V picks slots 1–16 (STEP) or
  blends neighbours (SCAN). The squares show which slots are filled. Shapes are saved with the
  patch. Right-click: capture mask (which bands CAPTURE writes), clear one slot or all.

### Strips (one per band)

From the top: band number and current synthesis frequency; **source** (A, B, NOISE or a mix);
**DLY**; **PAN**; **LOCK**; the meter (teal: the envelope; amber: the band's final gain, white
while a HISS gate is open; dot: sound after the band); **LEVEL**; the **CV** input, which
replaces that band's envelope (a patched 0 V closes the band; the LEVEL knob still scales it);
the **ENV** output (0–8 V, or 0–10 V from the right-click menu).

### Jacks

In: PROGRAM, A, B, V/OCT, PWM, LFO (rate, 1 V/oct), SHIFT, TRIG, HOLD (high at 2.5 V, low under
2 V), VCA (0–8 V), CLOCK, RESET, CAPT, SLOT, MEM, ROUTE, TIME, SPREAD. Out: VCO, NOISE, LFO,
EG, PROG (after GAIN), P.ENV (the whole-program envelope), P.TRIG (10 V, 1 ms per onset),
L/MONO, R. With R unpatched, L carries both sides mixed.

The **▪ poly jacks carry one channel per band** (ten channels), not ten voices:
CTRL▪ in replaces the band gains (a shorter cable replaces only the bands it has; a single
channel replaces band 1 only), EXCITE▪ in replaces each band's source, ENV▪ / GAIN▪ / STEM▪ out
carry the envelopes, final gains and each band's audio.

## Patches worth trying

Three of them, recorded running in Rack (download the patch under each; they need VCV's free
Fundamental modules):

**Borrowed Hands:** FDAM's kick and hats move MINOTAUR's oscillators; ENV 1 → CV 7 adds the
2.3 kHz accent on every kick. ([patch](docs/patches/borrowed-hands.vcv))

![Borrowed Hands: MINOTAUR and FDAM into RACKTRAVOX, the scope shows the vocoded output](docs/img/borrowed-hands.gif)

**Late Metal:** LINK clocks the delays; bands 1–2 stay on the beat, 3–10 answer 1–3
sixteenths later, panned (watch the band meters light up after each hit).
([patch](docs/patches/late-metal.vcv))

![Late Metal: the delayed bands light up after each hit](docs/img/late-metal.gif)

**Afterimage:** no drums at all. Three stored shapes (a kick, a metal hit, an open hat) are
stepped by SEQ 3 into SLOT and played on a saw; each step fires the EG.
([patch](docs/patches/afterimage.vcv))

![Afterimage: SEQ 3 steps through three stored shapes](docs/img/afterimage.gif)

All five as recipes:

| Patch | Cables and settings | What you get |
| --- | --- | --- |
| **Borrowed Hands** | FDAM → PROGRAM, MINOTAUR's MIXER → A, VOCODER. Then ENV 1 → CV 7. | The kick opens the chord's bass and adds a narrow 2.3 kHz accent. |
| **Two Jobs** | A voice → PROGRAM, MINOTAUR → A, FILTER BANK; ENV 4 → (attenuator) → FDAM's VCF CV. | Filter the synth by hand while the voice moves something else. |
| **Consonants** | A voice → PROGRAM, PULSE at 25%, VOCODER, HISS; ENV 9 → CV 9, then ENV 10 → CV 10. | Switched noise against proportional noise on the same excitation. |
| **Afterimage** | CAPTURE a kick, a metal hit and an open hat into slots 1–3. Unplug PROGRAM, MEM 100%, VCA EG, step SLOT with 0 / 0.67 / 1.33 V and trigger the EG. | Three drum timbres played as a sequence on a new chord. |
| **Late Metal** | rackbridge LINK (1 PPQN) → CLOCK, FDAM → PROGRAM, MINOTAUR → A, right-click *Late Metal*. | A centred bass pulse with a stereo reply. Change the chord just before a delayed hit. |

## Under the hood

- **Analysis**: 230 Hz low-pass, eight band-passes (320 … 3200 Hz, Q 2.5) and a 5400 Hz
  high-pass; full-wave followers, 2 ms attack, 45 ms release, sensitivity 4. The frequency
  table is the instrument's, not an equal spacing.
- **Synthesis**: ten trapezoidal state-variable filters (Cytomic/Simper), retuned per sample
  when SHIFT, its CV or the LFO move; band-pass peaks rise with resonance; bands pushed past
  0.45 × sample rate fade out instead of piling up.
- **Control delays** sit after the route and before the band VCAs, with linear-interpolated
  reads and a 10 ms crossfade when a delay changes.
- CPU: about 4–5% of one core at 48 kHz with everything moving (route morph, scanning memory,
  ten delays, LFO); less when SHIFT is still.
- Tests run without Rack: `make RACK_DIR=<Rack-SDK> test` (105 checks: filters against the
  design sketch, the reference diagnostic patch, HISS self-patch, HOLD, delays, memory reload,
  stereo law). `tools/render_demo.cpp` renders a 40 s listening test.

## License

GPL-3.0-or-later, like the rest of the plugin.
