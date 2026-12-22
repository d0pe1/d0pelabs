// GROOVER: a groove through the patch format and back (src/groove_json.hpp), headless.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Spec: a saved patch plays exactly as before. Every field comes back bit for bit, also through
// JSON text; a patch without a groove has none; a groove past the limits is refused (and too many
// notes before they are read); malformed notes are skipped, not misread.
//
// jansson comes from Rack: link the SDK's import library and run with Rack's folder on PATH.
// Build (MSYS2 MINGW64), from groover/:
//   g++ -std=c++17 -O2 -Wall -Wextra -Idsp/include -Isrc -I$RACK_SDK/dep/include
//       tests/test_json.cpp -o build/test_json -L$RACK_SDK -lRack     (one line)
//   PATH="/c/Program Files/VCV/Rack2Pro:$PATH" ./build/test_json
#include "groove_json.hpp"

#include <groover/engine.hpp>
#include <groover/factory.hpp>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <vector>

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

bool same(const Groove& a, const Groove& b) {
    if (a.name != b.name || a.grid != b.grid || a.notes.size() != b.notes.size()) return false;
    // Bit-for-bit: compare the bytes, so -0.0 vs 0.0 or a last-digit difference fails.
    auto eq = [](double x, double y) { return std::memcmp(&x, &y, sizeof x) == 0; };
    if (!eq(a.loopStart, b.loopStart) || !eq(a.loopEnd, b.loopEnd) || !eq(a.timing, b.timing) ||
        !eq(a.random, b.random) || !eq(a.velocity, b.velocity) || !eq(a.quantize, b.quantize))
        return false;
    for (size_t i = 0; i < a.notes.size(); i++)
        if (!eq(a.notes[i].time, b.notes[i].time) || a.notes[i].velocity != b.notes[i].velocity) return false;
    return true;
}

// The module's data object holding `g`, as dataToJson builds it.
json_t* moduleData(const Groove& g, const std::string& source) {
    json_t* root = json_object();
    json_object_set_new(root, "version", json_integer(1));
    json_object_set_new(root, "groove", groover::grooveToJson(g, source));
    return root;
}

// Through JSON text, as a saved patch file is.
json_t* throughText(json_t* j) {
    char* s = json_dumps(j, JSON_COMPACT);
    json_error_t err;
    json_t* back = json_loads(s, 0, &err);
    std::free(s);
    return back;
}

Groove oddGroove() {
    Groove g;
    g.name = "Nico's \"MPC\" 16 & <swing> \xc3\xa4\xe2\x99\xaa";  // quotes, markup, UTF-8
    g.grid = 4;                                                   // 1/16T
    g.loopStart = 0.1;
    g.loopEnd = 0.1 + 2.0 / 3.0;
    g.timing = 87.3;
    g.random = 1e-9;
    g.velocity = 133.0;                                           // past 100: the engine allows it
    g.quantize = -50.0;
    g.notes = {{0.1, 127}, {0.1 + 1.0 / 6.0 + 0.013, 64}, {0.43333333333333335, -5}, {0.6, 1000000}};
    return g;
}

std::vector<int64_t> fires(const Groove& g) {
    groover::Engine e;
    e.setSampleRate(48000.0);
    e.setPpqn(24);
    e.setStepQuarters(1.0 / 6.0);
    e.setGroove(g);
    std::vector<int64_t> f;
    for (int64_t n = 0; n < 100000; ++n) {
        groover::EngineInput in;
        in.clock = n % 1000 == 0;
        if (e.process(in).trigger) f.push_back(n);
    }
    return f;
}

void testRoundTrip() {
    std::vector<Groove> grooves = {oddGroove()};
    for (int i = 0; i < groover::kFactoryCount; i++) grooves.push_back(groover::factoryGroove(i));
    for (const Groove& g : grooves) {
        json_t* data = moduleData(g, "file.agr");
        groover::GrooveFromJson r = groover::grooveFromJson(data);
        CHECK(r.present);
        CHECK(r.check == groover::GrooveCheck::Ok);
        CHECK(same(r.groove, g));
        CHECK(r.source == "file.agr");
        json_t* text = throughText(data);
        CHECK(text != nullptr);
        groover::GrooveFromJson t = groover::grooveFromJson(text);
        CHECK(t.present && t.check == groover::GrooveCheck::Ok);
        CHECK(same(t.groove, g));
        // And it plays the same.
        CHECK(fires(t.groove) == fires(g));
        json_decref(text);
        json_decref(data);
    }
}

void testNoGroove() {
    json_t* empty = json_object();
    json_object_set_new(empty, "version", json_integer(1));
    CHECK(!groover::grooveFromJson(empty).present);
    json_object_set_new(empty, "groove", json_array());  // not an object
    CHECK(!groover::grooveFromJson(empty).present);
    json_decref(empty);
    CHECK(!groover::grooveFromJson(nullptr).present);
}

void testLimits() {
    // 4097 notes: refused before reading them.
    Groove g = groover::factoryGroove(10);
    g.notes.assign(4097, groover::GrooveNote{});
    json_t* data = moduleData(g, "x");
    groover::GrooveFromJson r = groover::grooveFromJson(data);
    CHECK(r.present && r.check == groover::GrooveCheck::TooManyNotes);
    CHECK(r.groove.notes.empty());
    json_decref(data);
    // 4096 notes: fine.
    g.notes.assign(4096, groover::GrooveNote{});
    data = moduleData(g, "x");
    r = groover::grooveFromJson(data);
    CHECK(r.check == groover::GrooveCheck::Ok && r.groove.notes.size() == 4096);
    json_decref(data);
    // A loop of 8000 1/32 steps.
    g = groover::factoryGroove(10);
    g.grid = 5;
    g.loopEnd = 1000.0;
    data = moduleData(g, "x");
    CHECK(groover::grooveFromJson(data).check == groover::GrooveCheck::TooLong);
    json_decref(data);
}

void testMalformed() {
    json_error_t err;
    json_t* data = json_loads(
        "{\"groove\": {\"name\": 7, \"grid\": 3.0, \"loopStart\": \"0\", \"loopEnd\": 1,"
        " \"timing\": null, \"notes\": [[0.25, 100], [\"a\", 1], [0.5], 3, [0.75, \"loud\"], []]}}",
        0, &err);
    CHECK(data != nullptr);
    groover::GrooveFromJson r = groover::grooveFromJson(data);
    CHECK(r.present && r.check == groover::GrooveCheck::Ok);
    CHECK(r.groove.name.empty());            // a number is not a name
    CHECK(r.groove.grid == 3);               // 3.0 is grid 3
    CHECK(r.groove.loopStart == 0.0);        // a string is not a number: default
    CHECK(r.groove.loopEnd == 1.0);
    CHECK(r.groove.timing == 0.0);
    CHECK(r.groove.notes.size() == 3);       // [0.25,100], [0.5], [0.75,"loud"]
    if (r.groove.notes.size() == 3) {
        CHECK(r.groove.notes[0].time == 0.25 && r.groove.notes[0].velocity == 100);
        CHECK(r.groove.notes[1].time == 0.5 && r.groove.notes[1].velocity == 127);
        CHECK(r.groove.notes[2].time == 0.75 && r.groove.notes[2].velocity == 127);
    }
    CHECK(r.source.empty());
    json_decref(data);

    data = json_loads("{\"groove\": {\"grid\": 1e300, \"notes\": []}}", 0, &err);
    r = groover::grooveFromJson(data);
    CHECK(r.groove.grid == 64);  // clamped: an unknown grid, played straight
    json_decref(data);
}

} // namespace

int main() {
    testRoundTrip();
    testNoGroove();
    testLimits();
    testMalformed();
    std::cout << g_passed << '/' << g_total << " checks passed\n";
    return g_passed == g_total ? 0 : 1;
}
