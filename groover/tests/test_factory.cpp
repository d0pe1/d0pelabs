// Tests for groover/factory.hpp (the swing grooves we ship) and
// groover/limits.hpp (what a loaded groove must satisfy). Expectations come
// from the definition of swing: the off-beat of each two-step pair sits at
// `share` of the pair, so its shift is (2 * share - 1) grid steps. Engine fire
// samples are hand-computed at 48 kHz, 24 PPQN, a pulse every 1000 samples
// (a quarter = 24000 samples, so a shift of x beats = 24000 x samples).
// main() returns non-zero on any failure and prints "N/N checks passed".

#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

#include "groover/agr.hpp"
#include "groover/analysis.hpp"
#include "groover/engine.hpp"
#include "groover/factory.hpp"
#include "groover/limits.hpp"

namespace {
int g_total = 0;
int g_passed = 0;
}

#define CHECK(cond)                                                                   \
    do {                                                                              \
        ++g_total;                                                                    \
        if (cond) ++g_passed;                                                         \
        else std::cerr << __FILE__ << ':' << __LINE__ << ": FAIL: " #cond << '\n';    \
    } while (0)

namespace {

using groover::Groove;

std::vector<int64_t> run(const Groove* g, double stepQuarters, int64_t samples, double timingOverride = -1.0,
                         int64_t resetAt = -1) {
    groover::Engine e;
    e.setSampleRate(48000.0);
    e.setPpqn(24);
    e.setStepQuarters(stepQuarters);
    if (g) e.setGroove(*g);
    if (timingOverride >= 0.0) e.setAmounts(timingOverride, 0.0, 0.0);
    std::vector<int64_t> fires;
    for (int64_t n = 0; n < samples; ++n) {
        groover::EngineInput in;
        in.clock = n % 1000 == 0;
        in.resetEdge = n == resetAt;
        if (e.process(in).trigger) fires.push_back(n);
    }
    return fires;
}

// The list: 8ths then 16ths, each at 50, 54, 58, 62, 66.7 (triplet), 71, 75 %.
void testFactoryList() {
    const double shares[7] = {0.50, 0.54, 0.58, 0.62, 2.0 / 3.0, 0.71, 0.75};
    CHECK(groover::kFactoryCount == 14);
    for (int i = 0; i < groover::kFactoryCount; ++i) {
        const groover::FactorySwing& f = groover::factorySwing(i);
        CHECK(f.grid == (i < 7 ? 1 : 3));
        CHECK(f.share == shares[i % 7]);
    }
    CHECK(groover::factoryGroove(0).name == "Swing 8 50%");
    CHECK(groover::factoryGroove(3).name == "Swing 8 62%");
    CHECK(groover::factoryGroove(4).name == "Swing 8 66.7%");
    CHECK(groover::factoryGroove(13).name == "Swing 16 75%");
    CHECK(groover::factoryGroove(-5).name == "Swing 8 50%");   // clamped, never out of range
    CHECK(groover::factoryGroove(99).name == "Swing 16 75%");
}

// Each groove is exactly its share: one pair, on-beat at 0, off-beat at share * pair.
void testSwingShape() {
    for (int i = 0; i < groover::kFactoryCount; ++i) {
        const groover::FactorySwing& f = groover::factorySwing(i);
        const Groove g = groover::factoryGroove(i);
        const double base = f.grid == 1 ? 0.5 : 0.25;
        CHECK(g.grid == f.grid);
        CHECK(g.loopStart == 0.0 && g.loopEnd == 2.0 * base);
        CHECK(g.notes.size() == 2);
        CHECK(g.notes[0].time == 0.0 && g.notes[0].velocity == 127);
        CHECK(std::fabs(g.notes[1].time - 2.0 * base * f.share) < 1e-15);
        CHECK(g.notes[1].velocity == 127);
        CHECK(g.timing == 100.0 && g.random == 0.0 && g.velocity == 0.0 && g.quantize == 0.0);
        CHECK(groover::checkGroove(g) == groover::GrooveCheck::Ok);

        // Measured back by the analysis tool. fitSwing's off-beat window is half-open, so a
        // note exactly 3/4 through the pair counts as the next on-beat: 75 % is outside
        // what it can measure (profile(), which the engine uses, does see it: below).
        if (f.share < 0.75) {
            const groover::SwingFit fit = groover::fitSwing(g);
            CHECK(fit.isSwing);
            CHECK(std::fabs(fit.share - f.share) < 1e-12);
        }
        const std::vector<groover::Slot> slots = groover::profile(g);
        CHECK(slots.size() == 2);
        if (slots.size() == 2) {
            CHECK(slots[0].offset == 0.0 && slots[0].velocity == 127);
            CHECK(std::fabs(slots[1].offset - (2.0 * f.share - 1.0) * base) < 1e-15);
            CHECK(slots[1].velocity == 127);  // 75 % sits exactly half a step out: still seen
        }
    }
}

// Through the engine.
void testSwingInEngine() {
    // 16ths 62 %, 1/16 steps: off-beats 0.24 * 0.25 = 0.06 beats = 1440 samples late.
    const Groove s62 = groover::factoryGroove(10);
    CHECK(run(&s62, 0.25, 30000) == std::vector<int64_t>({0, 7440, 12000, 19440, 24000}));
    // 16ths 66.7 %: (1/3) * 0.25 beats = 2000 samples.
    const Groove s67 = groover::factoryGroove(11);
    CHECK(run(&s67, 0.25, 30000) == std::vector<int64_t>({0, 8000, 12000, 20000, 24000}));
    // 16ths 75 %: half a step (3000) late, exactly at the engine's half-step clamp; steps
    // never cross. The late step's 50 % gate ends exactly where the next on-beat is due, and
    // the engine shows one low gate sample before a step whose predecessor's gate was still
    // high: the on-beats come one sample late (12001, 24001).
    const Groove s75 = groover::factoryGroove(13);
    CHECK(run(&s75, 0.25, 30000) == std::vector<int64_t>({0, 9000, 12001, 21000, 24001}));
    // 8ths 75 % with 1/8 steps: 0.25 beats = 6000 samples.
    const Groove e75 = groover::factoryGroove(6);
    CHECK(run(&e75, 0.5, 50000) == std::vector<int64_t>({0, 18000, 24001, 42000, 48001}));
    // 50 % is straight: the same as no groove at all.
    const Groove s50 = groover::factoryGroove(7);
    CHECK(run(&s50, 0.25, 30000) == run(nullptr, 0.25, 30000));
    CHECK(run(nullptr, 0.25, 30000) == std::vector<int64_t>({0, 6000, 12000, 18000, 24000}));
    // Timing 0 % plays any swing straight; 100 % is the full share.
    CHECK(run(&s75, 0.25, 30000, 0.0) == run(nullptr, 0.25, 30000));
    CHECK(run(&s62, 0.25, 30000, 100.0) == run(&s62, 0.25, 30000));
    // 50 % of 62 % swing moves the off-beat half as far: 720 samples.
    CHECK(run(&s62, 0.25, 30000, 50.0) == std::vector<int64_t>({0, 6720, 12000, 18720, 24000}));
    // A reset on the same sample as a pulse (30000) is beat 0: step 0 fires there and the
    // swing starts over from it.
    CHECK(run(&s62, 0.25, 45000, -1.0, 30000) ==
          std::vector<int64_t>({0, 7440, 12000, 19440, 24000, 30000, 37440, 42000}));
}

void testLimits() {
    using groover::GrooveCheck;
    using groover::checkGroove;
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();

    Groove empty;  // what "Clear" leaves: no notes, unknown grid
    CHECK(checkGroove(empty) == GrooveCheck::Ok);

    Groove g = groover::factoryGroove(10);
    g.loopEnd = nan;
    CHECK(checkGroove(g) == GrooveCheck::NotFinite);
    g = groover::factoryGroove(10);
    g.timing = inf;
    CHECK(checkGroove(g) == GrooveCheck::NotFinite);
    g = groover::factoryGroove(10);
    g.notes[1].time = -inf;
    CHECK(checkGroove(g) == GrooveCheck::NotFinite);

    // Note count: 4096 is the most.
    g = groover::factoryGroove(10);
    g.notes.assign(4096, groover::GrooveNote{});
    CHECK(checkGroove(g) == GrooveCheck::Ok);
    g.notes.push_back(groover::GrooveNote{});
    CHECK(checkGroove(g) == GrooveCheck::TooManyNotes);

    // Loop length: 4096 grid steps is the most (1/32: 512 beats).
    g = groover::factoryGroove(10);
    g.grid = 5;
    g.loopStart = 0.0;
    g.loopEnd = 512.0;
    CHECK(checkGroove(g) == GrooveCheck::Ok);
    g.loopEnd = 512.125;
    CHECK(checkGroove(g) == GrooveCheck::TooLong);
    g.loopStart = 0.125;  // the span is what counts
    CHECK(checkGroove(g) == GrooveCheck::Ok);
    // An unknown grid never builds slots, so any span is harmless (plays straight).
    g.grid = 9;
    g.loopEnd = 1e12;
    CHECK(checkGroove(g) == GrooveCheck::Ok);
    CHECK(groover::profile(g).empty());

    CHECK(std::string(groover::grooveCheckName(GrooveCheck::TooLong)) == "loop too long");
}

} // namespace

int main() {
    testFactoryList();
    testSwingShape();
    testSwingInEngine();
    testLimits();
    std::cout << g_passed << '/' << g_total << " checks passed\n";
    return g_passed == g_total ? 0 : 1;
}
