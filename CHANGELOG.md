# Changelog

Each module family keeps its own detailed history in its folder: `fdam/CHANGELOG.md`,
`minotaur/CHANGELOG.md`, `rackbridge/CHANGELOG.md`.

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
