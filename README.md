# d0pe.labs

VCV Rack 2 modules by d0pe.labs, in one plugin (slug `d0pelabs`):

| Module | What it is | Manual |
| --- | --- | --- |
| **FDAM** | An analog-style percussion voice with a 16-step sequencer: two oscillators with four models each (wavetables from WAV files included), six cross-modulation modes, a multimode filter, three envelopes, an ABUSE destruction stage, probability, ratchets and parameter locks. | [fdam/docs/MANUAL.md](fdam/docs/MANUAL.md) |
| **MINOTAUR** | A dual-register generative instrument: two mutating gate+voltage sequencers with play and write heads, CORRUPT, chaining into shared memory; probability, ratchets, glide, conditions and locks per step; VA, FM, modal and wavetable sources, a wavefolder and a state-variable filter in three orders, analog character, MIDI input. | [minotaur/README.md](minotaur/README.md) |
| **RACKTRAVOX** | A ten-band vocoder and filter bank: a program signal's ten envelopes play a carrier through ten movable filters, with SHIFT, two morphing routes, per-band control delays synced to a clock (TIME), sixteen captured envelope shapes (MEMORY), stereo placement and poly band buses. | [racktravox/README.md](racktravox/README.md) |
| **MAMA64** | A monophonic bass synth and 64-step sequencer: one oscillator with saw and pulse, a ladder filter, accent and glide; four read positions (pitch, articulation, accent, colour) that can borrow from 64 patterns, step locks, swing, and PRINT 64, which keeps the last phrase you heard as an editable pattern. *New in 2.3.0.* | [mama64/README.md](mama64/README.md) |
| **SUBMARINICON** | A dub chord instrument on a subharmonic architecture: two parents with integer-divided children, four clock dividers into two step lanes with ANY / ONE / ALL logic, six slots that each pick an engine, a chord and what strikes it, a centred bass, stereo stabs and a throwable ping-pong echo. *Unreleased.* | [submarinicon/README.md](submarinicon/README.md) |
| **GROOVER** | Groove from a clock: a steady 1-96 PPQN clock and a reset become a grooved step trigger, gate and accent, shaped by an Ableton .agr groove you load from your own disk (Timing, Random and Velocity amounts with CV) or by one of fourteen built-in swing grooves. No Ableton data ships with it. *Unreleased.* | [groover/README.md](groover/README.md) |
| **SEND, RECV, LINK, CLOCKS, VOICE** (rackbridge) | Audio, MIDI and Ableton Link clock between a standalone VCV Rack and a DAW, through shared memory; the DAW side is a VST3 plug-in (Windows), in the [release](https://github.com/d0pe1/d0pelabs/releases/latest) bundle. | [rackbridge/docs/MANUAL.md](rackbridge/docs/MANUAL.md) |

MINOTAUR's sequencer starts from the published functional description of the Moog Labyrinth,
RACKTRAVOX from that of the Moog Spectravox, MAMA64 from that of the Moog Mother-32,
SUBMARINICON from that of the Moog Subharmonicon. None is
affiliated with or endorsed by Moog Music; no Moog code, firmware, circuits or artwork are used.
GROOVER reads Ableton .agr groove files you already have; it ships no Ableton grooves or data
taken from them, and d0pe.labs is not affiliated with Ableton.

## Install

**[INSTALL.md](INSTALL.md)** has the steps. In short:

- **Rack plugin:** from the [VCV Library](https://library.vcvrack.com/d0pelabs), or the
  `.vcvplugin` for your system from the
  [latest release](https://github.com/d0pe1/d0pelabs/releases/latest) into Rack's plugins
  folder (Help > Open user folder > plugins-*), then restart Rack.
- **DAW plug-ins** (rackbridge Receive, Send, MIDI, I/O; Windows): the
  `d0pelabs-<version>-windows.zip` bundle on the same release holds `rackbridge.vst3`;
  copy it into `C:\Program Files\Common Files\VST3\`. Only SEND, RECV and VOICE need them.

**Coming from the separate FDAM, MINOTAUR or rackbridge plugins?** They were merged here in
December 2026 (the VCV Library lists one plugin per brand). The modules are the same, but a
saved patch names the plugin, so old patches look for "FDAM", "MINOTAUR" or "rackbridge".
`tools/migrate_patch.sh` writes a converted copy of a patch (it never changes the original);
the old plugins can stay installed side by side while you convert.

## Bugs, ideas, questions

Please [open an issue](https://github.com/d0pe1/d0pelabs/issues/new/choose): a bug, a
sound or feature you'd like, or a question about how something works. Short reports are
welcome; a small patch (.vcv) that shows the problem helps most.

## Build

```sh
git submodule update --init --recursive rackbridge/third_party/link
make RACK_DIR=<path to Rack-SDK>          # build
make RACK_DIR=<path to Rack-SDK> dist     # dist/d0pelabs-<version>-<platform>.vcvplugin
```

Each module family keeps its own DSP, tests and tools in its folder (`fdam/`, `minotaur/`,
`rackbridge/`), with its full history: this repository was put together from
[d0pe1/FDAM](https://github.com/d0pe1/FDAM), [d0pe1/MINOTAUR](https://github.com/d0pe1/MINOTAUR)
and [d0pe1/rackbridge](https://github.com/d0pe1/rackbridge) with `git subtree`. The shared
plugin code (init, panel text) is in `src/`, the factory presets in `presets/<module>/`.

## License

GPL-3.0-or-later. rackbridge uses Ableton Link (GPL-2.0-or-later) and, for its VST3 plug-in,
the Steinberg VST3 SDK (see `rackbridge/README.md`).
