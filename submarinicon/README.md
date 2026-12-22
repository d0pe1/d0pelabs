# SUBMARINICON

A dub chord instrument built on the architecture of a subharmonic synthesizer: two parent
oscillators, each with two children at exact integer divisions, four clock dividers that feed two
four-step lanes, and six **slots** (A0 A1 A2 B0 B1 B2) that decide what each division sounds like,
which notes speak together, and which of those hits go to the echo.

The first patch is the one it was built for: a 55 Hz A holds the centre, a rootless minor ninth
answers on one rhythm, a suspended ninth on another, and THROW sends a single stab into a
ping-pong echo that keeps its pitch after you change the chord.

60 HP. Part of [d0pe.labs](../README.md). The design brief is [docs/DESIGN.md](docs/DESIGN.md);
everything the brief leaves open is decided in [docs/LEDGER.md](docs/LEDGER.md).

## Start here

1. Add SUBMARINICON. It plays on its own (internal clock, 145 BPM): A1 is the bass on R1, B1 the
   minor 9 stab on R2 /3 and R3 /5, R3 hits are thrown to the echo (AUTO R3).
2. Patch MAIN L (and R for stereo) to your mixer.
3. Click **B1** and change ANSWER to *Sus 9*: every R3 hit now plays the suspended voicing. One
   voice moves two semitones; G3, B3 and E4 stay.
4. Set lane B's logic to **ONE**: when R2 and R3 land together, neither plays; the echo fills the
   hole. ANY brings the hit back, ALL keeps only the meetings.
5. Set AUTO to OFF, tap **THROW** just before a stab, pull DRY to zero, change the chord. The old
   chord keeps ringing in the echo.

The menu's **Scenes** put the study's passes and a **DIVIDE** dry reference (six dividers into the
ladder, no chords, no echo) on the panel; each is one undo step.

## How it is organised

**Groups A and B.** FREQ sets the parent (C4..C8, about 262-4186 Hz). The two DIV knobs pick
integer denominators 16 (counter-clockwise) .. 1 (clockwise); the readout shows the divisor and
the frequency. The WAVE switch is the reference's: square for all three, middle (parent pulse,
children saw, the first child's saw modulating the parent's pulse width), or saw for all. The
three LEVELS are the reference mixer; the slot names above them select the slot in the editor.
SEQ A/B to: which of parent, first and second divisor the lane's steps move (all eight
combinations work).

**Rhythm.** Four dividers of the master tick (16..1), each with two buttons: into lane A, into
lane B. A rhythm can run unrouted (it still shows on DIVS and can strike a slot). Each lane has
four step knobs (bipolar, times the RANGE of 1, 2 or 5 octaves), its LOGIC (ANY, ONE, ALL,
PARITY) and LEN. Collisions advance a lane once.

**Slot editor.** Each of the six slots keeps its own parameters; the editor shows the selected
one.

| Control | What it does |
| --- | --- |
| ENGINE | Divide (the reference divided wave at the anchor), Sine, Triangle, Saw, Pulse, Wavetable, External (EXT A/B), Off |
| DEST | Classic (mixer, ladder, shared VCA), Bass (mono, centred, own contour, never sent), Stab (stereo, own contour, filter pair, send) |
| CHORD | Single, Minor 9, Minor 11, Major 9, Sus 9, Minor 6/9, Dominant 9, Fifth, Just minor 9 (6/5, 9/5, 9/4, 3) |
| ANSWER / ANS ON | the chord a strike plays when that rhythm is in its tick |
| STRIKE | what articulates a Bass or Stab slot: lane A, lane B, R1-R4, the trigger bus, silent. A STRK A/B cable replaces it for the group |
| LIFT | the lowest tone up by octaves until it is above the top (C3 in a minor 9 on A2 lands on C5) |
| INVERT | the bottom tone up exactly one octave (C3 to C4, between B3 and E4); negative takes the top down |
| COPIES, DETUNE, WIDTH | unison 1/3/5/7 per tone, outer deviation in cents, stereo spread; the centre copy stays exact |
| POSITION, SCAN, SPREAD | wavetable frame, how far the strike contour scans it, how far apart the chord's ranks read |
| TRANSP | semitones after the division |
| DECAY | the Bass / Stab contour (60 dB) |

Chord, answer, lift, invert and transpose take effect **on the next strike** (the sounding chord
and its echoes keep their notes); *Live edit* in the menu makes them immediate. Copies, detune,
width and spread act at once.

**Voice + dub.** The classic path: CUTOFF, RES, DRIVE (the mixer saturates as you open more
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

Unpatched, the internal tempo runs at TEMPO with four ticks per quarter (sixteenths). Patch
CLOCK and every rising edge is one tick; WAIT lights when no edge has come for 2.5 intervals. The
menu sets the input's pulses per quarter (for the echo's time) and can divide a fast clock down
to four ticks per quarter, for example 24 PPQN from rackbridge CLOCKS.

RESET selects step 1 on both lanes and rhythm phase 0. The first clock edge at or after it is the
downbeat, so a reset and a clock on the same sample (as from CLOCKS) start the bar on that
sample; a reset that arrives within 1 ms after an edge makes that edge the downbeat. Hold RESET
and the steps stay while the rhythms keep articulating. PLAY (button or gate) starts and stops;
stopping freezes the position, playing again continues from it; the echo keeps ringing.

## Menu

Scenes; PAIR (each rhythm follows its child's divisor: A1 R1, A2 R2, B1 R3, B2 R4, so pitch
ratios become event-count ratios); MEET members; accent rhythm (default R4); rhythm phases;
clock settings; live edit; oscillator capacity (48 / 96 / 192 copies, the bass and each note's
centre copy first); which slot PITCH / GATE follow; echo sync; jack levels.

## Numbers

- Internal clock: every tick on round(k x period) for a minute at 44.1, 48 and 96 kHz.
- The study's 320 ticks, 570 chord pitches and 30 stabs / 16 bass hits / 13 sends per pass reproduce exactly.
- Divider tuning: 110 Hz from a 660 Hz parent within 0.1 cent over 10 s.
- CPU (Windows, MinGW -O2 build of the test): the dub scene (bass plus 20 wavetable copies and
  the echo) about 5 % of one core at 48 kHz, the DIVIDE scene about 3 %.

## Not in this version

MIDI; per-step gates, probability, ratchets and locks; voice leading (Lead mode) and Learn; PM
and Modal engines; poly EXT returns; event re-strikes. See [docs/LEDGER.md](docs/LEDGER.md).

## Credits

The architecture follows the documented functions of the Moog Subharmonicon; SUBMARINICON is
not affiliated with or endorsed by Moog, and contains no Moog code or samples. GPL-3.0-or-later.
