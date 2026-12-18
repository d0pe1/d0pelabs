// rackbridge Timing Probe: how exactly does the host place MIDI inside a block?
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A measurement instrument (own bundle, rackbridge-probe.vst3), not part of rackbridge.
// On a MIDI track playing a clip whose notes / CC steps sit on the 1/16 grid:
// - left output: a one-sample impulse (+1) at the sample offset of every note-on;
// - right output: a one-sample impulse at every CC1 / pitch-bend change point (CCs reach
//   a VST3 plug-in as parameter changes through IMidiMapping, with their own offsets);
// - a log (%TEMP%\rackbridge-timing-probe.log): for every event, its distance in samples
//   from the nearest 1/16 of the host's own song position (ProcessContext ppq at block
//   start + offset), plus the block size. So it measures the host's offsets against the
//   host's grid, with no recording in between; the impulses allow the same check on a
//   recording (tools/gridcheck.py) and, later, in Rack.
#include "public.sdk/source/main/pluginfactory.h"
#include "public.sdk/source/vst/vstsinglecomponenteffect.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstevents.h"
#include "pluginterfaces/vst/ivstmidicontrollers.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace {

const FUID kProbeUID(0x5E0B6C2A, 0x7F2D4A41, 0x9C3E21B7, 0x4D8A10F3);  // 2026-12-18
enum : ParamID { kCC1 = 0, kBend = 1 };

struct Rec {
	char kind;  // 'N' note-on, 'C' CC1, 'B' pitch bend
	int32 block, offset, data;
	double errSamples;  // vs the nearest 1/16 of the host's ppq; NAN if the host gave no position
};

class Probe : public SingleComponentEffect, public IMidiMapping {
public:
	static FUnknown* create(void*) { return static_cast<IAudioProcessor*>(new Probe); }

	tresult PLUGIN_API initialize(FUnknown* ctx) SMTG_OVERRIDE {
		tresult r = SingleComponentEffect::initialize(ctx);
		if (r != kResultOk) return r;
		addAudioOutput(STR16("Out"), SpeakerArr::kStereo);
		addEventInput(STR16("MIDI In"), 1);
		parameters.addParameter(STR16("CC1"), nullptr, 0, 0, ParameterInfo::kCanAutomate, kCC1);
		parameters.addParameter(STR16("Bend"), nullptr, 0, 0.5, ParameterInfo::kCanAutomate, kBend);
		return kResultOk;
	}
	tresult PLUGIN_API terminate() SMTG_OVERRIDE {
		stopWriter();
		return SingleComponentEffect::terminate();
	}
	tresult PLUGIN_API setBusArrangements(SpeakerArrangement*, int32 numIns, SpeakerArrangement* out,
	                                      int32 numOuts) SMTG_OVERRIDE {
		if (numIns == 0 && numOuts == 1 && out[0] == SpeakerArr::kStereo) return kResultTrue;
		return kResultFalse;
	}
	tresult PLUGIN_API canProcessSampleSize(int32 s) SMTG_OVERRIDE { return s == kSample32 ? kResultTrue : kResultFalse; }
	tresult PLUGIN_API setupProcessing(ProcessSetup& s) SMTG_OVERRIDE {
		rate_ = s.sampleRate > 0 ? s.sampleRate : 48000;
		return SingleComponentEffect::setupProcessing(s);
	}
	tresult PLUGIN_API setActive(TBool on) SMTG_OVERRIDE {
		if (on) startWriter();
		else stopWriter();
		return SingleComponentEffect::setActive(on);
	}
	uint32 PLUGIN_API getLatencySamples() SMTG_OVERRIDE { return 0; }
	uint32 PLUGIN_API getTailSamples() SMTG_OVERRIDE { return kInfiniteTail; }

	// CC1 and pitch bend arrive as parameter changes.
	tresult PLUGIN_API getMidiControllerAssignment(int32 bus, int16, CtrlNumber cc, ParamID& id) SMTG_OVERRIDE {
		if (bus != 0) return kResultFalse;
		if (cc == 1) return id = kCC1, kResultTrue;
		if (cc == kPitchBend) return id = kBend, kResultTrue;
		return kResultFalse;
	}

	tresult PLUGIN_API process(ProcessData& d) SMTG_OVERRIDE {
		const int32 n = d.numSamples;
		if (n <= 0 || d.numOutputs < 1 || !d.outputs[0].channelBuffers32) return kResultOk;
		float* L = d.outputs[0].channelBuffers32[0];
		float* R = d.outputs[0].channelBuffers32[1];
		std::fill_n(L, n, 0.f);
		std::fill_n(R, n, 0.f);
		d.outputs[0].silenceFlags = 0;
		const ProcessContext* c = d.processContext;
		constexpr uint32 need = ProcessContext::kPlaying | ProcessContext::kTempoValid | ProcessContext::kProjectTimeMusicValid;
		const bool pos = c && (c->state & need) == need && c->tempo > 0;
		auto err = [&](int32 off) {
			if (!pos) return double(NAN);
			const double ppq = c->projectTimeMusic + off * c->tempo / (60.0 * rate_);
			const double e = ppq - std::round(ppq * 4.0) / 4.0;  // vs the nearest 1/16
			return e * 60.0 * rate_ / c->tempo;
		};
		if (IEventList* ev = d.inputEvents) {
			for (int32 i = 0, k = ev->getEventCount(); i < k; ++i) {
				Event e{};
				if (ev->getEvent(i, e) != kResultOk || e.type != Event::kNoteOnEvent || e.noteOn.velocity <= 0) continue;
				const int32 o = std::clamp(e.sampleOffset, 0, n - 1);
				L[o] = 1.f;
				push({'N', n, e.sampleOffset, e.noteOn.pitch, err(e.sampleOffset)});
			}
		}
		if (IParameterChanges* pc = d.inputParameterChanges) {
			for (int32 i = 0, k = pc->getParameterCount(); i < k; ++i) {
				IParamValueQueue* q = pc->getParameterData(i);
				if (!q) continue;
				const ParamID id = q->getParameterId();
				if (id != kCC1 && id != kBend) continue;
				for (int32 j = 0, m = q->getPointCount(); j < m; ++j) {
					int32 off;
					ParamValue v;
					if (q->getPoint(j, off, v) != kResultOk) continue;
					R[std::clamp(off, 0, n - 1)] = id == kCC1 ? 0.5f : -0.5f;
					push({id == kCC1 ? 'C' : 'B', n, off, int32(std::lround(v * 127)), err(off)});
				}
			}
		}
		return kResultOk;
	}

	DEFINE_INTERFACES
		DEF_INTERFACE(IMidiMapping)
	END_DEFINE_INTERFACES(SingleComponentEffect)
	REFCOUNT_METHODS(SingleComponentEffect)

private:
	static constexpr uint32_t kRing = 4096;
	void push(const Rec& r) {  // audio thread; drops when the writer falls behind
		const uint32_t w = w_.load(std::memory_order_relaxed);
		if (w - r_.load(std::memory_order_acquire) >= kRing) return;
		ring_[w % kRing] = r;
		w_.store(w + 1, std::memory_order_release);
	}
	void startWriter() {
		stopWriter();
		run_ = true;
		writer_ = std::thread([this] {
			std::string path = std::getenv("TEMP") ? std::getenv("TEMP") : ".";
			path += "\\rackbridge-timing-probe.log";
			FILE* f = std::fopen(path.c_str(), "a");
			if (f) std::fprintf(f, "# session start, rate %.0f\n# kind block offset data err_samples\n", rate_);
			while (run_ || r_.load() != w_.load()) {
				while (r_.load() != w_.load()) {
					const Rec& x = ring_[r_.load() % kRing];
					if (f) std::fprintf(f, "%c %d %d %d %.3f\n", x.kind, x.block, x.offset, x.data, x.errSamples);
					r_.fetch_add(1, std::memory_order_release);
				}
				if (f) std::fflush(f);
				std::this_thread::sleep_for(std::chrono::milliseconds(50));
			}
			if (f) std::fclose(f);
		});
	}
	void stopWriter() {
		run_ = false;
		if (writer_.joinable()) writer_.join();
	}

	double rate_ = 48000;
	Rec ring_[kRing];
	std::atomic<uint32_t> w_{0}, r_{0};
	std::atomic<bool> run_{false};
	std::thread writer_;
};

}  // namespace

BEGIN_FACTORY_DEF("rackbridge", "", "")
DEF_CLASS2(INLINE_UID_FROM_FUID(kProbeUID), PClassInfo::kManyInstances, kVstAudioEffectClass,
           "rackbridge Timing Probe", 0, "Instrument|Tools", "0.1.0", kVstVersionString, Probe::create)
END_FACTORY
