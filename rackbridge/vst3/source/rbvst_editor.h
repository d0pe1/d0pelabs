// rackbridge VST3: a plain editor window built from the plug-in's own parameter list.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Hosts such as Ableton Live draw a generic view for a plug-in without an editor; others
// (FL Studio) show nothing. This editor gives every host a window: a dropdown per list
// parameter, a slider per continuous one, live text for the read-only values, and a
// line of help. Windows only (native Win32 controls); elsewhere createEditor returns
// nullptr and the host's generic view stays.
#pragma once

#include "pluginterfaces/gui/iplugview.h"
#include "public.sdk/source/vst/vsteditcontroller.h"

namespace rbvst {

Steinberg::IPlugView* createEditor(Steinberg::Vst::EditController* controller, const char* title, const char* help);

}  // namespace rbvst
