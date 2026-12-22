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
					if (held_ < kMaxHeld) stack_[held_++] = {e.d1, e.d2, 0};
					note_ = e.d1;
					vel_ = e.d2;
					polyAt_ = 0;
					return true;
				}
				[[fallthrough]];
			case 0x80:
				remove(e.d1);
				if (held_ > 0) {  // legato back to the last held note, with its own velocity and poly pressure
					note_ = stack_[held_ - 1].note;
					vel_ = stack_[held_ - 1].vel;
					polyAt_ = stack_[held_ - 1].polyAt;
				}
				return false;
			case 0xA0:
				for (int i = 0; i < held_; ++i)
					if (stack_[i].note == e.d1) stack_[i].polyAt = e.d2;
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
	void setChannel(int ch) {
		if (ch == channel) return;
		channel = ch;
		allOff();
	}

	bool gate() const { return held_ > 0; }
	float voct() const { return (note_ - 60) / 12.f + bend() * bendRange / 12.f; }
	float bend() const { return bend_ / 8192.f; }  // -1..+1
	float velocity() const { return vel_ / 127.f * 10.f; }
	float aftertouch() const { return std::max(chanAt_, polyAt_) / 127.f * 10.f; }
	float cc(int i) const { return cc_[i] / 127.f * 10.f; }

private:
	static constexpr int kMaxHeld = 32;
	struct Held {
		int note, vel, polyAt;
	};
	void remove(int n) {
		int j = 0;
		for (int i = 0; i < held_; ++i)
			if (stack_[i].note != n) stack_[j++] = stack_[i];
		held_ = j;
	}
	Held stack_[kMaxHeld] = {};
	int held_ = 0;
	int note_ = 60, vel_ = 0, chanAt_ = 0, polyAt_ = 0, bend_ = 0;
	int cc_[4] = {};
};

// Several voices on one MIDI channel (VOICE's polyphony setting, 2..16). Each note-on takes
// a voice by the allocation mode; a note held again restarts the voice that holds it; when
// every voice is busy the oldest note is stolen. Pitch bend, channel pressure and CC are
// channel-wide; poly pressure follows its note. The sustain pedal (CC 64) holds releases.
// LOW_HIGH / HIGH_LOW: each note-on deals the sounding notes out by pitch (voice 1 = lowest,
// or highest), keeping the lowest (highest) ones when there are more notes than voices; a
// note-off closes its own voice without reshuffling the rest. For big chords.
// MPE: MIDI channel n plays voice n, with its own pitch bend and pressure (the channel
// setting is ignored); CC stays global.
class MidiPolyVoice {
public:
	enum Mode { ROTATE, REUSE, RESET, MPE, LOW_HIGH, HIGH_LOW };  // saved by value: keep the order
	static constexpr int kMax = 16;
	int channel = 0;
	int voices = 4;  // 1..16
	Mode mode = ROTATE;
	float bendRange = 2.f;
	int ccNum[4] = {1, 2, 3, 4};

	// Applies one event; returns the voice a note started on (retrigger), or -1.
	int apply(const MidiEvent& e) {
		const int type = e.status & 0xF0, ch = e.status & 0x0F;
		const int n = count();
		const bool mpe = mode == MPE;
		if (mpe ? ch >= n : ch != channel) return -1;
		switch (type) {
			case 0x90:
				if (e.d2 > 0) return mpe ? start(ch, e.d1, e.d2) : noteOn(e.d1, e.d2, n);
				[[fallthrough]];
			case 0x80:
				for (int j = 0; j < pendingN_; ++j)  // queued in the same sample: drop it
					if (pending_[j].note == e.d1) pending_[j--] = pending_[--pendingN_];
				for (int i = mpe ? ch : 0; i < (mpe ? ch + 1 : n); ++i)
					if (v_[i].held && v_[i].note == e.d1) {
						v_[i].held = false;
						if (!sustain_) v_[i].gate = false;
					}
				return -1;
			case 0xA0:
				for (int i = 0; i < n; ++i)
					if (v_[i].gate && v_[i].note == e.d1 && (!mpe || i == ch)) v_[i].polyAt = e.d2;
				return -1;
			case 0xD0:
				if (mpe) v_[ch].chanAt = e.d1;
				else chanAt_ = e.d1;
				return -1;
			case 0xE0:
				if (mpe) v_[ch].bend = (int(e.d2) << 7 | e.d1) - 8192;
				else bend_ = (int(e.d2) << 7 | e.d1) - 8192;
				return -1;
			case 0xB0:
				for (int i = 0; i < 4; ++i)
					if (ccNum[i] == e.d1) cc_[i] = e.d2;
				if (e.d1 == 64) {
					sustain_ = e.d2 >= 64;
					if (!sustain_)
						for (auto& v : v_) v.gate = v.held;
				}
				if (e.d1 == 123 || e.d1 == 120) allOff();
				return -1;
			default: return -1;
		}
	}
	void allOff() {
		pendingN_ = 0;
		for (auto& v : v_) v.gate = v.held = false;
		sustain_ = false;
	}
	void setChannel(int ch) {
		if (ch == channel) return;
		channel = ch;
		if (mode == MPE) return;  // channel is ignored in MPE
		allOff();
		started_ = 0;  // a transition emits no RETRIG
	}
	void setVoices(int n) {
		const int clamped = n < 1 ? 1 : n > kMax ? kMax : n;
		const int old = count();
		voices = clamped;
		if (clamped >= old) return;  // growing (or unchanged): no state change
		pendingN_ = 0;  // a queued start could deal into a retired voice
		for (int i = clamped; i < kMax; ++i) {
			v_[i].gate = v_[i].held = false;
			started_ &= ~(1u << i);
		}
	}
	int count() const { return voices < 1 ? 1 : voices > kMax ? kMax : voices; }
	// Voices (bit i = voice i) that started a note since the last call: their RETRIG fires.
	uint32_t takeStarted() {
		const uint32_t m = started_;
		started_ = 0;
		return m;
	}

	bool gate(int i) const { return v_[i].gate; }
	bool anyGate() const {
		for (int i = 0; i < count(); ++i)
			if (v_[i].gate) return true;
		return false;
	}
	float voct(int i) const { return (v_[i].note - 60) / 12.f + bend(i) * bendRange / 12.f; }
	float velocity(int i) const { return v_[i].vel / 127.f * 10.f; }
	float aftertouch(int i) const { return std::max(mode == MPE ? v_[i].chanAt : chanAt_, v_[i].polyAt) / 127.f * 10.f; }
	// -1..+1: the channel's bend, or in MPE the voice's own.
	float bend(int i = 0) const { return (mode == MPE ? v_[i].bend : bend_) / 8192.f; }
	float cc(int i) const { return cc_[i] / 127.f * 10.f; }

private:
	struct V {
		int note = 60, vel = 0, polyAt = 0, chanAt = 0, bend = 0;  // chanAt, bend: MPE only
		bool gate = false, held = false;
		bool used = false;  // has ever started a note (default note 60 is not history)
		uint32_t age = 0;  // order the voice last started in
	};
	int noteOn(int note, int vel, int n) {
		if (mode == LOW_HIGH || mode == HIGH_LOW) return sorted(note, vel, n);
		int pick = -1;
		for (int i = 0; i < n && pick < 0; ++i)  // the same note again: restart its voice
			if (v_[i].gate && v_[i].note == note) pick = i;
		if (pick < 0 && mode == REUSE)
			for (int i = 0; i < n && pick < 0; ++i)
				if (v_[i].used && !v_[i].gate && v_[i].note == note) pick = i;
		if (pick < 0) {
			const int start = mode == ROTATE || mode == REUSE ? (last_ + 1) % n : 0;
			for (int k = 0; k < n && pick < 0; ++k) {
				const int i = (start + k) % n;
				if (!v_[i].gate) pick = i;
			}
		}
		if (pick < 0) {  // all busy: steal the oldest
			pick = 0;
			for (int i = 1; i < n; ++i)
				if (v_[i].age < v_[pick].age) pick = i;
		}
		return start(pick, note, vel);
	}
	int start(int pick, int note, int vel) {
		V& v = v_[pick];
		v.note = note;
		v.vel = vel;
		v.polyAt = 0;
		v.gate = v.held = true;
		v.used = true;
		v.age = ++clock_;
		last_ = pick;
		started_ |= 1u << pick;
		return pick;
	}
	// Deal the sounding notes (and the new one) out by pitch.
	// LOW_HIGH / HIGH_LOW queue note-ons and deal them out once, in flush(): a chord's notes
	// arrive one by one within the same sample, and re-sorting after each would move voices
	// and fire RETRIG up to 15 times while the chord builds up. (Verified end to end
	// Live -> VOICE -> CV-MIDI -> Live: 16-note chords come back complete in both modes.)
	int sorted(int note, int vel, int) {
		for (int i = 0; i < pendingN_; ++i)
			if (pending_[i].note == note) {
				pending_[i].vel = vel;
				return -1;
			}
		if (pendingN_ < kMaxPending) pending_[pendingN_++] = {note, vel};
		return -1;
	}

public:
	// Deals queued note-ons out by pitch. Call once per sample after that sample's events.
	void flush() {
		if (pendingN_ == 0) return;
		const int n = count();
		struct E {
			int note, vel, polyAt;
			bool held, isNew;
		} e[kMax + kMaxPending];
		int k = 0;
		for (int i = 0; i < n; ++i) {
			if (!v_[i].gate) continue;
			bool again = false;
			for (int j = 0; j < pendingN_; ++j) again |= pending_[j].note == v_[i].note;
			if (!again) e[k++] = {v_[i].note, v_[i].vel, v_[i].polyAt, v_[i].held, false};
		}
		for (int j = 0; j < pendingN_; ++j) e[k++] = {pending_[j].note, pending_[j].vel, 0, true, true};
		pendingN_ = 0;
		const bool up = mode == LOW_HIGH;
		std::sort(e, e + k, [up](const E& a, const E& b) { return up ? a.note < b.note : a.note > b.note; });
		if (k > n) k = n;  // keep the lowest (highest) notes
		for (int i = 0; i < n; ++i) {
			V& v = v_[i];
			if (i >= k) {
				v.gate = v.held = false;
				continue;
			}
			if (e[i].isNew || !v.gate || v.note != e[i].note) {
				started_ |= 1u << i;
				v.age = ++clock_;
			}
			v.note = e[i].note;
			v.vel = e[i].vel;
			v.polyAt = e[i].polyAt;
			v.held = e[i].held;
			v.gate = true;
		}
	}

private:
	V v_[kMax];
	int last_ = -1;
	uint32_t clock_ = 0, started_ = 0;
	static constexpr int kMaxPending = 32;
	struct Pending {
		int note, vel;
	} pending_[kMaxPending];
	int pendingN_ = 0;
	bool sustain_ = false;
	int chanAt_ = 0, bend_ = 0;
	int cc_[4] = {};
};

}  // namespace rb
