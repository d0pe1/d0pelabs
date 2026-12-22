// rackbridge MIDI: Live's MIDI (16 channels) to Rack's VOICE modules, sample-accurate.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "public.sdk/source/vst/vstsinglecomponenteffect.h"
#include "pluginterfaces/vst/ivstmidicontrollers.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"

#include <rb/midi.hpp>
#include <rb/stream.hpp>

#include <vector>

#include "rbvst_common.h"
#include "rbvst_ids.h"

namespace rbvst {

class Midi : public SingleComponentEffect, public IMidiMapping {
public:
	static FUnknown* createInstance(void*) { return static_cast<IAudioProcessor*>(new Midi); }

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
	uint32 PLUGIN_API getTailSamples() SMTG_OVERRIDE { return kInfiniteTail; }
	// IMidiMapping: CCs, pitch bend and channel pressure arrive as parameter changes.
	tresult PLUGIN_API getMidiControllerAssignment(int32 busIndex, int16 channel, CtrlNumber midiControllerNumber,
	                                               ParamID& id) SMTG_OVERRIDE;

	IPlugView* PLUGIN_API createView(FIDString name) SMTG_OVERRIDE {
		return FIDStringsEqual(name, ViewType::kEditor)
		           ? createEditor(this, "rackbridge MIDI",
		                          "Sends the MIDI routed into this track to VCV Rack: one VOICE module per "
		                          "channel (1-16). Nothing to set here.")
		           : nullptr;
	}

	DEFINE_INTERFACES
		DEF_INTERFACE(IMidiMapping)
	END_DEFINE_INTERFACES(SingleComponentEffect)
	REFCOUNT_METHODS(SingleComponentEffect)

private:
	static constexpr int kMaxEvents = 1024;  // per block
	struct Pending {
		int32 offset;
		int order;
		uint8_t status, d1, d2;
	};
	bool beatValid_ = false;  // this block's song position (audio thread)
	double beat0_ = 0, beatsPerSample_ = 0;
	void workerTick();
	void openStreams();

	rb::Sender tx_;  // the one-channel timeline stream "midi"
	rb::MidiRing ring_;
	StreamGuard guard_;
	Worker worker_;
	std::atomic<int> status_{int(rb::Sender::Status::Closed)};
	int64_t lastTryNs_ = 0;

	// audio thread
	double sampleRate_ = 48000;
	std::vector<float> zeros_;
	Pending pending_[kMaxEvents];
	int last_[16][130];  // last value sent per (channel, controller): changes only

public:
	Midi() {
		for (auto& ch : last_)
			for (int& v : ch) v = -1;
	}
};

}  // namespace rbvst
