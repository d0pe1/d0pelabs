# rackbridge manual

rackbridge connects VCV Rack (standalone) and a DAW running on the same computer:
audio both ways, MIDI from the DAW into Rack, and a shared clock through Ableton
Link. Each program keeps its own audio interface or driver. No multi-client ASIO
driver, virtual cable or loopback device is needed.

It has two halves:

- **Rack modules** (this plugin, from the VCV Library): SEND, RECV, VOICE, LINK and
  CLOCKS.
- **VST3 plug-ins** for the DAW: rackbridge Receive, rackbridge Send, rackbridge
  MIDI and rackbridge I/O. Download them from the
  [d0pe.labs release](https://github.com/d0pe1/d0pelabs/releases/latest) (in the Windows bundle). They are built
  for Windows so far.

LINK and CLOCKS need no plug-in at all: they work with any program that speaks
Ableton Link, on any computer in the network.

Written and tested with Ableton Live 12, which is what the examples use. Any VST3
host should work for audio; the timing features (LINK's AUTO offset, VOICE's
on-the-grid notes) rely on the host giving plug-ins its song position, as Live does.

---

## Contents

1. [Install](#install)
2. [Buses](#buses)
3. [Recipes](#recipes)
4. [Rack modules](#rack-modules): SEND, RECV, VOICE, LINK, CLOCKS
5. [DAW plug-ins](#daw-plug-ins): Receive, Send, MIDI, I/O
6. [Levels, latency and timing](#levels-latency-and-timing)
7. [Troubleshooting](#troubleshooting)

---

## Install

**Rack side.** Add d0pe.labs from the VCV Library (inside Rack: Library menu), or
download the `.vcvplugin` from the [d0pe.labs release](https://github.com/d0pe1/d0pelabs/releases/latest) and drop it into Rack's
`plugins-<os>-<arch>` folder (Help → Open user folder), then restart Rack.

**DAW side (Windows).** Unpack `d0pelabs-<version>-windows.zip` from the same release and copy the `rackbridge.vst3` folder
into `C:\Program Files\Common Files\VST3\`. Rescan plug-ins in your DAW. Close the DAW
before replacing an older copy.

Keep both halves on the same release where you can. The stream format is designed so
that a newer half still works with an older one (newer features then simply stay
off), but only matched releases are tested together.

---

## Buses

Audio and MIDI travel on **buses**: named blocks of shared memory that both programs
open. Buses go one way:

| Direction | Names | Written by | Read by |
| --- | --- | --- | --- |
| Rack → DAW | bus 1 … 16 (`tolive01` … `tolive16`) | SEND in Rack | rackbridge Receive in the DAW |
| DAW → Rack | bus 1 … 16 (`torack01` … `torack16`) | rackbridge Send in the DAW | RECV in Rack |

So "SEND on bus 3" and "Receive on bus 3" are the same wire. Each bus carries up to 16
channels. A bus has one writer and any number of readers: three Receives in the DAW
can all play bus 3, for example its channels 1/2, 3/4 and 5/6 on three tracks.

The DAW side works in stereo **pairs**: pair 1/2, 3/4 … 15/16 of a bus.

---

## Recipes

### Rack into the DAW

1. In Rack: patch your mix into **SEND**, bus 1, inputs 1 and 2. The OK light turns on.
2. In the DAW: put **rackbridge Receive** on an audio track, Bus 1, Pair 1/2.
3. Play. Receive's **Status** shows `ok`, and SEND's LISTEN light turns on.

For stems, patch more SEND inputs (3/4, 5/6 …) and add one Receive per pair, each on
its own track, so you can process and record them separately.

### The DAW into Rack

1. In the DAW: put **rackbridge Send** on the track you want in Rack (as the last
   device), Bus 1, Pair 1/2. **Thru** On keeps the track audible in the DAW too.
2. In Rack: add **RECV** on bus 1. Outputs 1 and 2 carry the track.

Any number of Sends can share one bus, one pair each; they stay sample-aligned with
each other.

### Rack in time with Live (Ableton Link)

1. In Live: turn on **Link** (and **Start Stop Sync** if Rack should follow Live's
   play and stop).
2. In Rack: add **LINK**. Its PEERS light turns on when it finds Live. Switch
   **SYNC** on to follow start/stop.
3. Patch **CLOCK** (and **RESET** for bar starts) into your sequencers. For other
   rates, snap **CLOCKS** to LINK's right side.
4. Leave **AUTO** on and also send Rack's audio to Live (recipe 1) with a Receive
   playing it while the transport runs. LINK then learns how late Rack is heard in
   Live and moves its clock earlier by exactly that, so Rack's beat lands on Live's
   grid. Without a Receive, set **OFFSET** by hand (your output latency).

### MIDI from the DAW into Rack

1. In the DAW: put **rackbridge MIDI** (an instrument) on a MIDI track.
2. Route your MIDI tracks into it, each on its own channel (in Live: MIDI To →
   the rackbridge MIDI track, channel n).
3. In Rack: add one **VOICE** per channel and set its CHANNEL. Patch V/OCT, GATE and
   VEL into a voice.

Notes arrive on the exact sample the DAW scheduled them, not through the DAW's
external MIDI path, which jitters by around a millisecond. With LINK in the patch
and the transport running, VOICE also lines notes up with Live's audible grid (see
[Timing](#levels-latency-and-timing)).

---

## Rack modules

### SEND (Rack → DAW)

| Control | What it does |
| --- | --- |
| **BUS** 1-16 | The bus to write. |
| Inputs **1-16** | One channel each. The bus carries as many channels as the highest connected input (at least 2). |
| **POLY** input | All channels of a polyphonic cable (up to 16). When connected, it wins over 1-16. |
| **OK** light | Sending. |
| **IN USE** light | Another program or SEND already writes this bus. Pick another bus. |
| **LISTEN** light | A Receive is reading the bus. |

### RECV (DAW → Rack)

| Control | What it does |
| --- | --- |
| **BUS** 1-16 | The bus to read. |
| **MARGIN** 0.5-20 ms | Safety buffer against the two programs' audio blocks arriving unevenly. Lower = less latency, higher = safer. |
| **AUTO** | Grows the margin by half after each dropout (underrun). On by default. |
| Outputs **1-16** | One channel each. |
| **POLY** output | All channels of the stream on one cable. |
| Lights | Sender alive, locked (the drift correction has settled), underrun. |

The screen and the right-click menu show latency, drift (ppm), margin, underruns, and
whether the sender is alive and the loop locked. The menu can also write these stats
to Rack's log every 5 seconds.

### VOICE (MIDI → CV)

One MIDI channel from rackbridge MIDI as CV. Mono, last-note priority, legato.

| Control | What it does |
| --- | --- |
| **CHANNEL** 1-16 | The MIDI channel to play. Several VOICEs may share a channel. |
| **PB RANGE** 1-24 | Pitch-bend range in semitones. |
| **CC A-D** 0-127 | Which controller each CC output follows (default CC 1-4). |
| **V/OCT** | Pitch, C4 = 0 V, pitch bend included. |
| **GATE** | 10 V while a note is held. |
| **RETRIG** | 1 ms trigger at each new note. |
| **VEL** | Velocity, 0-10 V. |
| **AT** | Aftertouch: channel pressure or this note's poly pressure, 0-10 V. |
| **PB** | Pitch bend, -5 … +5 V. |
| **CC A-D** outputs | 0-10 V. |
| Light | Receiving from rackbridge MIDI. |

The right-click menu shows how early or late notes arrive against LINK's beat.

### LINK (Ableton Link clock)

| Control | What it does |
| --- | --- |
| **LINK** | Joins the Link session (on by default). |
| **SYNC** | Follow the session's start/stop (Live: Start Stop Sync). Off = always running. |
| **PPQN** | CLOCK resolution: 1, 2, 4, 8, 12, 16, 24 or 48 pulses per beat. |
| **QUANTUM** 1-16 | Beats per bar; sets where RESET and the bar ramp fall. |
| **OFFSET** ±50 ms | Moves all outputs earlier (positive) by hand: your output latency. Added to the auto offset. |
| **AUTO** | Learns the offset from a rackbridge Receive (see below). On by default. |
| **BPM** input | Tempo CV, 1 V/oct, 0 V = 120 BPM. While connected, it sets the session tempo for everyone. |
| **START** / **STOP** inputs | Triggers that start or stop the session. |
| **CLOCK** | 50 % gate at the PPQN rate. |
| **RESET** | 1 ms trigger at each bar start. |
| **RUN** | Gate while playing. |
| **BEAT** / **BAR** | Phase ramps 0-10 V over a beat / a bar. |
| **BPM** output | Tempo CV, 1 V/oct, 0 V = 120 BPM. |
| Lights | Link on, peers connected, playing. |

The first LINK in a patch is the one that drives; others follow it.

**AUTO offset.** A rackbridge Receive in the DAW compares the beat each sample was
stamped with in Rack against the DAW's own song position, and reports how late
Rack's beat is heard. LINK slowly moves its clock earlier by that amount (at most
2 ms per second, never a jump, 0-100 ms), until Rack is on the DAW's grid. The learned
value is saved with the patch. It needs: Link on with the DAW as a peer, a SEND whose
bus a Receive plays, and the DAW's transport running. The right-click menu shows the
learned and applied offset and the last measurement, and can reset what was learned.

### CLOCKS (LINK expander)

Snap it to the right of LINK (or of another CLOCKS) for eight more clock outputs.
Each has its own rate: /16, /8, /4, /3, /2 (one tick every N beats) and x1, x2, x3,
x4, x6, x8, x12, x16, x24, x32, x48, x64, x96 per beat. Use x32 for a 32 PPQN
sequencer, x3 / x6 / x12 / x24 for triplets.

The ticks come straight from the Link beat line, not from a clock multiplier, so they
follow tempo changes at once and stay on the grid. A divided clock lands on beats
that are multiples of its length: /4 ticks on every bar in 4/4. The green light shows
that it found a LINK.

---

## DAW plug-ins

All of them report **zero latency** to the host on purpose, so adding or removing one
never changes the DAW's delay compensation.

Each plug-in has a small window (since 2.1.1; before, only hosts that draw their own
generic view, such as Live, showed anything): a dropdown per setting, Margin as a
slider, and the read-only values (latency, drift, status ...) updating live. The same
values are also parameters, for automation and the host's own views.

| Receive | Send | I/O | MIDI |
| --- | --- | --- | --- |
| ![Receive](img/editor-receive.png) | ![Send](img/editor-send.png) | ![I/O](img/editor-io.png) | ![MIDI](img/editor-midi.png) |

### rackbridge Receive (audio effect): Rack → DAW

| Parameter | What it does |
| --- | --- |
| **Bus** 1-16 | The bus to play (a SEND bus in Rack). |
| **Pair** | Which two channels of the bus: 1/2 … 15/16. |
| **Mix** | Replace: the track plays only the stream. Add: the stream is summed with the track's own input (useful on a return track that also gets sends). |
| **Margin**, **Auto** | As on RECV. |
| Latency, Drift, Underruns, Status | Read-only. |
| **Lateness** | Read-only: how late Rack's beat is heard against the song position, the value LINK's AUTO uses. `n/a` while stopped. |

### rackbridge Send (audio effect): DAW → Rack

| Parameter | What it does |
| --- | --- |
| **Bus** 1-16 | The bus to write (a RECV bus in Rack). |
| **Pair** | Which two channels of the bus this track fills. Any number of Sends can share a bus, one pair each. |
| **Thru** | On: the track still plays in the DAW. Off: it only goes to Rack. |
| Status | `ok`; `name in use` (another program writes this bus); `pair in use` (another Send has this pair). |
| Receiver listening | A RECV is reading the bus. |
| Sync | How Sends sharing a bus keep their audio blocks aligned: `by order` or by the host's time. Informational. |

### rackbridge MIDI (instrument): DAW → VOICE

Put it on a MIDI track and route MIDI tracks into it, one per channel. It carries 16
channels: every note, CC, pitch bend and pressure change goes to Rack stamped with
the exact sample it happens on. It makes no sound itself.

### rackbridge I/O (instrument): many routes in one plug-in

For bigger setups: four buses each way in one plug-in.

- **Inputs** "to Rack A 1/2" … "to Rack D 15/16" (32 stereo pairs) appear as routing
  targets for other tracks, including CV outputs of devices like Live's CV Tools. All
  pairs arrive in Rack sample-aligned.
- **Outputs** "from Rack A 1/2" … "from Rack D 15/16": other tracks pick them as their
  audio source.
- **To Rack** / **From Rack** choose the first bus (the other three follow); Margin
  and Auto as on Receive.

---

## Levels, latency and timing

**Levels.** Rack's ±5 V is the DAW's full scale: a ±5 V signal in Rack is 0 dBFS in
the DAW, and the other way round. (Rack's own Audio module uses ±10 V instead, so
expect rackbridge to be 6 dB hotter for the same patch.)

**Latency.** The two programs run on separate audio clocks, which drift apart by a
few to a few hundred ppm. rackbridge resamples the stream continuously to follow that
drift, so it never clicks or slowly falls behind. What it costs is a small buffer:
typically about 5-20 ms one way, shown live as Latency on RECV and Receive. If you need Rack
audio exactly on the grid in the DAW, put that value into the track's delay.

**Timing of MIDI.** VOICE holds notes that arrive early and fires them on LINK's beat,
so they land where the DAW plays them. That works when notes leave the DAW early
enough, which is the case when the DAW's overall delay compensation is larger than
the Rack round trip (about 25 ms). VOICE's right-click menu tells you whether notes
arrive early (good: held and placed on the grid) or late.

---

## Troubleshooting

| Symptom | Check |
| --- | --- |
| Receive/RECV status not `ok`, no sound | Same bus number on both sides? Rack and the DAW in the same Windows login session (an elevated DAW still works). |
| SEND shows IN USE | Two writers on one bus: another SEND or another program. Use another bus. |
| Clicks or dropouts | Underruns: raise MARGIN, or leave AUTO on. Very uneven host block timing (large or changing buffer sizes) needs more margin. |
| LINK has no peers | Link enabled in the other program? Same network? A firewall may block Link's multicast (UDP port 20808). |
| Rack's beat early or late in the DAW | Leave AUTO on with a Receive playing the SEND's bus while the transport runs, or set OFFSET by hand. |
| VOICE notes late | Increase the DAW's delay compensation or buffer, see Timing above. |
| Linux/macOS | The Rack modules build and load there, and LINK/CLOCKS work with any Link app. The streams live in `/dev/shm` (about 1 MB per bus) until reboot; they are reused by name. The DAW plug-ins are Windows-only so far. |

Bugs and ideas: [open an issue](https://github.com/d0pe1/rackbridge/issues/new/choose).
