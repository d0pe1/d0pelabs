// Groover factory grooves: pure swing, defined here mathematically. No data
// from Ableton's groove library is used or shipped; these are built from the
// swing share alone.
//
// A swing groove has one note pair per two grid steps: the on-beat on the
// pair's start, the off-beat at `share` of the pair (0.5 = straight, 2/3 =
// triplet swing, 0.75 = dotted). Its loop is that one pair. A share above
// 0.75 would put the off-beat further than half a grid step from its grid
// point, where profile() no longer sees it, so 0.75 is the ceiling.
#ifndef GROOVER_FACTORY_HPP
#define GROOVER_FACTORY_HPP

#include <cmath>
#include <cstdio>
#include <string>

#include "agr.hpp"

namespace groover {

// Grid 1 = 8ths, grid 3 = 16ths (agr.hpp gridBeats).
inline Groove makeSwing(int grid, double share) {
    Groove g;
    const double base = gridBeats(grid);
    const double pair = 2.0 * base;
    g.grid = grid;
    g.loopStart = 0.0;
    g.loopEnd = pair;
    g.notes = {{0.0, 127}, {pair * share, 127}};
    g.timing = 100.0;
    char name[48];
    const double pct = share * 100.0;
    if (std::fabs(pct - std::round(pct)) < 1e-9)
        std::snprintf(name, sizeof name, "Swing %s %d%%", grid == 1 ? "8" : "16", int(std::lround(pct)));
    else
        std::snprintf(name, sizeof name, "Swing %s %.1f%%", grid == 1 ? "8" : "16", pct);
    g.name = name;
    return g;
}

struct FactorySwing {
    int grid;
    double share;
};

// Menu order; saved patches hold the groove itself, not this index.
constexpr int kFactoryCount = 14;
inline const FactorySwing& factorySwing(int i) {
    static const FactorySwing list[kFactoryCount] = {
        {1, 0.50}, {1, 0.54}, {1, 0.58}, {1, 0.62}, {1, 2.0 / 3.0}, {1, 0.71}, {1, 0.75},
        {3, 0.50}, {3, 0.54}, {3, 0.58}, {3, 0.62}, {3, 2.0 / 3.0}, {3, 0.71}, {3, 0.75},
    };
    return list[i < 0 ? 0 : (i >= kFactoryCount ? kFactoryCount - 1 : i)];
}

inline Groove factoryGroove(int i) {
    const FactorySwing& f = factorySwing(i);
    return makeSwing(f.grid, f.share);
}

} // namespace groover

#endif // GROOVER_FACTORY_HPP
