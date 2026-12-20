// rackbridge Send: writes the track's stereo signal to one pair of a Live -> Rack bus
// (torack<NN>). Sends on the same bus share it through SharedBus, sample-aligned.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "rbvst_send.h"

#include "pluginterfaces/vst/ivstprocesscontext.h"

namespace rbvst {

using namespace send;

namespace {

void textStatus(double v, char* b, size_t n) {
	static const char* names[] = {"off", "ok", "name in use", "error", "pair in use"};
	std::snprintf(b, n, "%s", names[std::clamp(int(v), 0, 4)]);
}
void textSync(double v, char* b, size_t n) {
	static const char* names[] = {"by order", "continuous time", "system time"};
	std::snprintf(b, n, "%s", names[std::clamp(int(v), 0, 2)]);
}
void textPair(double v, char* b, size_t n) {
	const int p = std::clamp(int(std::lround(v)), 1, 8);
	std::snprintf(b, n, "%d/%d", 2 * p - 1, 2 * p);
}
bool parsePair(const char* s, double& v) {
	double x;
	if (!firstNumber(s, x)) return false;
	v = std::clamp(std::floor((x + 1) / 2), 1.0, 8.0);  // "3/4" or "3" -> pair 2
	return true;
}
void textYesNo(double v, char* b, size_t n) { std::snprintf(b, n, "%s", v >= 0.5 ? "yes" : "no"); }

}  // namespace

Send::Send() {
	in_[kBus] = normFromStep(1, kNumBuses - 1, 1);
	in_[kThru] = 1.0;
	in_[kPair] = 0.0;  // 1/2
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
	parameters.addParameter(new FormatParameter(STR16("Pair"), kPair, nullptr, 1, 8, 1, 7, list, textPair, parsePair));
	parameters.addParameter(new FormatParameter(STR16("Status"), kStatus, nullptr, 0, 4, 0, 4, roList, textStatus));
	parameters.addParameter(
	    new FormatParameter(STR16("Receiver listening"), kListening, nullptr, 0, 1, 0, 1, roList, textYesNo));
	parameters.addParameter(new FormatParameter(STR16("Sync"), kSync, nullptr, 0, 2, 0, 2, roList, textSync));
	return kResultOk;
}

tresult PLUGIN_API Send::terminate() {
	worker_.stop();
	leaveBus();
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

// Joins `bus` with `pair` (worker / setActive only). The audio thread sees the bus
// once shared_ is set, and only ever calls SharedBus::process, which checks membership.
void Send::joinBus(int bus, int pair) {
	SharedBus& b = SharedBus::get(bus);
	switch (b.join(pair, sampleRate_)) {
		case SharedBus::Join::Ok:
			openBus_ = bus;
			openPair_ = pair;
			joinedPair_ = pair;
			shared_ = &b;
			status_ = kOk;
			break;
		case SharedBus::Join::PairInUse: status_ = kPairInUse; break;
		case SharedBus::Join::NameInUse: status_ = kNameInUse; break;
		default: status_ = kError; break;
	}
}

void Send::leaveBus() {
	SharedBus* b = shared_.exchange(nullptr);
	if (b) b->leave(openPair_);
	openBus_ = openPair_ = 0;
	listening_ = false;
}

tresult PLUGIN_API Send::setActive(TBool state) {
	worker_.stop();
	leaveBus();
	if (state) {
		joinBus(bus(), pair());
		triedBus_ = bus();
		triedPair_ = pair();
		lastTryNs_ = rb::nowNs();
		worker_.start([this] { workerTick(); }, 20);
	} else {
		status_ = kOff;  // releases the pair (and the stream, if it was the last), so another may take it
	}
	return SingleComponentEffect::setActive(state);
}

// Worker thread: rejoin when BUS or PAIR changed; while the name or the pair is taken
// (or the open failed), try again once a second.
void Send::workerTick() {
	const int wantBus = bus(), wantPair = pair();
	const int64_t now = rb::nowNs();
	if (SharedBus* b = shared_.load()) {
		listening_ = b->consumerConnected();
		sync_ = int(b->sync());
	}
	const bool joined = shared_.load() != nullptr;
	const bool moved = joined && (wantBus != openBus_ || wantPair != openPair_);
	// not joined: try at once when BUS or PAIR changed, else once a second
	const bool retry = !joined && (wantBus != triedBus_ || wantPair != triedPair_ || now - lastTryNs_ >= 1'000'000'000);
	if (!moved && !retry) return;
	leaveBus();
	joinBus(wantBus, wantPair);
	triedBus_ = wantBus;
	triedPair_ = wantPair;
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
		if (SharedBus* b = shared_.load(std::memory_order_acquire)) {
			SharedBus::HostTime ht;
			if (const ProcessContext* pc = data.processContext) {
				ht.has[SharedBus::kCont] = (pc->state & ProcessContext::kContTimeValid) != 0;
				ht.t[SharedBus::kCont] = pc->continousTimeSamples;
				ht.has[SharedBus::kSys] = (pc->state & ProcessContext::kSystemTimeValid) != 0;
				ht.t[SharedBus::kSys] = pc->systemTime;
			}
			// null channels send silence
			b->process(joinedPair_.load(std::memory_order_relaxed), in ? in[0] : nullptr, in ? in[1] : nullptr,
			           frames, ht);
		}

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
	const double v[3] = {status_.load() / 4.0, listening_.load() ? 1.0 : 0.0, sync_.load() / 2.0};
	const ParamID ids[3] = {kStatus, kListening, kSync};
	for (int i = 0; i < 3; ++i) {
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
