# rackbridge — design

Audio and clock between VCV Rack standalone and Ableton Live on one Windows machine,
without a multi-client ASIO driver. GPLv3.

## Why

VB-Matrix VASIO endpoints accept one client each. ASIOLink, which used to share one
endpoint between Rack and Live, no longer works on Windows 11. With rackbridge each
program keeps its own audio device, and audio travels between them in memory.

## Parts

| Part | Where | What |
| --- | --- | --- |
| `rbcore` | `core/include/rb/` | Header-only C++17: shared-memory stream, polyphase windowed-sinc resampler, PI drift controller, `Sender` / `Receiver`. Reusable reference DSP. |
| Rack plugin | `rack/` | Modules: **LINK** (Ableton Link clock), **SEND** and **RECV** (rbcore streams). |
| VST3 plugin | `vst3/` | **rackbridge Receive** and **rackbridge Send** for Live (or any VST3 host). |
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
delay the same way the USAMO and TD-3 offsets do. The plugins report **0** latency to
the host on purpose: a PDC change would desync the outboard rig.

## Clock: LINK module

Uses the Ableton Link SDK (GPLv2+). Inside Rack's `process()` it reads the session
state at the time the sample will be heard: now + output latency (the *offset* knob,
in ms, tuned once). Outputs: clock (PPQN selectable), reset on bar, run gate, beat
phase ramp, bar phase ramp, BPM as CV. Inputs: tempo CV and start/stop (start/stop
sync is optional in Link).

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
