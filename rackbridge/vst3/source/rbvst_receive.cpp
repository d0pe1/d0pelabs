// rackbridge Receive: plays one stereo pair of an rbcore stream into the track.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "rbvst_receive.h"

#include "pluginterfaces/vst/ivstprocesscontext.h"

namespace rbvst {

using namespace receive;

namespace {

constexpr double kMarginMin = 0.5, kMarginMax = 20.0, kMarginDefault = 1.5;
constexpr double kLatencyMax = 500.0, kDriftMax = 10000.0, kUnderrunsMax = 1e6;
constexpr double kLatenessMax = 250.0;  // the minimum means "no measurement"

void textPair(double v, char* b, size_t n) { std::snprintf(b, n, "%d/%d", 2 * int(v) - 1, 2 * int(v)); }
bool parsePair(const char* s, double& v) {
	double first;
	if (!firstNumber(s, first)) return false;
	v = std::floor((first + 1) / 2);  // "3/4" and "3" -> pair 2
	return true;
}
void textMs1(double v, char* b, size_t n) { std::snprintf(b, n, "%.1f ms", v); }
void textMs2(double v, char* b, size_t n) { std::snprintf(b, n, "%.2f ms", v); }
void textPpm(double v, char* b, size_t n) { std::snprintf(b, n, "%+.1f ppm", v); }
void textCount(double v, char* b, size_t n) { std::snprintf(b, n, "%.0f", v); }
void textMix(double v, char* b, size_t n) { std::snprintf(b, n, "%s", v >= 0.5 ? "add" : "replace"); }
bool parseMix(const char* s, double& v) {
	if (std::strstr(s, "add")) return v = 1, true;
	if (std::strstr(s, "rep")) return v = 0, true;
	return firstNumber(s, v);
}
void textLateness(double v, char* b, size_t n) {
	if (v <= -kLatenessMax) std::snprintf(b, n, "n/a");
	else std::snprintf(b, n, "%+.2f ms", v);
}
void textStatus(double v, char* b, size_t n) {
	static const char* names[] = {"no producer", "acquiring", "locked"};
	std::snprintf(b, n, "%s", names[std::clamp(int(v), 0, 2)]);
}

}  // namespace

Receive::Receive() {
	in_[kBus] = normFromStep(1, kNumBuses - 1, 1);
	in_[kPair] = normFromStep(1, 7, 1);
	in_[kMargin] = (kMarginDefault - kMarginMin) / (kMarginMax - kMarginMin);
	in_[kAuto] = 1.0;
	in_[kMix] = 0.0;
}

tresult PLUGIN_API Receive::initialize(FUnknown* context) {
	tresult r = SingleComponentEffect::initialize(context);
	if (r != kResultOk) return r;

	addAudioInput(STR16("Stereo In"), SpeakerArr::kStereo);
	addAudioOutput(STR16("Stereo Out"), SpeakerArr::kStereo);

	const int32 automate = ParameterInfo::kCanAutomate;
	const int32 list = ParameterInfo::kCanAutomate | ParameterInfo::kIsList;
	const int32 ro = ParameterInfo::kIsReadOnly;
	parameters.addParameter(new FormatParameter(STR16("Bus"), kBus, nullptr, 1, kNumBuses, 1, kNumBuses - 1, list,
	                                            textBus));
	parameters.addParameter(new FormatParameter(STR16("Pair"), kPair, nullptr, 1, 8, 1, 7, list, textPair, parsePair));
	parameters.addParameter(new FormatParameter(STR16("Margin"), kMargin, STR16("ms"), kMarginMin, kMarginMax,
	                                            kMarginDefault, 0, automate, textMs1));
	parameters.addParameter(new FormatParameter(STR16("Auto"), kAuto, nullptr, 0, 1, 1, 1, list, textOnOff, parseOnOff));
	parameters.addParameter(new FormatParameter(STR16("Mix"), kMix, nullptr, 0, 1, 0, 1, list, textMix, parseMix));

	parameters.addParameter(
	    new FormatParameter(STR16("Latency"), kLatency, STR16("ms"), 0, kLatencyMax, 0, 0, ro, textMs2));
	parameters.addParameter(
	    new FormatParameter(STR16("Drift"), kDrift, STR16("ppm"), -kDriftMax, kDriftMax, 0, 0, ro, textPpm));
	parameters.addParameter(
	    new FormatParameter(STR16("Underruns"), kUnderruns, nullptr, 0, kUnderrunsMax, 0, 0, ro, textCount));
	parameters.addParameter(new FormatParameter(STR16("Status"), kStatus, nullptr, 0, 2, 0, 2,
	                                            ro | ParameterInfo::kIsList, textStatus));
	parameters.addParameter(new FormatParameter(STR16("Lateness"), kLateness, STR16("ms"), -kLatenessMax,
	                                            kLatenessMax, -kLatenessMax, 0, ro, textLateness));
	return kResultOk;
}

tresult PLUGIN_API Receive::terminate() {
	worker_.stop();
	rx_.close();
	return SingleComponentEffect::terminate();
}

tresult PLUGIN_API Receive::setBusArrangements(SpeakerArrangement* inputs, int32 numIns,
                                               SpeakerArrangement* outputs, int32 numOuts) {
	if (numIns == 1 && numOuts == 1 && inputs[0] == SpeakerArr::kStereo && outputs[0] == SpeakerArr::kStereo)
		return SingleComponentEffect::setBusArrangements(inputs, numIns, outputs, numOuts);
	return kResultFalse;
}

tresult PLUGIN_API Receive::canProcessSampleSize(int32 symbolicSampleSize) {
	return symbolicSampleSize == kSample32 ? kResultTrue : kResultFalse;
}

tresult PLUGIN_API Receive::setupProcessing(ProcessSetup& setup) {
	sampleRate_ = setup.sampleRate > 0 ? setup.sampleRate : 48000;
	const size_t n = size_t(std::max<int32>(setup.maxSamplesPerBlock, 64));
	for (auto& s : scratch_) s.assign(n, 0.f);
	return SingleComponentEffect::setupProcessing(setup);
}

tresult PLUGIN_API Receive::setActive(TBool state) {
	worker_.stop();
	if (state) {
		if (scratch_[0].empty())
			for (auto& s : scratch_) s.assign(1024, 0.f);
		openBus_ = bus();
		rxOpen_ = rx_.open(rb::busStreamName(rb::Dir::ToLive, openBus_));
		openGen_.fetch_add(1, std::memory_order_relaxed);
		lastTryNs_ = rb::nowNs();
		applySettings(true);
		worker_.start([this] { workerTick(); }, 20);
	} else {
		rx_.close();
		rxOpen_ = false;
		openBus_ = 0;
	}
	return SingleComponentEffect::setActive(state);
}

// Worker thread: reopen when BUS changed, retry a failed open once a second.
void Receive::workerTick() {
	const int want = bus();
	const int64_t now = rb::nowNs();
	if (want == openBus_ && (rxOpen_ || now - lastTryNs_ < 1'000'000'000)) return;
	guard_.lock();
	rxOpen_ = rx_.open(rb::busStreamName(rb::Dir::ToLive, want));
	openGen_.fetch_add(1, std::memory_order_relaxed);
	guard_.unlock();
	openBus_ = want;
	lastTryNs_ = now;
}

void Receive::applySettings(bool force) {
	const double margin = kMarginMin + in_[kMargin].load() * (kMarginMax - kMarginMin);
	if (force || margin != appliedMargin_) {
		rx_.setMarginMs(margin);  // atomics: safe on the audio thread
		appliedMargin_ = margin;
	}
	const int autoOn = in_[kAuto].load() >= 0.5 ? 1 : 0;
	if (force || autoOn != appliedAuto_) {
		rx_.setAutoMargin(autoOn != 0);
		appliedAuto_ = autoOn;
	}
}

tresult PLUGIN_API Receive::process(ProcessData& data) {
	forEachParamChange(data.inputParameterChanges, [this](ParamID id, ParamValue v) {
		if (id < kNumIn) in_[id].store(v);
	});
	applySettings(false);

	const int32 frames = data.numSamples;
	if (frames > 0 && data.numOutputs > 0 && data.outputs[0].channelBuffers32) {
		AudioBusBuffers& ob = data.outputs[0];
		float* const* in = (data.numInputs > 0 && data.inputs[0].numChannels >= 2) ? data.inputs[0].channelBuffers32
		                                                                            : nullptr;
		const bool add = in && in_[kMix].load() >= 0.5;
		const uint32_t first = uint32_t(2 * (stepFromNorm(in_[kPair].load(), 7, 1) - 1));
		const int32 chunk = int32(scratch_[0].size());
		const bool entered = guard_.tryEnter();
		const int64_t now = rb::nowNs();
		bool havePos = false;  // the block's first frame played stream audio
		double pos = 0, rate = 0;
		for (int32 done = 0; done < frames;) {
			const int32 n = std::min(frames - done, chunk);
			float* sp[2] = {scratch_[0].data(), scratch_[1].data()};
			if (entered) {
				rx_.processChannels(sp, first, 2, uint32_t(n), sampleRate_, now);
				if (done == 0) havePos = rx_.blockSource(pos, rate);
			} else {
				std::fill_n(sp[0], n, 0.f);  // the worker is reopening the stream
				std::fill_n(sp[1], n, 0.f);
			}
			for (int32 c = 0; c < ob.numChannels; ++c) {
				float* o = ob.channelBuffers32[c] + done;
				if (c >= 2) {
					std::fill_n(o, n, 0.f);
					continue;
				}
				// The input may share memory with the output (in-place): read before write.
				if (add) {
					const float* x = in[c] + done;
					for (int32 i = 0; i < n; ++i) o[i] = x[i] + sp[c][i];
				} else {
					std::copy_n(sp[c], n, o);
				}
			}
			done += n;
		}
		if (entered) {
			measure(data.processContext, havePos, pos, rate, now);
			guard_.leave();
		}
		ob.silenceFlags = 0;
	}
	publishOutputs(data.outputParameterChanges, std::max<int32>(frames, 0));
	return kResultOk;
}

// Sync measurement (audio thread, inside the stream guard). Only while the host is
// playing with a valid tempo and musical position: then the ppq at block start is
// the grid position at which this block's first sample is heard (the plug-in reports
// 0 latency), and the producer's stamp says which beat it played at that frame.
void Receive::measure(const ProcessContext* ctx, bool havePos, double pos, double rate, int64_t now) {
	const int gen = openGen_.load(std::memory_order_relaxed);
	if (gen != meterGen_) {
		meterGen_ = gen;
		meter_.reset();
	}
	constexpr uint32 kNeed = ProcessContext::kPlaying | ProcessContext::kTempoValid | ProcessContext::kProjectTimeMusicValid;
	const bool host = ctx && (ctx->state & kNeed) == kNeed && ctx->tempo > 0;
	meter_.process(rx_, host && havePos, host ? ctx->projectTimeMusic : 0.0, host ? ctx->tempo : 0.0, pos, rate, now);
}

// Read-only parameters for the host's generic view, about 20 times a second.
void Receive::publishOutputs(IParameterChanges* out, int32 frames) {
	if (!out) return;
	sinceOutput_ += frames;
	const rb::ReceiverStats s = rx_.stats();
	const int status = !s.producerAlive ? kNoProducer : (s.locked ? kLocked : kAcquiring);
	const double statusNorm = status / 2.0;
	if (sinceOutput_ < int64_t(sampleRate_ * 0.05) && statusNorm == sent_[3]) return;
	sinceOutput_ = 0;
	double late = 0;
	const bool lateOk = meter_.latest(late, rb::nowNs());
	const double v[5] = {
	    std::clamp(s.latencyMs / kLatencyMax, 0.0, 1.0),
	    std::clamp((s.ppm + kDriftMax) / (2 * kDriftMax), 0.0, 1.0),
	    std::clamp(double(s.underruns) / kUnderrunsMax, 0.0, 1.0),
	    statusNorm,
	    lateOk ? std::clamp((late + kLatenessMax) / (2 * kLatenessMax), 1e-6, 1.0) : 0.0,
	};
	const ParamID ids[5] = {kLatency, kDrift, kUnderruns, kStatus, kLateness};
	for (int i = 0; i < 5; ++i) {
		if (v[i] == sent_[i]) continue;
		sendOutputParam(out, ids[i], v[i]);
		sent_[i] = v[i];
	}
}

tresult PLUGIN_API Receive::setState(IBStream* state) {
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

tresult PLUGIN_API Receive::getState(IBStream* state) { return writeParamState(state, kStateMagic, in_); }

}  // namespace rbvst
