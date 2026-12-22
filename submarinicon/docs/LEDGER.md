# SUBMARINICON ledger

Where the design (DESIGN.md) leaves a hardware behaviour open (U) or proposes a starting value
(D), this records what the module does and why. Nothing here was measured on a Subharmonicon;
every row is a policy a bench measurement may replace.

| Topic | DESIGN.md | SUBMARINICON does | Status |
| --- | --- | --- | --- |
| RESET and a coincident clock | §9.3 step 2 (1 ms guard) | the first edge at or after RESET is tick 0 (the guard's purpose, no double advance, without losing the downbeat); an edge up to 1 ms *before* RESET is taken as the downbeat at once (it has already articulated once: a late reset can retrigger) | design choice |
| Divisor knob boundaries | §5.1 step 3 | 0.003 of travel hysteresis on either side of a boundary; host-set integers bypass it | as specified |
| Rhythm divisor CV | §9.1 | knob + 0.1 x volts, latched each sample (the tick reads the current one) | as specified |
| ONE with three or more sources | §2, U | ONE is exactly one; PARITY (odd count) is a separate logic | as specified |
| Stop / continue | §2, §9.3 | Stop freezes the fractional tick position; PLAY continues from it; the internal clock's next tick keeps its phase | design choice |
| External clock loss | §9.1 | WAIT after 2.5 estimated intervals (at least 100 ms); the last interval estimate is kept for the echo | as specified |
| Clock convert | §9.1 | every (PPQN / 4)th edge from RESET is a tick; no multiplication of sparse clocks | as specified |
| MIDI | §2.1 | not in this module (MIDI-CV into VCO / CLOCK / PLAY instead) | open |
| Parent range | §5.1 step 6 | 1-10 000 Hz clamp; knob C4..C8 | as specified |
| Quantize order | §5.1 step 2, U | panel quantized with 2 cents of hysteresis past a boundary, the step quantized as an interval from 0 (no hysteresis), the jack added after | as specified |
| JI grids | §5.2, U | the brief's 8-JI and 12-JI tables | provisional |
| SUB CV | §3, U | knob + 0.1 x (SUB volts + assigned step), same rule for both children | as specified |
| Middle-wave PWM depth | §7.1, U | duty 0.5 + 0.39 x first-sub saw internally, 0.5 + 0.098 x volts from the jack, 1-99 % | provisional |
| Moving-duty edges | §7.1 | two polyBLEP corrections per cycle at the current duty; no sub-sample search for extra crossings | simplified |
| Divide engine on a chord | §7 | Divide plays the reference wave at the anchor only; chords need Sine..Wavetable | design choice |
| Contours | §8.1 | linear attack from the current level, 60 dB decay from where it starts; a trigger during attack is consumed; independent arbiters | as specified |
| Contour knob ranges | §1.2 | attack 1 ms-10 s, decay 5 ms-10 s, logarithmic | as specified |
| HELD and the trigger bus | §1.2, U | HELD ignores the button and jack; TRIGGER OUT stays silent in HELD | provisional |
| Mixer | §8.1 | tanh(0.42 x drive x sum), drive 0.25-4, no compensation for open levels | as specified |
| Ladder | §8.1 | FDAM's ladder at 2x, k = 4.25 res^2, saturation 0.14, input trim 0.56; a seeded 1e-5 excitation above res 0.9 | as specified |
| Stab filter | §8, §12.3 | the study's two-pole TPT pair at the host rate, cutoff x 2^(GESTURE x hit envelope), resonance k 1.36-0.30 | study's |
| Strike contour | §8.2 | Strike mode: every accepted strike restarts from the current level, 2 ms attack | as specified |
| Accent | §12.2 | accent rhythm (R4) in the stab's tick: level 1 and filter gesture 1, otherwise 0.8 and 0.71 (the study's values) | study's |
| Chord edits | §6.2 | apply at the next strike; *Live edit* applies them at once; copies, detune, width, spread always at once | as specified |
| Shape address | §6.2 | min(7, floor(clamp(V, 0, 10) x 0.8)), bins 0-7 = Single..Dominant 9 (Just minor 9 only from the knob) | design choice |
| Answer priority | §6.2 | SHAPE cable, then the answer rhythm in the tick's mask, then the slot's chord; no step locks yet | simplified |
| Unison gains | §7.3 | weight (1 - 0.24 abs x) per copy, normalised by the root of the summed squares; coherent (centred) when one copy or zero detune | as specified |
| Capacity | §11.2 | 48 / 96 / 192 copies; centre copies first, extra pairs B1, A1, B2, A2, B0, A0 | as specified |
| Partials near Nyquist | §5.1 step 6 | fade between 0.40 and 0.45 of the host rate, mute above, phase keeps running | as specified |
| Wavetable bank | §7.2 | the study's six procedural frames, 2048 samples, 8 mip levels, level from f / host rate | study's |
| User wavetables | §7.2 | not yet (FDAM's WAV import is the plan) | open |
| Echo time | §8.3 | synced: TIME sixteenths of the clock's quarter; free: TIME x 50 ms; clamped 5 ms-3 s; tape-style head slew | simplified |
| Echo writes | §8.3 | the study's alternating weights (L 1.48, R 0.45), feedback through high-pass then low-pass, CROSS from same side to ping-pong, soft clip | study's |
| THROW | §8.3 | tap arms the next stab strike, a second tap cancels, held over 250 ms sends every stab; Stop clears the arm | as specified |
| Send gate | §8.3 | sampled at the strike, held until the next stab strike, 1.1 ms slew | study's |
| CLEAR | §8.3 | logical: history reads as silence, filters reset, the wet fades back in over 5 ms | as specified |
| Rate change | §11.2 | pitch phases and the tick position kept; the echo memory is re-reserved and flushed | as specified |
| Patch load | §11.2 | settings restored; no sounding note, queued throw or echo audio | as specified |
| PITCH / GATE poly | §10.1 | one channel per chord tone (no unison); the gate drops for one sample on a new strike | design choice |
| Step memory beyond 4, gates, probability, ratchets, locks | §9.4 | not yet | open |
| Lead (voice leading), Learn, PM, Modal, re-strikes, poly EXT returns | §6.3, §7.4, §8.3 | not yet | open |
