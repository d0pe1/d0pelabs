// rackbridge MIDI: Live's MIDI as events stamped with a stream frame, for Rack.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The producer (Live plug-in "rackbridge MIDI") runs a one-channel stream "midi" of
// silence purely as a timeline, and appends every MIDI event to a shared ring with the
// stream frame it belongs to (the frame the block starts at + the event's sample
// offset). A consumer (Rack's VOICE modules) plays that stream through rb::Receiver,
// which follows the drift between the two clocks; each output frame knows which stream
// frame it is playing (Receiver::blockSource), and the events up to that frame fire
// then. So an event lands on the same frame a sample written at its offset would: as
// exact as audio (Live itself places notes on the first sample at or after the grid,
// docs/DESIGN.md).
//
// While Live's transport runs, each event also carries its song position (beats). Live
// computes every track ahead of what is heard by the set's overall delay compensation,
// so the events reach Rack early or late depending on the set. A consumer with a LINK
// beat line (which AUTO aligns to Live's audible grid) holds an early event until that
// line reaches the event's position (midiHoldBeats), so the gate lands on the grid
// whatever the set's compensation; a late event fires at once.
#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <string>

#include "shm.hpp"
#include "sync.hpp"

namespace rb {

constexpr const char* kMidiStream = "midi";  // the timeline stream (rackbridge.v1.midi)

struct MidiEvent {
	uint64_t frame;  // stream frame the event belongs to
	uint64_t token;  // the producer's stream token: events of an earlier producer are ignored
	double beat;  // Live's song position of the event (valid if flags & kBeatValid)
	uint8_t status, d1, d2, flags;  // a MIDI message (status with channel)
	uint32_t pad;
	static constexpr uint8_t kBeatValid = 1;  // the transport was running
};
static_assert(sizeof(MidiEvent) == 32, "MidiEvent layout is shared memory");

// How many beats an event at `eventBeat` is still ahead of `nowBeat`, compared by phase
// within the quantum (Live's song position and the Link beat agree only modulo the
// bar). Positive: hold it; 0: fire now (late, on time, or implausibly far ahead).
inline double midiHoldBeats(double eventBeat, double nowBeat, double quantum, double tempo, double maxAheadSec = 0.25) {
	const double d = wrapBeats(eventBeat - nowBeat, quantum);
	return d > 0 && d * 60.0 / tempo <= maxAheadSec ? d : 0.0;
}

class MidiRing {
public:
	static constexpr uint32_t kMagic = 0x3244494Du;  // "MID2" (32-byte events with a beat)
	static constexpr uint64_t kCapacity = 8192;  // events (power of two)

	// `name`: the ring's shared-memory name after "rackbridge.v1." (tests use their own).
	// "midi.events2": the 32-byte layout (the 24-byte one was "midi.events").
	bool open(const std::string& name = "midi.events2") {
		if (!shm_.open(SharedMemory::sanitizeName("rackbridge.v1." + name),
		               sizeof(Header) + kCapacity * sizeof(MidiEvent)))
			return false;
		h_ = static_cast<Header*>(shm_.data());
		ev_ = reinterpret_cast<MidiEvent*>(static_cast<char*>(shm_.data()) + sizeof(Header));
		if (shm_.created()) h_->magic.store(kMagic, std::memory_order_release);
		return true;
	}
	void close() {
		shm_.close();
		h_ = nullptr;
		ev_ = nullptr;
	}
	bool isOpen() const { return h_ != nullptr; }

	// Producer (one at a time: the owner of the "midi" stream). Real-time safe.
	void push(const MidiEvent& e) {
		const uint64_t n = h_->count.load(std::memory_order_relaxed);
		ev_[n & (kCapacity - 1)] = e;
		h_->count.store(n + 1, std::memory_order_release);
	}

	// Consumer: a read cursor. start() skips history; peek() gives the next event in
	// order without consuming it (false: none yet). A consumer more than the ring
	// behind jumps ahead.
	struct Cursor {
		uint64_t at = 0;
	};
	void start(Cursor& c) const { c.at = h_->count.load(std::memory_order_acquire); }
	bool peek(Cursor& c, MidiEvent& e) const {
		for (;;) {
			const uint64_t n = h_->count.load(std::memory_order_acquire);
			if (n - c.at > kCapacity) c.at = n - kCapacity;
			if (c.at >= n) return false;
			e = ev_[c.at & (kCapacity - 1)];
			// The producer may have lapped this slot while it was copied: check again.
			if (h_->count.load(std::memory_order_acquire) - c.at <= kCapacity) return true;
		}
	}

private:
	struct Header {
		std::atomic<uint32_t> magic;
		uint32_t version;
		alignas(64) std::atomic<uint64_t> count;  // events ever written
		char pad[64 - sizeof(std::atomic<uint64_t>)];
	};
	SharedMemory shm_;
	Header* h_ = nullptr;
	MidiEvent* ev_ = nullptr;
};

// One monophonic voice from one MIDI channel: last-note priority, legato (a held note
// comes back without a new gate), pitch bend added to V/OCT. Outputs in Rack volts.
class MidiVoice {
public:
	int channel = 0;  // 0..15
	float bendRange = 2.f;  // semitones
	int ccNum[4] = {1, 2, 3, 4};

	// Applies one event of any channel; true when it started a note (retrigger).
	bool apply(const MidiEvent& e) {
		const int type = e.status & 0xF0, ch = e.status & 0x0F;
		if (ch != channel) return false;
		switch (type) {
			case 0x90:
				if (e.d2 > 0) {
					remove(e.d1);
					if (held_ < kMaxHeld) stack_[held_++] = e.d1;
					note_ = e.d1;
					vel_ = e.d2;
					polyAt_ = 0;
					return true;
				}
				[[fallthrough]];
			case 0x80:
				remove(e.d1);
				if (held_ > 0) note_ = stack_[held_ - 1];  // legato back to the last held note
				return false;
			case 0xA0:
				if (e.d1 == note_) polyAt_ = e.d2;
				return false;
			case 0xD0: chanAt_ = e.d1; return false;
			case 0xE0: bend_ = (int(e.d2) << 7 | e.d1) - 8192; return false;
			case 0xB0:
				for (int i = 0; i < 4; ++i)
					if (ccNum[i] == e.d1) cc_[i] = e.d2;
				if (e.d1 == 123 || e.d1 == 120) held_ = 0;  // all notes / sound off
				return false;
			default: return false;
		}
	}
	void allOff() { held_ = 0; }

	bool gate() const { return held_ > 0; }
	float voct() const { return (note_ - 60) / 12.f + bend() * bendRange / 12.f; }
	float bend() const { return bend_ / 8192.f; }  // -1..+1
	float velocity() const { return vel_ / 127.f * 10.f; }
	float aftertouch() const { return std::max(chanAt_, polyAt_) / 127.f * 10.f; }
	float cc(int i) const { return cc_[i] / 127.f * 10.f; }

private:
	static constexpr int kMaxHeld = 32;
	void remove(int n) {
		int j = 0;
		for (int i = 0; i < held_; ++i)
			if (stack_[i] != n) stack_[j++] = stack_[i];
		held_ = j;
	}
	uint8_t stack_[kMaxHeld] = {};
	int held_ = 0;
	int note_ = 60, vel_ = 0, chanAt_ = 0, polyAt_ = 0, bend_ = 0;
	int cc_[4] = {};
};

}  // namespace rb
