// rb::MidiPolyVoice: VOICE's polyphony (issue #2). Chords spread over voices, allocation modes,
// same-note restart, stealing the oldest, sustain pedal, poly pressure, channel-wide bend/CC.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Build: g++ -std=c++17 -O2 -Wall -Wextra -Icore/include core/test/test_midi_poly.cpp -o build/test_midi_poly
#include <rb/midi.hpp>

#include <cmath>
#include <cstdio>

static int failures = 0, checks = 0;
static void expect(bool ok, const char* what) {
	checks++;
	if (!ok) failures++;
	std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
}
static rb::MidiEvent ev(uint8_t s, int a, int b) { return rb::MidiEvent{0, 0, 0.0, s, uint8_t(a), uint8_t(b), 0, 0}; }
static float v(int note) { return (note - 60) / 12.f; }

int main() {
	{
		rb::MidiPolyVoice p;
		p.voices = 4;
		expect(p.apply(ev(0x90, 60, 100)) == 0 && p.apply(ev(0x90, 64, 90)) == 1 && p.apply(ev(0x90, 67, 80)) == 2,
		       "a C major chord takes voices 1, 2, 3");
		expect(p.gate(0) && p.gate(1) && p.gate(2) && !p.gate(3), "three gates high, the fourth low");
		expect(std::fabs(p.voct(1) - v(64)) < 1e-6f && std::fabs(p.velocity(2) - 80 / 127.f * 10.f) < 1e-4f,
		       "each voice keeps its own pitch and velocity");
		expect(p.apply(ev(0x91, 72, 100)) == -1 && !p.gate(3), "other channels are ignored");
		p.apply(ev(0x80, 64, 0));
		expect(p.gate(0) && !p.gate(1) && p.gate(2), "releasing E closes only its voice");
		expect(std::fabs(p.voct(1) - v(64)) < 1e-6f, "a released voice keeps its pitch for the release tail");
		expect(p.apply(ev(0x90, 65, 100)) == 3, "ROTATE: the next note goes to the next free voice (4)");
		expect(p.apply(ev(0x90, 69, 100)) == 1, "ROTATE wraps to the free voice 2");
		expect(p.apply(ev(0x90, 71, 100)) == 0, "all four busy: the oldest note (C, voice 1) is stolen");
		expect(p.apply(ev(0x90, 67, 50)) == 2, "the same note again restarts the voice that holds it");
	}
	{
		rb::MidiPolyVoice p;
		p.voices = 4;
		p.mode = rb::MidiPolyVoice::RESET;
		p.apply(ev(0x90, 60, 100));
		p.apply(ev(0x90, 62, 100));
		p.apply(ev(0x80, 60, 0));
		expect(p.apply(ev(0x90, 64, 100)) == 0, "RESET: always the lowest free voice");
	}
	{
		rb::MidiPolyVoice p;
		p.voices = 4;
		p.mode = rb::MidiPolyVoice::REUSE;
		p.apply(ev(0x90, 60, 100));
		p.apply(ev(0x90, 62, 100));
		p.apply(ev(0x80, 62, 0));
		p.apply(ev(0x80, 60, 0));
		expect(p.apply(ev(0x90, 62, 100)) == 1, "REUSE: a note returns to the voice that last played it");
		// Detached notes: each key is released before the next, so no gated restart can
		// rescue the pick: the second note must round-robin, the first must come back via history.
		rb::MidiPolyVoice p2;
		p2.voices = 4;
		p2.mode = rb::MidiPolyVoice::REUSE;
		expect(p2.apply(ev(0x90, 61, 100)) == 0, "REUSE detached: first 61 takes voice 1");
		p2.apply(ev(0x80, 61, 0));
		expect(p2.apply(ev(0x90, 62, 100)) == 1, "REUSE detached: 62 round-robins to voice 2");
		p2.apply(ev(0x80, 62, 0));
		expect(p2.apply(ev(0x90, 61, 100)) == 0, "REUSE detached: 61 returns to voice 1 via history");
		// First-time C4: never-used slots default to note 60 and must not count as history.
		// The first 60 round-robins from the last voice (0) to voice 1; after a release,
		// a replay returns there via real history.
		rb::MidiPolyVoice p3;
		p3.voices = 4;
		p3.mode = rb::MidiPolyVoice::REUSE;
		expect(p3.apply(ev(0x90, 61, 100)) == 0, "REUSE first-time 60: 61 takes voice 1");
		expect(p3.apply(ev(0x90, 62, 100)) == 1, "REUSE first-time 60: 62 takes voice 2");
		p3.apply(ev(0x80, 62, 0));
		expect(p3.apply(ev(0x90, 61, 100)) == 0, "REUSE first-time 60: held 61 restarts voice 1");
		expect(p3.apply(ev(0x90, 60, 100)) == 1, "REUSE first-time 60: unused slots are not history, round-robin to voice 2");
		p3.apply(ev(0x80, 60, 0));
		expect(p3.apply(ev(0x90, 60, 100)) == 1, "REUSE first-time 60: replay returns to voice 2 via real history");
	}
	{
		rb::MidiPolyVoice p;
		p.voices = 3;
		p.ccNum[0] = 74;
		p.apply(ev(0x90, 60, 100));
		p.apply(ev(0x90, 64, 100));
		p.apply(ev(0xB0, 64, 127));  // sustain down
		p.apply(ev(0x80, 60, 0));
		expect(p.gate(0), "sustain pedal holds a released note");
		p.apply(ev(0xB0, 64, 0));
		expect(!p.gate(0) && p.gate(1), "pedal up releases it; the held note stays");
		p.apply(ev(0xA0, 64, 100));
		expect(std::fabs(p.aftertouch(1) - 100 / 127.f * 10.f) < 1e-4f && p.aftertouch(0) == 0.f,
		       "poly pressure follows its note");
		p.apply(ev(0xE0, 0, 127));
		const float b = (16256 - 8192) / 8192.f * 2 / 12.f;
		expect(std::fabs(p.voct(1) - (v(64) + b)) < 1e-5f, "pitch bend moves every voice");
		p.apply(ev(0xB0, 74, 127));
		expect(std::fabs(p.cc(0) - 10.f) < 1e-4f, "CC by number, channel-wide");
		p.apply(ev(0xB0, 123, 0));
		expect(!p.anyGate(), "all notes off");
	}
	{
		rb::MidiPolyVoice p;
		p.voices = 4;
		p.mode = rb::MidiPolyVoice::MPE;
		p.channel = 9;  // ignored in MPE
		expect(p.apply(ev(0x91, 60, 100)) == 1 && p.apply(ev(0x93, 67, 100)) == 3, "MPE: channel 2 plays voice 2, channel 4 voice 4");
		p.apply(ev(0xE1, 0, 127));  // bend on channel 2 only
		expect(p.bend(1) > 0.9f && p.bend(3) == 0.f && std::fabs(p.voct(3) - v(67)) < 1e-6f, "MPE: pitch bend is per voice");
		p.apply(ev(0xD3, 90, 0));
		expect(std::fabs(p.aftertouch(3) - 90 / 127.f * 10.f) < 1e-4f && p.aftertouch(1) == 0.f, "MPE: pressure is per voice");
		expect(p.apply(ev(0x95, 60, 100)) == -1, "MPE: channels beyond the voice count are ignored");
		p.apply(ev(0x81, 60, 0));
		expect(!p.gate(1) && p.gate(3), "MPE: a note-off closes only its channel's voice");
	}
	{
		rb::MidiPolyVoice p;
		p.voices = 4;
		p.mode = rb::MidiPolyVoice::LOW_HIGH;
		p.apply(ev(0x90, 67, 100));
		p.apply(ev(0x90, 60, 100));
		p.flush();
		p.takeStarted();
		p.apply(ev(0x90, 64, 100));  // a chord played G, C, E arrives sorted
		p.flush();
		expect(p.voct(0) == v(60) && p.voct(1) == v(64) && p.voct(2) == v(67) && !p.gate(3),
		       "LOW->HIGH: voice 1 lowest, voice 3 highest, whatever the playing order");
		expect(p.takeStarted() == 0b110, "LOW->HIGH: only the voices whose note changed retrigger");
		p.apply(ev(0x80, 64, 0));
		expect(p.gate(0) && !p.gate(1) && p.gate(2) && p.voct(2) == v(67), "a note-off closes its voice without reshuffling");
		p.apply(ev(0x90, 48, 100));
		p.apply(ev(0x90, 72, 100));
		p.apply(ev(0x90, 76, 100));  // five notes, four voices
		p.flush();
		expect(p.voct(0) == v(48) && p.voct(3) == v(72) && p.gate(3), "five notes on four voices keep the lowest four");
	}
	{
		rb::MidiPolyVoice p;
		p.voices = 3;
		p.mode = rb::MidiPolyVoice::HIGH_LOW;
		p.apply(ev(0x90, 60, 100));
		p.apply(ev(0x90, 72, 100));
		p.apply(ev(0x90, 64, 100));
		p.flush();
		expect(p.voct(0) == v(72) && p.voct(1) == v(64) && p.voct(2) == v(60), "HIGH->LOW: voice 1 highest");
	}
	{
		// Issue found by the Live -> Rack -> Live round trip: a 16-note chord arriving note by note
		// (lowest first, as Live sends it) must not move voices while it builds up.
		for (auto mode : {rb::MidiPolyVoice::HIGH_LOW, rb::MidiPolyVoice::LOW_HIGH}) {
			rb::MidiPolyVoice p;
			p.voices = 16;
			p.mode = mode;
			for (int n = 65; n <= 80; ++n) p.apply(ev(0x90, n, 100));
			bool untouched = !p.anyGate();  // nothing dealt before flush
			p.flush();
			bool order = true;
			for (int i = 0; i < 16; ++i) order &= p.voct(i) == v(mode == rb::MidiPolyVoice::HIGH_LOW ? 80 - i : 65 + i);
			expect(untouched && order && p.takeStarted() == 0xFFFF,
			       mode == rb::MidiPolyVoice::HIGH_LOW ? "HIGH->LOW: a 16-note chord is dealt once, voice 1 = 80 ... voice 16 = 65"
			                                           : "LOW->HIGH: a 16-note chord is dealt once, voice 1 = 65 ... voice 16 = 80");
			for (int n = 65; n <= 80; ++n) p.apply(ev(0x80, n, 0));
			for (int n = 62; n <= 77; ++n) p.apply(ev(0x90, n, 100));
			p.flush();
			expect(p.voct(0) == v(mode == rb::MidiPolyVoice::HIGH_LOW ? 77 : 62) && p.takeStarted() == 0xFFFF,
			       "the next chord is dealt once too, every voice restarts once");
		}
		rb::MidiPolyVoice q;
		q.voices = 4;
		q.mode = rb::MidiPolyVoice::HIGH_LOW;
		q.apply(ev(0x90, 60, 100));
		q.apply(ev(0x80, 60, 0));  // on and off within one sample
		q.flush();
		expect(!q.anyGate(), "a note released in the same sample it started never sounds");
	}
	{
		rb::MidiPolyVoice p;
		p.voices = 16;
		bool all = true;
		for (int n = 0; n < 16; ++n) all &= p.apply(ev(0x90, 48 + n, 100)) == n;
		expect(all && p.anyGate(), "sixteen notes, sixteen voices");
		p.voices = 99;
		expect(p.count() == 16, "voice count is clamped to 16");
	}
	{
		// Issue #5: reducing the voice count and restoring it must not resurrect
		// released voices. ROTATE, four notes played and released, shrink then grow.
		rb::MidiPolyVoice p;
		p.setVoices(4);
		p.apply(ev(0x90, 60, 100));
		p.apply(ev(0x90, 61, 100));
		p.apply(ev(0x90, 62, 100));
		p.apply(ev(0x90, 63, 100));
		expect(p.gate(0) && p.gate(1) && p.gate(2) && p.gate(3), "issue #5: four notes on four ROTATE voices");
		p.apply(ev(0x80, 60, 0));
		p.apply(ev(0x80, 61, 0));
		p.apply(ev(0x80, 62, 0));
		p.apply(ev(0x80, 63, 0));
		p.setVoices(2);
		p.setVoices(4);
		expect(!p.gate(0) && !p.gate(1) && !p.gate(2) && !p.gate(3) && !p.anyGate(),
		       "issue #5: shrink to 2 and grow back to 4 leaves gates 0,0,0,0");
		expect(p.apply(ev(0x90, 60, 100)) == 0 && p.gate(0), "issue #5: a fresh note-on still gates after shrink/grow");
	}
	{
		// Issue #5, held variant: a shrink while notes sound retires the removed
		// voices; growing again leaves them silent until the next note-on.
		rb::MidiPolyVoice p;
		p.setVoices(4);
		p.apply(ev(0x90, 60, 100));
		p.apply(ev(0x90, 61, 100));
		p.apply(ev(0x90, 62, 100));
		p.apply(ev(0x90, 63, 100));
		p.setVoices(2);
		expect(p.gate(0) && p.gate(1) && !p.gate(2) && !p.gate(3), "issue #5: shrink to 2 retires held voices 3 and 4");
		p.setVoices(4);
		expect(p.gate(0) && p.gate(1) && !p.gate(2) && !p.gate(3), "issue #5: growing back does not resurrect retired held voices");
		expect((p.takeStarted() & 0b1100) == 0, "issue #5: retired voices leave no started bit after regrowth");
		expect(p.apply(ev(0x90, 65, 100)) == 2 && p.gate(2), "issue #5: a fresh note-on gates a retired voice");
	}
	{
		// Issue #5: changing the channel releases notes held on the previous channel.
		rb::MidiPolyVoice p;
		p.setVoices(4);
		expect(p.apply(ev(0x90, 60, 100)) == 0 && p.gate(0), "issue #5: channel 0 note held on voice 1");
		p.setChannel(1);
		expect(!p.anyGate(), "issue #5: setChannel(1) releases the note held on channel 0");
		expect(p.apply(ev(0x80, 60, 0)) == -1 && !p.anyGate(), "issue #5: a note-off on the old channel is ignored");
		expect(p.apply(ev(0x91, 60, 100)) == 1 && p.gate(1), "issue #5: a fresh note-on on channel 1 gates");
		p.setChannel(1);
		expect(p.gate(1), "issue #5: setChannel to the same channel releases nothing");
	}
	{
		// Issue #5: a shrink below the voices a pending sorted chord would take
		// drops the pending starts, so flush() deals nothing and fires no RETRIG.
		rb::MidiPolyVoice p;
		p.setVoices(4);
		p.mode = rb::MidiPolyVoice::LOW_HIGH;
		p.apply(ev(0x90, 60, 100));
		p.apply(ev(0x90, 64, 100));
		p.apply(ev(0x90, 67, 100));
		p.apply(ev(0x90, 72, 100));
		expect(!p.anyGate(), "issue #5: LOW->HIGH note-ons are pending, nothing dealt before flush");
		p.setVoices(2);
		p.flush();
		expect(!p.anyGate() && p.takeStarted() == 0, "issue #5: shrink below pending voices, flush leaves gates low and takeStarted() == 0");
		p.apply(ev(0x90, 60, 100));
		p.flush();
		expect(p.gate(0) && p.voct(0) == v(60) && p.takeStarted() == 0b1, "issue #5: a fresh note-on still deals and retriggers after the shrink");
	}
	std::printf("\n%d/%d checks passed\n", checks - failures, checks);
	return failures ? 1 : 0;
}
