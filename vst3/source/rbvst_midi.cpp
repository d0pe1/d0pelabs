// rackbridge MIDI: Live's MIDI (16 channels) to Rack's VOICE modules, sample-accurate.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// An instrument on a MIDI track; other MIDI tracks route into it on their own channel
// (one channel = one voice in Rack). Every event is stamped with the frame of the
// one-channel timeline stream "midi" it belongs to (block start + sample offset) and
// appended to the event ring (core/include/rb/midi.hpp). Live hands notes to plug-ins
// on the first sample at or after their grid time (docs/DESIGN.md), and Rack fires
// them on that frame, so the path is as exact as audio.
//
// Notes and poly pressure arrive as VST3 events. CCs, pitch bend and channel pressure
// reach a VST3 plug-in only as parameter changes through IMidiMapping, so there is a
// hidden parameter for each (channel, controller): 16 x (128 CCs + bend + pressure).
#include "rbvst_midi.h"

#include "pluginterfaces/vst/ivstevents.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"

#include <algorithm>

namespace rbvst {

namespace {
constexpr ParamID kCtlBase = 1000;
constexpr int kCtlPerChannel = 130;  // CC 0-127, 128 = pitch bend, 129 = channel pressure
ParamID ctlId(int ch, int ctl) { return kCtlBase + ParamID(ch * kCtlPerChannel + ctl); }
}  // namespace

tresult PLUGIN_API Midi::initialize(FUnknown* context) {
	tresult r = SingleComponentEffect::initialize(context);
	if (r != kResultOk) return r;
	addAudioOutput(STR16("Out"), SpeakerArr::kStereo);  // silent: Live wants an instrument to have one
	addEventInput(STR16("MIDI In"), 16);
	for (int ch = 0; ch < 16; ++ch)
		for (int c = 0; c < kCtlPerChannel; ++c) {
			char name[32];
			std::snprintf(name, sizeof name, c < 128 ? "Ch%d CC%d" : (c == 128 ? "Ch%d Bend" : "Ch%d Pressure"), ch + 1, c);
			String128 t;
			UString(t, 128).fromAscii(name);
			parameters.addParameter(t, nullptr, 0, c == 128 ? 0.5 : 0.0, ParameterInfo::kIsHidden, ctlId(ch, c));
		}
	return kResultOk;
}

tresult PLUGIN_API Midi::getMidiControllerAssignment(int32 bus, int16 channel, CtrlNumber cc, ParamID& id) {
	if (bus != 0 || channel < 0 || channel > 15) return kResultFalse;
	if (cc >= 0 && cc < 128) return id = ctlId(channel, cc), kResultTrue;
	if (cc == kPitchBend) return id = ctlId(channel, 128), kResultTrue;
	if (cc == kAfterTouch) return id = ctlId(channel, 129), kResultTrue;
	return kResultFalse;
}

tresult PLUGIN_API Midi::terminate() {
	worker_.stop();
	tx_.close();
	ring_.close();
	return SingleComponentEffect::terminate();
}

tresult PLUGIN_API Midi::setBusArrangements(SpeakerArrangement*, int32 numIns, SpeakerArrangement* outputs,
                                            int32 numOuts) {
	if (numIns == 0 && numOuts == 1 && outputs[0] == SpeakerArr::kStereo) return kResultTrue;
	return kResultFalse;
}

tresult PLUGIN_API Midi::canProcessSampleSize(int32 s) { return s == kSample32 ? kResultTrue : kResultFalse; }

tresult PLUGIN_API Midi::setupProcessing(ProcessSetup& setup) {
	sampleRate_ = setup.sampleRate > 0 ? setup.sampleRate : 48000;
	zeros_.assign(size_t(std::max<int32>(setup.maxSamplesPerBlock, 64)), 0.f);
	return SingleComponentEffect::setupProcessing(setup);
}

void Midi::openStreams() {
	if (!ring_.isOpen()) ring_.open();
	status_ = int(tx_.open(rb::kMidiStream, 1, sampleRate_));
	lastTryNs_ = rb::nowNs();
}

tresult PLUGIN_API Midi::setActive(TBool state) {
	worker_.stop();
	if (state) {
		if (zeros_.empty()) zeros_.assign(1024, 0.f);
		openStreams();
		worker_.start([this] { workerTick(); }, 100);
	} else {
		tx_.close();
		status_ = int(rb::Sender::Status::Closed);
	}
	return SingleComponentEffect::setActive(state);
}

// Worker: while another program owns the "midi" stream (a second rackbridge MIDI), retry once a second.
void Midi::workerTick() {
	if (status_.load() == int(rb::Sender::Status::Ok) && tx_.status() == rb::Sender::Status::Ok) return;
	if (rb::nowNs() - lastTryNs_ < 1'000'000'000) return;
	guard_.lock();
	openStreams();
	guard_.unlock();
}

tresult PLUGIN_API Midi::process(ProcessData& data) {
	const int32 frames = data.numSamples;
	if (data.numOutputs > 0 && data.outputs[0].channelBuffers32) {
		for (int32 c = 0; c < data.outputs[0].numChannels; ++c) std::fill_n(data.outputs[0].channelBuffers32[c], std::max(frames, 0), 0.f);
		data.outputs[0].silenceFlags = 3;
	}
	if (frames <= 0) return kResultOk;

	// Song position at block start, when the transport runs: each event gets its own
	// (Rack's VOICE holds early events until LINK's beat reaches it).
	const ProcessContext* ctx = data.processContext;
	constexpr uint32 kNeed = ProcessContext::kPlaying | ProcessContext::kTempoValid | ProcessContext::kProjectTimeMusicValid;
	beatValid_ = ctx && (ctx->state & kNeed) == kNeed && ctx->tempo > 0;
	beat0_ = beatValid_ ? ctx->projectTimeMusic : 0;
	beatsPerSample_ = beatValid_ ? ctx->tempo / (60.0 * sampleRate_) : 0;

	// Gather the block's MIDI in time order.
	int n = 0;
	auto add = [&](int32 offset, uint8_t status, int d1, int d2) {
		if (n >= kMaxEvents) return;
		pending_[n] = {std::clamp(offset, 0, frames - 1), n, status, uint8_t(d1 & 127), uint8_t(d2 & 127)};
		++n;
	};
	if (IEventList* ev = data.inputEvents) {
		for (int32 i = 0, k = ev->getEventCount(); i < k; ++i) {
			Event e{};
			if (ev->getEvent(i, e) != kResultOk) continue;
			switch (e.type) {
				case Event::kNoteOnEvent: {
					const int v = std::clamp(int(std::lround(e.noteOn.velocity * 127)), 1, 127);
					add(e.sampleOffset, uint8_t(0x90 | (e.noteOn.channel & 15)), e.noteOn.pitch, v);
					break;
				}
				case Event::kNoteOffEvent:
					add(e.sampleOffset, uint8_t(0x80 | (e.noteOff.channel & 15)), e.noteOff.pitch,
					    int(std::lround(e.noteOff.velocity * 127)));
					break;
				case Event::kPolyPressureEvent:
					add(e.sampleOffset, uint8_t(0xA0 | (e.polyPressure.channel & 15)), e.polyPressure.pitch,
					    int(std::lround(e.polyPressure.pressure * 127)));
					break;
				default: break;
			}
		}
	}
	if (IParameterChanges* pc = data.inputParameterChanges) {
		for (int32 i = 0, k = pc->getParameterCount(); i < k; ++i) {
			IParamValueQueue* q = pc->getParameterData(i);
			if (!q) continue;
			const ParamID id = q->getParameterId();
			if (id < kCtlBase || id >= kCtlBase + 16 * kCtlPerChannel) continue;
			const int ch = int(id - kCtlBase) / kCtlPerChannel, ctl = int(id - kCtlBase) % kCtlPerChannel;
			for (int32 j = 0, m = q->getPointCount(); j < m; ++j) {
				int32 off;
				ParamValue v;
				if (q->getPoint(j, off, v) != kResultOk) continue;
				if (ctl == 128) {
					const int b = std::clamp(int(std::lround(v * 16383)), 0, 16383);
					if (b == last_[ch][ctl]) continue;
					last_[ch][ctl] = b;
					add(off, uint8_t(0xE0 | ch), b & 127, b >> 7);
				} else {
					const int x = std::clamp(int(std::lround(v * 127)), 0, 127);
					if (x == last_[ch][ctl]) continue;
					last_[ch][ctl] = x;
					if (ctl == 129) add(off, uint8_t(0xD0 | ch), x, 0);
					else add(off, uint8_t(0xB0 | ch), ctl, x);
				}
			}
		}
	}
	std::sort(pending_, pending_ + n, [](const Pending& a, const Pending& b) {
		return a.offset != b.offset ? a.offset < b.offset : a.order < b.order;
	});

	if (guard_.tryEnter()) {
		if (tx_.status() == rb::Sender::Status::Ok && ring_.isOpen()) {
			const uint64_t f0 = tx_.nextFrame();
			const uint64_t token = tx_.token();
			for (int i = 0; i < n; ++i)
				ring_.push({f0 + uint64_t(pending_[i].offset), token, beat0_ + pending_[i].offset * beatsPerSample_,
				            pending_[i].status, pending_[i].d1, pending_[i].d2,
				            uint8_t(beatValid_ ? rb::MidiEvent::kBeatValid : 0), 0});
			for (int32 done = 0; done < frames;) {
				const int32 c = std::min<int32>(frames - done, int32(zeros_.size()));
				const float* src[1] = {zeros_.data()};
				tx_.write(src, 1, uint32_t(c));
				done += c;
			}
		}
		guard_.leave();
	}  // else the worker is reopening: this block's events are lost (only after a name conflict)
	return kResultOk;
}

}  // namespace rbvst
