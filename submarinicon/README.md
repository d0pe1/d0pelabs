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
| Velocity | the strike's level and filter gesture |
| Lock 1-4 | while this step is the lane's current one (until the next accepted step, a rest too): a divisor of the lane's group, cutoff (+-octaves, classic and stab), decay (x 2^v), position, width, or Send (1: the step's stabs go to the echo, 0: never) |

Every step edit is one undo step.

**Slot editor.** Each of the six slots keeps its own parameters; the editor shows the selected
one.

| Control | What it does |
| --- | --- |
| ENGINE | Divide (the reference divided wave at the anchor), Sine, Triangle, Saw, Pulse, Wavetable, External (EXT A/B), Off, PM, Modal |
| DEST | Classic (mixer, ladder, shared VCA), Bass (mono, centred, own contour, never sent), Stab (stereo, own contour, filter pair, send) |
| CHORD | Single, Minor 9, Minor 11, Major 9, Sus 9, Minor 6/9, Dominant 9, Fifth, Just minor 9 (6/5, 9/5, 9/4, 3), Learned |
| ANSWER / ANS ON | the chord a strike plays when that rhythm is in its tick |
| STRIKE | what articulates a Bass or Stab slot: lane A, lane B, R1-R4, the trigger bus, silent. A STRK A/B cable replaces it for the group |
| LIFT | the lowest tone up by octaves until it is above the top (C3 in a minor 9 on A2 lands on C5) |
| INVERT | the bottom tone up exactly one octave (C3 to C4, between B3 and E4); negative takes the top down |
| COPIES, DETUNE, WIDTH | unison 1/3/5/7 per tone, outer deviation in cents, stereo spread; the centre copy stays exact |
| POSITION, SCAN, SPREAD | wavetable frame, how far the strike contour scans it, how far apart the chord's ranks read (PM and Modal: see Engines) |
| TRANSP | semitones after the division |
| DECAY | the Bass / Stab contour (60 dB) |

Chord, answer, lift, invert and transpose take effect **on the next strike** (the sounding chord
and its echoes keep their notes); *Live edit* in the menu makes them immediate. Copies, detune,
width and spread act at once.

**MORE** (top right of the editor) shows the slot's second page:

- **CHANGE**: HIT plays each new chord whole. LEAD moves the sounding voices to the nearest notes
  of the new chord (each may shift an octave; shared notes stay, keep their phase and do not
  click), with GLIDE (0-250 ms) between them; new notes ramp in over 2 ms, dropped ones fade over
  5 ms.
- **STRUM** and STRUM DIR: the chord's notes start 0-32 ms apart, upward, downward or from the
  outside in; all unison copies of a note start together.
- **LEARN**: press (or trigger the LEARN jack) and the polyphonic LEARN V cable becomes this
  slot's chord: intervals from the slot's anchor (or from the lowest note, in the menu), sorted,
  notes within a cent merged, the first eight kept. Set CHORD (or ANSWER) to *Learned* to play it.
  An empty cable leaves the chord as it was. The learned chord is saved with the patch.
- The slot's wavetable: built-in, or a WAV you load from the menu (Serum tables and single
  cycles, as in FDAM). A table that is missing when a patch loads falls back to the built-in one
  and says so here. Swaps crossfade over 5 ms.

**Engines** beyond the VA and wavetable ones: **PM** (two operators per note: POSITION is the
modulator ratio 1/8..16, SCAN the index up to 8 radians, falling with the strike to 7 %, SPREAD
the modulator feedback) and **Modal** (eight resonators per note struck by a short noise burst:
POSITION is the material from string to bar, SCAN the strike point, SPREAD how much faster the
upper modes die; DECAY is the ring time). A PM copy costs two oscillators of the capacity, a modal
copy four. Modal sounds on the Bass and Stab buses. **External** takes EXT A/B: a mono cable
sounds once; a polyphonic one feeds one channel per chord note (missing channels are silent), for
example from the PITCH / GATE outputs through a polyphonic oscillator and back.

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

Scenes; PAIR (each rhythm follows its child's divisor: A1 R1, A2 R2, B1 R3, B2 R4, so pitch
ratios become event-count ratios); MEET members; accent rhythm (default R4); rhythm phases;
clock settings; live edit; oscillator capacity (48 / 96 / 192 copies, the bass and each note's
centre copy first); which slot PITCH / GATE follow; LEARN from the lowest note; the selected
slot's wavetable; MIDI; the echo return (Audio, Re-strikes, Both) and whether re-strikes climb
an inversion each time; echo sync; jack levels.

**Re-strikes** are an echo made of events instead of audio: every stab that would be sent comes
back after the echo time as a new strike of the same chord (or one inversion higher each time),
FEEDBK quieter each generation, at most four. Stop ends them; the audio echo, in Both, keeps
ringing.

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
