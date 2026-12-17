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

## Testing

- `core/test`: simulations with two virtual clocks, rates offset by up to ±500 ppm,
  jittery block sizes, producer restart, overrun. Checks lock time, steady ratio
  error, latency and THD+N of a sine through the bridge.
- A cross-process test: two processes on one named stream.
- The Rack modules are tested in a sandbox through vcv-lab's rackhost. Production Rack
  and Live are only touched with permission, and only while closed.
