// rackbridge VST3: the plug-in factory (one bundle, two audio effects).
// SPDX-License-Identifier: GPL-3.0-or-later
#include "public.sdk/source/main/pluginfactory.h"

#include "rbvst_ids.h"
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

END_FACTORY
