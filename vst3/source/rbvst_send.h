// rackbridge Send: writes the track's stereo signal to an rbcore stream.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "public.sdk/source/vst/vstsinglecomponenteffect.h"

#include <rb/stream.hpp>

#include "rbvst_common.h"
#include "rbvst_ids.h"

namespace rbvst {

class Send : public SingleComponentEffect {
public:
	Send();
	static FUnknown* createInstance(void*) { return static_cast<IAudioProcessor*>(new Send); }

	tresult PLUGIN_API initialize(FUnknown* context) SMTG_OVERRIDE;
	tresult PLUGIN_API terminate() SMTG_OVERRIDE;
	tresult PLUGIN_API setBusArrangements(SpeakerArrangement* inputs, int32 numIns, SpeakerArrangement* outputs,
	                                      int32 numOuts) SMTG_OVERRIDE;
	tresult PLUGIN_API canProcessSampleSize(int32 symbolicSampleSize) SMTG_OVERRIDE;
	tresult PLUGIN_API setupProcessing(ProcessSetup& setup) SMTG_OVERRIDE;
	tresult PLUGIN_API setActive(TBool state) SMTG_OVERRIDE;
	tresult PLUGIN_API setProcessing(TBool) SMTG_OVERRIDE { return kResultOk; }
	tresult PLUGIN_API process(ProcessData& data) SMTG_OVERRIDE;
	uint32 PLUGIN_API getLatencySamples() SMTG_OVERRIDE { return 0; }
	// Keep feeding the stream through silence, so receivers stay locked.
	uint32 PLUGIN_API getTailSamples() SMTG_OVERRIDE { return kInfiniteTail; }
	tresult PLUGIN_API setState(IBStream* state) SMTG_OVERRIDE;
	tresult PLUGIN_API getState(IBStream* state) SMTG_OVERRIDE;

	static constexpr int32 kStateMagic = 0x53784252;  // "RBxS"

private:
	int bus() const { return stepFromNorm(in_[send::kBus].load(), kNumBuses - 1, 1); }
	void workerTick();
	static int statusOf(rb::Sender::Status s);

	rb::Sender tx_;
	StreamGuard guard_;
	Worker worker_;
	std::atomic<double> in_[send::kNumIn];
	std::atomic<int> status_{send::kOff};  // last status seen by the audio thread (or the worker)
	std::atomic<bool> listening_{false};

	// worker-owned (and setActive's, while the worker is stopped)
	int openBus_ = 0;
	int64_t lastTryNs_ = 0;

	// audio thread
	double sampleRate_ = 48000;
	double sent_[2] = {-1, -1};
};

}  // namespace rbvst
