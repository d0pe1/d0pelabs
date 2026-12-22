"""Writes RACKTRAVOX's factory presets to presets/RACKTRAVOX/*.vcvm (run from the repo root).

Presets carry knobs only, no "data": Rack calls dataFromJson only when a preset has data, so
loading a preset never touches the captured shapes in MEMORY. Parameter IDs and defaults
mirror racktravox/src/Racktravox.cpp (append-only IDs).

    py -3 -I racktravox/tools/make_presets.py
"""
import json
import math
import os

VERSION = "2.2.0"

# Param IDs (racktravox/src/Racktravox.cpp, enum ParamId).
GAIN, HOLD, PROGTRIG, VCO_FREQ, WAVE, PW, MIX, MODE, HISS = range(9)
SHIFT, SHIFT_ATT, RES, LFO_RATE, LFO_AMT, SPREAD = range(9, 15)
TRIG, DECAY, VCA, VOLUME = range(15, 19)
ROUTE_A, ROUTE_B, ROUTE = range(19, 22)
TIME, SYNC, PPQN = range(22, 25)
MEM, ADDR, CAPTURE, SCAN = range(25, 29)
ROUTE_ATT, TIME_ATT, MEM_ATT, SPREAD_ATT = range(29, 33)
LEVEL, DELAY, PAN, LOCK, SRC = 33, 43, 53, 63, 73
N = 83

DEFAULTS = {i: 0.0 for i in range(N)}
DEFAULTS.update({VCO_FREQ: math.log2(261.6256), PW: 1.0, SHIFT_ATT: 1.0, SPREAD: 1.0, DECAY: -1.0, VOLUME: 1.0,
                 ROUTE_B: 4.0, TIME: 1.0, SYNC: 1.0, ROUTE_ATT: 1.0, TIME_ATT: 1.0, MEM_ATT: 1.0, SPREAD_ATT: 1.0})
for i in range(10):
    DEFAULTS[LEVEL + i] = 0.7

# Route presets: 0 DIRECT, 1 MIRROR, 2..10 ROT +1..+9, 11 LOW->ALL. Sources: 0 A, 1 B, 2 NOISE, 3 A+N, 4 B+N, 5 A+B.
VOCODER = {MODE: 1}
LATE_DELAYS = [0, 0, 1, 2, 3, 1, 2, 3, 1, 2]
LATE_PANS = [0, 0, -.6, .6, -.7, .7, -.5, .5, -.4, .4]


def lanes(base, delays=None, pans=None, locks=None, srcs=None, levels=None):
    p = dict(base)
    for i in range(10):
        if delays: p[DELAY + i] = delays[i]
        if pans: p[PAN + i] = pans[i]
        if locks: p[LOCK + i] = locks[i]
        if srcs: p[SRC + i] = srcs[i]
        if levels: p[LEVEL + i] = levels[i]
    return p


PRESETS = {
    "01 Reference 10": {},
    "02 Studio 10": {**VOCODER, MIX: 0.1},
    "03 Late Metal": lanes({**VOCODER, MIX: 0.1}, LATE_DELAYS, LATE_PANS, [1, 1] + [0] * 8, [0] * 7 + [3] * 3),
    "04 Kick Plays the Chord": {**VOCODER, ROUTE_A: 11, RES: 0.3},
    "05 Mirror Choir": {**VOCODER, ROUTE_A: 1, SPREAD: 1.4, RES: 0.5},
    "06 Rotating Formants": {**VOCODER, ROUTE_A: 0, ROUTE_B: 4, ROUTE: 0.5, LFO_RATE: math.log2(0.2), LFO_AMT: 0.3},
    "07 Hiss Consonants": {**VOCODER, HISS: 1, WAVE: 1, PW: (0.25 - 0.01) / 0.49},
    "08 Afterimage (capture first)": {**VOCODER, MEM: 1.0, VCA: 1, DECAY: math.log2(0.35)},
    "09 Resonant Drift": {RES: 0.8, LFO_RATE: math.log2(0.27), LFO_AMT: 1.0},
    "10 Stereo Spread Delays": lanes({**VOCODER, TIME: 0.5}, [0, 0.5, 1, 1.5, 2, 2.5, 3, 3.5, 4, 4],
                                     [(-1) ** i * (0.2 + 0.08 * i) for i in range(10)], [1] + [0] * 9),
}


def main():
    out = os.path.join("presets", "RACKTRAVOX")
    os.makedirs(out, exist_ok=True)
    for name, over in PRESETS.items():
        vals = dict(DEFAULTS)
        vals.update(over)
        doc = {"plugin": "d0pelabs", "model": "RACKTRAVOX", "version": VERSION,
               "params": [{"value": float(vals[i]), "id": i} for i in range(N)]}
        with open(os.path.join(out, name + ".vcvm"), "w", encoding="utf-8", newline="\n") as f:
            json.dump(doc, f, indent=1)
            f.write("\n")
        print("wrote", name)


if __name__ == "__main__":
    main()
