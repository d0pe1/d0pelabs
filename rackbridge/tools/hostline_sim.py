"""Compare HostLine filters on simulated Rack wake-ups (one call per block start).

Wakes are late by an exponential delay (mean 150 us) with 2 % spikes of 0.5-3 ms and
1 % slightly early ones; the sample clock drifts by `ppm` against the host clock.
Prints the line's jitter (sd, peak-to-peak) against the ideal frame times after a
quarter of the run. `old` is the offset-only early-side filter (before 2026-12-18),
`new` mirrors rb::HostLine in core/include/rb/sync.hpp (PI on offset and rate).

    py -3.12 tools/hostline_sim.py
"""
import random
import statistics as st

SR = 48000.0


def run(make, block=256, ppm=150, secs=60, seed=1):
    random.seed(seed)
    us_per = 1e6 / SR * (1 + ppm * 1e-6)
    line, errs, frame, t0 = make(), [], 0, 1e6
    n = int(secs * SR / block)
    for b in range(n):
        ideal = t0 + frame * us_per
        lat = random.expovariate(1 / 150.0) + (random.random() < 0.02) * random.uniform(500, 3000)
        if random.random() < 0.01:
            lat -= random.uniform(0, 80)
        line.block(frame, ideal + lat)
        if b > n // 4:
            errs.append(line.host(frame) - ideal)
        frame += block
    m = st.median(errs)
    d = [e - m for e in errs]
    return st.pstdev(d), max(d) - min(d)


class Old:
    def __init__(self):
        self.base = None

    def block(self, frame, now):
        if self.base is None:
            self.base, self.bf = now, frame
            return
        err = now - self.host(frame)
        self.base += 0.5 * err if err < 0 else 0.0005 * err

    def host(self, frame):
        return self.base + (frame - self.bf) * 1e6 / SR


class New:
    W, KP, KI = 500000.0, 0.25, 0.04

    def __init__(self):
        self.base, self.rate, self.wmin = None, 0.0, None

    def block(self, frame, now):
        if self.base is None:
            self.base, self.bf, self.wstart = now, frame, now
            return
        err = now - self.host(frame)
        self.wmin = err if self.wmin is None else min(self.wmin, err)
        if now - self.wstart >= self.W:
            self.base, self.bf = self.host(frame) + self.KP * self.wmin, frame
            self.rate += self.KI * self.wmin / self.W
            self.wmin, self.wstart = None, now

    def host(self, frame):
        return self.base + (frame - self.bf) * 1e6 / SR * (1 + self.rate)


for name, make in (("old", Old), ("new", New)):
    for block in (64, 256, 512):
        for ppm in (0, 150, -300):
            sd, pp = run(make, block, ppm)
            print(f"{name} block {block:4d} ppm {ppm:+4d}: sd {sd / 1000:.3f} ms  p-p {pp / 1000:.3f} ms")
