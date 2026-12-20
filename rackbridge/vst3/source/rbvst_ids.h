// rackbridge VST3: class IDs and parameter IDs. The FUIDs were generated once at
// random (2026-12-17); never change them, hosts store them in projects.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "pluginterfaces/base/funknown.h"
#include "pluginterfaces/vst/vsttypes.h"

namespace rbvst {

static const Steinberg::FUID kReceiveUID(0xAB416DD7, 0xD4D5411C, 0xB8027C91, 0xD02B5B45);
static const Steinberg::FUID kSendUID(0xC7132602, 0x46524D69, 0xA0202BCF, 0x1FDB9302);
static const Steinberg::FUID kMidiUID(0xEF03ACCE, 0x90814BF5, 0x8F5BFD4D, 0x15A1834A);  // 2026-12-18
static const Steinberg::FUID kIOUID(0xDB5C8959, 0x35BC4D01, 0xAA26DA01, 0xAF5A6E6E);  // 2026-12-18

namespace receive {
enum : Steinberg::Vst::ParamID {
	kBus = 0,
	kPair,
	kMargin,
	kAuto,
	kMix,
	kNumIn,  // input parameters are 0..kNumIn-1; their order is the state layout

	kLatency = 100,  // read-only outputs
	kDrift,
	kUnderruns,
	kStatus,
	kLateness,  // sync: how late the producer's beat is heard against the host's grid
};
enum Status { kNoProducer = 0, kAcquiring = 1, kLocked = 2 };
}  // namespace receive

namespace send {
enum : Steinberg::Vst::ParamID {
	kBus = 0,
	kThru,
	kPair,  // appended: older states keep their layout
	kNumIn,

	kStatus = 100,  // read-only outputs
	kListening,
	kSync,  // what marks the host's audio cycles on a shared bus (SharedBus::Sync)
};
enum Status { kOff = 0, kOk = 1, kNameInUse = 2, kError = 3, kPairInUse = 4 };
}  // namespace send

namespace io {
enum : Steinberg::Vst::ParamID {
	kToRackBus = 0,  // first of the 4 Live -> Rack buses (1..13)
	kFromRackBus,  // first of the 4 Rack -> Live buses (1..13)
	kMargin,
	kAuto,
	kNumIn,
};
}  // namespace io

}  // namespace rbvst
