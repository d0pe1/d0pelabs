"""Measure where pulse edges land against the beat grid in a recorded WAV.

The file must start on a beat (Live session recordings launched on the bar do). For each
rising edge through half the channel's peak (sub-sample interpolated) it prints the offset
from the nearest beat, then median / range and the beat-to-beat spacing error.

    py -3.12 tools/gridcheck.py TAKE.wav [--bpm 145] [--channel 1] [--skip-beats 0]
"""
import argparse
import statistics as st
import wave

ap = argparse.ArgumentParser()
ap.add_argument("wav")
ap.add_argument("--bpm", type=float, default=145.0)
ap.add_argument("--channel", type=int, default=1, help="0 = left, 1 = right")
ap.add_argument("--skip-beats", type=int, default=0, help="ignore edges before this beat")
a = ap.parse_args()

with wave.open(a.wav) as w:
    n, ch, sw, sr = w.getnframes(), w.getnchannels(), w.getsampwidth(), w.getframerate()
    raw = w.readframes(n)
scale = float(1 << (8 * sw - 1))
x = [int.from_bytes(raw[(k * ch + a.channel) * sw:(k * ch + a.channel + 1) * sw], "little", signed=True) / scale
     for k in range(n)]
spb = sr * 60.0 / a.bpm
th = max(x) / 2
edges = [k - 1 + (th - x[k - 1]) / (x[k] - x[k - 1]) for k in range(1, n) if x[k] > th >= x[k - 1]]
edges = [e for e in edges if round(e / spb) >= a.skip_beats]
if not edges:
    raise SystemExit("no edges found")
offs = [(e - round(e / spb) * spb) / sr * 1000 for e in edges]
gaps = [(b - c - spb) / sr * 1000 for c, b in zip(edges, edges[1:])]
print(f"{a.wav}: ch {a.channel}, {sr} Hz, {len(edges)} edges")
print("offsets ms:", " ".join(f"{o:+.2f}" for o in offs))
print(f"offset median {st.median(offs):+.3f} ms, min {min(offs):+.3f}, max {max(offs):+.3f}")
if gaps:
    print(f"spacing error: sd {st.pstdev(gaps):.3f} ms, worst {max(gaps, key=abs):+.3f} ms")
