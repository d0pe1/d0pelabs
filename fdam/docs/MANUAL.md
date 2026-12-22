# FDAM manual

**FDAM (Fenomenal Drums Assortment Mother)** is a drum synthesizer for VCV Rack.
It is one complete drum voice (two oscillators, noise, a filter and envelopes)
with its own 16-step sequencer. It makes kicks, toms, zaps, metallic hits,
hats and anything in between. It plays a rhythm on its own, and every step can
have its own pitch, loudness, chance, repeats and even its own sound settings.

You don't need to know synthesis to use it. Start with a preset, turn knobs,
watch the scopes, listen.

![FDAM panel](img/panel.png)

Out of the box, playing into VCV's Scope (OUT on channel 1, the VCA envelope on channel 2):
the sequencer steps along the lit GATE row, and the three small scopes show both oscillators
and the last hit.

![FDAM playing its own sequence](img/sequencer.gif)

---

## 1. Quick start (3 minutes)

1. Right-click an empty space in your rack and add **FDAM**.
2. Patch **OUT** (bottom right, on the dark plate) to your audio output or a
   mixer.
3. It already plays: the sequencer runs on its own clock (the green **RUN**
   light is on), and you hear a hit on every step.
4. Right-click FDAM, open **Preset**, and try the factory presets: *Classic
   Kick*, *Tom Solo*, *Metal Ring*, *Neuro Hit*, *Comb Zap*, *Crushed Hats*,
   *Techno Perc*.
5. Turn the big **CUTOFF** knob, then **VCO DECAY** and **VCO1 EG**, and watch
   the **OUT** scope at the bottom change. You are now sound designing.

Nothing playing? See [Troubleshooting](#11-troubleshooting).

---

## 2. How a hit is made

Every time a step plays, FDAM **triggers three envelopes at once**. An envelope
is a quick swell that dies away; each one moves something different:

| Envelope | What it moves | Knobs |
|---|---|---|
| **VCO envelope** | the oscillators' pitch: the "dooom" of a kick, the "pew" of a zap | VCO DECAY, CURVE, VCO1 EG, VCO2 EG |
| **VCF envelope** | the filter: how bright the hit starts and how fast it gets dark | VCF DECAY, VCF EG |
| **VCA envelope** | the loudness: how long the hit rings | VCA DECAY, ATK F/S |

The step's **velocity** sets how strongly all three fire. A quiet step is not
only softer, it also bends less and opens the filter less, just like hitting a
drum softly.

---

## 3. The scopes

Three small screens sit below the step knobs:

- **VCO 1** and **VCO 2** draw one cycle of each oscillator's waveform as it is
  set right now: the SHAPE position, the model, the wavetable frame. Turn SHAPE
  and watch the wave change. The caption names the model and where SHAPE is.
- **OUT** draws the most recent hit as it came out of FDAM, from the trigger
  over about a third of a second: you see the attack, how fast it decays, and
  how the filter and pitch envelopes change the waveform over time.

The scopes only draw; they cost no audio processing.

---

## 4. The sound section (top half)

The top half reads like a signal flowing from left to right: oscillators,
mixer, ABUSE, filter, amplifier.

### Oscillators

FDAM has two oscillators (VCO 1 and VCO 2). They are the raw tone of the drum.

- **VCO1 FREQ / VCO2 FREQ**: the base pitch of each oscillator, over ten
  octaves. Low for kicks and toms, high for metal and hats.
- **SHAPE** (one per oscillator): the waveform. In the standard model it goes
  smoothly from a soft sine, through triangle and saw, to a hard square, and then
  to an ever thinner pulse. The VCO scopes show it.
- **VCO DECAY**: how long the pitch envelope lasts. Short = a snappy "tok", long =
  a slow pitch dive.
- **CURVE**: the shape of that pitch dive. Left: drops fast at first (punchy
  kicks). Middle: even. Right: holds and then drops late (laser zaps).
- **VCO1 EG / VCO2 EG**: how far the pitch envelope bends each oscillator. Centre
  = no bend. Right = the pitch starts high and falls. Left = it starts low and
  rises. Turn VCO1 EG right for the classic kick "dooom".
- **SEQ PITCH**: which oscillators follow the sequencer's per-step pitch: both,
  none, or only VCO 2. Hover the switch to see the setting. With *none*, every
  step has the same pitch.

#### Oscillator models (click the name under SHAPE, or right-click → *VCO 1 model* / *VCO 2 model*)

Each oscillator can run one of four engines. The panel shows the current one
under its SHAPE knob; click that orange name to step to the next engine. The
other orange names work the same way: the 1>2 mode under 1>2 MOD, the ABUSE
algorithm and PRE/POST under ABUSE, the filter model under CUTOFF. All of them,
and Character, are parameters. MIDI-Map learns the orange names (click one while
MIDI-Map is learning), as does Rack Pro's mapping for Live; a lock lane can
change them per step (see the locks section).

- **Classic**: sine, triangle, saw, square, pulse (as described above).
- **Phase distortion**: starts as a pure sine; turning SHAPE up bends it into a
  hollow, rubbery, almost vocal sweep.
- **Wavefold**: a sine that gets folded over itself; SHAPE goes from round and
  soft to bright and screaming.
- **Wavetable**: SHAPE scans through a series of waveforms (a "wavetable").
  There are 8 built in, and you can load your own (see [Wavetables](#7-wavetables)).

### 1>2 MOD: making the oscillators interact

**1>2 MOD** sets how strongly VCO 1 changes VCO 2. What it does depends on the
mode (right-click → *1 > 2 interaction*; the panel shows it under the knob):

- **Linear FM**: VCO 1 wobbles VCO 2's pitch very fast. Low amounts add grit;
  high amounts give clangs, bells and noise.
- **Phase modulation**: like FM but more controlled and "glassy"; good for
  bells and metal.
- **Ring mod**: multiplies the two oscillators. Inharmonic, metallic, robotic.
- **Crossfold**: VCO 1 folds VCO 2's waveform. Aggressive and buzzy.
- **Shape mod**: VCO 1 moves VCO 2's SHAPE at audio speed. Growls and textures.
- **Feedback FM**: VCO 2 modulates itself (VCO 1 is not involved). From
  slightly rough to screaming noise.

**SYNC** forces VCO 2 to restart every time VCO 1 does. With SYNC on, sweeping
VCO2 FREQ (or its envelope) gives the classic tearing "sync" sound. It works
together with every mode above.

### Mixer

Three small knobs in their own strip: **VCO1**, **NOISE/EXT** and **VCO2**. They
set how much of each goes into the filter. Turning them up a lot drives the
mixer into saturation, which is part of the sound: crank them for dirt.

**NOISE/EXT** is white noise, useful for snares, hats and texture. If you patch
something into the **EXT IN** jack, that replaces the noise.

### ABUSE: destruction

**ABUSE** sets how much a destruction effect is applied, **CHAR** (the small
knob above it) changes its character. At zero ABUSE does nothing at all. Choose
the effect with right-click → *ABUSE algorithm*; the panel shows it under the
knob:

| Effect | What it does | CHAR changes |
|---|---|---|
| **Fold** | folds the signal over itself: brighter, buzzier | how lopsided the fold is |
| **Rectify** | flips the negative half up: octave-up, hollow, gnarly | where the flip happens |
| **Decimate** | lowers the sample rate: retro, grainy, robotic | adds jitter |
| **Crush** | lowers the bit depth: digital crunch | shifts the steps |
| **Comb** | a very short echo with feedback: metallic, tuned, resonant | the echo time (the tuning) |
| **Slew** | slows down fast movements: rounds, smears, muffles | rise against fall |

Right-click → *ABUSE position* puts it **before the filter** (the filter tames
the mess) or **after the filter** (the mess stays raw).

### Filter

- **CUTOFF**: how bright the sound is. Low = dark and muffled, high = open.
- **RESO** (resonance): emphasizes the cutoff point. Turned high it whistles, and
  near the top it sings on its own.
- **MODE**: low-pass (cuts the highs; the usual choice), band-pass (keeps only
  a band around the cutoff: nasal, hollow, woody) or high-pass (cuts the lows:
  for hats, clicks, thin sounds). The label under CUTOFF shows the filter and
  its mode, e.g. *LADDER LP*.
- **Filter model** (right-click → *Filter model*): three filters with three
  personalities.
  - *Ladder 24 dB*: thick and heavy, steep; the DFAM's kind of filter. High
    resonance thins the bass, as on the real thing.
  - *State variable 12 dB*: gentler and more open; resonance sings and rings
    rather than whistles. Great for toms, woodblocks and band-pass percussion.
  - *Diode 12 dB*: driven and aggressive; resonance screams, tears and
    distorts. For acid-ish zaps and nasty hits.
- **VCF EG**: how much the filter envelope opens (right) or closes (left) the
  filter on every hit. Right gives a bright attack that gets dark.
- **VCF DECAY**: how long that filter movement takes.
- **NOISE>VCF**: shakes the cutoff with noise: adds grit and air. Patching
  something into **VCF MOD** replaces the noise as the shaker.
- **PARALLEL**: adds the unfiltered sound back after the filter. Keeps the
  attack's crack while the filter makes the body warm.

### Amplifier

- **VCA DECAY**: how long each hit rings. Short = tight, long = boomy.
- **ATK F/S**: fast attack (a hard click at the start) or slow attack (a soft
  swell, 100 ms). Hover to see which.
- **VOLUME**: the output level.

---

## 5. The sequencer (bottom half)

The sequencer has 16 steps, each a column with two knobs and a button.

### The step buttons

The **buttons** in the middle row switch each step on (green) or off (dark). A
step that is off stays silent. The **red** light shows the step that is playing
right now. A **blue** light means the step has a lock (see below).

### Pages: what the two rows of knobs edit

The **PAGE** button (bottom left) switches what the step knobs edit. The page's
name is shown above the button. Each press goes to the next page:

1. **PITCH/VEL**: top row: the step's pitch. Bottom row: its loudness
   (velocity).
2. **PROB/RATCH**: top row: the chance the step plays (fully right = always,
   halfway = half the time). Bottom row: how many quick hits the step plays (1 to
   4, a drum roll or "ratchet").
3. **LOCK A/B** and 4. **LOCK C/D**: per-step sound changes (next section).

Switching pages changes only what you see and edit; the sequencer keeps all
four pages' settings.

### Locks: a different sound on each step

A **lock** lets one step sound different. For example: step 7 with a darker
filter, step 12 with a different waveform. FDAM has four lock lanes (A, B, C,
D), and each lane is aimed at one sound knob.

To make step 5 darker than the others:

1. Press **PAGE** until it says **LOCK A/B**. The top row is lane A, aimed at
   **CUTOFF** by default (the label left of the row says *A CUTOFF*).
2. All lock knobs start fully left, which means *off*: the panel knob plays.
3. Turn step 5's top knob to the right. From now on, step 5 plays with that
   cutoff, and every other step uses the normal CUTOFF knob. Its step button
   glows blue.

To aim a lane at something else: right-click → *Lock lanes* → *Lane A target*.
You can lock pitch, shapes, decays, levels, resonance, the 1>2 MOD amount,
ABUSE and more, and the modes too: a VCO model, the 1>2 mode, the ABUSE
algorithm or position, the filter model. On a mode lane the step knob picks the
mode (its tooltip names it), so a kick step and a metal step can live in one
pattern. *Clear all locks* in the same menu removes every lock.

The default lanes are A = cutoff, B = VCO 2 shape, C = VCA decay, D = 1>2 MOD.

### Transport and timing

- **TEMPO**: the speed of the built-in clock (used when nothing is patched into
  CLOCK). One clock tick = one step.
- **RUN**: start and stop (green light = running).
- **ADV**: move one step forward without playing it.
- **TRIG**: play the current step once (handy while stopped, to audition a
  sound).
- **LENGTH**: how many steps the pattern has (1 to 16). 8 gives the classic
  8-step feel, 12 gives triplet feels against a 4/4 kick, odd lengths give
  shifting polyrhythms.
- **DIR**: forward, backward, pendulum (back and forth) or random.
- **ADDRESS**: how the sequencer picks steps. *Clocked* is normal. The other
  modes let a voltage at the **ADDRESS** input choose the step: *Direct* (the
  voltage picks the step), *Offset* (the voltage shifts the pattern) and
  *Interpolated* (the voltage glides between steps' pitch and loudness). Leave it
  on Clocked until you want to experiment.

### Playing in sync with other gear

Patch a clock into **CLOCK**: one pulse per step, so a 16th-note clock for
normal 16-step patterns. The TEMPO knob is then ignored. Patch a once-per-bar
pulse into **RESET** to keep FDAM's step 1 on your downbeat. (FDAM waits for the
next clock after a reset, so the downbeat never gets swallowed.) **RUN** can
also be patched: high = running, low = stopped.

---

## 6. Recipes

**Under a kick:** the *Techno Perc* preset is a rolling percussion part for
around 145 BPM that leaves the quarter notes free for your kick drum: accents on
the off-beats, quiet ghost notes that only sometimes play, and a roll at the end
of some bars.

Start from the *Classic Kick* preset, then:

- **Fat kick**: VCO1 FREQ low, VCO1 EG about two thirds right, VCO DECAY short,
  CURVE left, VCA DECAY medium, CUTOFF low. Turn VCO2 level down.
- **Tom groove**: load *Tom Solo*. Set different pitches per step on the
  PITCH/VEL page; small changes sound like a set of toms.
- **Snare**: NOISE up, VCO1 level medium, VCO1 FREQ middle, short VCA DECAY,
  VCF EG right, a little RESO. Try ABUSE *Crush* after the filter.
- **Hats**: NOISE fully up, VCOs down, MODE on high-pass, CUTOFF high, VCA DECAY
  very short. Use PROB/RATCH to make some steps random and some roll.
- **Metal**: VCO 2 on Wavetable, SHAPE at the end (the "metal" frame), 1>2 MOD
  mode *Ring mod*, both FREQs high.
- **Zap / laser**: VCO1 EG fully right, VCO DECAY short, CURVE right.
- **Variation without new patterns**: on LOCK A/B, lock a few steps' cutoff
  darker or brighter. On PROB/RATCH, give the last step of the bar a ratchet.

---

## 7. Wavetables

Set an oscillator's model to *Wavetable* and its SHAPE knob scans through a
table of waveforms; the VCO scope shows the waveform you are on.

- **Built-in**: 8 waveforms (sine, warm, saw, square, two vowel-like formants,
  digital, metal).
- **Your own**: right-click → *VCO 1 wavetable* (or VCO 2) shows the built-in
  table and your wavetable folders. Pick a file, and that oscillator switches to
  the Wavetable model and plays it. The panel shows the table's name under
  SHAPE.
- **Serum**: if Xfer Serum is installed, its table folders appear
  automatically.
- **Other folders**: right-click → *Wavetable folders* → *Add folder...*. Folders
  stay in the list until you remove them.

Any normal WAV file works: wavetables made for Serum or other synths, single-cycle
waveforms and short samples. Very long tables are thinned to 64 waveforms.
Loading a table takes a moment (up to a quarter of a second); the sound keeps
playing meanwhile.

Patches remember which table they use. If you open a patch on another computer
where the table sits in a different place, add its folder under *Wavetable
folders* and FDAM finds it. If it can't, the panel shows **MISSING** and the
built-in table plays instead.

---

## 8. Two FDAMs, one pattern

One FDAM is one voice. For two sounds playing the same rhythm (a kick and its
noise layer, for example):

1. Patch FDAM A's **TRIG** output into FDAM B's **TRIG** input, and A's **VEL**
   output into B's **VEL** input.
2. Optionally patch A's **PITCH** output into B's **VCO1 CV** and set B's SEQ PITCH
   to *none*, so B follows A's melody.

B now plays whenever A does, with A's loudness, but with its own sound. Ratchets
come along too. For two independent patterns, simply clock both FDAMs from the
same clock and reset.

---

## 9. The right-click menu

The mode entries (Character, Filter model, VCO models, 1 > 2 interaction, ABUSE
algorithm and position) set the same parameters as the panel's orange names.

| Entry | What it does |
|---|---|
| Character | Clean / Analog / Worn, see below |
| New unit (other tolerances) | turns this FDAM into a different "unit": slightly different tuning, filter and decays |
| Filter model | Ladder 24 dB, State variable 12 dB, Diode 12 dB (see *Filter*) |
| VCO 1 / VCO 2 model | the oscillator engine (Classic, Phase distortion, Wavefold, Wavetable) |
| VCO 1 / VCO 2 wavetable | pick a table: built-in or from your folders |
| 1 > 2 interaction | how 1>2 MOD connects the oscillators |
| ABUSE algorithm / position | the destruction effect, before or after the filter |
| Lock lanes | aim lanes A to D, clear all locks |
| Wavetable folders | add or remove folders for the table browser |
| Anti-aliasing | Off / Normal / High, see below |
| Preset | Rack's standard preset menu, with FDAM's factory presets |

**Character**: how far FDAM is from a perfect, digital circuit.

- *Analog* (the default for a new FDAM): the oscillators drift slowly and never
  quite agree, so two of them beat and move; waveforms have soft corners; the
  mixer saturates unevenly, which adds warmth; the filter saturates in every
  stage; no two hits are exactly alike; the noise is darker; the amplifier
  thumps softly as it opens and leaks a whisper when closed. Each FDAM is a
  slightly different unit (its tuning, filter and decays are a little off, the
  same way every time); *New unit* picks another.
- *Worn*: all of that, more: an old unit that was never calibrated.
- *Clean*: exact and steady. Patches saved before Character existed load as
  Clean, so they sound as they did.

Because Analog drifts, tune VCO 1 and VCO 2 against each other by ear rather
than by the numbers.

**Anti-aliasing**: digital oscillators can produce harsh, out-of-tune
artifacts at high pitches, especially with folding, FM and ABUSE. FDAM avoids
them by working internally at a higher sample rate. *Normal* (the default) is
right for almost everything. *High* is for extreme settings at high pitches.
*Off* saves processing power when you run many FDAMs. At high session sample
rates (96 kHz and up) FDAM automatically does less extra work, because it
needs less.

---

## 10. Jacks

**Inputs** (the two left columns):

| Jack | What it does |
|---|---|
| TRIG | plays a hit; replaces the sequencer's own triggers |
| VEL | loudness 0 to 5 V; replaces the steps' velocity |
| VCA CV | opens the amplifier (adds to its envelope) |
| VCA DEC, VCF DEC, VCO DEC | change those decay times |
| EXT IN | external audio instead of the noise |
| NOISE | changes the noise level |
| VCF MOD | shakes the cutoff instead of the noise |
| VCO1 CV, VCO2 CV | pitch, 1 V per octave |
| FM | changes the 1>2 MOD amount |
| TEMPO | speeds up or slows down the internal clock (1 V doubles it) |
| CLOCK | external clock, one pulse per step |
| RESET | the next clock plays step 1 |
| RUN | high runs, low stops |
| ADDRESS | picks the step (when ADDRESS isn't on Clocked) |
| SHAPE 1, SHAPE 2 | move the oscillators' SHAPE (5 V = the whole range) |
| ABUSE | moves the ABUSE amount |

**Outputs** (the right column, on the dark plate): **OUT** (the sound), the three
envelopes (**VCA EG**, **VCF EG**, **VCO EG**: use them to modulate other modules
in time with the drum), **VCO1** and **VCO2** (the raw oscillators), and the
sequencer's **TRIG**, **VEL** and **PITCH**.

---

## 11. Troubleshooting

**No sound at all**
- Is **OUT** patched? Is **VOLUME** up?
- Is the sequencer running (green **RUN** light)? Press **TRIG**: if you hear a
  hit now, the sequencer is just stopped or not getting a clock.
- Something in **CLOCK**? Then FDAM only plays when that clock runs (for example,
  when your DAW's transport is playing).
- Are the steps on (green buttons), their velocity up (PITCH/VEL page, bottom
  row), and their chance up (PROB/RATCH page, top row)?
- Very short **VCA DECAY** and low **CUTOFF** together can make hits almost
  inaudible. The **OUT** scope shows whether anything comes out at all.

**The pitch knobs of the steps do nothing**: **SEQ PITCH** is set to *none*.

**It's quieter or louder than other modules**: FDAM's output is around ±4 V at
full velocity. Use VOLUME or your mixer.

**Harsh, fizzy high notes**: set right-click → *Anti-aliasing* to *High*.

**Too much CPU with many FDAMs**: set *Anti-aliasing* to *Off* on the ones that
don't need it (low drums rarely do).

**A click at the start of every hit**: that's the fast attack, which is often
what you want. Switch **ATK F/S** to slow, or lower the VCO levels.

**A wavetable shows MISSING**: the file moved. Add its folder under
right-click → *Wavetable folders*, or pick it again from the browser.

**The first hit after pressing play in my DAW comes too early or too late**:
FDAM plays on the clock it receives. Fix the timing at the clock source; the
clock module may have an offset setting.

---

*FDAM is inspired by the published architecture of a classic analog
percussion synthesizer. It is an independent project, not affiliated with or
endorsed by Moog Music.*
