# rackbridge

Audio and clock between VCV Rack standalone and Ableton Live on one Windows machine,
with no multi-client ASIO driver. Each program keeps its own audio device. Audio
travels through shared memory, with drift-compensating resampling. GPLv3.

**Platforms.** Developed and used on Windows. The Rack plugin also builds and loads
on Linux (Ubuntu 24.04, 2026-12-19: SEND, RECV and VOICE create their streams; core
tests 19/19); macOS is untested. LINK and CLOCKS work with any Ableton Link app on
any platform. SEND, RECV and VOICE need the VST3 side on the same machine, which is
built for Windows only so far. On Linux and macOS the streams are POSIX shared memory
and stay in `/dev/shm` (about 1 MB per bus in use) until reboot; they are reused by
name, so they never pile up.

- `core/include/rb/` — `rbcore`, header-only C++17. Contains the shared-memory stream
  (`stream.hpp`), the Sender, and the Receiver with its ASRC and drift controller
  (`receiver.hpp`).
- `src/`, `res/`, `plugin.json`, `Makefile` — VCV Rack plugin: LINK (Ableton Link clock) + CLOCKS, SEND, RECV, VOICE.
- `vst3/` — VST3 plugins for Live: rackbridge Send / Receive.
- `docs/DESIGN.md` — how it works and why.
- `tools/tools.md` — the helper programs.

Buses are one-way, 16 in each direction (since 2026-12-18): Rack → Live streams are
`tolive01` … `tolive16`, Live → Rack streams are `torack01` … `torack16`. A SEND on
bus 3 in Rack is heard by every Receive set to bus 3 in Live; Sends set to bus 3 in
Live are heard by every RECV on bus 3 in Rack. Each bus carries up to 16 channels.

## Build and test the core

MSYS2 MINGW64:

```sh
g++ -std=c++17 -O2 -Icore/include core/test/test_core.cpp -o build/test_core.exe -static -ladvapi32
./build/test_core.exe
```

## Rack plugin

Modules (slug `rackbridge`):

- **SEND** (to Live, 10HP): BUS 1-16, inputs 1-16 or POLY (POLY wins; channels =
  its count, else the highest connected input, at least 2). LEDs: OK, IN USE (another sender owns the
  name), LISTEN (a receiver is connected).
- **RECV** (from Live): BUS 1-16, MARGIN 0.5-20 ms, AUTO (margin grows after an
  underrun). Outputs 1-16 plus POLY with the stream's channel count. (Jacks 9-16
  have ids after POLY, so patches from the 8-jack version keep their cables.) The screen and the context
  menu show latency, drift (ppm), margin, underruns, and whether the sender is alive
  and the loop locked. The context menu can log the stats to Rack's log every 5 s.
- **LINK**: Ableton Link clock. Outputs CLOCK (50 % gate at 1-48 PPQN; other rates: CLOCKS), RESET
  (1 ms at each bar start), RUN, BEAT and BAR phase ramps (0-10 V), BPM
  (1 V/oct, 0 V = 120 BPM). Inputs BPM (same scale; sets the session tempo while
  connected), START, STOP. OFFSET (±50 ms) shifts everything earlier by the output
  latency, by hand. **AUTO** (on by default) adds a learned offset on top: a
  rackbridge Receive in Live measures how late Rack's beat is heard against Live's
  grid, and LINK slowly integrates that lateness to zero (at most 2 ms/s, never a
  jump, 0-100 ms). The screen's fourth line and the context menu show the auto
  offset and the measured lateness. The learned value is saved with the patch.
  Needs Link on with Live as a peer, a SEND whose bus a Receive in Live plays, and
  Live's transport running. The first LINK module in a patch drives it.
- **CLOCKS**: LINK expander. Snap it to the right of LINK (or of another CLOCKS)
  for eight more clock outputs, each with its own rate: /16 to /2 (one tick every
  N beats) and x1 to x96 per beat (x32 for a 32 PPQN sequencer, x3/x6/x12/x24 for
  triplets). The ticks come straight from the Link beat line, not from a clock
  multiplier, so they follow tempo changes at once and stay on Live's grid; a
  divided clock lands on beats that are multiples of its length (/4 on every bar
  in 4/4). The green light shows it is next to a LINK.
- **VOICE** (LINK family): one MIDI channel from Live's **rackbridge MIDI** plug-in as
  CV. CHANNEL 1-16, PB RANGE 1-24 semitones, four CC outputs with selectable numbers
  (default 1-4). Outputs V/OCT (C4 = 0 V, pitch bend included), GATE, RETRIG (1 ms),
  VEL, AT (channel or this note's poly pressure), PB (±5 V), CC A-D (0-10 V). Mono,
  last-note priority, legato. Every event fires on the exact frame Live gave it (see
  "Live plugins"); with the transport running and a LINK in the patch, early events
  wait for LINK's beat, so gates land on Live's audible grid (the context menu shows
  how early or late notes arrive). One module per voice; several may share a channel.

**Sync measurement in Live:** rackbridge Receive compares Live's song position
(the ProcessContext ppq, only while the transport plays) with the beat that SEND
stamped into the stream for the frame it is playing. It writes the median of the
last second back to the stream for LINK, and shows it as the read-only **Lateness**
parameter (`n/a` when there is nothing to measure). Receive still reports 0 latency
to Live, so Live's delay compensation never changes. `rbprobe stat <bus>` prints the
stamp and the lateness. How it works and how well: `docs/DESIGN.md`, "Sync
compensation".

**Levels:** the stream carries floats where ±1.0 is the DAW's full scale. Rack audio
is ±5 V, so SEND divides by 5 and RECV multiplies by 5: a ±5 V signal in Rack is
0 dBFS in Live. (Rack's own Audio module maps ±10 V to full scale instead.)

## Live plugins (VST3)

- **rackbridge Receive**: Bus (Rack → Live) and **Pair** (1/2 … 15/16): plays that
  pair of the bus on the track. **Mix** replace/add (add sums the stream with the
  track's input, e.g. on a return track that also gets Live sends). Read-only:
  latency, drift, underruns, status, Lateness (sync).
- **rackbridge Send**: Bus (Live → Rack) and **Pair**: writes the track's stereo
  signal to that pair. Any number of Sends in Live share one bus, one per pair, and
  stay sample-aligned with each other (pitch, gate and velocity on three tracks
  arrive in Rack on the same frame). **Thru** passes the input on. Read-only:
  status (`ok`, `name in use`: another program owns the bus, `pair in use`: another
  Send has this pair), receiver listening, **Sync** (what tells the Sends' audio
  blocks apart: `by order`, or a host time Live gives every plug-in alike; see
  `docs/DESIGN.md`, "Shared Live → Rack buses").
- **rackbridge MIDI** (instrument, on a MIDI track): 16 voices, one per MIDI
  channel. Route MIDI tracks into it on their own channel; each VOICE module in Rack
  picks one. It sends MIDI, not CV: every note, CC, pitch bend and pressure change is
  stamped with the frame of a one-channel timeline stream (`midi`) and the event ring
  `midi.events`, and Rack fires it on that frame. Live puts notes on the first sample
  at or after their grid time, so this is as exact as audio (measured: 0 to +0.98
  samples at 120/145/172 BPM; simulator: every event within one sample of an audio
  impulse written at the same offset). Not Live's external MIDI path, and its jitter.
- **rackbridge I/O** (instrument, on a MIDI track, like VCV Rack 2): 4 buses each
  way in one plug-in. Inputs "to Rack A 1/2" … "to Rack D 15/16" (32 stereo pairs)
  are routing targets for other tracks and for CV Instrument / CV Tools outputs: a
  voice (pitch+gate, velocity+modwheel, CC1+2, CC3+4, panned L/R in pairs by Utility)
  takes 4 pairs, so a bus holds two voices. All pairs arrive in one process call, so
  they reach Rack sample-aligned. Outputs "from Rack A 1/2" (the track itself) …
  "from Rack D 15/16" are picked by other tracks under Audio From. **To Rack** /
  **From Rack** choose bus A (B-D follow), plus Margin and Auto for the receivers.
- All three report 0 latency, so Live's delay compensation never changes.

## Templates (2026-12-18)

- **Rack:** `%LOCALAPPDATA%\Rack2\patches\rackbridge template.vcv`, also installed as
  Rack's default for File → New (`%LOCALAPPDATA%\Rack2\template.vcv`). LINK + CLOCKS,
  MixMaster + AuxSpander into SEND bus 1 (1/2 main, 3/4-9/10 aux A-D, white cables),
  VOICE 1-4 on channels 1-4, Notes with the bus layout and the cable colour legend,
  Glue, CableColourKey, RackMCP Bridge. The previous default is kept at
  `Documents\rackbridge\backups\rack-template-before-rackbridge-2026-12-18.vcv`.
- **Live:** the rig set, plus (one colour, to be grouped as "VCV"): VCV Main (Receive
  bus 1, 1/2), VCV Aux A-D (Receive bus 1, 3/4 / 5/6 / 7/8 / 9/10, output Sends Only,
  each at 0 dB into its own return A-D; the returns hold only the FX), rackbridge
  MIDI, Voice 1-4 (input KeyLab, MIDI To "n-rackbridge MIDI"). Needs a set
  compensation larger than the round trip (~25 ms; Overbridge gives 53 ms) for MIDI to
  land on the grid; VOICE's context menu says if notes arrive late.

Build (MSYS2 MINGW64, Rack SDK 2.6.x):

```sh
make RACK_DIR=/c/temp/GitHub/vcv-lab/vendor/Rack-SDK        # plugin.dll
make RACK_DIR=/c/temp/GitHub/vcv-lab/vendor/Rack-SDK dist   # dist/*.vcvplugin
```

`make install` would copy into the production Rack folder; install by hand when
Rack is closed. Testing in a sandbox: `tools/rackhost-e2e.sh` (see `tools/tools.md`).
