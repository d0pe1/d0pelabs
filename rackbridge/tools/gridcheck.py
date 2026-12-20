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
ap.add_argument("--ref", help="a take recorded at the same time (same start) whose edges are the grid: "
                "prints this file's edges minus the reference's, beat by beat")
ap.add_argument("--ref-channel", type=int, default=0)
a = ap.parse_args()


def read_samples(path, channel):
    """One channel of a PCM or 32-bit float WAV (Rack's capture files are float)."""
    data = open(path, "rb").read()
    fmt, pos = None, 12
    while pos + 8 <= len(data):
        cid, size = data[pos:pos + 4], int.from_bytes(data[pos + 4:pos + 8], "little")
        body = data[pos + 8:pos + 8 + size]
        if cid == b"fmt ":
            tag, ch, sr = int.from_bytes(body[0:2], "little"), int.from_bytes(body[2:4], "little"), int.from_bytes(body[4:8], "little")
            bits = int.from_bytes(body[14:16], "little")
            if tag == 0xFFFE:  # WAVE_FORMAT_EXTENSIBLE: the sub-format's first two bytes
                tag = int.from_bytes(body[24:26], "little")
            fmt = (tag, ch, sr, bits // 8)
        elif cid == b"data" and fmt:
            tag, ch, sr, sw = fmt
            n = len(body) // (ch * sw)
            if tag == 3:
                import struct
                x = list(struct.unpack_from(f"<{n * ch}f", body))[channel::ch]
            else:
                scale = float(1 << (8 * sw - 1))
                x = [int.from_bytes(body[(k * ch + channel) * sw:(k * ch + channel + 1) * sw], "little", signed=True) / scale
                     for k in range(n)]
            return sr, x
        pos += 8 + size + (size & 1)
    raise SystemExit("no fmt/data chunk in " + path)


def read_edges(path, channel):
    sr, x = read_samples(path, channel)
    n = len(x)
    th = max(x) / 2
    return sr, [k - 1 + (th - x[k - 1]) / (x[k] - x[k - 1]) for k in range(1, n) if x[k] > th >= x[k - 1]]


sr, edges = read_edges(a.wav, a.channel)
spb = sr * 60.0 / a.bpm
edges = [e for e in edges if round(e / spb) >= a.skip_beats]
if not edges:
    raise SystemExit("no edges found")
if a.ref:
    rsr, ref = read_edges(a.ref, a.ref_channel)
    byBeat = {round(e / spb): e for e in ref if round(e / spb) >= a.skip_beats}
    diffs = [((e - byBeat[round(e / spb)]) / sr * 1000, round(e / spb)) for e in edges if round(e / spb) in byBeat]
    if not diffs:
        raise SystemExit("no beats in common with the reference")
    d = [x for x, _ in diffs]
    print(f"vs reference {a.ref} (ch {a.ref_channel}): {len(d)} beats in common")
    print("this - ref ms:", " ".join(f"{x:+.3f}" for x in d))
    print(f"median {st.median(d):+.3f} ms, min {min(d):+.3f}, max {max(d):+.3f}, sd {st.pstdev(d):.3f}")
    raise SystemExit(0)
offs = [(e - round(e / spb) * spb) / sr * 1000 for e in edges]
gaps = [(b - c - spb) / sr * 1000 for c, b in zip(edges, edges[1:])]
print(f"{a.wav}: ch {a.channel}, {sr} Hz, {len(edges)} edges")
print("offsets ms:", " ".join(f"{o:+.2f}" for o in offs))
print(f"offset median {st.median(offs):+.3f} ms, min {min(offs):+.3f}, max {max(offs):+.3f}")
if gaps:
    print(f"spacing error: sd {st.pstdev(gaps):.3f} ms, worst {max(gaps, key=abs):+.3f} ms")
