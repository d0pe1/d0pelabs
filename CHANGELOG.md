# Changelog

Each module family keeps its own detailed history in its folder: `fdam/CHANGELOG.md`,
`minotaur/CHANGELOG.md`, `racktravox/CHANGELOG.md`, `mama64/CHANGELOG.md`, `rackbridge/CHANGELOG.md`.

## 2.3.0 (2026-12-22)

- New module **MAMA64**: a bass synth and 64-step sequencer with four read positions, locks and
  PRINT 64 ([mama64/README.md](mama64/README.md)).

## 2.2.0 (2026-12-22)

- New module **RACKTRAVOX**: a ten-band vocoder and filter bank with SHIFT, ROUTE, TIME and
  MEMORY ([racktravox/README.md](racktravox/README.md)).
- rackbridge VOICE: polyphony 1-16 with Rotate / Reuse / Reset / MPE / Low → high /
  High → low modes
  ([#2](https://github.com/d0pe1/d0pelabs/issues/2)).
- Manuals: FDAM gets its panel picture and an animated one of it playing; MINOTAUR and
  RACKTRAVOX get animated pictures of patches running in Rack.

## 2.1.1 (2026-12-22)

- rackbridge DAW plug-ins: each has its own window now (Receive, Send, I/O, MIDI). Hosts
  that draw no generic view for VST3 plug-ins, such as FL Studio, showed nothing
  ([#1](https://github.com/d0pe1/d0pelabs/issues/1)). Get it from the release; the Library
  only carries the Rack plugin.
- FDAM and MINOTAUR: the patchbay jacks are centred on their panel areas.

## 2.1.0 (2026-12-21)

Sound modes become parameters: lockable per step, reachable by agents, and mappable or
automatable where they have a panel control. No sound changes; patches and presets play as
before, and 2.0 still opens 2.1 patches.

- FDAM: VCO models, 1>2 interaction, ABUSE algorithm and position, filter model and
  Character are parameters; the orange mode names on the panel are click switches; lock
  lanes can aim at them.
- MINOTAUR: each source's engine and all its settings, and CHARACTER, are parameters. A new
  ENGINE column (panel 52 → 56 HP) has the engine switch and two macro knobs per source,
  with CV jacks; the macros follow the engine. Engines and macros can be locked per step.

## 2.0.0 (2026-12-20)

The first release of the combined plugin. The VCV Library lists one plugin per brand, so the
separate FDAM, MINOTAUR and rackbridge plugins are now modules of one plugin, **d0pe.labs**
(slug `d0pelabs`).

- Modules: FDAM (from FDAM 2.0.1), MINOTAUR (from MINOTAUR 2.1.0, plus MIDI input and the
  RUN button fix from its Unreleased section), and SEND, RECV, LINK, CLOCKS and VOICE (from
  rackbridge).
- Module slugs, parameters and saved settings are unchanged. A patch saved with the old
  plugins names them, though: `tools/migrate_patch.sh` writes a converted copy.
- Factory presets moved to `presets/FDAM/` and `presets/MINOTAUR/`.
- rackbridge's DAW-side VST3 plug-in is unchanged and stays a separate download.
