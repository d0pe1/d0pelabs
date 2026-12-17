// rackbridge Send: writes the track's stereo signal to an rbcore stream.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "rbvst_send.h"

namespace rbvst {

using namespace send;

namespace {

void textStatus(double v, char* b, size_t n) {
	static const char* names[] = {"off", "ok", "name in use", "error"};
	std::snprintf(b, n, "%s", names[std::clamp(int(v), 0, 3)]);
}
void textYesNo(double v, char* b, size_t n) { std::snprintf(b, n, "%s", v >= 0.5 ? "yes" : "no"); }

}  // namespace

Send::Send() {
	in_[kBus] = normFromStep(1, kNumBuses - 1, 1);
	in_[kThru] = 1.0;
}

tresult PLUGIN_API Send::initialize(FUnknown* context) {
	tresult r = SingleComponentEffect::initialize(context);
	if (r != kResultOk) return r;

	addAudioInput(STR16("Stereo In"), SpeakerArr::kStereo);
	addAudioOutput(STR16("Stereo Out"), SpeakerArr::kStereo);

	const int32 list = ParameterInfo::kCanAutomate | ParameterInfo::kIsList;
	const int32 roList = ParameterInfo::kIsReadOnly | ParameterInfo::kIsList;
	parameters.addParameter(new FormatParameter(STR16("Bus"), kBus, nullptr, 1, kNumBuses, 1, kNumBuses - 1, list,
	                                            textBus));
	parameters.addParameter(new FormatParameter(STR16("Thru"), kThru, nullptr, 0, 1, 1, 1, list, textOnOff, parseOnOff));
	parameters.addParameter(new FormatParameter(STR16("Status"), kStatus, nullptr, 0, 3, 0, 3, roList, textStatus));
	parameters.addParameter(
	    new FormatParameter(STR16("Receiver listening"), kListening, nullptr, 0, 1, 0, 1, roList, textYesNo));
	return kResultOk;
}

tresult PLUGIN_API Send::terminate() {
	worker_.stop();
	tx_.close();
	return SingleComponentEffect::terminate();
}

tresult PLUGIN_API Send::setBusArrangements(SpeakerArrangement* inputs, int32 numIns, SpeakerArrangement* outputs,
                                            int32 numOuts) {
	if (numIns == 1 && numOuts == 1 && inputs[0] == SpeakerArr::kStereo && outputs[0] == SpeakerArr::kStereo)
		return SingleComponentEffect::setBusArrangements(inputs, numIns, outputs, numOuts);
	return kResultFalse;
}

tresult PLUGIN_API Send::canProcessSampleSize(int32 symbolicSampleSize) {
	return symbolicSampleSize == kSample32 ? kResultTrue : kResultFalse;
}

tresult PLUGIN_API Send::setupProcessing(ProcessSetup& setup) {
	sampleRate_ = setup.sampleRate > 0 ? setup.sampleRate : 48000;
	return SingleComponentEffect::setupProcessing(setup);
}

int Send::statusOf(rb::Sender::Status s) {
	switch (s) {
		case rb::Sender::Status::Ok: return kOk;
		case rb::Sender::Status::NameInUse: return kNameInUse;
		case rb::Sender::Status::Error: return kError;
		default: return kOff;
	}
}

tresult PLUGIN_API Send::setActive(TBool state) {
	worker_.stop();
	if (state) {
		openBus_ = bus();
		status_ = statusOf(tx_.open(busStream(openBus_), 2, sampleRate_));
		lastTryNs_ = rb::nowNs();
		worker_.start([this] { workerTick(); }, 20);
	} else {
		tx_.close();  // releases the name at once, so another producer may take it
		status_ = kOff;
		listening_ = false;
		openBus_ = 0;
	}
	return SingleComponentEffect::setActive(state);
}

// Worker thread: reopen when BUS changed; while the name is taken (or the open
// failed), try again once a second.
void Send::workerTick() {
	const int want = bus();
	const int64_t now = rb::nowNs();
	const int st = status_.load();
	const bool retry = (st == kNameInUse || st == kError) && now - lastTryNs_ >= 1'000'000'000;
	if (want == openBus_ && !retry) return;
	guard_.lock();
	const int s = statusOf(tx_.open(busStream(want), 2, sampleRate_));
	status_ = s;
	guard_.unlock();
	openBus_ = want;
	lastTryNs_ = now;
}

tresult PLUGIN_API Send::process(ProcessData& data) {
	forEachParamChange(data.inputParameterChanges, [this](ParamID id, ParamValue v) {
		if (id < kNumIn) in_[id].store(v);
	});

	const int32 frames = data.numSamples;
	if (frames > 0) {
		float* const* in = (data.numInputs > 0 && data.inputs[0].numChannels >= 2 && data.inputs[0].channelBuffers32)
		                       ? data.inputs[0].channelBuffers32
		                       : nullptr;
		if (guard_.tryEnter()) {
			const float* src[2] = {in ? in[0] : nullptr, in ? in[1] : nullptr};  // null channels send silence
			tx_.write(src, 2, uint32_t(frames));
			status_.store(statusOf(tx_.status()));
			listening_.store(tx_.consumerConnected());
			guard_.leave();
		}  // else the worker is reopening the stream: this block is not sent

		if (data.numOutputs > 0 && data.outputs[0].channelBuffers32) {
			AudioBusBuffers& ob = data.outputs[0];
			const bool thru = in && in_[kThru].load() >= 0.5;
			for (int32 c = 0; c < ob.numChannels; ++c) {
				float* o = ob.channelBuffers32[c];
				if (thru && c < 2) {
					if (o != in[c]) std::copy_n(in[c], frames, o);
				} else {
					std::fill_n(o, frames, 0.f);
				}
			}
			const int32 nc = std::clamp<int32>(ob.numChannels, 0, 63);
			ob.silenceFlags = thru ? data.inputs[0].silenceFlags : (uint64(1) << nc) - 1;
		}
	}

	// Read-only parameters, sent when they change.
	const double v[2] = {status_.load() / 3.0, listening_.load() ? 1.0 : 0.0};
	const ParamID ids[2] = {kStatus, kListening};
	for (int i = 0; i < 2; ++i) {
		if (v[i] == sent_[i] || !data.outputParameterChanges) continue;
		sendOutputParam(data.outputParameterChanges, ids[i], v[i]);
		sent_[i] = v[i];
	}
	return kResultOk;
}

tresult PLUGIN_API Send::setState(IBStream* state) {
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

tresult PLUGIN_API Send::getState(IBStream* state) { return writeParamState(state, kStateMagic, in_); }

}  // namespace rbvst
