"""Build FDAM's factory presets (../presets/FDAM/*.vcvm at the plugin root).

Usage:
  python tools/make_presets.py defaults SNAPSHOT.json   # refresh tools/fdam_defaults.json
  python tools/make_presets.py build                    # write the presets
  python tools/make_presets.py ops TITLE MODULE_ID DIR   # rack-mcp transactions for one preset

`defaults` reads a rack-mcp get_patch_snapshot (JSON) holding an FDAM and
keeps every parameter's id, name and default value, so presets always list
every parameter (Rack leaves unlisted parameters as they were when a preset
loads). Presets below override by parameter *name*, so they survive id moves.

The sounds are starting points set by numbers, not tuned by ear.
"""
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULTS = os.path.join(HERE, "fdam_defaults.json")
OUT = os.path.join(HERE, "..", "..", "presets", "FDAM")  # the d0pe.labs plugin root

# Module data: models 0 Classic, 1 Phase distortion, 2 Wavefold, 3 Wavetable;
# interaction 0 linear FM, 1 PM, 2 ring, 3 crossfold, 4 shape mod, 5 feedback;
# ABUSE 0 fold, 1 rectify, 2 decimate, 3 crush, 4 comb, 5 slew.
# No "seed": a preset keeps the loading module's own component tolerances.
BASE_DATA = {"vco1Model": 0, "vco2Model": 0, "oversample": 2, "interaction": 0, "abuseAlgo": 0, "abusePost": 0,
             "filterType": 0, "analog": 1, "vcfModes": 3, "lockTargets": [14, 9, 20, 5]}

# A 16-step groove: accents on the quarters, ghosts between.
GROOVE_VEL = [5, 0.8, 2.5, 1.2, 4.5, 0.8, 3, 1.5, 5, 1, 2.5, 3.5, 4.5, 0.8, 3, 2]
TOM_PITCH = [0, 0.5, 0, 1.0, 0, 0.25, 0, 0.58, 0, 0.5, 0, 1.0, 0, 0.25, 0.75, 0.42]


def steps(name, values):
    return {f"Step {i + 1} {name}": v for i, v in enumerate(values)}


KICK = {"VCO decay": 0.15, "VCO 1 EG amount": 0.6, "VCO 1 frequency": -2.5, "VCO 1 shape": 1, "1 -> 2 depth": 0.2,
        "VCO 2 EG amount": 0.4, "VCO 2 frequency": -1.2, "VCO 2 shape": 3, "VCO 1 level": 0.8, "Noise / ext level": 0.15,
        "VCO 2 level": 0.35, "Cutoff": 0.55, "Resonance": 0.3, "VCF decay": 0.25, "VCF EG amount": 0.4,
        "VCA decay": 0.35, "VCO EG curve": -0.7, "Length": 16}

PRESETS = {
    "Classic Kick": (dict(KICK, **steps("velocity", GROOVE_VEL)), {}),
    "Tom Solo": (dict(KICK, **steps("velocity", GROOVE_VEL), **steps("pitch", TOM_PITCH)), {}),
    "Metal Ring": (dict(KICK, **{"VCO 1 frequency": 0.5, "VCO 2 frequency": 1.3, "VCO 2 shape": 4, "1 -> 2 depth": 0.75,
                                 "VCO 1 EG amount": 0.15, "VCO 2 EG amount": 0.2, "VCO 2 level": 0.8, "VCO 1 level": 0.3,
                                 "VCF mode": 2, "Cutoff": 0.62, "Resonance": 0.5, "VCA decay": 0.22, "Noise / ext level": 0.25},
                         **steps("pitch", [0, 0.3, 0.7, 0.1, 0.45, 0, 0.9, 0.2, 0, 0.6, 0.3, 1.1, 0.15, 0.5, 0.8, 0.25]),
                         **steps("velocity", GROOVE_VEL)),
                   {"vco2Model": 3, "interaction": 2}),
    "Neuro Hit": (dict(KICK, **{"VCO 1 frequency": -1.5, "VCO 2 frequency": -1.0, "VCO 2 shape": 3, "1 -> 2 depth": 0.6,
                                "VCO 2 level": 0.7, "Cutoff": 0.6, "Resonance": 0.6, "VCF EG amount": 0.6, "VCF decay": 0.3,
                                "VCA decay": 0.4, "ABUSE amount": 0.5, "ABUSE character": 0.65},
                        **steps("velocity", GROOVE_VEL)),
                  {"vco2Model": 2, "interaction": 5, "abuseAlgo": 0, "abusePost": 1}),
    "Comb Zap": (dict(KICK, **{"VCO 1 frequency": 0, "VCO 1 EG amount": 0.9, "VCO decay": 0.1, "VCO 1 shape": 2.5,
                               "VCO 2 shape": 3, "Cutoff": 0.7, "VCA decay": 0.25, "ABUSE amount": 0.7,
                               "ABUSE character": 0.3, "VCO EG curve": -0.9},
                       **steps("velocity", GROOVE_VEL)),
                 {"vco1Model": 1, "vco2Model": 1, "abuseAlgo": 4, "abusePost": 1}),
    "Crushed Hats": (dict(KICK, **{"VCO 1 level": 0.1, "VCO 2 level": 0.2, "Noise / ext level": 1.0, "VCF mode": 2,
                                   "Cutoff": 0.8, "Resonance": 0.25, "VCF EG amount": 0.0, "VCA decay": 0.12,
                                   "VCO 1 frequency": 2.5, "VCO 2 frequency": 3.2, "ABUSE amount": 0.5,
                                   "ABUSE character": 0.4},
                           **steps("velocity", [4, 1.5, 3, 1.5] * 4),
                           **steps("probability", [1, 0.7, 1, 0.5] * 4),
                           **steps("ratchets", [1, 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 3, 1, 1, 2, 1])),
                     {"abuseAlgo": 3, "abusePost": 1}),
}

# Techno Perc: a rolling percussion part for 145 BPM that leaves the quarters
# to a kick. Off-beat accents, minor-pentatonic pitch moves, ghost notes on 2/6/10
# with probability, a 50 % ratchet fill on 16. Locks: cutoff opens on the accents
# (lane A), VCO 2 goes narrow-pulse on 8 and 12 (lane B), 16 rings longer (lane C).
_ST = 1.0 / 12.0  # a semitone in volts
_gate = [0, 1, 1, 1, 0, 1, 1, 1, 0, 1, 1, 1, 0, 1, 1, 1]
_vel = [0, 1.5, 5, 2.5, 0, 1.4, 4.5, 2.2, 0, 1.6, 5, 2.6, 0, 3, 4.5, 3.2]
_pitch = [0, 0, 0, 3 * _ST, 0, 0, 0, 5 * _ST, 0, 0, 0, 7 * _ST, 0, 3 * _ST, 0, 10 * _ST]
_prob = [1, 0.5, 1, 1, 1, 0.4, 1, 1, 1, 0.6, 1, 1, 1, 0.9, 1, 0.5]
_ratch = [1] * 15 + [3]
_off = -0.1  # a lock knob's "off"
_lockA = [_off, _off, 0.66, _off, _off, _off, 0.62, _off, _off, _off, 0.68, _off, _off, _off, 0.64, _off]
_lockB = [_off] * 7 + [0.9] + [_off] * 3 + [0.9] + [_off] * 4
_lockC = [_off] * 15 + [0.45]
PRESETS["Techno Perc"] = (
    {"VCO decay": 0.12, "VCO EG curve": -0.6, "VCO 1 EG amount": 0.35, "VCO 1 frequency": -1.6, "VCO 1 shape": 1,
     "1 -> 2 depth": 0.18, "Hard sync": 0, "VCO 2 EG amount": 0.2, "VCO 2 frequency": -0.6, "VCO 2 shape": 2.6,
     "VCO 1 level": 0.75, "Noise / ext level": 0.12, "VCO 2 level": 0.35, "Parallel": 0.15, "VCF mode": 0,
     "Cutoff": 0.5, "Resonance": 0.45, "VCF decay": 0.22, "VCF EG amount": 0.45, "Noise / VCF mod": 0.1,
     "VCA EG attack": 0, "VCA decay": 0.28, "Volume": 0.8, "Tempo": 0.38, "Length": 16, "Direction": 0,
     "Address mode": 0, "ABUSE amount": 0.15, "ABUSE character": 0.55,
     **steps("gate", _gate), **steps("velocity", _vel), **steps("pitch", _pitch),
     **steps("probability", _prob), **steps("ratchets", _ratch),
     **{f"Step {i + 1} lock A": v for i, v in enumerate(_lockA)},
     **{f"Step {i + 1} lock B": v for i, v in enumerate(_lockB)},
     **{f"Step {i + 1} lock C": v for i, v in enumerate(_lockC)},
     **{f"Step {i + 1} lock D": _off for i in range(16)}},
    {"abuseAlgo": 0, "abusePost": 0},
)


def preset_values(title):
    """Every parameter's value for one preset: {id: value}."""
    spec = json.load(open(DEFAULTS, encoding="utf-8"))
    by_name = {p["name"]: p for p in reversed(spec["params"])}
    overrides, data = PRESETS[title]
    values = {p["id"]: p["default"] for p in spec["params"]}
    for name, v in overrides.items():
        hit = by_name.get(name) or next((p for p in spec["params"] if p["name"].startswith(name)), None)
        if hit is None:
            raise SystemExit(f"{title}: no parameter named {name!r}")
        values[hit["id"]] = max(hit["min"], min(hit["max"], float(v)))
    return values, dict(BASE_DATA, **data), spec


def ops(title, module_id, out_dir, chunk=28):
    """rack-mcp set_parameter transactions (<= chunk changes each) for a preset."""
    values, data, spec = preset_values(title)
    skip = {p["id"] for p in spec["params"] if p["name"].startswith(("Advance", "Trigger (fire", "Page: cycle"))}
    items = [(i, v) for i, v in sorted(values.items()) if i not in skip]
    os.makedirs(out_dir, exist_ok=True)
    for k in range(0, len(items), chunk):
        part = [{"op": "set_parameter", "module": {"moduleId": module_id}, "paramId": i, "value": v}
                for i, v in items[k:k + chunk]]
        json.dump(part, open(os.path.join(out_dir, f"ops_{k // chunk:02d}.json"), "w"))
    print(f"{len(items)} parameters in {(len(items) + chunk - 1) // chunk} transactions -> {out_dir}; data: {data}")


def refresh_defaults(snapshot_path):
    d = json.load(open(snapshot_path, encoding="utf-8"))
    fdam = next(m for m in d["modules"] if m["modelSlug"] == "FDAM")
    params = [{"id": p["paramId"], "name": p["name"], "default": p["defaultValue"], "min": p["minValue"],
               "max": p["maxValue"]} for p in fdam["params"]]
    json.dump({"version": fdam["pluginVersion"], "params": params}, open(DEFAULTS, "w", encoding="utf-8"), indent=1)
    print(f"{len(params)} parameters -> {DEFAULTS}")


def build():
    spec = json.load(open(DEFAULTS, encoding="utf-8"))
    by_name = {}
    for p in spec["params"]:
        by_name.setdefault(p["name"], p)
    os.makedirs(OUT, exist_ok=True)
    for title, (overrides, data) in PRESETS.items():
        values = {p["id"]: p["default"] for p in spec["params"]}
        for name, v in overrides.items():
            # Names carry hints after the base name ("1 -> 2 depth (the mode ...)"): match the start.
            hit = by_name.get(name) or next((p for p in spec["params"] if p["name"].startswith(name)), None)
            if hit is None:
                raise SystemExit(f"{title}: no parameter named {name!r}")
            values[hit["id"]] = max(hit["min"], min(hit["max"], float(v)))
        preset = {"plugin": "d0pelabs", "model": "FDAM", "version": spec["version"],
                  "params": [{"value": values[i], "id": i} for i in sorted(values)],
                  "data": dict(BASE_DATA, **data)}
        path = os.path.join(OUT, f"{title}.vcvm")
        json.dump(preset, open(path, "w", encoding="utf-8"), indent=1)
        print(f"wrote {path}")


if __name__ == "__main__":
    if len(sys.argv) >= 3 and sys.argv[1] == "defaults":
        refresh_defaults(sys.argv[2])
    elif len(sys.argv) >= 2 and sys.argv[1] == "build":
        build()
    elif len(sys.argv) >= 5 and sys.argv[1] == "ops":
        ops(sys.argv[2], sys.argv[3], sys.argv[4])
    else:
        print(__doc__)
