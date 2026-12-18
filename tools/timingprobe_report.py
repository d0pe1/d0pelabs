"""Summarise the rackbridge Timing Probe log: how far from the 1/16 grid does the host put events?

The probe (vst3/source/rbvst_timingprobe.cpp) appends one line per event to
%TEMP%\\rackbridge-timing-probe.log: kind (N note-on, C CC1, B pitch bend), block size,
sample offset, data, and the event's distance in samples from the nearest 1/16 of the
host's own song position. Only the last session is used unless --all.

    py -3.12 tools/timingprobe_report.py [LOG] [--all]
"""
import argparse
import math
import os
import statistics as st

ap = argparse.ArgumentParser()
ap.add_argument("log", nargs="?", default=os.path.join(os.environ.get("TEMP", "."), "rackbridge-timing-probe.log"))
ap.add_argument("--all", action="store_true", help="every session in the file, not just the last")
a = ap.parse_args()

sessions, cur = [], []
for line in open(a.log, encoding="utf-8"):
    if line.startswith("# session"):
        cur = [line.strip()]
        sessions.append(cur)
    elif line.strip() and not line.startswith("#"):
        cur.append(line.split())
if not sessions:
    raise SystemExit("no sessions in " + a.log)
use = sessions if a.all else sessions[-1:]
rows = [r for s in use for r in s[1:]]
print(use[-1][0], f"({len(rows)} events)")
names = {"N": "note-on", "C": "CC1", "B": "pitch bend"}
for kind in "NCB":
    ev = [r for r in rows if r[0] == kind]
    errs = [float(r[4]) for r in ev if not math.isnan(float(r[4]))]
    if not ev:
        continue
    blocks = sorted({int(r[1]) for r in ev})
    print(f"{names[kind]}: {len(ev)} events, {len(errs)} with a song position, blocks {blocks}")
    if errs:
        within = sum(abs(e) <= 1.0 for e in errs)
        print(f"  error vs 1/16 grid, samples: median {st.median(errs):+.3f}  min {min(errs):+.3f}  max {max(errs):+.3f}"
              f"  sd {st.pstdev(errs):.3f}  |err| <= 1: {within}/{len(errs)}")
        print("  first 16:", " ".join(f"{e:+.2f}" for e in errs[:16]))
