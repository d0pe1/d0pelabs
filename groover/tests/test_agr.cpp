// Standalone tests for groover::parseAgr / gridBeats / fitSwing / profile.
//
// All XML test data is hand-written string literals in this file; no .agr
// files are read. main() returns non-zero on any failure and prints
// "N/N checks passed".

#include <clocale>
#include <cmath>
#include <iostream>
#include <string>
#include <vector>

#include "groover/agr.hpp"
#include "groover/analysis.hpp"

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

// Case 1: 16th swing, grid 3, loop 0..2. The clip carries its own
// <VelocityAmount Value="0"/> and a <Grid> block with children; the groove
// settings after </Clip> (Grid 3, Quantization 0, Timing 100, Random 0,
// Velocity 37) are the ones that must be read.
const char kSwing16[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<Ableton>\n"
    "  <Groove>\n"
    "    <Name Value=\"Swing 16th\"/>\n"
    "    <Clip>\n"
    "      <Loop>\n"
    "        <LoopStart Value=\"0\"/>\n"
    "        <LoopEnd Value=\"2\"/>\n"
    "      </Loop>\n"
    "      <KeyTrack>\n"
    "        <MidiNoteEvent Time=\"0\" Velocity=\"127\"/>\n"
    "        <MidiNoteEvent Time=\"0.27\" Velocity=\"127\"/>\n"
    "        <MidiNoteEvent Time=\"0.5\" Velocity=\"127\"/>\n"
    "        <MidiNoteEvent Time=\"0.77\" Velocity=\"127\"/>\n"
    "        <MidiNoteEvent Time=\"1.0\" Velocity=\"127\"/>\n"
    "        <MidiNoteEvent Time=\"1.27\" Velocity=\"127\"/>\n"
    "        <MidiNoteEvent Time=\"1.5\" Velocity=\"127\"/>\n"
    "        <MidiNoteEvent Time=\"1.77\" Velocity=\"127\"/>\n"
    "      </KeyTrack>\n"
    "      <VelocityAmount Value=\"0\"/>\n"
    "      <Grid>\n"
    "        <GridType Value=\"0\"/>\n"
    "        <IsEnabled Value=\"true\"/>\n"
    "      </Grid>\n"
    "    </Clip>\n"
    "    <Grid Value=\"3\"/>\n"
    "    <QuantizationAmount Value=\"0\"/>\n"
    "    <TimingAmount Value=\"100\"/>\n"
    "    <RandomAmount Value=\"0\"/>\n"
    "    <VelocityAmount Value=\"37\"/>\n"
    "  </Groove>\n"
    "</Ableton>\n";

void testSwing16() {
    groover::Groove g;
    CHECK(groover::parseAgr(kSwing16, g) == groover::AgrError::None);
    CHECK(std::string(groover::agrErrorName(groover::AgrError::None)) == "none");
    CHECK(g.name == "Swing 16th");
    CHECK(g.grid == 3);
    CHECK(near(g.loopStart, 0.0, 1e-12));
    CHECK(near(g.loopEnd, 2.0, 1e-12));
    CHECK(g.notes.size() == 8u);
    if (g.notes.size() == 8u) {
        const double times[8] = {0.0, 0.27, 0.5, 0.77, 1.0, 1.27, 1.5, 1.77};
        for (std::size_t i = 0; i < 8; ++i) {
            CHECK(near(g.notes[i].time, times[i], 1e-12));
            CHECK(g.notes[i].velocity == 127);
            if (i > 0) {
                CHECK(g.notes[i].time > g.notes[i - 1].time);
            }
        }
    }
    // Trailing VelocityAmount after </Clip>, not the clip's own 0.
    CHECK(near(g.quantize, 0.0, 1e-12));
    CHECK(near(g.timing, 100.0, 1e-12));
    CHECK(near(g.random, 0.0, 1e-12));
    CHECK(near(g.velocity, 37.0, 1e-12));

    groover::SwingFit fit = groover::fitSwing(g);
    CHECK(fit.isSwing);
    CHECK(near(fit.share, 0.54, 1e-9));
    CHECK(fit.onBeats == 4);
    CHECK(fit.offBeats == 4);
}

// Case 2: notes split over two KeyTracks and given out of order must be
// sorted by time in the result (velocities travel with their notes).
void testTwoKeyTracksOutOfOrder() {
    const char xml[] =
        "<?xml version=\"1.0\"?>\n"
        "<Ableton><Groove>\n"
        "  <Name Value=\"Two tracks\"/>\n"
        "  <Clip>\n"
        "    <Loop><LoopStart Value=\"0\"/><LoopEnd Value=\"2\"/></Loop>\n"
        "    <KeyTrack>\n"
        "      <MidiNoteEvent Time=\"1.5\" Velocity=\"101\"/>\n"
        "      <MidiNoteEvent Time=\"0.5\" Velocity=\"102\"/>\n"
        "    </KeyTrack>\n"
        "    <KeyTrack>\n"
        "      <MidiNoteEvent Time=\"1.0\" Velocity=\"103\"/>\n"
        "      <MidiNoteEvent Time=\"0\" Velocity=\"104\"/>\n"
        "    </KeyTrack>\n"
        "  </Clip>\n"
        "  <Grid Value=\"1\"/>\n"
        "</Groove></Ableton>\n";
    groover::Groove g;
    CHECK(groover::parseAgr(xml, g) == groover::AgrError::None);
    CHECK(g.notes.size() == 4u);
    if (g.notes.size() == 4u) {
        CHECK(near(g.notes[0].time, 0.0, 1e-12));
        CHECK(g.notes[0].velocity == 104);
        CHECK(near(g.notes[1].time, 0.5, 1e-12));
        CHECK(g.notes[1].velocity == 102);
        CHECK(near(g.notes[2].time, 1.0, 1e-12));
        CHECK(g.notes[2].velocity == 103);
        CHECK(near(g.notes[3].time, 1.5, 1e-12));
        CHECK(g.notes[3].velocity == 101);
    }
}

// Case 3: IsEnabled="false" is skipped; attribute order is free;
// VelocityDeviation / OffVelocity must not be mistaken for Velocity.
void testDisabledAndAttributeOrder() {
    const char xml[] =
        "<?xml version=\"1.0\"?>\n"
        "<Ableton><Groove>\n"
        "  <Name Value=\"Attrs\"/>\n"
        "  <Clip>\n"
        "    <Loop><LoopStart Value=\"0\"/><LoopEnd Value=\"1\"/></Loop>\n"
        "    <KeyTrack>\n"
        "      <MidiNoteEvent Time=\"0\" Velocity=\"80\"/>\n"
        "      <MidiNoteEvent Time=\"0.25\" Velocity=\"111\" IsEnabled=\"false\"/>\n"
        "      <MidiNoteEvent VelocityDeviation=\"-20\" OffVelocity=\"55\""
        " IsEnabled=\"true\" Velocity=\"90\" Time=\"0.5\"/>\n"
        "    </KeyTrack>\n"
        "  </Clip>\n"
        "  <Grid Value=\"3\"/>\n"
        "</Groove></Ableton>\n";
    groover::Groove g;
    CHECK(groover::parseAgr(xml, g) == groover::AgrError::None);
    CHECK(g.notes.size() == 2u);
    if (g.notes.size() == 2u) {
        CHECK(near(g.notes[0].time, 0.0, 1e-12));
        CHECK(g.notes[0].velocity == 80);
        CHECK(near(g.notes[1].time, 0.5, 1e-12));
        CHECK(g.notes[1].velocity == 90);
    }
}

// Case 4: &amp; and &quot; in the groove name are decoded.
void testNameEntities() {
    const char xml[] =
        "<?xml version=\"1.0\"?>\n"
        "<Ableton><Groove>\n"
        "  <Name Value=\"R&amp;B &quot;Groove&quot;\"/>\n"
        "  <Clip>\n"
        "    <Loop><LoopStart Value=\"0\"/><LoopEnd Value=\"1\"/></Loop>\n"
        "    <KeyTrack>\n"
        "      <MidiNoteEvent Time=\"0\" Velocity=\"100\"/>\n"
        "    </KeyTrack>\n"
        "  </Clip>\n"
        "  <Grid Value=\"0\"/>\n"
        "</Groove></Ableton>\n";
    groover::Groove g;
    CHECK(groover::parseAgr(xml, g) == groover::AgrError::None);
    CHECK(g.name == "R&B \"Groove\"");
}

// Case 5: error classification, plus a UTF-8 BOM before <?xml parses.
void testErrors() {
    groover::Groove g;

    CHECK(groover::parseAgr("", g) == groover::AgrError::Empty);
    CHECK(std::string(groover::agrErrorName(groover::AgrError::Empty)) == "empty");

    CHECK(groover::parseAgr("\x1f\x8b" "rest", g) == groover::AgrError::Gzip);
    CHECK(std::string(groover::agrErrorName(groover::AgrError::Gzip)) == "gzip");

    CHECK(groover::parseAgr("\xab\x1e\x56\x78" "rest", g) == groover::AgrError::Binary);
    CHECK(std::string(groover::agrErrorName(groover::AgrError::Binary)) == "binary");

    CHECK(groover::parseAgr("hello", g) == groover::AgrError::NotXml);
    CHECK(std::string(groover::agrErrorName(groover::AgrError::NotXml)) == "not xml");

    CHECK(groover::parseAgr("<?xml version=\"1.0\"?><Ableton></Ableton>", g) ==
          groover::AgrError::NoGroove);
    CHECK(std::string(groover::agrErrorName(groover::AgrError::NoGroove)) == "no groove");

    const char noNotes[] =
        "<?xml version=\"1.0\"?>\n"
        "<Ableton><Groove>\n"
        "  <Name Value=\"No notes\"/>\n"
        "  <Clip>\n"
        "    <Loop><LoopStart Value=\"0\"/><LoopEnd Value=\"2\"/></Loop>\n"
        "    <KeyTrack></KeyTrack>\n"
        "  </Clip>\n"
        "  <Grid Value=\"3\"/>\n"
        "  <VelocityAmount Value=\"37\"/>\n"
        "</Groove></Ableton>\n";
    CHECK(groover::parseAgr(noNotes, g) == groover::AgrError::NoNotes);
    CHECK(std::string(groover::agrErrorName(groover::AgrError::NoNotes)) == "no notes");
    // Out still holds what was read on NoNotes.
    CHECK(g.name == "No notes");
    CHECK(g.grid == 3);
    CHECK(near(g.loopStart, 0.0, 1e-12));
    CHECK(near(g.loopEnd, 2.0, 1e-12));
    CHECK(near(g.velocity, 37.0, 1e-12));
    CHECK(g.notes.empty());

    // UTF-8 BOM before <?xml parses normally.
    const std::string bomXml = std::string("\xEF\xBB\xBF", 3) +
        "<?xml version=\"1.0\"?><Ableton><Groove>"
        "<Name Value=\"BOM\"/>"
        "<Clip><Loop><LoopStart Value=\"0\"/><LoopEnd Value=\"1\"/></Loop>"
        "<KeyTrack><MidiNoteEvent Time=\"0\" Velocity=\"99\"/></KeyTrack></Clip>"
        "<Grid Value=\"0\"/></Groove></Ableton>";
    CHECK(groover::parseAgr(bomXml, g) == groover::AgrError::None);
    CHECK(g.name == "BOM");
    CHECK(g.notes.size() == 1u);
}

// Case 6: two off-beats at shares 0.54 and 0.60 do not fit one swing share.
void testNonSwingSpread() {
    groover::Groove g;
    g.grid = 3; // base 0.25, pair 0.5
    g.loopStart = 0.0;
    g.loopEnd = 1.0;
    g.notes.push_back(groover::GrooveNote{0.27, 127}); // share 0.54
    g.notes.push_back(groover::GrooveNote{0.30, 127}); // share 0.60

    groover::SwingFit fit = groover::fitSwing(g);
    CHECK(!fit.isSwing);
    CHECK(fit.offBeats == 2);
    CHECK(fit.onBeats == 0);
    CHECK(near(fit.share, 0.57, 1e-9));
    CHECK(fit.maxError > 0.002);
    CHECK(near(fit.maxError, 0.015, 1e-9));
}

// Case 7: profile of the case-1 groove, plus a grid point with no note.
void testProfile() {
    groover::Groove g;
    CHECK(groover::parseAgr(kSwing16, g) == groover::AgrError::None);

    std::vector<groover::Slot> slots = groover::profile(g);
    CHECK(slots.size() == 8u);
    if (slots.size() == 8u) {
        const double offsets[8] = {0.0, 0.02, 0.0, 0.02, 0.0, 0.02, 0.0, 0.02};
        for (std::size_t i = 0; i < 8; ++i) {
            CHECK(near(slots[i].offset, offsets[i], 1e-9));
            CHECK(slots[i].velocity == 127);
        }
    }

    // Only a note at 0: later grid points have no note within base/2.
    groover::Groove sparse;
    sparse.grid = 3; // base 0.25
    sparse.loopStart = 0.0;
    sparse.loopEnd = 1.0;
    sparse.notes.push_back(groover::GrooveNote{0.0, 100});
    std::vector<groover::Slot> sparseSlots = groover::profile(sparse);
    CHECK(sparseSlots.size() == 4u);
    if (sparseSlots.size() == 4u) {
        CHECK(near(sparseSlots[0].offset, 0.0, 1e-12));
        CHECK(sparseSlots[0].velocity == 100);
        CHECK(sparseSlots[1].offset == 0.0);
        CHECK(sparseSlots[1].velocity == -1);
        CHECK(sparseSlots[2].offset == 0.0);
        CHECK(sparseSlots[2].velocity == -1);
        CHECK(sparseSlots[3].offset == 0.0);
        CHECK(sparseSlots[3].velocity == -1);
    }

    // Unknown grid or non-positive span -> empty profile.
    groover::Groove unknown;
    unknown.grid = 9;
    unknown.loopStart = 0.0;
    unknown.loopEnd = 2.0;
    CHECK(groover::profile(unknown).empty());
    groover::Groove emptySpan;
    emptySpan.grid = 3;
    emptySpan.loopStart = 1.0;
    emptySpan.loopEnd = 1.0;
    CHECK(groover::profile(emptySpan).empty());
}

// Case 8: gridBeats table.
void testGridBeats() {
    CHECK(near(groover::gridBeats(0), 1.0, 1e-12));
    CHECK(near(groover::gridBeats(1), 0.5, 1e-12));
    CHECK(near(groover::gridBeats(2), 1.0 / 3.0, 1e-12));
    CHECK(near(groover::gridBeats(3), 0.25, 1e-12));
    CHECK(near(groover::gridBeats(4), 1.0 / 6.0, 1e-12));
    CHECK(near(groover::gridBeats(5), 0.125, 1e-12));
    CHECK(groover::gridBeats(9) == 0.0);
}

// Case 9: numbers never depend on the locale (a German locale writes 0,27).
void testLocale() {
    double v = 0;
    CHECK(groover::detail::parseDouble("0.270899413086913066", v) && near(v, 0.270899413086913066, 1e-15));
    CHECK(groover::detail::parseDouble("-1.5e-3", v) && near(v, -0.0015, 1e-15));
    CHECK(groover::detail::parseDouble("127", v) && v == 127.0);
    CHECK(!groover::detail::parseDouble("abc", v) && !groover::detail::parseDouble("", v));
    const char* names[] = {"de_DE.UTF-8", "de_DE", "German_Germany.1252", "German", nullptr};
    const char* got = nullptr;
    for (int i = 0; names[i] && !got; i++) got = std::setlocale(LC_ALL, names[i]);
    if (got) {
        groover::Groove g;
        CHECK(groover::parseAgr(kSwing16, g) == groover::AgrError::None);
        CHECK(g.notes.size() == 8 && near(g.notes[1].time, 0.27, 1e-9));
        std::setlocale(LC_ALL, "C");
    }
    std::cout << "locale check " << (got ? got : "(no German locale on this machine: skipped)") << std::endl;
}

} // namespace

int main() {
    testSwing16();
    testTwoKeyTracksOutOfOrder();
    testDisabledAndAttributeOrder();
    testNameEntities();
    testErrors();
    testNonSwingSpread();
    testProfile();
    testGridBeats();
    testLocale();

    std::cout << g_passed << '/' << g_total << " checks passed\n";
    return g_passed == g_total ? 0 : 1;
}
