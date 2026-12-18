// rackbridge I/O: one instrument with 4 buses to Rack and 4 buses from Rack.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Inputs: 32 stereo aux buses "to Rack A 1/2" .. "to Rack D 15/16". Live lists each as a
// target for other tracks' outputs (and for CV Instrument / CV Tools outputs), so a
// voice's pitch, gate, velocity and CCs reach Rack through one plug-in. Every pair
// arrives in the same process() call, so all of them are sample-aligned by design.
// Outputs: "from Rack A 1/2" is the main output (plays on this track), "from Rack A 3/4"
// .. "from Rack D 15/16" are aux outputs other tracks pick under Audio From. It is an
// instrument because Live offers an instrument's extra outputs to other tracks.
// Bus A is the TO RACK / FROM RACK bus parameter, B..D the next three.
#include "rbvst_io.h"

namespace rbvst {

using namespace io;

namespace {

constexpr double kMarginMin = 0.5, kMarginMax = 20.0, kMarginDefault = 1.5;

void textFirst(double v, char* b, size_t n) {
	const int f = int(std::lround(v));
	std::snprintf(b, n, "A = bus %02d (A-D: %02d-%02d)", f, f, f + IO::kBuses - 1);
}
void textMs1(double v, char* b, size_t n) { std::snprintf(b, n, "%.1f", v); }

std::u16string busName(const char* dir, int bus, int pair) {
	char b[48];
	std::snprintf(b, sizeof b, "%s %c %d/%d", dir, 'A' + bus, 2 * pair + 1, 2 * pair + 2);
	std::u16string s;
	for (const char* p = b; *p; ++p) s += char16_t(*p);
	return s;
}

}  // namespace

IO::IO() {
	in_[kToRackBus] = 0.0;  // bus 1
	in_[kFromRackBus] = 0.0;
	in_[kMargin] = (kMarginDefault - kMarginMin) / (kMarginMax - kMarginMin);
	in_[kAuto] = 1.0;
}

tresult PLUGIN_API IO::initialize(FUnknown* context) {
	tresult r = SingleComponentEffect::initialize(context);
	if (r != kResultOk) return r;

	for (int b = 0; b < kBuses; ++b)
		for (int p = 0; p < kPairs; ++p)
			addAudioInput(reinterpret_cast<const TChar*>(busName("to Rack", b, p).c_str()), SpeakerArr::kStereo,
			              kAux, 0);
	for (int b = 0; b < kBuses; ++b)
		for (int p = 0; p < kPairs; ++p)
			addAudioOutput(reinterpret_cast<const TChar*>(busName("from Rack", b, p).c_str()), SpeakerArr::kStereo,
			               b == 0 && p == 0 ? kMain : kAux, b == 0 && p == 0 ? BusInfo::kDefaultActive : 0);
	addEventInput(STR16("MIDI In"), 1);  // an instrument: Live puts it on a MIDI track

	const int32 list = ParameterInfo::kCanAutomate | ParameterInfo::kIsList;
	const int32 steps = kNumBuses - kBuses;
	parameters.addParameter(
	    new FormatParameter(STR16("To Rack"), kToRackBus, nullptr, 1, 1 + steps, 1, steps, list, textFirst));
	parameters.addParameter(
	    new FormatParameter(STR16("From Rack"), kFromRackBus, nullptr, 1, 1 + steps, 1, steps, list, textFirst));
	parameters.addParameter(new FormatParameter(STR16("Margin"), kMargin, STR16("ms"), kMarginMin, kMarginMax,
	                                            kMarginDefault, 0, ParameterInfo::kCanAutomate, textMs1));
	parameters.addParameter(new FormatParameter(STR16("Auto"), kAuto, nullptr, 0, 1, 1, 1, list, textOnOff, parseOnOff));
	return kResultOk;
}

tresult PLUGIN_API IO::terminate() {
	worker_.stop();
	for (auto& t : tx_) t.close();
	for (auto& r : rx_) r.close();
	return SingleComponentEffect::terminate();
}

tresult PLUGIN_API IO::setBusArrangements(SpeakerArrangement* inputs, int32 numIns, SpeakerArrangement* outputs,
                                          int32 numOuts) {
	for (int32 i = 0; i < numIns; ++i)
		if (inputs[i] != SpeakerArr::kStereo) return kResultFalse;
	for (int32 i = 0; i < numOuts; ++i)
		if (outputs[i] != SpeakerArr::kStereo) return kResultFalse;
	return SingleComponentEffect::setBusArrangements(inputs, numIns, outputs, numOuts);
}

tresult PLUGIN_API IO::canProcessSampleSize(int32 symbolicSampleSize) {
	return symbolicSampleSize == kSample32 ? kResultTrue : kResultFalse;
}

tresult PLUGIN_API IO::setupProcessing(ProcessSetup& setup) {
	sampleRate_ = setup.sampleRate > 0 ? setup.sampleRate : 48000;
	const size_t n = size_t(std::max<int32>(setup.maxSamplesPerBlock, 64));
	for (auto& s : scratch_) s.assign(n, 0.f);
	zeros_.assign(n, 0.f);
	return SingleComponentEffect::setupProcessing(setup);
}

// Opens the 4 + 4 streams (worker / setActive only; the caller holds guard_ or the
// audio thread is stopped). A bus another program sends on stays closed: retried.
void IO::openAll(int to, int from) {
	for (int b = 0; b < kBuses; ++b) {
		tx_[b].open(rb::busStreamName(rb::Dir::ToRack, to + b), 2 * kPairs, sampleRate_);
		rx_[b].open(rb::busStreamName(rb::Dir::ToLive, from + b));
	}
	openTo_ = to;
	openFrom_ = from;
	appliedMargin_ = -1;  // the new receivers get the settings again
	appliedAuto_ = -1;
}

tresult PLUGIN_API IO::setActive(TBool state) {
	worker_.stop();
	if (state) {
		if (scratch_[0].empty()) {
			for (auto& s : scratch_) s.assign(1024, 0.f);
			zeros_.assign(1024, 0.f);
		}
		openAll(toFirst(), fromFirst());
		applySettings(true);
		lastTryNs_ = rb::nowNs();
		worker_.start([this] { workerTick(); }, 20);
	} else {
		for (auto& t : tx_) t.close();
		for (auto& r : rx_) r.close();
		openTo_ = openFrom_ = 0;
	}
	return SingleComponentEffect::setActive(state);
}

// Worker thread: reopen when a bus parameter changed; while a send bus is taken by
// another program, try again once a second.
void IO::workerTick() {
	const int to = toFirst(), from = fromFirst();
	const int64_t now = rb::nowNs();
	bool failed = false;
	for (auto& t : tx_) failed = failed || t.status() != rb::Sender::Status::Ok;
	const bool moved = to != openTo_ || from != openFrom_;
	if (!moved && !(failed && now - lastTryNs_ >= 1'000'000'000)) return;
	guard_.lock();
	openAll(to, from);
	guard_.unlock();
	lastTryNs_ = now;
}

void IO::applySettings(bool force) {
	const double margin = kMarginMin + in_[kMargin].load() * (kMarginMax - kMarginMin);
	const int autoOn = in_[kAuto].load() >= 0.5 ? 1 : 0;
	if (!force && margin == appliedMargin_ && autoOn == appliedAuto_) return;
	for (auto& r : rx_) {
		r.setMarginMs(margin);  // atomics: safe on the audio thread
		r.setAutoMargin(autoOn != 0);
	}
	appliedMargin_ = margin;
	appliedAuto_ = autoOn;
}

tresult PLUGIN_API IO::process(ProcessData& data) {
	forEachParamChange(data.inputParameterChanges, [this](ParamID id, ParamValue v) {
		if (id < kNumIn) in_[id].store(v);
	});
	const int32 frames = data.numSamples;
	if (frames <= 0) return kResultOk;
	const int32 chunk = int32(zeros_.size());
	const bool entered = guard_.tryEnter();  // else the worker is reopening: this block is skipped
	if (entered) applySettings(false);
	const int64_t now = rb::nowNs();

	// to Rack: every input pair of a bus in one write, so they stay sample-aligned
	for (int b = 0; b < kBuses && entered; ++b) {
		for (int32 done = 0; done < frames;) {
			const int32 n = std::min(frames - done, chunk);
			const float* src[2 * kPairs];
			for (int p = 0; p < kPairs; ++p) {
				const int32 i = b * kPairs + p;
				const bool live = i < data.numInputs && data.inputs[i].numChannels >= 2 && data.inputs[i].channelBuffers32;
				src[2 * p] = live ? data.inputs[i].channelBuffers32[0] + done : zeros_.data();
				src[2 * p + 1] = live ? data.inputs[i].channelBuffers32[1] + done : zeros_.data();
			}
			tx_[b].write(src, 2 * kPairs, uint32_t(n), now);
			done += n;
		}
	}

	// from Rack: each bus's 16 channels onto its 8 output pairs
	for (int b = 0; b < kBuses; ++b) {
		for (int32 done = 0; done < frames;) {
			const int32 n = std::min(frames - done, chunk);
			float* sp[2 * kPairs];
			for (int c = 0; c < 2 * kPairs; ++c) sp[c] = scratch_[c].data();
			if (entered) {
				rx_[b].processChannels(sp, 0, 2 * kPairs, uint32_t(n), sampleRate_, now);
			} else {
				for (auto* s : sp) std::fill_n(s, n, 0.f);
			}
			for (int p = 0; p < kPairs; ++p) {
				const int32 o = b * kPairs + p;
				if (o >= data.numOutputs || !data.outputs[o].channelBuffers32) continue;
				AudioBusBuffers& ob = data.outputs[o];
				for (int32 c = 0; c < ob.numChannels; ++c)
					if (c < 2) std::copy_n(sp[2 * p + c], n, ob.channelBuffers32[c] + done);
					else std::fill_n(ob.channelBuffers32[c] + done, n, 0.f);
				ob.silenceFlags = 0;
			}
			done += n;
		}
	}
	if (entered) guard_.leave();
	return kResultOk;
}

tresult PLUGIN_API IO::setState(IBStream* state) {
	double v[kNumIn];
	for (int i = 0; i < kNumIn; ++i) v[i] = in_[i].load();
	tresult r = readParamState(state, kStateMagic, v);
	if (r != kResultOk) return r;
	for (int i = 0; i < kNumIn; ++i) {
		in_[i].store(v[i]);
		setParamNormalized(ParamID(i), v[i]);
	}
	return kResultOk;
}

tresult PLUGIN_API IO::getState(IBStream* state) { return writeParamState(state, kStateMagic, in_); }

}  // namespace rbvst
