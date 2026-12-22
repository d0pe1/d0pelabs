// Standalone tests for groover::Engine.
//
// All Groove data is built in code (struct literals) or parsed from
// hand-written XML string literals; no .agr files are read. Expected fire
// sample indices are computed independently in this file from the nominal
// beat time plus the groove shift, using the pulse-anchored beat clock of
// the engine contract: pulseY(p) = p / ppqn anchored at the first pulse,
// yNow advances by 1 / (ppqn * period) between pulses (clamped at
// pulseY(pulse + 1)), and a step is due when w <= pulseY(pulse) or
// (w < pulseY(pulse + 1) and w <= yNow + 0.5 / (ppqn * period)). The
// tests never call engine internals to derive expectations; several
// expected samples are also asserted as hand-computed literals. main()
// returns non-zero on any failure and prints "N/N checks passed".

#include <cmath>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

#include "groover/agr.hpp"
#include "groover/analysis.hpp"
#include "groover/engine.hpp"

namespace {

int g_total = 0;
int g_passed = 0;

bool near(double actual, double expected, double tol) {
    return std::fabs(actual - expected) <= tol;
}

} // namespace

#define CHECK(cond)                                                        \
    do {                                                                   \
        ++g_total;                                                         \
        if (cond) {                                                        \
            ++g_passed;                                                    \
        } else {                                                           \
            std::cerr << __FILE__ << ':' << __LINE__ << ": FAIL: " #cond \
                      << '\n';                                             \
        }                                                                  \
    } while (0)

namespace {

// Independent model of the pulse-anchored beat clock (design.md "Timing
// model"). Given the pulse sample schedule, returns the first sample at
// which due(w) is true, or -1 if w is not due by the last pulse. This
// mirrors only the published interpolation rule -- it knows nothing about
// grooves, gates or firing -- so it can serve as an independent oracle
// for the engine's fire samples.
int64_t firstDueSample(double w, const std::vector<int64_t>& pulses, int ppqn,
                       double fs) {
    if (pulses.empty()) return -1;
    int64_t pulse = 0;
    double yNow = 0.0;
    int64_t lastPulseAt = -1;
    double period = 0.0;  // samples between the last two pulses
    bool timedOut = false;
    std::size_t next = 0;  // index of the next pulse to process

    auto pulseY = [&](int64_t p) { return double(p) / double(ppqn); };
    auto effPeriod = [&]() {
        return period > 0.0 ? period : fs * 60.0 / 120.0 / double(ppqn);
    };
    auto due = [&](double ww) {
        if (ww <= pulseY(pulse)) return true;
        const double per = effPeriod();
        const double dy = per > 0.0 ? 1.0 / (double(ppqn) * per) : 0.0;
        return ww < pulseY(pulse + 1) && ww <= yNow + 0.5 * dy;
    };

    for (int64_t n = pulses.front(); n <= pulses.back(); ++n) {
        if (next < pulses.size() && n == pulses[next]) {
            if (lastPulseAt < 0) {
                // First pulse anchors beat 0.
                pulse = 0;
                yNow = 0.0;
                lastPulseAt = n;
                timedOut = false;
            } else {
                period = double(n - lastPulseAt);
                ++pulse;
                yNow = std::max(yNow, pulseY(pulse));
                lastPulseAt = n;
                timedOut = false;
            }
            ++next;
            if (due(w)) return n;
        } else if (!timedOut) {
            const double per = effPeriod();
            if (lastPulseAt >= 0 && per > 0.0 &&
                double(n - lastPulseAt) > 2.5 * per) {
                timedOut = true;  // no firing while timed out
            } else if (per > 0.0) {
                yNow = std::min(yNow + 1.0 / (double(ppqn) * per),
                                pulseY(pulse + 1));
                if (due(w)) return n;
            }
        }
    }
    return -1;
}

struct RunResult {
    std::vector<int64_t> fires;  // absolute sample indices with trigger
    std::vector<float> accents;  // accent at each fire, in fire order
    std::vector<groover::EngineOutput> out;  // indexed by sample - start
};

// Feed an engine with a pulse schedule (and optional reset edges), all in
// absolute sample indices, starting at `start`. Both schedules must be
// sorted ascending.
RunResult runEngine(groover::Engine& eng, const std::vector<int64_t>& pulses,
                    int64_t totalSamples,
                    const std::vector<int64_t>& resets = {}, int64_t start = 0) {
    RunResult r;
    r.out.reserve(static_cast<std::size_t>(totalSamples));
    std::size_t pi = 0, ri = 0;
    for (int64_t n = start; n < start + totalSamples; ++n) {
        groover::EngineInput in;
        if (pi < pulses.size() && pulses[pi] == n) {
            in.clock = true;
            ++pi;
        }
        if (ri < resets.size() && resets[ri] == n) {
            in.resetEdge = true;
            ++ri;
        }
        groover::EngineOutput o = eng.process(in);
        if (o.trigger) {
            r.fires.push_back(n);
            r.accents.push_back(o.accent);
        }
        r.out.push_back(o);
    }
    return r;
}

std::vector<int64_t> pulsesEvery(int64_t period, int64_t count) {
    std::vector<int64_t> v;
    for (int64_t i = 0; i < count; ++i) v.push_back(i * period);
    return v;
}

bool strictlyIncreasing(const std::vector<int64_t>& v) {
    for (std::size_t i = 1; i < v.size(); ++i) {
        if (v[i] <= v[i - 1]) return false;
    }
    return true;
}

groover::Groove makeGroove(int grid, double loopStart, double loopEnd,
                           std::vector<groover::GrooveNote> notes,
                           double timing, double random, double velocity) {
    groover::Groove g;
    g.grid = grid;
    g.loopStart = loopStart;
    g.loopEnd = loopEnd;
    g.notes = std::move(notes);
    g.timing = timing;
    g.random = random;
    g.velocity = velocity;
    return g;
}

groover::Engine makeEngine(double fs, int ppqn, double stepQuarters) {
    groover::Engine eng;
    eng.setSampleRate(fs);
    eng.setPpqn(ppqn);
    eng.setStepQuarters(stepQuarters);
    return eng;
}

// Check that `r` fired exactly at the first-due samples for the given
// shifted fire times (nominal beat time + shift), computed with the
// independent model above.
void expectFires(const RunResult& r, const std::vector<int64_t>& pulses,
                 int ppqn, double fs, const std::vector<double>& fireTimes) {
    CHECK(r.fires.size() == fireTimes.size());
    if (r.fires.size() == fireTimes.size()) {
        for (std::size_t i = 0; i < fireTimes.size(); ++i) {
            const int64_t expected =
                firstDueSample(fireTimes[i], pulses, ppqn, fs);
            CHECK(expected >= 0);
            if (expected >= 0) {
                CHECK(r.fires[i] == expected);
                if (r.fires[i] != expected) {
                    std::cerr << "  step " << i << " fire time "
                              << fireTimes[i] << ": got sample " << r.fires[i]
                              << ", expected " << expected << '\n';
                }
            }
        }
    }
}

// The 16th swing groove of test_agr: grid 3, loop 0..2, off-beats shifted
// +0.02 beats, all velocities 127. Slot offsets are {0, +0.02} alternating.
groover::Groove swingGroove(double timing, double random, double velocity) {
    return makeGroove(3, 0.0, 2.0,
                      {{0.0, 127}, {0.27, 127}, {0.5, 127}, {0.77, 127},
                       {1.0, 127}, {1.27, 127}, {1.5, 127}, {1.77, 127}},
                      timing, random, velocity);
}

// One early off-beat: grid 3, loop 0..1, slot 1 offset -0.02.
groover::Groove earlyGroove(double timing, double random, double velocity) {
    return makeGroove(3, 0.0, 1.0,
                      {{0.0, 127}, {0.23, 127}, {0.5, 127}, {0.75, 127}},
                      timing, random, velocity);
}

// Straight clock, fs=48000, ppqn=24, period 1000 samples: quarter = 24000
// samples, sixteenth steps fire every 6000 samples. No groove set.
void testStraightClock() {
    groover::Engine eng = makeEngine(48000.0, 24, 0.25);
    std::vector<int64_t> pulses = pulsesEvery(1000, 32);  // 0..31000
    RunResult r = runEngine(eng, pulses, 32000);

    CHECK(r.fires == std::vector<int64_t>({0, 6000, 12000, 18000, 24000, 30000}));
    expectFires(r, pulses, 24, 48000.0, {0.0, 0.25, 0.5, 0.75, 1.0, 1.25});
    CHECK(!r.out[0].waiting);  // first pulse anchors beat 0

    // No groove: full accent on each trigger sample, 0 between them (review:
    // missing groove information is neutral, not silent).
    for (std::size_t n = 0; n < r.out.size(); ++n) {
        CHECK(r.out[n].accent == (r.out[n].trigger ? 1.f : 0.f));
    }
    // Trigger is exactly one sample per step.
    for (int64_t i = 0; i < 5; ++i) {
        int count = 0;
        for (int64_t n = i * 6000; n < (i + 1) * 6000; ++n) {
            if (r.out[static_cast<std::size_t>(n)].trigger) ++count;
        }
        CHECK(count == 1);
    }
    // Gate high from the fire sample until gateFraction * stepQuarters
    // (0.125 beats = 3 pulses = 3000 samples) after it.
    CHECK(r.out[0].gate);
    CHECK(r.out[2999].gate);
    CHECK(!r.out[3000].gate);
    CHECK(r.out[6000].gate);
    CHECK(r.out[8999].gate);
    CHECK(!r.out[9000].gate);
}

// Before the first pulse the engine waits and stays silent; a reset with no
// clock running only arms, and the pulse in the reset's own sample is beat 0
// (review: it used to be suppressed, moving beat 0 one pulse later).
void testResetBeforeFirstPulse() {
    groover::Engine eng = makeEngine(48000.0, 24, 0.25);
    std::vector<int64_t> pulses;
    for (int64_t n = 200; n <= 13200; n += 1000) pulses.push_back(n);
    RunResult r = runEngine(eng, pulses, 14000, {10, 200});

    for (std::size_t n = 0; n < 200; ++n) {
        CHECK(r.out[n].waiting);
        CHECK(!r.out[n].trigger);
        CHECK(!r.out[n].gate);
        CHECK(r.out[n].accent == 0.f);
    }
    // The pulse on the same sample as the reset (200) anchors beat 0.
    CHECK(!r.out[200].waiting);
    CHECK(r.out[200].trigger);
    CHECK(r.fires == std::vector<int64_t>({200, 6200, 12200}));
    expectFires(r, pulses, 24, 48000.0, {0.0, 0.25, 0.5});
}

// A reset while the clock runs is beat 0 at once: step 0 fires on the reset
// sample (13000) and the next pulse (14000) is pulse 1 of the new grid.
void testResetMidRun() {
    groover::Engine eng = makeEngine(48000.0, 24, 0.25);
    RunResult r = runEngine(eng, pulsesEvery(1000, 41), 40000, {13000});

    CHECK(r.fires == std::vector<int64_t>({0, 6000, 12000, 13000, 19000,
                                           25000, 31000, 37000}));
    CHECK(!r.out[13000].waiting);
    CHECK(r.out[13000].trigger);
    CHECK(!r.out[12999].trigger);
}

// The usual LINK case: the bar reset and a clock pulse in the same sample,
// 96 PPQN at 120 BPM (a pulse every 250 samples). The pulse is the downbeat:
// the bar starts on that sample, not one pulse later.
void testResetWithPulse96() {
    groover::Engine eng = makeEngine(48000.0, 96, 0.25);
    RunResult r = runEngine(eng, pulsesEvery(250, 121), 30001, {6000});
    CHECK(r.fires == std::vector<int64_t>({0, 6000, 12000, 18000, 24000, 30000}));
}

// The downbeat pulse arriving 20 samples after the reset is absorbed and
// becomes the time reference for the steps after it.
void testResetPulseSlightlyLate() {
    groover::Engine eng = makeEngine(48000.0, 24, 0.25);
    std::vector<int64_t> pulses;
    for (int64_t n = 0; n <= 3000; n += 1000) pulses.push_back(n);
    for (int64_t n = 3020; n <= 15020; n += 1000) pulses.push_back(n);
    RunResult r = runEngine(eng, pulses, 15100, {3000});
    CHECK(r.fires == std::vector<int64_t>({0, 3000, 9020, 15020}));
}

// Random 10 % is a fine jitter: at most a quarter of the 16th Base grid times
// 0.1 (0.00625 beats = 150 samples here), never a whole step.
void testRandomScale() {
    groover::Groove g = swingGroove(0.0, 10.0, 0.0);
    groover::Engine eng = makeEngine(48000.0, 96, 0.25);
    eng.setGroove(g);
    eng.setSeed(12345);
    RunResult r = runEngine(eng, pulsesEvery(250, 96 * 8 + 1), 192001);
    CHECK(r.fires.size() >= 32u);  // the 33rd may be jittered past the window
    int64_t worst = 0;
    for (std::size_t k = 0; k < r.fires.size(); ++k)
        worst = std::max<int64_t>(worst, std::llabs(r.fires[k] - int64_t(k) * 6000));
    CHECK(worst <= 151 && worst > 20);
}

// reset() called directly between process() calls behaves like a resetEdge
// input: beat 0 at once, and the pulse 19 samples later (inside 1 ms) is the
// absorbed downbeat that the following steps count from.
void testDirectReset() {
    groover::Engine eng = makeEngine(48000.0, 24, 0.25);
    RunResult first = runEngine(eng, pulsesEvery(1000, 7), 6001);  // 0..6000
    CHECK(first.fires == std::vector<int64_t>({0, 6000}));

    eng.reset();  // n == 6001; suppressUntil == 6049
    std::vector<int64_t> pulses;
    for (int64_t n = 6020; n <= 13020; n += 1000) pulses.push_back(n);
    RunResult second = runEngine(eng, pulses, 7999, {}, 6001);  // 6001..13999

    CHECK(!second.out[0].waiting);     // sample 6001: beat 0
    CHECK(second.out[0].trigger);      // step 0 fires on the reset
    CHECK(!second.out[19].trigger);    // sample 6020: the absorbed downbeat
    CHECK(second.fires == std::vector<int64_t>({6001, 12020}));
}

// Timing shift late: odd sixteenth steps move +0.02 beats, so step 1 fires
// at 6480 (hand-computed: 0.27 * 24 = 6.48 pulses; pulse 6 at 6000, then
// m = ceil(0.48*1000 - 0.5) = 480 samples into the interval).
void testTimingLate() {
    groover::Engine eng = makeEngine(48000.0, 24, 0.25);
    eng.setGroove(swingGroove(100.0, 0.0, 0.0));
    eng.setGateFraction(0.25);
    std::vector<int64_t> pulses = pulsesEvery(1000, 38);  // 0..37000
    RunResult r = runEngine(eng, pulses, 38000);

    CHECK(r.fires == std::vector<int64_t>(
                         {0, 6480, 12000, 18480, 24000, 30480, 36000}));
    expectFires(r, pulses, 24, 48000.0, {0.0, 0.27, 0.5, 0.77, 1.0, 1.27, 1.5});
    // Velocity amount 0 leaves the accent untouched (full), so every
    // slot (all velocities 127) reports accent 1.
    for (float a : r.accents) CHECK(a == 1.f);
    // Gate of step 1 ends at the first due sample for 0.27 + 0.25*0.25.
    CHECK(firstDueSample(0.3325, pulses, 24, 48000.0) == 7980);
    CHECK(r.out[7979].gate);
    CHECK(!r.out[7980].gate);
}

// Timing shift early: step 1 moves -0.02 beats to 0.23, firing at 5520 --
// before the pulse (6000) that would naively trigger it.
void testTimingEarly() {
    groover::Engine eng = makeEngine(48000.0, 24, 0.25);
    eng.setGroove(earlyGroove(100.0, 0.0, 0.0));
    eng.setGateFraction(0.25);
    std::vector<int64_t> pulses = pulsesEvery(1000, 25);  // 0..24000
    RunResult r = runEngine(eng, pulses, 26000);

    CHECK(r.fires == std::vector<int64_t>({0, 5520, 12000, 18000, 24000}));
    expectFires(r, pulses, 24, 48000.0, {0.0, 0.23, 0.5, 0.75, 1.0});
    CHECK(r.fires.size() >= 2u);
    if (r.fires.size() >= 2u) {
        CHECK(r.fires[1] > 5000);  // after pulse 5
        CHECK(r.fires[1] < 6000);  // before pulse 6
    }
}

// Timing amount scales the slot offset; amounts clamp to [0, 100].
void testTimingAmounts() {
    auto runWithTiming = [](double timing) {
        groover::Engine eng = makeEngine(48000.0, 24, 0.25);
        eng.setGroove(earlyGroove(timing, 0.0, 0.0));
        eng.setGateFraction(0.25);
        return runEngine(eng, pulsesEvery(1000, 13), 13000).fires;
    };
    auto checkSecond = [](const std::vector<int64_t>& fires, int64_t expected) {
        CHECK(fires.size() == 3u);
        if (fires.size() == 3u) {
            CHECK(fires[0] == 0);
            CHECK(fires[1] == expected);
            CHECK(fires[2] == 12000);
        }
    };
    checkSecond(runWithTiming(0.0), 6000);    // no shift
    checkSecond(runWithTiming(50.0), 5760);   // shift -0.01 beats
    checkSecond(runWithTiming(100.0), 5520);  // shift -0.02 beats
    checkSecond(runWithTiming(150.0), 5520);  // clamped to 100
    checkSecond(runWithTiming(-20.0), 6000);  // clamped to 0
    CHECK(firstDueSample(0.24, pulsesEvery(1000, 13), 24, 48000.0) == 5760);
}

// Accent = clamp(1 - (velocityAmount/100) * (1 - v/127), 0, 1) when the
// slot has a note, 0 when it does not. The amount is clamped only at 0, not
// at 100, so amounts above 100 push past the groove velocity. Groove:
// velocities 127, 64, 127, then a slot with no note near it.
void testVelocityAccents() {
    groover::Groove base = makeGroove(3, 0.0, 1.0,
                                      {{0.0, 127}, {0.25, 64}, {0.5, 127}},
                                      0.0, 0.0, 0.0);
    auto runWithVelocity = [&](double amount) {
        groover::Groove g = base;
        g.velocity = amount;
        groover::Engine eng = makeEngine(48000.0, 24, 0.25);
        eng.setGroove(g);
        return runEngine(eng, pulsesEvery(1000, 25), 26000).accents;
    };

    // Amount 0 leaves the accent untouched (full): every noted slot is 1,
    // the no-note slot stays 0.
    auto a0 = runWithVelocity(0.0);
    CHECK(a0.size() == 5u);
    if (a0.size() == 5u) {
        CHECK(a0[0] == 1.f);
        CHECK(a0[1] == 1.f);
        CHECK(a0[2] == 1.f);
        CHECK(a0[3] == 1.f);  // no groove note here: neutral, full
        CHECK(a0[4] == 1.f);
    }

    // Amount 37: velocity 127 -> 1 - 0.37*(1 - 127/127) == 1; velocity 64
    // -> 1 - 0.37*(63/127); no-note slot -> 0.
    auto a37 = runWithVelocity(37.0);
    CHECK(a37.size() == 5u);
    if (a37.size() == 5u) {
        CHECK(near(a37[0], 1.0, 1e-6));
        CHECK(near(a37[1], 1.0 - 0.37 * (63.0 / 127.0), 1e-6));
        CHECK(near(a37[2], 1.0, 1e-6));
        CHECK(a37[3] == 1.f);  // no groove note here: neutral, full
        CHECK(near(a37[4], 1.0, 1e-6));
    }

    // Amount 100: accent == v/127; no-note slot stays 0.
    auto a100 = runWithVelocity(100.0);
    CHECK(a100.size() == 5u);
    if (a100.size() == 5u) {
        CHECK(near(a100[0], 1.0, 1e-6));
        CHECK(near(a100[1], 64.0 / 127.0, 1e-6));
        CHECK(near(a100[2], 1.0, 1e-6));
        CHECK(a100[3] == 1.f);  // no groove note here: neutral, full
        CHECK(near(a100[4], 1.0, 1e-6));
    }

    // Amount above 100 is not clamped: accent =
    // clamp(1 - 1.5*(1 - v/127), 0, 1), so velocity 127 -> 1 and
    // velocity 64 -> 1 - 1.5*(63/127); no-note slot stays 0.
    auto a150 = runWithVelocity(150.0);
    CHECK(a150.size() == 5u);
    if (a150.size() == 5u) {
        CHECK(near(a150[0], 1.0, 1e-6));
        CHECK(near(a150[1], 1.0 - 1.5 * (63.0 / 127.0), 1e-6));
        CHECK(near(a150[2], 1.0, 1e-6));
        CHECK(a150[3] == 1.f);  // no groove note here: neutral, full
        CHECK(near(a150[4], 1.0, 1e-6));
    }

    // Negative amount clamps to 0: same as amount 0, all noted slots 1
    // and the no-note slot 0.
    auto aNeg = runWithVelocity(-20.0);
    CHECK(aNeg.size() == 5u);
    if (aNeg.size() == 5u) {
        CHECK(aNeg[0] == 1.f);
        CHECK(aNeg[1] == 1.f);
        CHECK(aNeg[2] == 1.f);
        CHECK(aNeg[3] == 1.f);  // no groove note here: neutral, full
        CHECK(aNeg[4] == 1.f);
    }
}

// Step finer than the groove grid: with base 0.5, pairs of sixteenth steps
// share one slot (its shift and velocity).
void testStepFinerThanGrid() {
    groover::Groove g = makeGroove(1, 0.0, 2.0,
                                   {{0.0, 100}, {0.53, 101}, {1.0, 102},
                                    {1.47, 103}},
                                   100.0, 0.0, 100.0);
    groover::Engine eng = makeEngine(48000.0, 24, 0.25);
    eng.setGroove(g);
    eng.setGateFraction(0.25);
    std::vector<int64_t> pulses = pulsesEvery(1000, 50);  // 0..49000
    RunResult r = runEngine(eng, pulses, 50000);

    // Steps 0,1 -> slot 0 (offset 0); 2,3 -> slot 1 (+0.03);
    // 4,5 -> slot 2 (0); 6,7 -> slot 3 (-0.03); 8 -> slot 0 again.
    expectFires(r, pulses, 24, 48000.0,
                {0.0, 0.25, 0.53, 0.78, 1.0, 1.25, 1.47, 1.72, 2.0});
    CHECK(r.fires.size() == 9u);
    if (r.fires.size() == 9u) {
        CHECK(r.fires[2] == 12720);
        CHECK(r.fires[6] == 35280);
        CHECK(r.fires[7] == 41280);
    }
    const double expectedAccent[9] = {100.0 / 127, 100.0 / 127, 101.0 / 127,
                                      101.0 / 127, 102.0 / 127, 102.0 / 127,
                                      103.0 / 127, 103.0 / 127, 100.0 / 127};
    CHECK(r.accents.size() == 9u);
    if (r.accents.size() == 9u) {
        for (int i = 0; i < 9; ++i) {
            CHECK(near(r.accents[static_cast<std::size_t>(i)],
                       expectedAccent[i], 1e-6));
        }
    }
}

// Step coarser than the groove grid: with base 0.25 and steps of 0.5, only
// slots 0 and 2 are ever hit; the shifted slots 1 and 3 are unused.
void testStepCoarserThanGrid() {
    groover::Groove g = makeGroove(3, 0.0, 1.0,
                                   {{0.0, 90}, {0.27, 91}, {0.5, 92}, {0.77, 93}},
                                   100.0, 0.0, 100.0);
    groover::Engine eng = makeEngine(48000.0, 24, 0.5);
    eng.setGroove(g);
    std::vector<int64_t> pulses = pulsesEvery(1000, 25);  // 0..24000
    RunResult r = runEngine(eng, pulses, 26000);

    CHECK(r.fires == std::vector<int64_t>({0, 12000, 24000}));
    expectFires(r, pulses, 24, 48000.0, {0.0, 0.5, 1.0});
    CHECK(r.accents.size() == 3u);
    if (r.accents.size() == 3u) {
        CHECK(near(r.accents[0], 90.0 / 127.0, 1e-6));
        CHECK(near(r.accents[1], 92.0 / 127.0, 1e-6));  // slot 2, not slot 1
        CHECK(near(r.accents[2], 90.0 / 127.0, 1e-6));
    }
}

// Loop length (1.5) not a multiple of the step length (0.4): the fmod wrap
// re-anchors the pattern at loop boundaries regardless.
void testLoopLengthMismatch() {
    groover::Groove g = makeGroove(3, 0.0, 1.5,
                                   {{0.0, 100}, {0.27, 101}, {0.5, 102},
                                    {0.77, 103}, {1.0, 104}, {1.27, 105}},
                                   100.0, 0.0, 100.0);
    // Cross-check the hand-derived slot table against profile().
    std::vector<groover::Slot> slots = groover::profile(g);
    CHECK(slots.size() == 6u);
    if (slots.size() == 6u) {
        const double off[6] = {0.0, 0.02, 0.0, 0.02, 0.0, 0.02};
        const int vel[6] = {100, 101, 102, 103, 104, 105};
        for (int i = 0; i < 6; ++i) {
            CHECK(near(slots[static_cast<std::size_t>(i)].offset, off[i], 1e-9));
            CHECK(slots[static_cast<std::size_t>(i)].velocity == vel[i]);
        }
    }

    groover::Engine eng = makeEngine(48000.0, 24, 0.4);
    eng.setGroove(g);
    eng.setGateFraction(0.25);
    std::vector<int64_t> pulses = pulsesEvery(1000, 60);  // 0..59000
    RunResult r = runEngine(eng, pulses, 60000);

    // step: nominal -> slot (fmod(nominal, 1.5) / 0.25) -> fire time
    //  0: 0.0 -> slot 0 -> 0.0
    //  1: 0.4 -> slot 1 -> 0.42
    //  2: 0.8 -> slot 3 -> 0.82
    //  3: 1.2 -> slot 4 -> 1.2
    //  4: 1.6 -> slot 0 (fmod 0.1) -> 1.6
    //  5: 2.0 -> slot 2 (fmod 0.5) -> 2.0
    //  6: 2.4 -> slot 3 (fmod 0.9) -> 2.42
    expectFires(r, pulses, 24, 48000.0, {0.0, 0.42, 0.82, 1.2, 1.6, 2.0, 2.42});
    CHECK(r.fires.size() == 7u);
    if (r.fires.size() == 7u) {
        CHECK(r.fires[1] == 10080);
        CHECK(r.fires[2] == 19680);
        CHECK(r.fires[6] == 58080);
    }
    const double expectedAccent[7] = {100.0 / 127, 101.0 / 127, 103.0 / 127,
                                      104.0 / 127, 100.0 / 127, 102.0 / 127,
                                      103.0 / 127};
    CHECK(r.accents.size() == 7u);
    if (r.accents.size() == 7u) {
        for (int i = 0; i < 7; ++i) {
            CHECK(near(r.accents[static_cast<std::size_t>(i)],
                       expectedAccent[i], 1e-6));
        }
    }
}

// ppqn 48 (period 500) and 96 (period 250) keep the quarter at 24000
// samples; shifted steps land on the same samples as at ppqn 24.
void testPpqn48And96() {
    for (int ppqn : {48, 96}) {
        const int64_t period = ppqn == 48 ? 500 : 250;
        groover::Engine eng = makeEngine(48000.0, ppqn, 0.25);
        std::vector<int64_t> pulses =
            pulsesEvery(period, 31000 / period + 1);
        RunResult r = runEngine(eng, pulses, 32000);
        CHECK(r.fires == std::vector<int64_t>(
                             {0, 6000, 12000, 18000, 24000, 30000}));
        CHECK(r.out[2999].gate);
        CHECK(!r.out[3000].gate);
    }
    {
        groover::Engine eng = makeEngine(48000.0, 48, 0.25);
        eng.setGroove(earlyGroove(100.0, 0.0, 0.0));
        eng.setGateFraction(0.25);
        std::vector<int64_t> pulses = pulsesEvery(500, 25);  // 0..12000
        RunResult r = runEngine(eng, pulses, 13000);
        CHECK(r.fires.size() == 3u);
        if (r.fires.size() >= 2u) CHECK(r.fires[1] == 5520);
        expectFires(r, pulses, 48, 48000.0, {0.0, 0.23, 0.5});
    }
    {
        groover::Engine eng = makeEngine(48000.0, 96, 0.25);
        eng.setGroove(swingGroove(100.0, 0.0, 0.0));
        eng.setGateFraction(0.25);
        std::vector<int64_t> pulses = pulsesEvery(250, 51);  // 0..12500
        RunResult r = runEngine(eng, pulses, 13000);
        CHECK(r.fires == std::vector<int64_t>({0, 6480, 12000}));
        expectFires(r, pulses, 96, 48000.0, {0.0, 0.27, 0.5});
    }
}

// Random amount with a fixed seed: identical seeds replay identical fire
// sequences, different seeds differ, and every shift stays within
// +/-random/100 beats of nominal.
void testRandomDeterminismAndBounds() {
    groover::Groove g = makeGroove(3, 0.0, 1.0,
                                   {{0.0, 127}, {0.25, 127}, {0.5, 127},
                                    {0.75, 127}},
                                   0.0, 50.0, 0.0);
    const int64_t steps = 64;
    // Pulses extend past the run so the bound oracle can evaluate the
    // last step's upper bound (15.75 + 0.125 = pulse 381).
    std::vector<int64_t> pulses = pulsesEvery(1000, 383);  // 0..382000
    auto runSeeded = [&](uint32_t seed) {
        groover::Engine eng = makeEngine(48000.0, 24, 0.25);
        eng.setGroove(g);
        eng.setSeed(seed);
        return runEngine(eng, pulses, 380000).fires;
    };
    std::vector<int64_t> a = runSeeded(42);
    std::vector<int64_t> b = runSeeded(42);
    std::vector<int64_t> c = runSeeded(43);

    CHECK(a.size() == static_cast<std::size_t>(steps));
    CHECK(a == b);   // same seed replays identically
    CHECK(c != a);   // different seed differs
    CHECK(strictlyIncreasing(a));
    CHECK(strictlyIncreasing(c));

    // Random 50 gives a raw shift of (2u-1) * 50/100 = +/-0.5 beats,
    // clamped by the engine to +/-0.5 * stepQuarters = +/-0.125 beats.
    for (int64_t k = 0; k < steps && static_cast<std::size_t>(k) < a.size();
         ++k) {
        const double nominal = double(k) * 0.25;
        const int64_t lo = firstDueSample(nominal - 0.125, pulses, 24, 48000.0);
        // +1 sample: the one-sample gate discipline can defer a fire.
        const int64_t hi = firstDueSample(nominal + 0.125, pulses, 24, 48000.0) + 1;
        CHECK(lo >= 0);
        CHECK(a[static_cast<std::size_t>(k)] >= lo);
        CHECK(a[static_cast<std::size_t>(k)] <= hi);
    }
    bool anyOffGrid = false;
    for (int64_t k = 0; k < steps && static_cast<std::size_t>(k) < a.size();
         ++k) {
        if (a[static_cast<std::size_t>(k)] != k * 6000) anyOffGrid = true;
    }
    CHECK(anyOffGrid);  // Random actually moves steps
}

// Random 100: shifts reach the +/-half-step clamp; bounds hold for the
// first 16 steps (the 17th step may also fire inside the run window).
void testRandomFullAmount() {
    groover::Groove g = makeGroove(3, 0.0, 1.0,
                                   {{0.0, 127}, {0.25, 127}, {0.5, 127},
                                    {0.75, 127}},
                                   0.0, 100.0, 0.0);
    std::vector<int64_t> pulses = pulsesEvery(1000, 101);  // 0..100000
    groover::Engine eng = makeEngine(48000.0, 24, 0.25);
    eng.setGroove(g);
    eng.setSeed(42);
    RunResult r = runEngine(eng, pulses, 100000);

    CHECK(r.fires.size() >= 16u);
    CHECK(strictlyIncreasing(r.fires));
    for (int64_t k = 0; k < 16 && static_cast<std::size_t>(k) < r.fires.size();
         ++k) {
        const double nominal = double(k) * 0.25;
        const int64_t lo = firstDueSample(nominal - 0.125, pulses, 24, 48000.0);
        const int64_t hi = firstDueSample(nominal + 0.125, pulses, 24, 48000.0) + 1;
        CHECK(r.fires[static_cast<std::size_t>(k)] >= lo);
        CHECK(r.fires[static_cast<std::size_t>(k)] <= hi);
    }
}

// Random 0 consumes no draws: a Timing-only run is identical regardless of
// the seed, and the Random-0 run is exactly the Timing-only run.
void testRandomZeroConsumesNoDraws() {
    std::vector<int64_t> pulses = pulsesEvery(1000, 25);
    auto runSeeded = [&](uint32_t seed, double random) {
        groover::Engine eng = makeEngine(48000.0, 24, 0.25);
        eng.setGroove(swingGroove(100.0, random, 0.0));
        eng.setSeed(seed);
        eng.setGateFraction(0.25);
        return runEngine(eng, pulses, 26000).fires;
    };
    std::vector<int64_t> a = runSeeded(7, 0.0);
    std::vector<int64_t> b = runSeeded(999, 0.0);
    CHECK(a == b);  // seed irrelevant when Random == 0
    CHECK(a == std::vector<int64_t>({0, 6480, 12000, 18480, 24000}));
    // The same groove with Random 100 does not replay the Timing-only run.
    CHECK(runSeeded(7, 100.0) != a);
}

// Many loops of the swing groove: every step fires exactly once, in order,
// at its model-computed sample; the gate drops low between fires.
void testManyLoopsNoDoubleFireNoSkip() {
    groover::Engine eng = makeEngine(48000.0, 24, 0.25);
    eng.setGroove(swingGroove(100.0, 0.0, 0.0));
    eng.setGateFraction(0.25);
    std::vector<int64_t> pulses = pulsesEvery(1000, 191);  // 0..190000
    RunResult r = runEngine(eng, pulses, 190000);

    std::vector<double> times;
    for (int k = 0; k < 32; ++k) {
        times.push_back(k * 0.25 + (k % 2 ? 0.02 : 0.0));
    }
    expectFires(r, pulses, 24, 48000.0, times);
    CHECK(r.fires.size() == 32u);
    CHECK(strictlyIncreasing(r.fires));
    for (std::size_t i = 1; i < r.fires.size(); ++i) {
        bool sawLow = false;
        for (int64_t n = r.fires[i - 1] + 1; n < r.fires[i]; ++n) {
            if (!r.out[static_cast<std::size_t>(n)].gate) sawLow = true;
        }
        CHECK(sawLow);
    }

    // Long straight run: 200 steps, each exactly once, on the grid.
    groover::Engine straight = makeEngine(48000.0, 24, 0.25);
    RunResult lr = runEngine(straight, pulsesEvery(1000, 1201), 1200000);
    CHECK(lr.fires.size() == 200u);
    CHECK(strictlyIncreasing(lr.fires));
    if (lr.fires.size() == 200u) {
        CHECK(lr.fires.back() == 199 * 6000);
    }
    bool allOnGrid = true;
    for (std::size_t k = 0; k < lr.fires.size(); ++k) {
        if (lr.fires[k] != static_cast<int64_t>(k) * 6000) allOnGrid = false;
    }
    CHECK(allOnGrid);
}

// Tempo change mid-run: the next pulse re-anchors the period; no step is
// doubled or skipped, and later steps fire at the new spacing.
void testTempoChange() {
    // Faster: period 1000 for five pulses, then 500.
    std::vector<int64_t> fast;
    for (int64_t n = 0; n <= 4000; n += 1000) fast.push_back(n);
    for (int64_t n = 4500; n <= 17500; n += 500) fast.push_back(n);
    groover::Engine eng = makeEngine(48000.0, 24, 0.25);
    RunResult r = runEngine(eng, fast, 18000);
    // Step 1 (pulse 6) now fires at 5000, not 6000; step 2 at 8000.
    CHECK(r.fires == std::vector<int64_t>({0, 5000, 8000, 11000, 14000, 17000}));
    expectFires(r, fast, 24, 48000.0, {0.0, 0.25, 0.5, 0.75, 1.0, 1.25});
    CHECK(strictlyIncreasing(r.fires));

    // Slower: period 1000, then 2000.
    std::vector<int64_t> slow;
    for (int64_t n = 0; n <= 4000; n += 1000) slow.push_back(n);
    for (int64_t n = 6000; n <= 22000; n += 2000) slow.push_back(n);
    groover::Engine eng2 = makeEngine(48000.0, 24, 0.25);
    RunResult r2 = runEngine(eng2, slow, 23000);
    CHECK(r2.fires == std::vector<int64_t>({0, 8000, 20000}));
    expectFires(r2, slow, 24, 48000.0, {0.0, 0.25, 0.5});
    CHECK(strictlyIncreasing(r2.fires));
}

// Clock stop with gateFraction 1.0: the gate stays high through the gap
// (yNow clamps at pulseY(5) = 0.2083 < gateOff 0.25) until the 2.5-period
// timeout closes it at sample 6501.
void testClockStopClosesGate() {
    std::vector<int64_t> pulses = {0, 1000, 2000, 3000, 4000, 12000, 13000};
    groover::Engine eng = makeEngine(48000.0, 24, 0.25);
    eng.setGateFraction(1.0);
    RunResult r = runEngine(eng, pulses, 14000);

    CHECK(r.fires == std::vector<int64_t>({0, 13000}));
    CHECK(r.out[6500].gate);    // 2500 samples after the last pulse
    CHECK(!r.out[6501].gate);   // 2501 > 2.5 * 1000: timeout
    CHECK(!r.out[7000].waiting);
    CHECK(!r.out[12000].trigger);  // resume pulse does not fire step 1
    bool anyInGap = false;
    for (int64_t n = 1; n < 12000; ++n) {
        anyInGap = anyInGap || r.out[static_cast<std::size_t>(n)].trigger;
    }
    CHECK(!anyInGap);
}

// Clock stop: nothing fires during the gap, and the resume pulse picks up
// at the next unplayed step (pulse 6) instead of bursting catch-up fires.
void testClockStopResumeWithoutCatchUp() {
    std::vector<int64_t> pulses;
    for (int64_t n = 0; n <= 4000; n += 1000) pulses.push_back(n);
    for (int64_t n = 12000; n <= 26000; n += 1000) pulses.push_back(n);
    groover::Engine eng = makeEngine(48000.0, 24, 0.25);
    RunResult r = runEngine(eng, pulses, 27000);

    CHECK(r.fires == std::vector<int64_t>({0, 13000, 19000, 25000}));
    expectFires(r, pulses, 24, 48000.0, {0.0, 0.25, 0.5, 0.75});
    CHECK(strictlyIncreasing(r.fires));
    CHECK(!r.out[10000].gate);
    bool anyInGap = false;
    for (int64_t n = 1; n < 13000; ++n) {
        anyInGap = anyInGap || r.out[static_cast<std::size_t>(n)].trigger;
    }
    CHECK(!anyInGap);
}

// Empty or unusable grooves (unknown grid, non-positive span, no notes)
// play straight unshifted steps with full accent.
void testEmptyAndUnknownGridGroove() {
    auto checkStraight = [](const groover::Groove& g) {
        groover::Engine eng = makeEngine(48000.0, 24, 0.25);
        eng.setGroove(g);
        RunResult r = runEngine(eng, pulsesEvery(1000, 25), 26000);
        CHECK(r.fires == std::vector<int64_t>({0, 6000, 12000, 18000, 24000}));
        for (float a : r.accents) CHECK(a == 1.f);
    };
    checkStraight(makeGroove(9, 0.0, 2.0, {{0.0, 127}, {0.27, 127}},
                             100.0, 0.0, 100.0));  // unknown grid
    checkStraight(makeGroove(3, 1.0, 1.0, {{1.0, 127}},
                             100.0, 0.0, 100.0));  // empty span
    checkStraight(makeGroove(-1, 0.0, 2.0, {{0.0, 127}, {0.27, 127}},
                             100.0, 0.0, 100.0));  // default grid
    checkStraight(makeGroove(3, 0.0, 1.0, {}, 100.0, 0.0, 100.0));  // no notes
}

// parseAgr -> setGroove integration: the swing groove parsed from a
// hand-written XML literal grooves the engine exactly like the struct.
void testParseAgrIntegration() {
    const char xml[] =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<Ableton><Groove>\n"
        "  <Name Value=\"Engine swing\"/>\n"
        "  <Clip>\n"
        "    <Loop><LoopStart Value=\"0\"/><LoopEnd Value=\"2\"/></Loop>\n"
        "    <KeyTrack>\n"
        "      <MidiNoteEvent Time=\"0\" Velocity=\"127\"/>\n"
        "      <MidiNoteEvent Time=\"0.27\" Velocity=\"127\"/>\n"
        "      <MidiNoteEvent Time=\"0.5\" Velocity=\"127\"/>\n"
        "      <MidiNoteEvent Time=\"0.77\" Velocity=\"127\"/>\n"
        "      <MidiNoteEvent Time=\"1.0\" Velocity=\"127\"/>\n"
        "      <MidiNoteEvent Time=\"1.27\" Velocity=\"127\"/>\n"
        "      <MidiNoteEvent Time=\"1.5\" Velocity=\"127\"/>\n"
        "      <MidiNoteEvent Time=\"1.77\" Velocity=\"127\"/>\n"
        "    </KeyTrack>\n"
        "  </Clip>\n"
        "  <Grid Value=\"3\"/>\n"
        "  <QuantizationAmount Value=\"100\"/>\n"
        "  <TimingAmount Value=\"100\"/>\n"
        "  <RandomAmount Value=\"0\"/>\n"
        "  <VelocityAmount Value=\"37\"/>\n"
        "</Groove></Ableton>\n";
    groover::Groove g;
    CHECK(groover::parseAgr(xml, g) == groover::AgrError::None);
    CHECK(g.grid == 3);
    CHECK(near(g.quantize, 100.0, 1e-12));
    CHECK(near(g.timing, 100.0, 1e-12));
    CHECK(near(g.velocity, 37.0, 1e-12));

    groover::Engine eng = makeEngine(48000.0, 24, 0.25);
    eng.setGroove(g);
    eng.setGateFraction(0.25);
    std::vector<int64_t> pulses = pulsesEvery(1000, 25);  // 0..24000
    RunResult r = runEngine(eng, pulses, 26000);

    CHECK(r.fires == std::vector<int64_t>({0, 6480, 12000, 18480, 24000}));
    expectFires(r, pulses, 24, 48000.0, {0.0, 0.27, 0.5, 0.77, 1.0});
    CHECK(r.accents.size() == 5u);
    // VelocityAmount 37 with all velocities 127: accent =
    // 1 - 0.37*(1 - 127/127) == 1.
    for (float a : r.accents) CHECK(near(a, 1.0, 1e-6));
}

// Gate fraction: 0.25 ends the gate 1500 samples after the fire; values
// outside (0, 1] clamp -- > 1 makes the gate end coincide with the next
// step, so the one-sample gate discipline defers each fire by one sample;
// 0 clamps to a hair above 0, leaving the gate high only on the fire.
void testGateFraction() {
    {
        groover::Engine eng = makeEngine(48000.0, 24, 0.25);
        eng.setGateFraction(0.25);
        std::vector<int64_t> pulses = pulsesEvery(1000, 13);
        RunResult r = runEngine(eng, pulses, 13000);
        CHECK(r.fires == std::vector<int64_t>({0, 6000, 12000}));
        CHECK(firstDueSample(0.0625, pulses, 24, 48000.0) == 1500);
        CHECK(r.out[1499].gate);
        CHECK(!r.out[1500].gate);
    }
    {
        groover::Engine eng = makeEngine(48000.0, 24, 0.25);
        eng.setGateFraction(2.0);  // clamps to 1.0
        RunResult r = runEngine(eng, pulsesEvery(1000, 19), 19000);
        CHECK(r.fires == std::vector<int64_t>({0, 6001, 12001, 18001}));
        CHECK(!r.out[6000].gate);
        CHECK(r.out[6001].trigger);
        CHECK(r.out[6001].gate);
    }
    {
        groover::Engine eng = makeEngine(48000.0, 24, 0.25);
        eng.setGateFraction(0.0);  // clamps to just above 0
        RunResult r = runEngine(eng, pulsesEvery(1000, 13), 13000);
        CHECK(r.fires == std::vector<int64_t>({0, 6000, 12000}));
        CHECK(r.out[0].gate);
        CHECK(!r.out[1].gate);
        CHECK(r.out[6000].gate);
        CHECK(!r.out[6001].gate);
    }
}

// Quantize amount is a documented no-op: setGroove() reads and keeps
// g.quantize but never applies it. Quantize would pull off-grid notes onto
// the Base grid before the groove applies, but clock-made steps are on the
// grid already. Prove it in the cases that would change if Quantize were
// applied:
//
//  * with Timing 0, Quantize 100 leaves the steps straight;
//  * with Timing 100, Quantize 0 and 100 produce identical fire samples and
//    accents (the swing groove shifts odd steps +0.02 beats, the early
//    groove shifts step 1 -0.02 beats, so Quantize 100 would pull them back
//    onto the grid if it were applied);
//  * with Timing 100, Quantize 100 does NOT pull the off-grid shifted steps
//    onto the grid: step 1 still fires at 6480 (swing, 0.27 beats), not
//    6000, and at 5520 (early, 0.23 beats);
//  * a negative Quantize (-50) has no effect either.
void testQuantizeIgnored() {
    std::vector<int64_t> pulses = pulsesEvery(1000, 25);  // 0..24000
    auto runWithQuantize = [](const groover::Groove& groove, double quantize) {
        groover::Groove g = groove;
        g.quantize = quantize;
        groover::Engine eng = makeEngine(48000.0, 24, 0.25);
        eng.setGroove(g);
        return runEngine(eng, pulsesEvery(1000, 25), 26000);
    };

    // Timing 0: Quantize 100 leaves the steps straight.
    groover::Groove straight = makeGroove(3, 0.0, 1.0,
                                          {{0.0, 127}, {0.27, 127}, {0.5, 127},
                                           {0.77, 127}},
                                          0.0, 0.0, 0.0);
    CHECK(runWithQuantize(straight, 100.0).fires ==
          std::vector<int64_t>({0, 6000, 12000, 18000, 24000}));

    // Timing 100, swing groove (+0.02 on odd steps): Quantize 0 vs 100 give
    // identical fires and accents, and Quantize 100 does not pull the
    // off-grid steps back onto the grid.
    RunResult swingQ0 = runWithQuantize(swingGroove(100.0, 0.0, 0.0), 0.0);
    RunResult swingQ100 = runWithQuantize(swingGroove(100.0, 0.0, 0.0), 100.0);
    CHECK(swingQ100.fires == swingQ0.fires);
    CHECK(swingQ100.accents == swingQ0.accents);
    CHECK(swingQ100.fires ==
          std::vector<int64_t>({0, 6480, 12000, 18480, 24000}));
    expectFires(swingQ100, pulses, 24, 48000.0, {0.0, 0.27, 0.5, 0.77, 1.0});
    if (swingQ100.fires.size() >= 2u) {
        CHECK(swingQ100.fires[1] == 6480);  // 0.27 beats, not 6000
        CHECK(swingQ100.fires[1] != 6000);
    }

    // Timing 100, early groove (step 1 at -0.02): Quantize 0 vs 100 give
    // identical fires and accents, and Quantize 100 does not pull step 1
    // forward onto the grid.
    RunResult earlyQ0 = runWithQuantize(earlyGroove(100.0, 0.0, 0.0), 0.0);
    RunResult earlyQ100 = runWithQuantize(earlyGroove(100.0, 0.0, 0.0), 100.0);
    CHECK(earlyQ100.fires == earlyQ0.fires);
    CHECK(earlyQ100.accents == earlyQ0.accents);
    CHECK(earlyQ100.fires == std::vector<int64_t>({0, 5520, 12000, 18000, 24000}));
    expectFires(earlyQ100, pulses, 24, 48000.0, {0.0, 0.23, 0.5, 0.75, 1.0});
    if (earlyQ100.fires.size() >= 2u) {
        CHECK(earlyQ100.fires[1] == 5520);  // 0.23 beats, not 6000
        CHECK(earlyQ100.fires[1] != 6000);
    }

    // A negative Quantize has no effect either: same fires as Quantize 0,
    // on both grooves.
    CHECK(runWithQuantize(swingGroove(100.0, 0.0, 0.0), -50.0).fires ==
          swingQ0.fires);
    CHECK(runWithQuantize(swingGroove(100.0, 0.0, 0.0), -50.0).accents ==
          swingQ0.accents);
    CHECK(runWithQuantize(earlyGroove(100.0, 0.0, 0.0), -50.0).fires ==
          earlyQ0.fires);
    CHECK(runWithQuantize(earlyGroove(100.0, 0.0, 0.0), -50.0).accents ==
          earlyQ0.accents);
}

// ---- Settings changed while the clock runs (the Rack adapter does this
// whenever a knob or switch moves) ----

// Like runEngine, but calls `hook` once, just before processing sample
// `hookAt`.
template <class F>
RunResult runWithHook(groover::Engine& eng, const std::vector<int64_t>& pulses,
                      int64_t totalSamples, int64_t hookAt, F hook) {
    RunResult r;
    std::size_t pi = 0;
    for (int64_t n = 0; n < totalSamples; ++n) {
        if (n == hookAt) hook();
        groover::EngineInput in;
        if (pi < pulses.size() && pulses[pi] == n) {
            in.clock = true;
            ++pi;
        }
        groover::EngineOutput o = eng.process(in);
        if (o.trigger) {
            r.fires.push_back(n);
            r.accents.push_back(o.accent);
        }
        r.out.push_back(o);
    }
    return r;
}

std::vector<int64_t> firesFrom(const RunResult& r, int64_t from) {
    std::vector<int64_t> v;
    for (int64_t f : r.fires)
        if (f >= from) v.push_back(f);
    return v;
}

// Step length changed mid-run. Spec: the step that was pending keeps its
// place in time (or the first grid point of the new length after it), and
// steps then follow at the new length; nothing already played is replayed and
// no burst of catch-up triggers appears. 48 kHz, 24 PPQN, 1000-sample pulses:
// a quarter is 24000 samples. Steps 0.25 at 0, 6000, 12000 have fired when
// the change comes at 13500; the pending step was beat 0.75 (sample 18000).
void testStepLengthChangeMidRun() {
    const std::vector<int64_t> pulses = pulsesEvery(1000, 60);
    {   // finer: 1/16 -> 1/32. Next fires at 0.75, 0.875, 1.0 ... (every 3000).
        groover::Engine eng = makeEngine(48000.0, 24, 0.25);
        RunResult r = runWithHook(eng, pulses, 40000, 13500, [&] { eng.setStepQuarters(0.125); });
        CHECK(firesFrom(r, 0) == std::vector<int64_t>({0, 6000, 12000, 18000, 21000, 24000, 27000, 30000,
                                                      33000, 36000, 39000}));
    }
    {   // coarser: 1/16 -> 1/8. Beat 0.75 is not on the 1/8 grid: the next is 1.0 (24000), then 1.5.
        groover::Engine eng = makeEngine(48000.0, 24, 0.25);
        RunResult r = runWithHook(eng, pulses, 50000, 13500, [&] { eng.setStepQuarters(0.5); });
        CHECK(firesFrom(r, 0) == std::vector<int64_t>({0, 6000, 12000, 24000, 36000, 48000}));
    }
    {   // to triplets: 1/16 -> 1/8T (1/3 beat). Next grid point at or after 0.75 is 1.0.
        groover::Engine eng = makeEngine(48000.0, 24, 0.25);
        RunResult r = runWithHook(eng, pulses, 50000, 13500, [&] { eng.setStepQuarters(1.0 / 3.0); });
        CHECK(firesFrom(r, 0) == std::vector<int64_t>({0, 6000, 12000, 24000, 32000, 40000, 48000}));
    }
}

// PPQN changed mid-run. Spec: the beat position reached so far is kept, and
// beat time advances at the new pulses-per-quarter from there; no step fires
// twice and none burst. Pulses every 1000 samples throughout; 24 -> 12 PPQN
// at sample 13500 (after pulse 13, beat 13/24). From then on a quarter takes
// 12 pulses = 12000 samples.
void testPpqnChangeMidRun() {
    const std::vector<int64_t> pulses = pulsesEvery(1000, 60);
    groover::Engine eng = makeEngine(48000.0, 24, 0.25);
    RunResult r = runWithHook(eng, pulses, 60000, 13500, [&] { eng.setPpqn(12); });
    const std::vector<int64_t> after = firesFrom(r, 13500);
    CHECK(firesFrom(r, 0).size() >= 3 && firesFrom(r, 0)[2] == 12000);
    // Beat 0.75 is 0.75 - 13/24 = 0.2083 beats after pulse 13 = 2.5 pulses at 12 PPQN:
    // half-way between the pulses at 15000 and 16000.
    CHECK(!after.empty() && after[0] >= 15000 && after[0] <= 16000);
    // Then one step every 3 pulses (0.25 * 12).
    for (std::size_t i = 1; i < after.size(); ++i) CHECK(after[i] - after[i - 1] >= 2990 && after[i] - after[i - 1] <= 3010);
    CHECK(after.size() >= 10);

    // 24 -> 48: beat time slows; the pending step 0.75 is 0.2083 beats = 10 pulses after pulse 13.
    groover::Engine eng2 = makeEngine(48000.0, 24, 0.25);
    RunResult r2 = runWithHook(eng2, pulses, 60000, 13500, [&] { eng2.setPpqn(48); });
    const std::vector<int64_t> after2 = firesFrom(r2, 13500);
    CHECK(!after2.empty() && after2[0] == 23000);
    CHECK(after2.size() >= 2 && after2[1] == 35000);
}

// Sample-rate change mid-run (Rack's engine switching 48 -> 96 kHz). The
// clock keeps its physical tempo, so pulses arrive every 2000 samples of the
// new rate. Spec: steps keep their beat positions; an early-shifted step that
// needs prediction between pulses uses the rescaled period. Schedule: pulses
// 0, 1000, 2000 at 48 kHz; the switch at sample 2500; pulse 3 is 500 old =
// 1000 new samples later (3500), then every 2000.
void testSampleRateChangeMidRun() {
    std::vector<int64_t> pulses = {0, 1000, 2000};
    for (int64_t n = 3500; n <= 3500 + 40 * 2000; n += 2000) pulses.push_back(n);
    groover::Engine eng = makeEngine(48000.0, 24, 0.25);
    eng.setGroove(earlyGroove(100.0, 0.0, 0.0));  // step 1 at 0.23, step 3 at 0.75
    RunResult r = runWithHook(eng, pulses, 60000, 2500, [&] { eng.setSampleRate(96000.0); });
    expectFires(r, pulses, 24, 48000.0, {0.0, 0.23, 0.5, 0.75, 1.0, 1.23});
    // Hand-computed: step 1 at 0.23 = pulse 5 (7500) + 0.52 pulse; the 0.5-sample look-ahead
    // makes it 7500 + 1040.
    CHECK(r.fires.size() >= 2 && r.fires[1] == 8540);
    CHECK(strictlyIncreasing(r.fires));
}

// setAmounts: the knob amounts replace the groove file's. Spec: amounts set
// this way give exactly what a groove carrying the same amounts gives; 0 %
// Timing is straight, and a change mid-run moves only steps not yet played.
void testSetAmounts() {
    const std::vector<int64_t> pulses = pulsesEvery(1000, 50);
    for (double t : {0.0, 37.0, 100.0}) {
        for (double v : {0.0, 100.0}) {
            groover::Engine a = makeEngine(48000.0, 24, 0.25);
            groover::Groove g = swingGroove(t, 0.0, v);
            for (auto& note : g.notes) note.velocity = 64;
            a.setGroove(g);
            RunResult ra = runEngine(a, pulses, 49000);
            groover::Engine b = makeEngine(48000.0, 24, 0.25);
            groover::Groove g0 = swingGroove(5.0, 0.0, 5.0);  // amounts in the file differ
            for (auto& note : g0.notes) note.velocity = 64;
            b.setGroove(g0);
            b.setAmounts(t, 0.0, v);
            RunResult rb = runEngine(b, pulses, 49000);
            CHECK(ra.fires == rb.fires);
            CHECK(ra.accents == rb.accents);
        }
    }
    // 0 % Timing with a groove is exactly the straight grid.
    {
        groover::Engine e = makeEngine(48000.0, 24, 0.25);
        e.setGroove(swingGroove(100.0, 0.0, 0.0));
        e.setAmounts(0.0, 0.0, 0.0);
        RunResult r = runEngine(e, pulses, 49000);
        CHECK(r.fires == std::vector<int64_t>({0, 6000, 12000, 18000, 24000, 30000, 36000, 42000, 48000}));
        for (float acc : r.accents) CHECK(acc == 1.f);
    }
    // 100 % Timing: off-beats +0.02 beats = +480 samples.
    {
        groover::Engine e = makeEngine(48000.0, 24, 0.25);
        e.setGroove(swingGroove(0.0, 0.0, 0.0));
        e.setAmounts(100.0, 0.0, 0.0);
        RunResult r = runEngine(e, pulses, 49000);
        CHECK(r.fires == std::vector<int64_t>({0, 6480, 12000, 18480, 24000, 30480, 36000, 42480, 48000}));
    }
    // Mid-run: straight until 20000, then 100 %. Step 3 (18000) already played straight.
    {
        groover::Engine e = makeEngine(48000.0, 24, 0.25);
        e.setGroove(swingGroove(0.0, 0.0, 0.0));
        RunResult r = runWithHook(e, pulses, 49000, 20000, [&] { e.setAmounts(100.0, 0.0, 0.0); });
        CHECK(r.fires == std::vector<int64_t>({0, 6000, 12000, 18000, 24000, 30480, 36000, 42480, 48000}));
    }
}

// The off-audio-thread hand-over: makeProfile on one thread, setProfile on
// the audio thread. Spec: identical output to setGroove, and setProfile hands
// the engine's previous slots back in the profile it was given (so they are
// freed by the caller, not in process()).
void testProfileHandOver() {
    const std::vector<int64_t> pulses = pulsesEvery(1000, 50);
    groover::Engine a = makeEngine(48000.0, 24, 0.25);
    a.setGroove(swingGroove(100.0, 0.0, 100.0));
    RunResult ra = runEngine(a, pulses, 49000);

    groover::Engine b = makeEngine(48000.0, 24, 0.25);
    groover::GrooveProfile first = groover::makeProfile(earlyGroove(100.0, 0.0, 0.0));
    b.setProfile(first);
    CHECK(first.slots.empty());  // the engine had no slots before
    groover::GrooveProfile p = groover::makeProfile(swingGroove(100.0, 0.0, 100.0));
    CHECK(p.slots.size() == 8);  // grid 1/16 over 2 beats
    b.setProfile(p);
    CHECK(p.slots.size() == 4);  // earlyGroove's four slots came back
    RunResult rb = runEngine(b, pulses, 49000);
    CHECK(ra.fires == rb.fires);
    CHECK(ra.accents == rb.accents);

    // Clearing: an empty profile plays straight.
    groover::GrooveProfile none;
    groover::Engine c = makeEngine(48000.0, 24, 0.25);
    c.setGroove(swingGroove(100.0, 0.0, 0.0));
    c.setProfile(none);
    RunResult rc = runEngine(c, pulses, 49000);
    CHECK(rc.fires == std::vector<int64_t>({0, 6000, 12000, 18000, 24000, 30000, 36000, 42000, 48000}));
}

} // namespace

int main() {
    testResetWithPulse96();
    testResetPulseSlightlyLate();
    testRandomScale();
    testStraightClock();
    testResetBeforeFirstPulse();
    testResetMidRun();
    testDirectReset();
    testTimingLate();
    testTimingEarly();
    testTimingAmounts();
    testVelocityAccents();
    testStepFinerThanGrid();
    testStepCoarserThanGrid();
    testLoopLengthMismatch();
    testPpqn48And96();
    testRandomDeterminismAndBounds();
    testRandomFullAmount();
    testRandomZeroConsumesNoDraws();
    testManyLoopsNoDoubleFireNoSkip();
    testTempoChange();
    testClockStopClosesGate();
    testClockStopResumeWithoutCatchUp();
    testEmptyAndUnknownGridGroove();
    testParseAgrIntegration();
    testGateFraction();
    testQuantizeIgnored();
    testStepLengthChangeMidRun();
    testPpqnChangeMidRun();
    testSampleRateChangeMidRun();
    testSetAmounts();
    testProfileHandOver();

    std::cout << g_passed << '/' << g_total << " checks passed\n";
    return g_passed == g_total ? 0 : 1;
}
