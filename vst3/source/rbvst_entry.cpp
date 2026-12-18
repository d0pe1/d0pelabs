// rackbridge VST3: the plug-in factory (one bundle: Receive, Send, I/O).
// SPDX-License-Identifier: GPL-3.0-or-later
#include "public.sdk/source/main/pluginfactory.h"

#include "rbvst_ids.h"
#include "rbvst_io.h"
#include "rbvst_midi.h"
#include "rbvst_receive.h"
#include "rbvst_send.h"

using namespace Steinberg;
using namespace Steinberg::Vst;

BEGIN_FACTORY_DEF("rackbridge", "", "")

// Single-component effects cannot be distributed: class flags 0.
DEF_CLASS2(INLINE_UID_FROM_FUID(rbvst::kReceiveUID), PClassInfo::kManyInstances, kVstAudioEffectClass,
           "rackbridge Receive", 0, "Fx|Tools", RBVST_VERSION, kVstVersionString, rbvst::Receive::createInstance)

DEF_CLASS2(INLINE_UID_FROM_FUID(rbvst::kSendUID), PClassInfo::kManyInstances, kVstAudioEffectClass,
           "rackbridge Send", 0, "Fx|Tools", RBVST_VERSION, kVstVersionString, rbvst::Send::createInstance)

// An instrument, so Live offers its extra outputs to other tracks.
DEF_CLASS2(INLINE_UID_FROM_FUID(rbvst::kIOUID), PClassInfo::kManyInstances, kVstAudioEffectClass, "rackbridge I/O", 0,
           "Instrument|Tools", RBVST_VERSION, kVstVersionString, rbvst::IO::createInstance)

// MIDI to Rack's VOICE modules; an instrument so MIDI tracks can route into it per channel.
DEF_CLASS2(INLINE_UID_FROM_FUID(rbvst::kMidiUID), PClassInfo::kManyInstances, kVstAudioEffectClass, "rackbridge MIDI",
           0, "Instrument|Tools", RBVST_VERSION, kVstVersionString, rbvst::Midi::createInstance)

END_FACTORY
