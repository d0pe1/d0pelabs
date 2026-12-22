// rackbridge I/O: one instrument with 4 buses to Rack and 4 buses from Rack, as
// stereo pairs Live can route tracks into and out of (like a multi-I/O plug-in).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "public.sdk/source/vst/vstsinglecomponenteffect.h"

#include <rb/receiver.hpp>
#include <rb/stream.hpp>

#include <vector>

#include "rbvst_common.h"
#include "rbvst_ids.h"

namespace rbvst {

class IO : public SingleComponentEffect {
public:
	static constexpr int kBuses = 4;  // per direction
	static constexpr int kPairs = 8;  // per bus (16 channels)

	IO();
	static FUnknown* createInstance(void*) { return static_cast<IAudioProcessor*>(new IO); }

	tresult PLUGIN_API initialize(FUnknown* context) SMTG_OVERRIDE;
	tresult PLUGIN_API terminate() SMTG_OVERRIDE;
	tresult PLUGIN_API setBusArrangements(SpeakerArrangement* inputs, int32 numIns, SpeakerArrangement* outputs,
	                                      int32 numOuts) SMTG_OVERRIDE;
	tresult PLUGIN_API canProcessSampleSize(int32 symbolicSampleSize) SMTG_OVERRIDE;
	tresult PLUGIN_API setupProcessing(ProcessSetup& setup) SMTG_OVERRIDE;
	tresult PLUGIN_API setActive(TBool state) SMTG_OVERRIDE;
	tresult PLUGIN_API setProcessing(TBool) SMTG_OVERRIDE { return kResultOk; }
	tresult PLUGIN_API process(ProcessData& data) SMTG_OVERRIDE;
	// Zero: Live's delay compensation must never change (the outboard rig depends on it).
	uint32 PLUGIN_API getLatencySamples() SMTG_OVERRIDE { return 0; }
	uint32 PLUGIN_API getTailSamples() SMTG_OVERRIDE { return kInfiniteTail; }
	tresult PLUGIN_API setState(IBStream* state) SMTG_OVERRIDE;
	tresult PLUGIN_API getState(IBStream* state) SMTG_OVERRIDE;
	IPlugView* PLUGIN_API createView(FIDString name) SMTG_OVERRIDE {
		return FIDStringsEqual(name, ViewType::kEditor)
		           ? createEditor(this, "rackbridge I/O",
		                          "Four buses each way. Route tracks to its \"to Rack\" inputs; other tracks "
		                          "pick its \"from Rack\" outputs as their input.")
		           : nullptr;
	}

	static constexpr int32 kStateMagic = 0x49784252;  // "RBxI"

private:
	int toFirst() const { return stepFromNorm(in_[io::kToRackBus].load(), kNumBuses - kBuses, 1); }
	int fromFirst() const { return stepFromNorm(in_[io::kFromRackBus].load(), kNumBuses - kBuses, 1); }
	void workerTick();
	void openAll(int to, int from);
	void applySettings(bool force);

	rb::Sender tx_[kBuses];
	rb::Receiver rx_[kBuses];
	StreamGuard guard_;  // all streams: the worker reopens them together
	Worker worker_;
	std::atomic<double> in_[io::kNumIn];

	// worker-owned (and setActive's, while the worker is stopped)
	int openTo_ = 0, openFrom_ = 0;
	int64_t lastTryNs_ = 0;

	// audio thread
	double sampleRate_ = 48000;
	std::vector<float> scratch_[2 * kPairs];
	std::vector<float> zeros_;
	double appliedMargin_ = -1;
	int appliedAuto_ = -1;
};

}  // namespace rbvst
