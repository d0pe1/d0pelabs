# SUBMARINICON

A dub chord instrument built on the architecture of a subharmonic synthesizer: two parent
oscillators, each with two children at exact integer divisions, four clock dividers that feed two
four-step lanes, and six **slots** (A0 A1 A2 B0 B1 B2) that decide what each division sounds like,
which notes speak together, and which of those hits go to the echo.

Out of the box it plays a dub techno chord: a 55 Hz A holds the bass, a minor 7 stab on the same
root answers every dotted eighth, and every stab goes into a ping-pong echo that keeps its pitch
after you change the chord.

60 HP. Part of [d0pe.labs](../README.md). The design brief is [docs/DESIGN.md](docs/DESIGN.md);
everything the brief leaves open is decided in [docs/LEDGER.md](docs/LEDGER.md).

## Start here

1. Add SUBMARINICON. It plays on its own (internal clock, 122 BPM): A1 is the bass, B1 the minor 7
   stab on R2 (every third sixteenth), every stab thrown into the echo (AUTO).
2. Patch MAIN L (and R for stereo) to your mixer. Patch a clock into CLOCK (sixteenths, or set its
   pulses per quarter in the menu) and RESET to follow your DAW.
3. Click **B1**: the editor shows only what this slot's engine and output use. Try CHORD (MIN,
   MIN7, MIN9, MIN11, SUS2, SUS4, ...): the display spells out the notes.
4. Turn on R3 for lane B and set ANSWER to MIN11 on R3: hits that include R3 play the 11th.
5. Set AUTO to OFF, tap **THROW** just before a stab, pull DRY down, change the chord: the old chord
   keeps ringing in the echo.

Rack's **Presets** menu has the starting points: Dub Techno Chord, Minor 9 Wash, Modal Chords, PM
Keys and Reference Dividers (the original instrument: six divided waves through the ladder).

## How it is organised

**Groups A and B.** PARENT sets the group's top note (C4..C8). The two DIV knobs pick whole-number
divisions 16 (counter-clockwise) .. 1 (clockwise); each readout shows the division and the note it
makes, with cents where it falls between equal-tempered notes (660 Hz / 5 is C3 +16). These are
the roots the slots build on. The WAVE switch shapes the divided wave (square for all three,
middle: parent pulse with the first child's saw moving its width, or saw for all); it only
matters for slots whose engine is DIVIDE, and it dims when none is. The
three LEVELS are the reference mixer; the slot names above them select the slot in the editor.
SEQ A/B to: which of parent, first and second divisor the lane's steps move (all eight
combinations work).

**Rhythm.** Four dividers of the master tick (16..1), each with two buttons: into lane A, into
lane B. A rhythm can run unrouted (it still shows on DIVS and can strike a slot). Each lane has
its LOGIC (ANY, ONE, ALL, PARITY), LEN (1-16 steps) and up to sixteen steps, four knobs at a
time: the page switch above them (1-4, 5-8, 9-12, 13-16) picks which. A step knob is bipolar,
times the RANGE of 1, 2 or 5 octaves. Collisions advance a lane once.

**Steps.** Right-click a step knob for the rest of the step; the line under the knob shows what
is set.

| Step setting | What it does |
| --- | --- |
| Gate | off: a rest. The lane still moves and clocks SEQ, nothing is struck |
| Probability | drawn once per visit from the lane's own stream (the same patch plays the same way) |
| Tie | no new attack after a sounding step: the pitch moves, the chord rings on. A tie after a rest is an ordinary attack |
| Hits | 1-4 strikes spread over the time until the lane's next step (predicted from the rhythms and the clock); a new step or Stop cancels the rest |
| Glide | the parent glides into this step's pitch over GLIDE (the transport row's knob) |
| Chord | the chord this step's strikes play, before SHAPE and answers |
| Inversion | added to the chord's inversion on this step (-3..+3) |
| Velocity | the strike's level and filter gesture |
| Lock 1-4 | while this step is the lane's current one (until the next accepted step, a rest too): a divisor of the lane's group, cutoff (+-octaves, classic and stab), decay (x 2^v), position, width, or Send (1: the step's stabs go to the echo, 0: never) |

Every step edit is one undo step.

**Slot editor.** Click a slot name (in the groups or above the editor). The editor shows only
the controls that slot's engine and output use, and they rearrange as you change them: a slot
set to OFF shows only ENGINE; DETUNE and WIDTH appear with more than one VOICE; GLIDE with LEAD;
the wavetable, PM and Modal controls with their engine. Every slot and engine keeps its own
parameters, so MIDI-Map and automation never change meaning.

| Control | What it does |
| --- | --- |
| ENGINE | DIVIDE (the divided wave itself), SINE, TRI, SAW, PULSE, TABLE (wavetable), PM, MODAL, EXT (the EXT input), OFF |
| OUTPUT | CLASSIC (the mixer, ladder filter and VCA, played by the classic contours), BASS (mono, centred, never in the echo), STAB (stereo, stab filter, echo send) |
| PLAYED BY | what strikes a Bass or Stab slot: lane A, lane B, a rhythm R1-R4, the trigger bus; a STRK A/B cable replaces it |
| DECAY | how long a Bass or Stab hit rings (and a Modal note's ring time) |
| CHORD | NOTE, 5TH (root, fifth, octave), MIN, MIN7, MIN9, MIN11, SUS2, SUS4, MAJ7, DOM7, the design study's rootless voicings (for a bass that plays the root), MIN7 in just intonation, LEARNED |
| CHORD INV | the chord's inversion: +1 moves its bottom note up an octave, -1 its top note down |
| ANSWER, ANSWER ON, ANSWER INV | another chord for hits that include that rhythm, with its own inversion |
| CHANGE, GLIDE | HIT plays each new chord whole; LEAD moves the sounding notes to the nearest notes of the next chord (shared notes stay and keep their phase), with an optional glide |
| LIFT, TRANSPOSE | lift: the lowest note goes above the top; semitones |
| VOICES, DETUNE, WIDTH | unison voices per note (1, 3, 5, 7), their detune in cents and stereo spread; the centre voice stays exact |
| STRUM, STRUM DIR | the chord's notes start up to 32 ms apart, upward, downward or from the outside in |
| TABLE, POSITION, SCAN, SPREAD | the wavetable (click: the same browser as FDAM's, with your wavetable folders), the frame, how far a hit sweeps it, how far apart the chord's notes read it |
| RATIO, INDEX, INDEX DEC, FEEDBACK | PM: the modulator's ratio (1/8..16), the modulation index, how fast it falls after a hit, feedback |
| MATERIAL, STRIKE, DAMPING | Modal: from string to bar, where it is struck, how much faster the upper modes die |
| LEARN | the polyphonic LEARN V cable becomes this slot's LEARNED chord (press, or trigger LEARN) |

Chord, answer, lift, invert and transpose take effect **on the next hit**, so a ringing chord and
its echoes keep their notes; the menu can make them immediate. The display shows the slot's root
as a note (and the division it comes from) and the notes of its chord.

**Voice + dub.** The upper half dims when no slot plays the classic path, the lower half when no
slot plays stabs. The classic path: CUTOFF, RES, DRIVE (the mixer saturates as you open more
levels), VOLUME, the two contours (F ATK, F DEC, F DEPTH; A ATK, A DEC) and EG mode ON / OFF / HELD.
Each contour refuses new triggers during its own attack, so a slow filter swell survives fast
amp articulations. The stab bus: STAB CUT (resting cutoff), STAB RES, GESTURE (how many octaves a
hit opens it). The echo: TIME (sixteenths of the quarter, or 50 ms steps when unsynced), FEEDBK,
CROSS (0 same side, 1 ping-pong), LOW CUT / HI CUT in the loop, DRY (the stab after its send
tap), RETURN. THROW: tap arms the next stab, tap again cancels, hold sends every stab. CUT mutes
the dry stab with 3 ms edges (bass and echo continue). AUTO sends every stab on that rhythm.
CLEAR empties the echo.

## Jacks

The right-hand field is the reference instrument's 4 x 8 patch matrix (MIDI is not included; use
a MIDI-CV module). VCO 2 follows VCO 1's cable until patched (a 0 V cable replaces it). A PWM
cable replaces the first-sub modulation in the middle wave position, even at 0 V. Raw outputs
A0..B2 are each slot's sound before its level.

Along the bottom:

| Inputs | |
| --- | --- |
| EXT A, EXT B | audio for slots set to External (channels summed) |
| SHAPE A, SHAPE B | 0-10 V picks the chord a strike plays (8 bins, Single .. Dominant 9); a patched 0 V picks Single |
| STRK A, STRK B | triggers that articulate the group's Bass / Stab slots instead of their STRIKE source |
| LEARN V, LEARN | the polyphonic pitch cable LEARN samples, and its trigger |
| THROW, CUT | like the buttons |
| RET L, RET R | an external echo instead of the internal one (R follows L) |

| Outputs | |
| --- | --- |
| MAIN L, MAIN R | the mix; with R unpatched, L carries the mono blend |
| BASS, STAB L/R, ECHO L/R | the stems (stab after DRY, echo after RETURN) |
| SEND L/R | the stab's send, before the echo |
| MEET | 10 V, 1 ms when all MEET members fire together |
| DIVS | four channels, the raw R1..R4 pulses |
| PITCH A/B, GATE A/B | polyphonic 1 V/oct and gates of the chord in A1 and B1 (menu: any slot of the group) |

Clock, trigger and SEQ clocks are 1 ms pulses at 10 V (5 V in the menu).

## Clock

Unpatched, the internal tempo runs at TEMPO with four ticks per quarter (sixteenths). MIDI
timing clock, when it arrives, outranks the CLOCK jack (every sixth clock is a tick; Start
selects step 1 and plays, Continue plays, Stop stops). Patch CLOCK and every rising edge is one
tick; WAIT lights when no edge has come for 2.5 intervals. The
menu sets the input's pulses per quarter (for the echo's time) and can divide a fast clock down
to four ticks per quarter, for example 24 PPQN from rackbridge CLOCKS.

RESET selects step 1 on both lanes and rhythm phase 0. The first clock edge at or after it is the
downbeat, so a reset and a clock on the same sample (as from CLOCKS) start the bar on that
sample; a reset that arrives within 1 ms after an edge makes that edge the downbeat. Hold RESET
and the steps stay while the rhythms keep articulating. PLAY (button or gate) starts and stops;
stopping freezes the position, playing again continues from it; the echo keeps ringing.

## MIDI

Pick the device and channel with the MIDI button in the patch field (where the original's MIDI
jack sits) or in the menu.

| Message | Effect |
| --- | --- |
| Note, running | transposes both parents (C4 = no transpose); it stays after release |
| Note, stopped | plays: transposes and articulates (the classic contours and Trigger-struck slots), held while the key is |
| Pitch bend | +-2 semitones |
| CC 4 / 36, CC 12 / 44 | 14-bit pitch offset of A, B: +-2.5 octaves, centre neutral |
| CC 23 / 55, 24 / 56, 28 / 60, 29 / 61 | filter attack, decay, amp attack, decay, until the knob moves |
| CC 91 | note priority: low (0-42), high (43-85), last (86-127) |
| CC 103-106 | the A1, A2, B1, B2 divisor: 16 - value / 8, until the knob moves |
| CC 113 | the lanes' logic: ANY (0-63) or ONE (64-127), until a LOGIC switch moves |
| Clock, Start, Continue, Stop | as above |

## Menu

Only settings that have no knob: the CLOCK input's pulses per quarter and whether a faster clock
is divided to sixteenths; which rhythm accents, which rhythms count for MEET, rhythm offsets, and
whether the rhythms follow the divisors (each rhythm's division then equals its slot's divisor,
so pitch ratios become rhythm ratios); whether chord edits sound immediately; LEARN from the
lowest note; which slot the PITCH / GATE outputs follow; whether the echo returns audio,
re-played chords (each stab comes back as a new, quieter hit of the same chord, up to four
times) or both; the echo's clock sync; output levels; MIDI in.

## Numbers

- Internal clock: every tick on round(k x period) for a minute at 44.1, 48 and 96 kHz.
- The study's 320 ticks, 570 chord pitches and 30 stabs / 16 bass hits / 13 sends per pass reproduce exactly.
- Divider tuning: 110 Hz from a 660 Hz parent within 0.1 cent over 10 s.
- CPU (Linux, GCC -O2 build of the test): the dub scene (bass plus 20 wavetable copies and the
  echo) about 3 % of one core at 48 kHz, the DIVIDE scene about 2 %.

Every behaviour the design left open is decided in [docs/LEDGER.md](docs/LEDGER.md).

## Credits

The architecture follows the documented functions of the Moog Subharmonicon; SUBMARINICON is
not affiliated with or endorsed by Moog, and contains no Moog code or samples. GPL-3.0-or-later.
