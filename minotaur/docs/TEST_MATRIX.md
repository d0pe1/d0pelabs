# Test matrix

Status of the spec's release gates ([IMPLEMENTATION_SPEC.md §15](IMPLEMENTATION_SPEC.md)).
Evidence is the named check in `tests/test_seq.cpp` (run: see the README). Hardware facts
behind each check: [LABYRINTH_REFERENCE.md](LABYRINTH_REFERENCE.md).

| ID | State | Evidence / note |
| --- | --- | --- |
| SEQ-001 | green (M1) | Init: two 8-step banks, aligned heads; 10k ticks of an empty sequence trigger and change nothing |
| SEQ-002 | green (M1) | BIT FLIP off→on stores a CV in [−5, +5]; same seed same value, other seed other value |
| SEQ-003 | green (M1) | on→off keeps the CV [EXT DEFAULT], off→on draws a new one, OFF bit never triggers |
| SEQ-004 | green (M1) | A rest outputs its stored CV without a trigger |
| SEQ-005 | green (M1) | Write offset 2: CORRUPT and BIT FLIP touch only the write step |
| SEQ-006 | green (M1) | BIT SHIFT rotates gate+CV tuples inside LENGTH; BIT SHIFT+RESET restores. Locks: M5 |
| SEQ-007 | green (M1) | RESET keeps the write offset; first clock plays bit 1; ADVANCE then clock plays the new bit |
| SEQ-008 | green (M1) | CHAIN: shared 16 addresses, heads set in phase, independent clocks and CV RANGE, BIT SHIFT 1/2 semantics, unchain keeps data |
| SEQ-009 | green (M1) | MINOTAUR_16 banks independent; reference view hides, never deletes, steps 9–16 |
| SEQ-010 | green (M1) | MINOTAUR_CHAIN_32 traversal |
| MUT-001 | green (M1) | CORRUPT 0: 10⁶ ticks, sequence unchanged, trace repeats |
| MUT-002 | green (M1) | Noon: 0 bit flips; CV renewal 0.2494 over 400k eligible steps (5σ = 0.0034) |
| MUT-003 | green (M1) | Max: bit flips 0.4996, CV renewal 0.5002 over 100k eligible steps |
| MUT-004 | green (M1) | SEQ1's mutations identical whether an analog stream draws or SEQ2 corrupts. Real analog streams arrive in M2/M4 |
| MUT-005 | green (M1) | Snapshot (state + RNG) replays the same future; BUFFER recall is exact |
| WS-001 | green (M5) | Step probability: 0 % never, 100 % always, 50 % ≈ half; Classic ignores it; repeatable from the seed; skips come from their own stream (CORRUPT writes the same) |
| WS-002 | green (M5) | Ratchets: ×3 gives three triggers per step and three envelope hits; Classic ignores them; pending repeats are cancelled by the next clock. Live in Rack over RackMCP: steps ×1/×4/0 %/×1 gave exactly 1.5 triggers per clock |
| WS-003 | green (M5) | Glide: the CV slides over the set share of the step, without glide it jumps |
| WS-004 | green (M5) | setStep clamps; REVERSE swaps whole steps inside LENGTH (live: extras move with their steps); INVERT; DRIFT bounded; MUTATE ONCE 0 = no change; FREEZE stops CORRUPT, not BIT FLIP |
| WS-006 | green (M5) | Conditions 1:2, 2:2, 3:4, First, Not first play exactly on their loops; RESET restarts the count; Classic ignores them. Live over RackMCP: 1:2 on a one-step sequence = 13 triggers for 26 clocks |
| WS-007 | green (M5) | Locks: same parameter replaces, 8 per step, remove one / all, REVERSE carries them; saved and reloaded. Live: VOLUME locked to 0 gave exactly 0 V while the step kept triggering, the knob untouched; removing it brought the sound back on the next step |
| WS-008 | green (M5) | Snapshot recall on the next bar waits for SEQ1 at step 1; next step lands on the next edge; stopped = at once; a pending recall is saved with the patch |
| WS-005 | green (M5) | 8 snapshot slots save / recall (live: recall restored the pre-mutation steps), empty slot does nothing; undo content restores steps, FREEZE and slots without moving heads or RNG. Ctrl+Z in the Rack UI itself: not yet exercised live |
| DSP-007a | green (M4) | VA: sine identical to the classic sine; a 3.5 kHz saw's audible alias (9th harmonic folded to 16.3 kHz) is −33.9 dB at 1x (naive saw −19.1 dB) and −89 dB at the default 2x (an earlier "11.5 dB" figure was measured at a knob-clamped 1.76 kHz and is withdrawn); pulse 50 % no DC, 10 % mean −4 V; full thru-zero FM stays ≤ 5 V (edge corrections only on real crossings). Live in Rack: saw harmonics at −20·log10(n) dB, fundamental 10/π V; pulse odd-only, even harmonics below −130 dB |
| DSP-007b | green (M4) | FM: modulator at 0 = the sine; index 0.6 vs 0.2 → 34× the 3rd harmonic; operator decay drops the modulation 385× within 250 ms; every algorithm at full index, feedback and thru-zero FM stays finite within ±5 V; a held operator plays without waiting for a step (found live, fixed). Live in Rack: 1:1 at index 1.28 rad gives the expected harmonic series |
| DSP-007c | green (M4) | Modal: silent until struck; a strike decays (−40 dB within 300 ms at decay 30 %); a string rings at its pitch, a bar puts its second mode at 2.78× not 2×; repeated strikes on a 10 s decay plus EXCITE IN stay within ±5 V (the sum is soft-saturated); a continuous exciter sings at about its own level (exciter gain fixed: it had been 70× hot at 110 Hz); FM reported not applicable. Live in Rack: steps strike it, pitch 110.7 Hz at 99.6 % confidence |
| DSP-007d | green (M4) | Wavetable: built-in frame 1 is a sine, the Saw frame has harmonics at 1/n; at 3.5 kHz the mip level leaves no folded 7th harmonic (−134 dB); a single-cycle WAV loads as a one-frame table and plays (square: odd harmonics at 1/n, even < −88 dB); a missing file is an error and the module plays the built-in table, keeping the path |
| MIDI-001 | green (M5) | Live in Rack, a virtual port (tools/midi_clock.cpp) into MINOTAUR's MIDI input: before Start the clock output ran at the internal TEMPO and no steps played; after Start, SEQ1 played at 8 steps/s (24 ppqn, 6 per step) with the RUN button off, and the button followed Stop. Found and fixed on the way: RUN was re-applied every sample and undid MIDI Start |
| ENG-001 | green (2.1) | Engines as parameters: settings → parameters → settings exact for every field of both slots, parameter defaults = a fresh MenuSettings, macros at 0 hand the voice the stored settings unchanged, each macro moves only its own engine's named settings (clamped), engine and macros lockable over their full ranges (`tests/test_presets.cpp`, 13 checks); FM engine with MACRO A +40 % sounds different and stays finite. All 8 presets plus a modal/wavetable and a VA/FM variant render **bit-identical** to 2.0 (render_preset, 6 s each). In Rack (vcv-lab `minotaur-agent-smoke.ts`, sandbox, 2026-12-21): a transaction sets engine and macro, the right-click menu sets the engine parameter, a 2.0-format patch loads its sources and character into the parameters |
| PRE-001 | green (M5) | Every factory preset loads without warnings and plays 8 s: finite, peak ≤ 6 V, rms ≥ 0.1 V, steps played (`tests/test_presets.cpp`, rendered through the module's own mapping and loader) |
| QTZ-001 | green (M1) | Range before quantizer; stored CV never overwritten |
| QTZ-002 | green (M1) | 16 names in manual order; every output is the nearest note of its scale; exact ties go down; NaN → 0 V. Six interval maps are [EXT DEFAULT] (ledger §2.6) |
| QTZ-003 | green (M1) | Note On transposes the quantized output only while a scale is on |
| CLK-001 | green (M1) | 3:4 clocks: 60/80 steps, each head on its own phase |
| CLK-002 | green (M1) | Held clock = one step; BIT FLIP held: LEVEL_AT_WRITE flips every step (ledger C1), EDGE flips once |
| CLK-003 | green (M1) | MIDI Start/Stop/Continue; RESET + clock on one sample plays bit 1; RUN/STOP keeps position |
| CLK-004 | green (M1) | Random tempo every 37 ms: steps = whole periods elapsed, no double steps |
| DSP-001 | green (M2) | `tests/test_voice.cpp`: PARALLEL, VCW>VCF, VCF>VCW feeds; a patched VCW IN / VCF IN overrides what ORDER feeds |
| DSP-002 | green (M2) | EG2 opens both VCAs; a patched VCA CV breaks only its path; a patched FOLD breaks the EG1 normal; U MIX ring normal and unity channel 2 |
| DSP-003 | green (M2) | Both sources OFF: zero oscillator samples computed, external audio still reaches the output |
| DSP-004 | green (M2) | EXTERNAL slot at noon = the jack at unity (error 2e-7) |
| DSP-005 | green (M2) | FM into an EXTERNAL slot 1 is flagged not applicable, audio unchanged |
| DSP-006 | green (M2) | Thru-zero FM at 4x carrier deviation ends on the same phase as no FM over whole MOD periods; bounded |
| DSP-007, 008, 010, 011 | open | M4 (modal, wavetable, graph feedback, alias metrics) |
| DSP-009 | green (M2) | Clean/Analog/Worn x LP/BP/HP: sweeps at full resonance with ±10 V noise bursts stay finite and within ±6 V; Analog self-oscillates from silence |
| DSP-012 | green (M3+) | ORDER changes at random samples, VCO at 63 / 110 / 182 Hz, plus ~6900 changes 50–300 samples apart: largest step ≤ 1.12× the steady signal's own. One VCW/VCF pair per ORDER, outputs crossfaded over 15 ms. The earlier input-routing fade looped VCW→VCF→VCW mid-fade (63 Hz failed) and jumped 2.6 V when a change interrupted a fade. |
| RT-001 | open | process() allocates nothing by construction (fixed arrays, no locks; UI commands through a lock-free queue); no instrumented proof yet |
| RT-002 | partial (M2) | Instrument at 48 kHz, 2x oversampling, sequencer running: 2.4 % (Clean) / 2.9 % (Analog) of one core; block-size and rate sweep in M3 |
| SER-001 | green (M3) | `tests/test_state.cpp`: save → load → save identical; settings, BUFFER and RNG states survive; the reloaded state plays the same 20k steps. In Rack (rackhost, sandbox): state saved, reloaded, continued exactly |
| SER-003 | green (M3) | Unknown keys written back, sparse old patches load, damaged values clamped or ignored, unknown RNG algorithm warns and reseeds, foreign data refused |
| SER-002 | green (M5) | Golden sequencer trace pinned (`7364d790cc18d39c`, seed `0x4d494e4f`): the same on Windows/MinGW and Linux/gcc 13 (2026-12-20). Audio fingerprints stay per-platform (libm rounding) |
| AGT-001 | green (M6) | vcv-lab `tests/integration/src/minotaur-agent-smoke.ts`, sandbox Rack Pro 2.6.6 + d0pelabs 2.0.0 (2026-12-20), 17/17: inspect_model finds MINOTAUR with its RackMCP adapter (vcv-lab `packages/adapters/src/d0pelabs.ts`: every param, jack and switch position with its meaning; ids checked against captured ground truth); recipe `minotaur_link_clocked` builds LINK → MINOTAUR → audio in one transaction; inspect_module reports adapter semantics (param 41 = run, 16 = cutoff); validate_patch 0 errors; a cutoff change commits and undo_last_mcp_transaction restores it; Edit steps > SEQ1 (top row) > Step 1 > Gate through invoke_context_menu flips the step (read back from the menu checkmark) |
| AGT-002 | green (M6), in two halves | **MINOTAUR vs LINK** (rackbridge `tools/rackhost-e2e.sh` with `tools/rb-e2e-minotaur.vcv` and `LINKPEER_ARGS="--ref-ch 3"`, 145 BPM, 60 s, Rack Pro VST3 in rackhost, linkpeer as the Link session, 2026-12-20): SEQ1 trigger vs LINK CLOCK in the same stream = **+1 frame on 580 of 580 steps** at 256- and 64-frame blocks (Rack's cable delay, 20.8 µs at 48 kHz, zero jitter); trigger rate 9.6670/s vs 9.6667 expected (+38 ppm, the host's clock). **LINK vs Live's grid**: measured in the rig 2026-12-18 with rackbridge `tools/gridcheck.py` (take "Rack REC 0004", Live 12.4.17, 145 BPM): median +0.59 ms, range +0.30 to +1.00 ms, spacing ±0.2 ms. So MINOTAUR lands on Live's grid where LINK does, plus 20.8 µs. A direct MINOTAUR take in Live (recipe `minotaur_to_live`, then gridcheck) is still to be recorded when Live is next up |

Also checked (no spec ID): LENGTH cycle 8→1→8; BUFFER contents and clear; MIDI clock wins
while active and times out after 5 s; patched CLOCK 1 overrides MIDI for both SEQs;
EG TRIG MIX; one flip when BIT FLIP and CORRUPT coincide (ledger C2); 2 M CORRUPTing
ticks in 0.03 s.
