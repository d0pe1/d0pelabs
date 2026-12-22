// Groover: what a groove from outside (a .agr file, a saved patch) must
// satisfy before makeProfile() sees it. profile() allocates one slot per grid
// step of the loop and scans every note per slot, so an absurd loop length or
// note count would stall or exhaust memory on the thread that loads it.
#ifndef GROOVER_LIMITS_HPP
#define GROOVER_LIMITS_HPP

#include <cmath>

#include "agr.hpp"

namespace groover {

constexpr int kMaxNotes = 4096;
constexpr double kMaxSlots = 4096.0;  // 128 bars of 1/32, 1024 bars of 1/8

enum class GrooveCheck { Ok, NotFinite, TooManyNotes, TooLong };

inline const char* grooveCheckName(GrooveCheck c) {
    switch (c) {
        case GrooveCheck::Ok: return "ok";
        case GrooveCheck::NotFinite: return "not a number";
        case GrooveCheck::TooManyNotes: return "too many notes";
        case GrooveCheck::TooLong: return "loop too long";
    }
    return "ok";
}

// An unknown grid or an empty / negative loop is accepted: the engine plays
// such a groove straight.
inline GrooveCheck checkGroove(const Groove& g) {
    if (!std::isfinite(g.loopStart) || !std::isfinite(g.loopEnd) || !std::isfinite(g.timing) ||
        !std::isfinite(g.random) || !std::isfinite(g.velocity) || !std::isfinite(g.quantize))
        return GrooveCheck::NotFinite;
    if (g.notes.size() > static_cast<std::size_t>(kMaxNotes)) return GrooveCheck::TooManyNotes;
    for (const GrooveNote& n : g.notes)
        if (!std::isfinite(n.time)) return GrooveCheck::NotFinite;
    const double base = gridBeats(g.grid);
    if (base > 0.0 && (g.loopEnd - g.loopStart) / base > kMaxSlots + 0.5) return GrooveCheck::TooLong;
    return GrooveCheck::Ok;
}

} // namespace groover

#endif // GROOVER_LIMITS_HPP
