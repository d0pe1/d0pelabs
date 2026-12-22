# MAMA64 changelog

## 2.3.0 (2026-12-22)

First release, in d0pe.labs 2.3.0.

### Built in stages

- **Stages 0-2**: the design brief and study (the study's WAV reproduces bit for bit); the
  transport (internal, PPQN, single advance, address; RUN, RESET, HOLD; swing; ties, glides,
  ratchets; clock out) and the voice.
- **Stages 3-4**: 64 patterns, four read positions with donors, locks, conditions, probability,
  Reference 32; PRINT 64 with audition, store and undo. All four passes of the design study come
  out of the engine with identical events.
- **Stage 5**: the 56 HP Rack module, step editor, patch storage, eleven factory presets, the
  manual. Fixed while testing it: a sample-rate change halved the tempo (the beat clock was
  re-anchored at the new rate instead of the old).
