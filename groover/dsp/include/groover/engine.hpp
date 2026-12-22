// Groover engine: a ppqn clock plus a reset becomes per-sample trigger /
// gate / accent outputs, with steps of a chosen length moved by a parsed
// Groove (Timing, Random and Velocity amounts, the groove's base grid and
// loop). Quantize amount is ignored.
//
// Beat time is measured in quarters (1.0 = one quarter note) and anchored
// to clock pulses, the way mama64's Ppqn transport anchors it: between
// pulses yNow advances by 1 / (ppqn * period) per sample and never runs
// past the next pulse's position; a pulse jumps yNow forward only. due(w)
// uses a half-pulse look-ahead, so a step shifted earlier than its grid
// point can fire before the pulse that would naively trigger it. After
// 2.5 periods without a pulse the engine times out (gate closed, no
// firing); the next pulse resumes from the next unplayed step, skipping
// by nominal time the steps that fell in the gap instead of catching up.
//
// The profile cache is built only by makeProfile() (setGroove() calls it);
// process() does no allocation, I/O, locks or unbounded loops. A host that
// must not allocate on its audio thread builds a GrooveProfile elsewhere and
// hands it in with setProfile(), which only swaps vectors.
#ifndef GROOVER_ENGINE_HPP
#define GROOVER_ENGINE_HPP

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "agr.hpp"
#include "analysis.hpp"

namespace groover {

struct EngineInput {
    bool clock = false;      // rising edge on the clock input (edge-detected by caller)
    bool resetEdge = false;  // rising edge on the reset input (edge-detected by caller)
};

struct EngineOutput {
    bool trigger = false;    // true only on the single sample a step fires
    bool gate = false;       // high from the fire sample until gateOff
    float accent = 0.f;      // 0..1, valid only on a trigger sample
    bool waiting = false;    // true until the first clock pulse has anchored the grid
};

// A groove prepared for the engine: its grid sampled into slots plus the
// amounts it carries. Built by makeProfile() (allocates), adopted by
// Engine::setProfile() (does not).
struct GrooveProfile {
    std::vector<Slot> slots;
    double baseBeats = 0.0;
    double loopLengthBeats = 0.0;
    double timing = 0.0, random = 0.0, velocity = 0.0, quantize = 0.0;
};

inline GrooveProfile makeProfile(const Groove& g) {
    GrooveProfile p;
    p.slots = profile(g);
    p.baseBeats = gridBeats(g.grid);
    p.loopLengthBeats = g.loopEnd - g.loopStart;
    p.timing = g.timing;
    p.random = g.random;
    p.velocity = g.velocity;
    p.quantize = g.quantize;
    return p;
}

class Engine {
public:
    void setSampleRate(double fs) {
        if (!(fs > 0.0)) return;
        // Rebase durations measured in samples (the last pulse period and
        // any pending clock suppression) at the old rate first, so a
        // physical interval keeps the same duration in samples of the new
        // rate. Beat time itself is rate-independent.
        const double ratio = fs / sampleRate;
        if (pulsePeriod > 0.0) pulsePeriod *= ratio;
        if (suppressUntil > n) {
            suppressUntil = n + static_cast<int64_t>(
                std::lround(double(suppressUntil - n) * ratio));
        }
        sampleRate = fs;
    }

    // A change while the clock runs keeps the beat position reached so far
    // and counts pulses at the new rate from there. (Fix, adapter stage:
    // pulseY() used to be re-read at the new rate from pulse 0, so the beat
    // jumped; going to fewer PPQN burst out the steps it jumped over.)
    void setPpqn(int newPpqn) {
        newPpqn = std::max(1, newPpqn);
        if (newPpqn == ppqn) return;
        const double here = pulseY(pulse);
        ppqn = newPpqn;
        pulseY0 = here - double(pulse) / double(ppqn);
        yNow = std::min(yNow, pulseY(pulse + 1));
    }

    // A change while the clock runs keeps the pending step's place in time:
    // the next step is the first of the new length at or after it. (Fix,
    // adapter stage: the step index used to be kept, so a shorter step put
    // the pending step in the past and the steps in between burst out.)
    void setStepQuarters(double q) {
        if (q > 0.0) {
            if (q != stepQuarters && nextStep > 0) {
                const double pending = double(nextStep) * stepQuarters;
                nextStep = static_cast<int64_t>(std::ceil(pending / q - 1e-9));
            }
            stepQuarters = q;
            nextTimeValid = false;
        }
    }

    void setGroove(const Groove& g) {
        GrooveProfile p = makeProfile(g);
        setProfile(p);
    }

    // Adopts a profile built by makeProfile() without allocating: the
    // engine's previous slots are swapped into `p`, for the caller to free
    // off the audio thread. The profile's amounts become the engine's.
    void setProfile(GrooveProfile& p) {
        slots.swap(p.slots);
        baseBeats = p.baseBeats;
        loopLengthBeats = p.loopLengthBeats;
        timingAmount = p.timing;
        randomAmount = p.random;
        velocityAmount = p.velocity;
        // Quantize is read and kept, but deliberately never applied anywhere
        // in the timing, shifting, or accent logic: Quantize pulls off-grid
        // notes onto the Base grid before the groove applies, and steps
        // made from a clock are on the grid already, so it changes nothing
        // here.
        quantizeAmount = p.quantize;
        nextTimeValid = false;
    }

    // Timing, Random and Velocity amounts in percent, replacing the ones the
    // groove carried (a host's knobs). Only steps not yet played move.
    void setAmounts(double timing, double random, double velocity) {
        if (timing != timingAmount || random != randomAmount) nextTimeValid = false;
        timingAmount = timing;
        randomAmount = random;
        velocityAmount = velocity;
    }

    void setSeed(uint32_t seed) {
        rngState = seed == 0u ? 0x9e3779b9u : seed;
        nextTimeValid = false;
    }

    void setGateFraction(double h) { gateFraction = h; }

    // Beat 0 is the reset sample itself, as in mama64's transport: step 0 fires
    // now (if due) and the grid runs on from here. A clock pulse in the same
    // sample, or one arriving within 1 ms after (the downbeat pulse that comes
    // with the reset, LINK sends both), is the same downbeat and is absorbed.
    // The measured pulse period is kept, so prediction between pulses keeps
    // working at once. (Review fix: the reset used to swallow that pulse and
    // anchor beat 0 one pulse later, shifting the whole bar.)
    // With no clock running (never started, or timed out) a reset only arms:
    // the next pulse, including one in the reset's own sample, is beat 0, and
    // no step fires into silence.
    void reset() {
        gate = false;
        gateEndActive = false;
        nextStep = 0;
        nextTimeValid = false;
        pulse = 0;
        pulseY0 = 0.0;
        yNow = 0.0;
        const bool running = !waiting && !timedOut && lastPulseAt >= 0;
        timedOut = false;
        if (running) {
            lastPulseAt = n;
            waiting = false;
            resetAnchored = true;
            suppressUntil = n + 1 + static_cast<int64_t>(std::ceil(sampleRate * 0.001));
        }
        else {
            lastPulseAt = -1;
            waiting = true;
            resetAnchored = false;
            suppressUntil = n;
        }
    }

    EngineOutput process(const EngineInput& in) {
        EngineOutput out;
        resetAnchored = false;
        if (in.resetEdge) reset();
        const bool gateWas = gate;

        // A pulse in the reset's own sample is the downbeat the reset anchored.
        // The downbeat pulse arriving inside the 1 ms window after a reset is
        // absorbed, but becomes the time reference: the grid runs from the
        // pulse, not from the reset sample.
        if (in.clock && !resetAnchored && n < suppressUntil && !waiting && pulse == 0) lastPulseAt = n;
        const bool clockEdge = in.clock && !resetAnchored && n >= suppressUntil;
        if (clockEdge) {
            handlePulse();
        } else if (!waiting && !timedOut) {
            advanceBeatTime();
        }

        // Gate ends are evaluated before firing in the same sample.
        if (gateEndActive && due(gateOffW)) {
            gate = false;
            gateEndActive = false;
        }

        if (!waiting && !timedOut && due(ensureNextTime())) {
            if (gateWas) {
                // The gate was high on the previous sample: show one low
                // sample first; the step fires on the next sample.
                gate = false;
            } else {
                out.trigger = true;
                out.accent = fireStep();
            }
        }

        out.gate = gate;
        out.waiting = waiting;
        ++n;
        return out;
    }

private:
    static double amount01(double amount) {
        return std::clamp(amount, 0.0, 100.0) / 100.0;
    }

    // Beat time of pulse p.
    double pulseY(int64_t p) const {
        return pulseY0 + double(p) / double(ppqn);
    }

    // Pulse period before any pulse pair has been measured (120 BPM).
    double fallbackPeriod() const {
        return sampleRate * 60.0 / 120.0 / double(ppqn);
    }

    bool due(double w) const {
        if (w <= pulseY(pulse)) return true;
        const double period = pulsePeriod > 0.0 ? pulsePeriod : fallbackPeriod();
        const double dy = period > 0.0 ? 1.0 / (double(ppqn) * period) : 0.0;
        return w < pulseY(pulse + 1) && w <= yNow + 0.5 * dy;
    }

    // Slot for step k, or nullptr when the groove has no usable profile
    // (unknown grid or non-positive span): straight unshifted steps.
    const Slot* slotForStep(int64_t k) const {
        if (slots.empty() || baseBeats <= 0.0 || loopLengthBeats <= 0.0) {
            return nullptr;
        }
        const double pos = std::fmod(double(k) * stepQuarters, loopLengthBeats);
        int idx = static_cast<int>(std::floor(pos / baseBeats + 1e-9));
        idx = std::clamp(idx, 0, static_cast<int>(slots.size()) - 1);
        return &slots[static_cast<std::size_t>(idx)];
    }

    // Shifted fire time of step k. Consumes one xorshift32 draw when the
    // Random amount is non-zero (none when it is zero). The total shift is
    // clamped to half a step, so steps can never cross each other.
    double stepTime(int64_t k) {
        const double nominal = double(k) * stepQuarters;
        const Slot* slot = slotForStep(k);
        if (!slot) return nominal;
        double shift = slot->offset * amount01(timingAmount);
        const double random = amount01(randomAmount);
        if (random > 0.0) {
            uint32_t x = rngState;
            x ^= x << 13;
            x ^= x >> 17;
            x ^= x << 5;
            rngState = x;
            const double u = double(x) / 4294967296.0;  // in [0, 1)
            // Random 100 % moves a step by at most a quarter of the groove's
            // Base grid (16ths at 120 BPM: +-31 ms), so small amounts are the
            // fine jitter a groove's Random is for. Provisional: Ableton does not
            // publish its scale. (Review fix: it was +-1 quarter note at 100 %.)
            shift += (2.0 * u - 1.0) * random * 0.25 * baseBeats;
        }
        shift = std::clamp(shift, -0.5 * stepQuarters, 0.5 * stepQuarters);
        return nominal + shift;
    }

    float stepAccent(int64_t k) const {
        const Slot* slot = slotForStep(k);
        // No groove (or no groove note at this step): nothing to shape it, so
        // the accent stays full. (Review fix: it used to be 0, which muted
        // those steps even at Velocity amount 0.)
        if (!slot || slot->velocity < 0) return 1.f;
        // Amount 0 leaves the accent full, 100 gives exactly the groove
        // note's velocity. The amount is clamped only at 0, not at 100:
        // amounts above 100 push past the groove velocity, clamped only
        // in the resulting accent.
        const double amount = std::max(0.0, velocityAmount) / 100.0;
        const double accent =
            1.0 - amount * (1.0 - double(slot->velocity) / 127.0);
        return static_cast<float>(std::clamp(accent, 0.0, 1.0));
    }

    // The next step's fire time, computed once per step occurrence (the
    // random draw is consumed here, not per sample).
    double ensureNextTime() {
        if (!nextTimeValid) {
            cachedNextTime = stepTime(nextStep);
            nextTimeValid = true;
        }
        return cachedNextTime;
    }

    float fireStep() {
        const double fireTime = ensureNextTime();
        const float accent = stepAccent(nextStep);
        gate = true;
        gateOffW = fireTime + std::clamp(gateFraction, 1e-6, 1.0) * stepQuarters;
        gateEndActive = true;
        ++nextStep;
        nextTimeValid = false;
        return accent;
    }

    void handlePulse() {
        if (waiting) {
            // First pulse: it is pulse 0, beat 0 of the current loop
            // iteration. Step 0 fires on this sample if it is due.
            waiting = false;
            pulse = 0;
            pulseY0 = 0.0;
            yNow = 0.0;
            lastPulseAt = n;
            timedOut = false;
            return;
        }
        const bool wasTimedOut = timedOut;
        if (lastPulseAt >= 0) pulsePeriod = double(n - lastPulseAt);
        ++pulse;
        yNow = std::max(yNow, pulseY(pulse));
        lastPulseAt = n;
        timedOut = false;
        if (wasTimedOut) {
            // Resume from the next unplayed step: steps whose nominal time
            // fell in the gap are skipped, not caught up. Skipping uses
            // nominal times only, so no random draws are consumed.
            while (double(nextStep) * stepQuarters < pulseY(pulse)) {
                ++nextStep;
            }
            nextTimeValid = false;
        }
    }

    void advanceBeatTime() {
        const double period = pulsePeriod > 0.0 ? pulsePeriod : fallbackPeriod();
        if (lastPulseAt >= 0 && period > 0.0 &&
            double(n - lastPulseAt) > 2.5 * period) {
            timedOut = true;
            gate = false;
            gateEndActive = false;
            return;
        }
        if (period > 0.0) {
            yNow = std::min(yNow + 1.0 / (double(ppqn) * period),
                            pulseY(pulse + 1));
        }
    }

    // Control-rate settings.
    double sampleRate = 48000.0;
    int ppqn = 24;
    double stepQuarters = 0.25;
    double gateFraction = 0.5;
    double timingAmount = 0.0, randomAmount = 0.0, velocityAmount = 0.0;
    double quantizeAmount = 0.0;  // kept for inspection only; never applied
    uint32_t rngState = 1;

    // Profile cache, built only in setGroove().
    std::vector<Slot> slots;
    double baseBeats = 0.0;
    double loopLengthBeats = 0.0;

    // Beat-time model state.
    int64_t n = 0;              // samples processed since construction
    int64_t pulse = 0;          // pulses since the grid origin
    double pulseY0 = 0.0;       // beat time of pulse 0
    int64_t lastPulseAt = -1;   // sample index of the last pulse
    double pulsePeriod = 0.0;   // samples between the last two pulses
    double yNow = 0.0;          // current beat-time estimate
    bool waiting = true;        // no pulse has anchored the grid yet
    bool timedOut = false;      // no pulse within 2.5 periods
    int64_t suppressUntil = 0;  // clock edges ignored until this sample
    bool resetAnchored = false; // this sample's reset already placed beat 0

    // Firing and gate state.
    int64_t nextStep = 0;
    double cachedNextTime = 0.0;
    bool nextTimeValid = false;
    bool gate = false;
    bool gateEndActive = false;
    double gateOffW = 0.0;      // beat time at which the gate goes low
};

} // namespace groover

#endif // GROOVER_ENGINE_HPP
