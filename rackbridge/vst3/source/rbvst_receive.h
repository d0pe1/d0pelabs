// rackbridge Receive: plays one stereo pair of an rbcore stream into the track.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "public.sdk/source/vst/vstsinglecomponenteffect.h"

#include <rb/receiver.hpp>
#include <rb/sync.hpp>

#include <vector>

#include "rbvst_common.h"
#include "rbvst_ids.h"

namespace rbvst {

class Receive : public SingleComponentEffect {
public:
	Receive();
	static FUnknown* createInstance(void*) { return static_cast<IAudioProcessor*>(new Receive); }

	tresult PLUGIN_API initialize(FUnknown* context) SMTG_OVERRIDE;
	tresult PLUGIN_API terminate() SMTG_OVERRIDE;
	tresult PLUGIN_API setBusArrangements(SpeakerArrangement* inputs, int32 numIns, SpeakerArrangement* outputs,
	                                      int32 numOuts) SMTG_OVERRIDE;
	tresult PLUGIN_API canProcessSampleSize(int32 symbolicSampleSize) SMTG_OVERRIDE;
	tresult PLUGIN_API setupProcessing(ProcessSetup& setup) SMTG_OVERRIDE;
	tresult PLUGIN_API setActive(TBool state) SMTG_OVERRIDE;
	tresult PLUGIN_API setProcessing(TBool) SMTG_OVERRIDE { return kResultOk; }
	tresult PLUGIN_API process(ProcessData& data) SMTG_OVERRIDE;
	// Zero on purpose: the bridge's own latency is shown as a parameter instead, so
	// Live's delay compensation never changes (the outboard rig depends on it).
	uint32 PLUGIN_API getLatencySamples() SMTG_OVERRIDE { return 0; }
	// Audio comes from the stream, not the input: keep processing through silence.
	uint32 PLUGIN_API getTailSamples() SMTG_OVERRIDE { return kInfiniteTail; }
	tresult PLUGIN_API setState(IBStream* state) SMTG_OVERRIDE;
	tresult PLUGIN_API getState(IBStream* state) SMTG_OVERRIDE;
	IPlugView* PLUGIN_API createView(FIDString name) SMTG_OVERRIDE {
		return FIDStringsEqual(name, ViewType::kEditor)
		           ? createEditor(this, "rackbridge Receive",
		                          "Plays a bus from VCV Rack's SEND module on this track. Pick SEND's bus and "
		                          "the pair of its inputs to hear.")
		           : nullptr;
	}

	static constexpr int32 kStateMagic = 0x52784252;  // "RBxR"

private:
	int bus() const { return stepFromNorm(in_[receive::kBus].load(), kNumBuses - 1, 1); }
	void applySettings(bool force);
	void workerTick();
	void publishOutputs(IParameterChanges* out, int32 frames);
	void measure(const ProcessContext* ctx, bool havePos, double pos, double rate, int64_t now);

	rb::Receiver rx_;
	rb::LatenessMeter meter_;  // audio thread (latest() from any)
	StreamGuard guard_;
	Worker worker_;
	std::atomic<double> in_[receive::kNumIn];

	std::atomic<int> openGen_{0};  // bumped by every (re)open: the meter starts over

	// worker-owned (and setActive's, while the worker is stopped)
	int openBus_ = 0;
	bool rxOpen_ = false;
	int64_t lastTryNs_ = 0;

	// audio thread
	double sampleRate_ = 48000;
	std::vector<float> scratch_[2];
	double appliedMargin_ = -1;
	int appliedAuto_ = -1;
	int64_t sinceOutput_ = 0;
	int meterGen_ = -1;
	double sent_[5] = {-1, -1, -1, -1, -1};
};

}  // namespace rbvst
