# SUBMARINICON changelog

## Unreleased

First version.

### Built in stages

- **Stage 1, time and pitch**: Schmitt edges, the internal clock (absolute sample rounding,
  tempo and rate changes keep the musical phase), the external clock (direct or divided, WAIT),
  PLAY / RESET / held RESET / NEXT, four rhythms with phases, two lanes with ANY / ONE / ALL /
  PARITY, MEET and its forecast; temperaments, the parent and its integer children with
  hysteresis, SEQ jacks; the chord vocabulary, lift, invert, open, drop 2, answers, unison.
  The kit's 320 clock rows and 570 pitches reproduce exactly.
- **Stages 2-3, voices**: the divided group oscillator with the three wave positions and the
  first-sub PWM normal, VA and wavetable engines, the two independent contours, the mixer into
  FDAM's ladder and the shared VCA, the Bass and Stab buses with their own contours, the stereo
  stab filter, the bounded dub echo with THROW, AUTO, CUT and CLEAR. The five study passes
  render in the kit's layout with 10 ms envelope correlation 0.85-0.97 against SUBMARINICON_145.wav.
- **Stage 4, the Rack module**: 60 HP panel, 173 parameters (each slot its own), 26 inputs, 30
  outputs, scenes with undo, the menu settings in the patch.
