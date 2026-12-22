#ifndef GROOVER_ANALYSIS_HPP
#define GROOVER_ANALYSIS_HPP

#include <cmath>
#include <vector>

#include "agr.hpp"

namespace groover {

struct SwingFit {
    bool isSwing = false;
    double share = 0.5;
    double maxError = 0;
    int onBeats = 0, offBeats = 0;
};

// Fit a two-beat swing model to the notes of `g`. Notes near a pair
// boundary (the on-beats) measure the timing error directly; the remaining
// off-beats are expected to sit at a single share of the pair, and their
// spread around the mean share is the error. An unknown grid yields the
// default (non-swing) result.
inline SwingFit fitSwing(const Groove& g, double tolBeats = 0.002) {
    SwingFit fit;
    const double base = gridBeats(g.grid);
    if (base == 0.0) {
        return fit;
    }
    const double pair = 2.0 * base;
    const double halfBase = base / 2.0;

    // First pass: classify notes and collect off-beat shares, tracking the
    // on-beat errors (distance to the nearest pair boundary).
    std::vector<double> offShares;
    offShares.reserve(g.notes.size());
    for (const GrooveNote& note : g.notes) {
        double p = std::fmod(note.time - g.loopStart, pair);
        if (p < 0.0) {
            p += pair;
        }
        if (p < halfBase || p >= pair - halfBase) {
            ++fit.onBeats;
            const double error = std::min(p, pair - p);
            if (error > fit.maxError) {
                fit.maxError = error;
            }
        } else {
            ++fit.offBeats;
            offShares.push_back(p / pair);
        }
    }

    // Off-beat error is the deviation from the mean share, in beats.
    if (!offShares.empty()) {
        double sum = 0.0;
        for (double share : offShares) {
            sum += share;
        }
        fit.share = sum / static_cast<double>(offShares.size());
        for (double share : offShares) {
            const double error = std::fabs(share - fit.share) * pair;
            if (error > fit.maxError) {
                fit.maxError = error;
            }
        }
    }

    fit.isSwing = fit.offBeats > 0 && fit.maxError <= tolBeats;
    return fit;
}

struct Slot {
    double offset = 0;
    int velocity = -1;
};

// Sample `g` on its grid: one Slot per grid point in [loopStart, loopEnd),
// holding the offset and velocity of the nearest note within half a grid
// step (inclusive; the first note wins a distance tie), or {0, -1} when no
// note is close enough. An unknown grid or a non-positive span yields an
// empty vector.
inline std::vector<Slot> profile(const Groove& g) {
    const double base = gridBeats(g.grid);
    if (base == 0.0) {
        return {};
    }
    const long n = std::lround((g.loopEnd - g.loopStart) / base);
    if (n <= 0) {
        return {};
    }

    std::vector<Slot> slots;
    slots.reserve(static_cast<std::size_t>(n));
    const double halfBase = base / 2.0;
    for (long k = 0; k < n; ++k) {
        const double gridPoint = g.loopStart + static_cast<double>(k) * base;
        Slot slot;
        double bestDistance = 0.0;
        bool found = false;
        for (const GrooveNote& note : g.notes) {
            const double distance = std::fabs(note.time - gridPoint);
            if (distance <= halfBase && (!found || distance < bestDistance)) {
                found = true;
                bestDistance = distance;
                slot.offset = note.time - gridPoint;
                slot.velocity = note.velocity;
            }
        }
        slots.push_back(slot);
    }
    return slots;
}

} // namespace groover

#endif // GROOVER_ANALYSIS_HPP
