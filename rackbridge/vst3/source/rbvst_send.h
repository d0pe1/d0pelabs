// rackbridge Send: writes the track's stereo signal to one pair of a Live -> Rack bus.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "public.sdk/source/vst/vstsinglecomponenteffect.h"

#include <rb/stream.hpp>

#include "rbvst_common.h"
#include "rbvst_ids.h"
#include "rbvst_sharedbus.h"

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
	IPlugView* PLUGIN_API createView(FIDString name) SMTG_OVERRIDE {
		return FIDStringsEqual(name, ViewType::kEditor)
		           ? createEditor(this, "rackbridge Send",
		                          "Sends this track to VCV Rack's RECV module (put it last on the track). Thru "
		                          "On keeps the track audible here too.")
		           : nullptr;
	}

	static constexpr int32 kStateMagic = 0x53784252;  // "RBxS"

private:
	int bus() const { return stepFromNorm(in_[send::kBus].load(), kNumBuses - 1, 1); }
	int pair() const { return stepFromNorm(in_[send::kPair].load(), 7, 1); }
	void workerTick();
	void joinBus(int bus, int pair);
	void leaveBus();

	// The bus this instance writes (null while not joined); the audio thread reads it.
	std::atomic<SharedBus*> shared_{nullptr};
	Worker worker_;
	std::atomic<double> in_[send::kNumIn];
	std::atomic<int> status_{send::kOff};  // last status seen by the audio thread (or the worker)
	std::atomic<bool> listening_{false};
	std::atomic<int> sync_{0};  // SharedBus::Sync, for display
	std::atomic<int> joinedPair_{1};

	// worker-owned (and setActive's, while the worker is stopped)
	int openBus_ = 0, openPair_ = 0;
	int triedBus_ = 0, triedPair_ = 0;  // last join attempt
	int64_t lastTryNs_ = 0;

	// audio thread
	double sampleRate_ = 48000;
	double sent_[3] = {-1, -1, -1};
};

}  // namespace rbvst
