# rackbridge — design

Audio, MIDI and clock between VCV Rack standalone and a DAW (developed with Ableton
Live) on one machine, without a multi-client ASIO driver. GPLv3. For using it, see
[MANUAL.md](MANUAL.md); this file is how it works and what was measured.

## Why

VB-Matrix VASIO endpoints accept one client each. ASIOLink, which used to share one
endpoint between Rack and Live, no longer works on Windows 11. With rackbridge each
program keeps its own audio device, and audio travels between them in memory.

## Parts

| Part | Where | What |
| --- | --- | --- |
| `rbcore` | `core/include/rb/` | Header-only C++17: shared-memory stream, polyphase windowed-sinc resampler, PI drift controller, `Sender` / `Receiver`. Reusable reference DSP. |
| Rack plugin | `src/`, `res/` (root `Makefile`, `plugin.json`) | Modules: **LINK** (Ableton Link clock) with its **CLOCKS** expander, **SEND** (to Live) and **RECV** (from Live), 16 channels each, **VOICE** (MIDI → CV). |
| VST3 plugin | `vst3/` | **rackbridge Receive**, **Send**, **MIDI** and **I/O** for Live (or any VST3 host). |
| Link Audio | later | Rack modules speaking Ableton Link Audio, for Live 12.4+ native interop and other machines. |

## Transport: rbcore stream

One named stream is one producer and any number of consumers.

- Windows named file mapping `Local\rackbridge.v1.<name>`, created by whichever side comes
  first. Its security descriptor allows everyone and low integrity
  (`D:P(A;;GA;;;WD)S:(ML;;NW;;;LW)`), so an elevated Live and a normal Rack still meet.
- Layout: header (cache-line separated atomics) + interleaved `float` ring,
  `kMaxChannels` = 16, `kCapacity` = 16384 frames (341 ms at 48 kHz).
- The producer writes samples, then publishes `writePos` (monotonic frame count) with a
  release store. It never waits for consumers: a consumer that falls behind by more than
  the ring detects the overrun and resyncs.
- `session` changes whenever a producer (re)starts or changes channel count or rate;
  consumers resync on a change.
- One producer per name: a producer claims the stream with its token. A second producer
  sees a live heartbeat (< 500 ms) under another token and refuses ("name in use").
- Consumers publish a heartbeat so the sender can show "connected".
- Names are one-way (2026-12-18): `tolive01..16` (Rack SEND → Live Receive) and
  `torack01..16` (Live Send → Rack RECV), built by `rb::busStreamName`. A direction
  never competes with the other for a bus.

### rackbridge I/O (multi-pair instrument)

Live routes a track's output (and CV Tools outputs) into any input bus of a plug-in on
another track, and offers an instrument's extra output buses to other tracks. The I/O
plug-in (`vst3/source/rbvst_io.cpp`) uses that: 32 stereo aux inputs (4 Live → Rack
buses x 8 pairs) and 32 stereo outputs (4 Rack → Live buses; output 1 is the main bus,
so the I/O track plays bus A 1/2). One process call carries every pair, so a whole
voice reaches Rack in one Sender write: alignment without any cross-instance
machinery. Tested in `tools/rbvst3host.cpp` (`io`): five input pairs over two buses,
sample for sample, and 16 channels of tolive03 on the outputs. The shared-bus Send
below stays for single tracks.

### How exactly Live places MIDI inside a block (measured 2026-12-18)

Question: can MIDI travel to Rack as events stamped with the stream frame (Rack builds
the CV) instead of as audio CV, without inheriting the jitter of Live's external MIDI
path (Ableton's MIDI fact sheet: mostly ±1 ms, outliers to ±5-6 ms)? That depends on
the sample offsets Live gives a plug-in's note events. `rackbridge Timing Probe`
(`vst3/source/rbvst_timingprobe.cpp`) logged each note-on's distance from the nearest
1/16 of Live's own song position; Live 12.4.17, 48 kHz, 128-sample blocks, a looping
clip of 1/16 notes:

| Tempo | Notes | Error vs the exact grid point |
| --- | --- | --- |
| 120 BPM | 202 | 0.000 samples, all (the grid falls on whole samples) |
| 145 BPM | 229 | +0.000 .. +0.966 samples |
| 172 BPM | 269 | +0.000 .. +0.977 samples (median +0.51, max 0.02 ms) |

Live puts every note on the first sample at or after its grid time: never early,
never a whole sample late, no jitter. Rendering audio cannot do better, so events
carried on the stream's frame timeline are as exact as audio. Not measured: CC and
pitch bend (they reach VST3 as parameter changes via IMidiMapping), other block sizes.

### MIDI to Rack (rackbridge MIDI → VOICE)

Built on the measurement above. `core/include/rb/midi.hpp`: the plug-in owns a
one-channel stream `midi` (silence, purely a timeline) and a shared ring
`rackbridge.v1.midi.events` of 24-byte events {stream frame, producer token, MIDI
bytes}. An event's frame is the stream's write position at block start plus its
sample offset. Each VOICE module plays the timeline through rb::Receiver (the same
drift loop as RECV) and, per output frame, fires every event whose frame is at or
before the stream position it is playing (+0.5, so to the nearest frame). Events of
another producer token (Live restarted) are dropped and the voice is reset.

- Notes and poly pressure come as VST3 events; CCs, pitch bend and channel pressure
  only as parameter changes through IMidiMapping, so the plug-in has a hidden
  parameter per (channel, controller), 16 x 130, like JUCE plug-ins do.
- Simulator (`core/test/test_core.cpp`, "midi events vs audio"): a Live-like producer
  at +150 ppm writes an impulse at each event's frame; a per-sample Rack-like consumer
  fires the events: 100/100 within one sample of their impulse, worst 0 samples.
- `tools/rbvst3host.cpp` (`midi`): note-on/off, CC1 and pitch bend at known offsets
  land in the ring with frame = block start + offset and the right bytes.
- Measured in the rig (2026-12-18, Live → VOICE gate vs LINK's 1 PPQN clock in Rack,
  AcousticProbe): spread sd 0.11-0.14 ms (worst 0.23 ms; the bridge's drift loop and
  Live's grid following the Link host clock, as with audio), but +25.3 ms late against
  LINK's grid. A negative track delay on the note track or on the plug-in's track
  changed nothing: Live computes every track at the same moment and only shifts their
  outputs in the mixer; what moves MIDI earlier relative to the audible grid is the
  set's overall delay compensation (e.g. Overbridge reporting ~52 ms), for all tracks.
- So the lead depends on the set. Events carry their song position (ppq at the
  event, only while the transport runs; ring `midi.events2`, 32-byte events). VOICE
  holds an early event until LINK's beat line (AUTO-aligned to Live's audible grid)
  reaches it, compared by phase within the quantum (`rb::midiHoldBeats`, at most
  0.25 s ahead), and fires a late one at once; its context menu shows the last
  note's lead or lateness. Transport stopped: no position, events fire on their frame.
- Measured with the hold (2026-12-18, same rig, Overbridge reporting 53.1 ms so the
  set compensates 2549 samples): VOICE gate vs LINK's 1 PPQN clock in Rack, 20
  quarter notes: +0.000 .. +0.021 ms (0-1 sample), sd 0.010 ms; gate spacing sd
  0.034 ms, the same as LINK's own clock. Live MIDI now lands on LINK's grid, which
  AUTO aligns to Live's audible grid.

### Shared Live → Rack buses

A Live track is stereo, so one Send carries one pair. For a MIDI-as-audio voice
(1V/oct, gate, velocity, pressure, CC1-4: four tracks, eight channels) all Sends on
one bus must land in the stream on the same frame. `vst3/source/rbvst_sharedbus.h`:

- Every Send in the Live process with the same BUS joins one `SharedBus` (one per
  bus, process-wide). It owns the stream's Sender; the first member opens it, the
  last closes it. A pair has one member ("pair in use" for a second).
- Each call writes its pair into a 8192-frame ring at the current cycle's position;
  the frames go to the stream once every active member has written them, so the
  last member of a cycle sends it. A member not seen for half the ring (a stuck
  track) stops holding the others back.
- Which cycle a call belongs to: Live processes all tracks of cycle k before any of
  cycle k+1, in any order, on several threads. A call starts a new cycle when its
  member has already written the current one. That is exact unless a member skips a
  cycle. A host time (ProcessContext `continousTimeSamples`, else `systemTime`) also
  marks cycles and survives skips, but only if the host gives every plug-in the same
  value in a cycle, which latency compensation may break. So a time is trusted only
  after 500 cycles of agreement between members, and dropped again when it keeps
  starting cycles for members that have not written the current one (a leaky count:
  rare skips stay below the limit, a per-track time does not). The Send's read-only
  **Sync** parameter shows the mode in use.
- Tested in `tools/rbvst3host.cpp` (`shared`): three Sends in random order per cycle,
  without a host time, with a shared time and one member skipping 20 % of cycles,
  and with a per-member shifted time: 0 misaligned frames in each case.
- What Live 12 actually provides was not known when this was written; read the Sync
  parameter of a Send in Live.

## Clock domains

Rack's audio device and Live's audio device run on different clocks: two sound cards,
or two VASIO endpoints. Even at the same nominal rate they drift by tens of ppm. Both
VASIO endpoints of one Matrix share a clock, so drift is near zero there, but blocks
still arrive in bursts.

The receiver therefore resamples asynchronously (ASRC):

- **Controlled quantity**: predicted headroom at the tightest moment, i.e. just before
  the producer's next block and after the consumer has read its own block:
  `(writePos - producerBlock + elapsed·rate) - (readPos + consumerBlock + 32)`.
  Both block sizes are measured, not configured: the sender publishes its block length,
  and the receiver measures its own, so Rack's per-sample calls count too. Latency is
  then the floor the two blocks allow plus a small margin (1.5 ms default; auto mode
  grows it by half after an underrun).
- The headroom error is low-passed: τ 0.05 s while acquiring, 2 s once locked.
- **PI controller** on the fill error in seconds. The output is a ratio correction `u`
  around the nominal ratio `srProducer / srConsumer`, clamped to ±1 %. The loop is fast
  while acquiring (natural frequency 0.2 Hz). Over 5 s it glides down to 0.01 Hz, so
  pitch wobble stays far below audibility. The learned drift survives a producer
  restart at the same rate.
- **Resampler**: 64-tap Kaiser-windowed sinc (β 10, about −100 dB), with its −6 dB
  point at 0.9 Nyquist: flat to about 19 kHz at 48 kHz, with no aliasing. It uses
  512 phases, linearly interpolated. The cutoff is scaled when the producer rate is
  higher than the consumer rate.
- **Underrun / overrun** → a 5 ms fade-in after a restart at the target headroom.

Measured in the simulator (`core/test/test_core.cpp`, 2026-12-17):

| Case | THD+N (100 ms windows) | Pitch error | Latency |
| --- | --- | --- | --- |
| 64/64 blocks, +50 ppm | −114 dB | 0.2 ppm | 3.7 ms |
| 256/128, +200 ppm, Rack per-sample send | −111 dB | 0.4 ppm | 6.4 ms |
| 44.1k → 48k, +80 ppm | −105 dB | 0.2 ppm | 9.0 ms |
| 64 vs 512, −500 ppm, ±0.3 ms jitter | −91 dB | 1.3 ppm | 13.7 ms | Each receiver reports its measured latency, so it can go into a Live track
delay the same way offsets for outboard gear are set. The plugins report **0** latency
to the host on purpose: a PDC change would desync externally clocked gear.

## Clock: LINK module

Uses the Ableton Link SDK (GPLv2+). Inside Rack's `process()` it reads the session
state at the time the sample will be heard: now + output latency (the *offset* knob,
in ms, tuned once). Outputs: clock (PPQN selectable), reset on bar, run gate, beat
phase ramp, bar phase ramp, BPM as CV. Inputs: tempo CV and start/stop (start/stop
sync is optional in Link).

- Clock ticks (LINK's CLOCK and every CLOCKS output) come from `rb::ClockEdge`
  (`core/include/rb/clock.hpp`): tick k sits at beat k/rate on the session's beat
  line. Counting sequencers must see every tick exactly once, so ticks count forward
  only (a peer nudging the timeline back fires nothing twice; a step back of more
  than a quarter beat is a relocation); a start or relocation within a quarter beat
  after a beat counts from that beat, and ticks a late start announcement already
  skipped are played as a burst of 1 ms triggers (at most 16), so a 32 PPQN
  sequencer still lands on the right step; a rate change or a stop re-arms without
  a pulse. Simulator cases in `core/test/test_core.cpp` (`clock ...`).
- CLOCKS gets LINK's beat (offsets applied), beats per sample, quantum and run
  through Rack's expander messages, one sample late per hop; it adds
  (hops + 1) x beats per sample, so its edges line up with LINK's own outputs.
- One `ableton::Link` per process, shared by every LINK module (and every Rack Pro
  instance in a DAW), so Rack is one peer. `enable()` is not real-time safe, so the
  plugin's worker thread applies the ENABLE switch (Link is on while any module wants
  it). Capture/commit of the audio session state is guarded by a try-lock, because
  Rack may run modules on several engine threads.
- **Host time of a sample.** Rack calls `process()` per sample, in bursts of one host
  block. The module keeps a line `baseUs + n / sr` over the sample count `n`; a pause
  of more than 250 µs between calls marks a block start, where the line is compared
  with `link.clock().micros()`. A host may wake late and then catch up with blocks
  back to back, but never early, so the line follows the early side: an early
  measurement pulls it down by half the error, a late one nudges it up by 0.05 %.
  (A symmetric filter chased late wakes and made the beat step backwards, which
  produced extra clock edges.) The session is captured once per block or every 256
  samples; `beatAtTime` is evaluated per sample at that host time plus OFFSET.
- Clock and reset edges only count forward, so a small step back of the timeline
  cannot fire a tick twice; a step back of more than a quarter beat (relocation)
  re-arms them.
- The host-time line is `rb::HostLine` and the frame → host time → beat mapping is
  `rb::BeatMap` (`core/include/rb/sync.hpp`), over Rack's engine frame count. Between
  two session captures it is "beat `refBeat` at host time `refUs`" plus the tempo,
  which is exact because Link's `beatAtTime` is linear in time for one captured
  session state. SEND stamps with the same map (next section).

## Sync compensation (AUTO offset)

Live is the Link tempo master and LINK follows it, but Rack is heard in Live through
Receive, so it sounds late: the receive buffer (≈ 4-25 ms, depending on the block
sizes) plus Live's own output path. OFFSET used to be set by ear. Now it is measured
and integrated away.

1. **Beat stamp (Rack → Live).** The first LINK module that runs owns the timeline:
   it publishes its `BeatMap` (effective offset included) through a seqlock
   (`src/timeline.cpp`). Every 32nd frame, SEND writes a stamp into its stream
   header: {stream frame index, the beat LINK's map gives for this engine frame,
   tempo, quantum, valid}. The stamp therefore says which musical position Rack's
   sequencers play at that frame. It is invalid with no LINK module, with Link off,
   or with no peer (then Rack's beat has nothing to do with Live's).
2. **Measurement (Receive, in Live).** Only in blocks where the ProcessContext has
   `kPlaying`, `kTempoValid` and `kProjectTimeMusicValid`. The source frame that the
   block's first output sample plays is the resampler's read position (the sinc
   kernel is centred on it). The meter keeps the last 64 stamps and extrapolates
   from the newest stamp at or before that frame, which stays exact across a tempo
   change: `rackBeat = beat + (pos − frame) / rate · tempo / 60`. Then
   `lateness = wrap(ppq − rackBeat, quantum) · 60000 / hostTempo`, wrapped to
   ±quantum/2. The median over 1 s (one sample per block) goes back into the
   header every 50 ms once the window spans 0.25 s; a gap of 0.25 s restarts the
   window. Receive also shows it as a read-only **Lateness** parameter ("n/a"
   without a measurement younger than 2 s).
3. **AUTO offset (LINK).** SEND's worker reads the lateness from its stream; LINK's
   worker takes the freshest one younger than 2 s across all buses. Effective
   offset = manual OFFSET + auto term. The auto term (`rb::AutoOffset`) integrates
   toward lateness → 0: rate = 0.6/s × lateness, limited to 2 ms/s, ignored inside a
   0.3 ms deadband, clamped to 0..100 ms. It is updated per sample, so the beat
   moves by at most 0.2 % in tempo terms and never steps; the forward-only edge
   logic stays as it was. Turning AUTO off (or "Reset learned auto offset") ramps
   the applied term at 10 ms/s; the integrator runs only while the applied term
   equals the learned one. The learned value is saved in the patch
   (`autoOffsetMs`), so a reload starts there. Other LINK modules follow the owning
   module's auto term.

**The assumption.** For a plug-in that reports 0 latency, Live's ppq at block start
(`projectTimeMusic`) is the grid position at which that block's first sample is
heard at the main output. Live applies its output-latency compensation to Link and
to the song position, and a 0-latency plug-in gets no PDC shift. If this is wrong
by X ms, AUTO converges to an offset X ms off. Only a real Live run can confirm it
(record Rack's clock and a Live click together, compare). Receive and Send keep
reporting 0 latency; nothing here changes Live's delay compensation. Also assumed:
Rack's quantum (BAR) equals Live's, because the wrap is by the stamp's quantum. With
several Receives on one bus, the last writer wins; they hear the same stream, so they
measure the same value unless they sit behind different track delays.

### Header evolution

The sync fields go into what version 1 left as padding, behind feature bits. The
version and the name `rackbridge.v1.*` stay the same:

| Offset | Field | Writer |
| --- | --- | --- |
| 0-15 | magic, version, capacity, maxChannels (unchanged) | creator |
| 16 | `features`: bit 0 beat stamps, bit 1 lateness | producer / consumer (`fetch_or`) |
| 20 | `stampSeq` (seqlock: odd while writing) | producer |
| 24 / 32 / 40 / 48 | `stampFrame` u64, `stampBeat`, `stampTempo`, `stampQuantum` (double) | producer |
| 56 | `stampValid` u32 | producer |
| 64-127 | producer line (unchanged) | producer |
| 128 | `consumerNs` (unchanged) | consumers |
| 136 | `lateness` u64: high 32 bits the consumer's clock in ms (0 = never), low 32 a float in ms | consumers |

Why not a version bump: a mapping lives as long as any process holds it. With a bump,
an updated Rack and a Live still running the old Receive (or the other way round)
would refuse each other's buses, and audio would stop. With padding:

- An old reader never reads the padding, so it cannot misread a new header.
- An old writer never writes it. Mappings are created zero-filled, so a new reader
  sees no feature bit and no stamp.
- A stale stamp, left by a new producer and then followed by an old one on the same
  name, is caught: `Sender::open` and `close` clear it, and the meter ignores stamps
  more than 0.5 s away from the frame it plays.

The lateness is one 64-bit word, so several receivers can write it without a lock.
The stamp has one writer and a seqlock. A writer that dies mid-write leaves the
counter odd: readers give up for that read, and the next write recovers.

### Measured (2026-12-18)

Simulator (`core/test/test_core.cpp`, virtual clocks, Link timeline as formulas, no
networking). The host output delay D is calibrated so the total lateness before
compensation is 5, 12 or 30 ms. Truth is decoded from the audio (a 0.5 Hz sin/cos
pair gives the source frame heard), against the beat LINK actually output for that
frame. AUTO is switched on at 6 s.

| Case (Rack/Live blocks) | D | Truth before | Measured error | Converged (\|lateness\| < 0.5 ms) | Overshoot | Max slew | End |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 5 ms, 64/64 | 2.43 ms | 4.99 ms | +0.000 ms | 2.9 s | 0.00 ms | 2.00 ms/s | auto 4.82 ms, lateness +0.18 ms |
| 12 ms, 256/128, +200 ppm | 7.08 ms | 12.00 ms | −0.001 ms | 6.4 s | 0.00 ms | 2.00 ms/s | auto 11.83 ms, +0.17 ms |
| 30 ms, 64/512, 0.3 ms jitter | 17.20 ms | 29.99 ms | −0.001 ms | 15.4 s | 0.00 ms | 2.00 ms/s | auto 29.84 ms, +0.16 ms |
| 12 ms, tempo 145 → 97.5 at 28 s, stop 34 s, start 37 s | 7.07 ms | 11.97 ms | −0.002 ms | 6.4 s | 0.00 ms | 2.00 ms/s | auto 11.83 ms, +0.17 ms |

In the last case the auto term did not move after the tempo change or the restart
(0.00 ms), and \|lateness\| stayed ≤ 0.19 ms once the meter's window had refilled.
For about 10 ms after the tempo change, Rack is heard playing what it computed before
it knew of the change (up to 7.1 ms early). That follows from any look-ahead and is
not the loop's doing; the median ignores it. The residual of ≈ 0.17 ms is the 0.3 ms
deadband at work.

VST3 Receive, real time (`rbvst3host --only sync`, 128-frame host blocks at 48 kHz).
`rbprobe send 10 --stamp-bpm 145` is the stamping producer (256-frame blocks, a
Link-free timeline). The host feeds ProcessContext from the same timeline with an
output delay D. Truth is the click times heard at the output plus D:

| Phase | Truth (clicks) | Published | Error |
| --- | --- | --- | --- |
| D 12 ms | 16.855 ms | 16.853 ms | 0.002 ms |
| D 30 ms | 34.835 ms | 34.834 ms | 0.001 ms |
| stopped 3 s | (none) | header value 3.0 s old, so LINK ignores it; parameter `n/a` | |
| restarted, D 5 ms, song position 2 bars off | 9.817 ms | 9.817 ms | 0.000 ms |

Truth − D ≈ 4.8 ms is the receive path, measured from where Receive plays rather than
from its average buffer fill. The full run of `rbvst3host` passes 76/76: the 60
earlier checks plus 16 sync checks. The SDK validator passes 94/0.

Not verified: the Live ppq assumption above, and the closed loop in Rack itself.
The LINK/SEND plumbing builds and runs the same `HostLine` / `BeatMap` /
`AutoOffset` code as the simulator, but no Rack + Live run has happened, because
that would join the production Link session.

### First real run: Rack 2.6.6 Pro + Live 12.4.17 (2026-12-18)

The setup:
- Live is the Link master at 145 BPM, with start/stop sync on.
- In Rack, LINK runs at 4 PPQN into a Count Modula Clock Divider. Its ÷4 output drives a
  VCV Drums Kick, and the raw trigger goes to SEND ch 2.
- In Live, Receive sits on a track and a second track records it (Post FX).
- `tools/gridcheck.py` measures the recorded rising edges against the grid.

Results:
- **Live's own path.** An unwarped audio clip from `tools/make_click.py`, recorded the
  same way, lands at 0.00 to +0.18 ms. Live's recording path adds no meaningful offset,
  which supports the ppq assumption. The first click after a clip launch sits later
  because of Live's clip-edge fade.
- **Rack, before the fixes below.** The click lands at +0.3 to +1.0 ms, median +0.59 ms,
  with ±0.2 ms from beat to beat. Receive measured +0.12 ms, which was inside the old
  0.3 ms deadband, so AUTO had stopped correcting. The beat-to-beat wobble is the old
  offset-only HostLine sawing against Rack's sample-clock drift.
- **Fixes.**
  - HostLine now tracks both offset and rate: a PI loop on the lower envelope of each
    0.5 s window of block-start errors.
  - The AutoOffset deadband went from 0.3 ms to 0.05 ms.
- **Offline simulation of 64/256/512-frame blocks at −300 / 0 / +150 ppm.** The line's
  peak-to-peak jitter is at most 0.067 ms, against up to 1.3 ms for the old filter at
  512/+150 ppm.
- **Core sync scenarios.** The residual after convergence is now 0.01–0.03 ms, against
  0.16–0.19 ms before.
- **Repeated in Live with the fixes** (take Rack REC 0006 / Live REC 0004). The
  reference is Live's own click, as a warped Re-Pitch loop recorded in the same take.
  `gridcheck.py --ref` compares the two beat by beat.
  - Rack minus Live: median +0.068 ms (about 3 samples), sd 0.15 ms, over 58 beats. The
    4th beat of each bar is left out, because Live's loop-wrap crossfade moves its own
    click about 0.8 ms early there.
  - Rack's beat-to-beat spacing: sd 0.061 ms, against ±0.2 ms before the fixes.
  - Measured against a fixed sample grid, both clicks wander together by ±0.3 ms. That is
    Live keeping its grid on Link's host clock while the audio interface runs on its own.

## Rack plugin threading

SEND and RECV open their stream on a plugin-wide worker thread (bus change, retry
once a second after "name in use"). The audio thread holds the same mutex with
`try_lock` only: while the worker reopens, a few frames are skipped (SEND) or output
as silence (RECV), and the audio thread never blocks. Channel-count and sample-rate
changes in SEND use `Sender::setFormat`, which is only atomic stores, directly on the
audio thread. RECV calls `Receiver::process(out, 16, 1, sampleRate)` once per sample.

Level convention: the stream carries floats where ±1.0 is the DAW's full scale; Rack's
±5 V is full scale (SEND ÷ 5, RECV × 5).

## Measured: Rack plugin in a sandboxed Rack Pro (2026-12-18)

`tools/rackhost-e2e.sh`, Rack Pro 2.6.6 VST3 in vcv-lab's rackhost, real time,
48 kHz, 256-frame host blocks, editor closed. The external processes are `rbprobe`
and `linkpeer`; each run measures 35 s.

Audio, `rbprobe loop 1 2` (128-frame blocks) → RECV bus01 → SEND bus02 → `rbprobe`:

| Run | THD+N median / worst | Round trip (click) | RECV latency / ppm (Rack log) | Underruns after settling (probe / RECV) |
| --- | --- | --- | --- | --- |
| 2 | −78.5 / −69.8 dB | 33.3 ms | 19.5 ms / +7.6 | 0 / 0 |
| 4 | −80.3 / −69.6 dB | 28.6 ms | 20.8 ms / +11.6 | 0 / 0 |
| 5 | −75.0 / −64.3 dB | 30.3 ms | 20.2 ms / +30 | 3 / 0 |

These are worse than two rbprobe processes alone (−97 dB median). The harness is the
cause we can see: rackhost paces with `sleep_until` at Windows' default 15.6 ms timer,
so its blocks start 6-7.5 ms late on average (max 9-45 ms) and then come back to back
(the receivers see bursts of 768 = 3 × 256 frames). That jitter moves the drift loop
(±10-35 ppm second to second) and sets the auto margin. A host with a steady audio
callback should behave like the two-process figure; not yet verified in Live.

LINK, `linkpeer` at 128 BPM, 4 PPQN, quantum 4, OFFSET 0, one peer:

| Check | Result |
| --- | --- |
| Peers | Rack log `rackbridge LINK: 1 peer(s)`; linkpeer sees 1 |
| BPM CV out | 0.09311 V → 128.000 BPM (log2(128/120) = 0.09311) |
| Clock rate | 299 edges in 35 s, 8.5346 /s vs 8.5333 expected (+151 ppm) |
| Clock edge vs the peer's grid | mean −0.58 ms, sd 1.6 ms, max 3.7 ms (against rackhost's on-time schedule) |
| 97.5 BPM | BPM CV −0.29956 V = 97.500 BPM, 6.5 edges/s |
| BPM input (8vert 0.415 V) | session and peer go to 160.000 BPM, 10.67 edges/s |

The edge error is measured against rackhost's on-time block schedule (the lower
envelope of the SEND write times); against the late, observed block times it is
+4 to +9 ms, which is rackhost's wake-up lateness.

## Testing

- `core/test`: simulations with two virtual clocks, rates offset by up to ±500 ppm,
  jittery block sizes, producer restart, overrun. Checks lock time, steady ratio
  error, latency and THD+N of a sine through the bridge.
- A cross-process test: two processes on one named stream.
- The Rack modules are tested in a sandbox through vcv-lab's rackhost. Production Rack
  and Live are only touched with permission, and only while closed.
