"""Write a reference click WAV: one bar, a 1 ms square pulse starting exactly on each beat.

Played unwarped in Live and recorded next to rackbridge's output, it shows where Live itself
puts a sample-exact source, i.e. Live's own record offset.

    py -3.12 tools/make_click.py OUT.wav [--bpm 145] [--rate 48000] [--beats 4]
"""
import argparse
import struct
import wave

ap = argparse.ArgumentParser()
ap.add_argument("out")
ap.add_argument("--bpm", type=float, default=145.0)
ap.add_argument("--rate", type=int, default=48000)
ap.add_argument("--beats", type=int, default=4)
ap.add_argument("--level", type=float, default=0.8)
a = ap.parse_args()

spb = a.rate * 60.0 / a.bpm
n = int(round(spb * a.beats))
pulse = int(round(a.rate * 0.001))
amp = int(a.level * 32767)
buf = bytearray(n * 4)  # 16-bit stereo, zeros
for b in range(a.beats):
    start = int(round(b * spb))
    for k in range(start, min(n, start + pulse)):
        struct.pack_into("<hh", buf, k * 4, amp, amp)
with wave.open(a.out, "wb") as w:
    w.setnchannels(2)
    w.setsampwidth(2)
    w.setframerate(a.rate)
    w.writeframes(bytes(buf))
print(f"{a.out}: {n} frames, {a.beats} clicks, {spb:.3f} samples/beat")
