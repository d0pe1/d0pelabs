"""Writes MAMA64's factory presets to presets/MAMA64/*.vcvm (run from the repo root).

Two kinds, and neither touches transport, the pattern choice or the patterns:
  sound presets  only the voice parameters (IDs 0-25)
  lane presets   only the four lanes and KEEP RESTS (IDs 44-68)
Rack applies just the parameters a preset lists, and these carry no "data", so the
bank in the module stays as it is. Parameter IDs mirror mama64/src/Mama64.cpp
(append-only).

    py -3 -I mama64/tools/make_presets.py
"""
import json
import os

VERSION = "2.3.0"

(TUNE, WAVE, PW, VCOMOD_SRC, VCOMOD_AMT, VCOMOD_DEST, LFO_RATE, LFO_WAVE, MIX, CUTOFF, RES, VCF_MODE,
 VCFMOD_SRC, VCFMOD_AMT, VCFMOD_POL, ATTACK, DECAY, SUSTAIN, VCA_MODE, VOLUME, GLIDE, VCMIX, ACC_VCF,
 ACC_VCA, DRIVE, HP_RETURN) = range(26)
LANE_SRC, LANE_MODE, LANE_LEN, LANE_ROT, LANE_RATE, LANE_FREEZE = 44, 48, 52, 56, 60, 64
KEEP_RESTS = 68
PITCH, ART, ACC, TONE = range(4)

SOUND_DEFAULTS = {TUNE: 0, WAVE: 0, PW: 0.5, VCOMOD_SRC: 0, VCOMOD_AMT: 0, VCOMOD_DEST: 0, LFO_RATE: 0.5,
                  LFO_WAVE: 0, MIX: 0, CUTOFF: 0.36, RES: 0.42, VCF_MODE: 0, VCFMOD_SRC: 0, VCFMOD_AMT: 0.22,
                  VCFMOD_POL: 1, ATTACK: 0, DECAY: 0.42, SUSTAIN: 1, VCA_MODE: 0, VOLUME: 0.8, GLIDE: 0.11,
                  VCMIX: 0.5, ACC_VCF: 0.16, ACC_VCA: 0.3, DRIVE: 0.14, HP_RETURN: 0.5}

SOUNDS = {
    "01 Reference Bass": {},
    "02 Acid Pulse": {WAVE: 1, PW: 0.35, CUTOFF: 0.3, RES: 0.78, VCFMOD_AMT: 0.42, DECAY: 0.3, SUSTAIN: 0,
                      ACC_VCF: 0.32, ACC_VCA: 0.35, DRIVE: 0.45, GLIDE: 0.14},
    "03 Rubber Sub": {CUTOFF: 0.24, RES: 0.15, VCFMOD_AMT: 0.12, DECAY: 0.55, GLIDE: 0.22, ACC_VCF: 0.08,
                      ACC_VCA: 0.2, VOLUME: 0.9},
    "04 Classic HP Pluck": {WAVE: 1, PW: 0.2, VCF_MODE: 1, CUTOFF: 0.42, RES: 0.62, VCFMOD_AMT: 0.3,
                            DECAY: 0.28, SUSTAIN: 0, HP_RETURN: 0.7},
    "05 PWM Drone": {WAVE: 1, VCOMOD_SRC: 1, VCOMOD_DEST: 1, VCOMOD_AMT: 0.35, LFO_RATE: 0.28, VCA_MODE: 1,
                     VCFMOD_SRC: 1, VCFMOD_AMT: 0.1, CUTOFF: 0.45, RES: 0.3, VOLUME: 0.6},
    "06 Noise Snap": {MIX: 0.55, CUTOFF: 0.5, RES: 0.55, VCFMOD_AMT: 0.35, DECAY: 0.22, SUSTAIN: 0,
                      ACC_VCF: 0.25, ACC_VCA: 0.4},
}


def lanes(**over):
    """All four lanes linked (SELF, FOLLOW, length of the pattern), then `over`."""
    p = {}
    for l in range(4):
        p[LANE_SRC + l] = 0
        p[LANE_MODE + l] = 0
        p[LANE_LEN + l] = 0
        p[LANE_ROT + l] = 0
        p[LANE_RATE + l] = 0
        p[LANE_FREEZE + l] = 0
    p[KEEP_RESTS] = 1
    p.update({int(k): v for k, v in over.items()})
    return p


# Sources: 0 SELF, 1 + pattern index (A1 = 1, A2 = 2, ...). Rates: 0 = 1/1, 3 = 3/2.
LANES = {
    "10 Lanes - Linked": lanes(),
    "11 Lanes - Borrowed Hands (ART A2, ACC A3)": lanes(**{str(LANE_SRC + ART): 2, str(LANE_MODE + ART): 1, str(LANE_LEN + ART): 7,
                                                           str(LANE_SRC + ACC): 3, str(LANE_MODE + ACC): 1, str(LANE_LEN + ACC): 5}),
    "12 Lanes - Colours from A4": lanes(**{str(LANE_SRC + TONE): 4, str(LANE_MODE + TONE): 1, str(LANE_LEN + TONE): 8}),
    "13 Lanes - 560 (everything borrowed)": lanes(**{str(LANE_SRC + ART): 2, str(LANE_MODE + ART): 1, str(LANE_LEN + ART): 7,
                                                     str(LANE_SRC + ACC): 3, str(LANE_MODE + ACC): 1, str(LANE_LEN + ACC): 5,
                                                     str(LANE_SRC + TONE): 4, str(LANE_MODE + TONE): 1, str(LANE_LEN + TONE): 8,
                                                     str(LANE_RATE + TONE): 3}),
    "14 Lanes - Rests from ART": lanes(**{str(LANE_SRC + ART): 2, str(LANE_MODE + ART): 1, str(LANE_LEN + ART): 7,
                                          str(KEEP_RESTS): 0}),
}


def write(out, name, params):
    doc = {"plugin": "d0pelabs", "model": "MAMA64", "version": VERSION,
           "params": [{"value": float(v), "id": i} for i, v in sorted(params.items())]}
    with open(os.path.join(out, name + ".vcvm"), "w", encoding="utf-8", newline="\n") as f:
        json.dump(doc, f, indent=1)
        f.write("\n")
    print("wrote", name)


def main():
    out = os.path.join("presets", "MAMA64")
    os.makedirs(out, exist_ok=True)
    for name, over in SOUNDS.items():
        write(out, name, {**SOUND_DEFAULTS, **over})
    for name, p in LANES.items():
        write(out, name, p)


if __name__ == "__main__":
    main()
