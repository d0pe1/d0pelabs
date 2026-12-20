// d0pe.labs VCV Rack plugin: what the modules share.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <rack.hpp>

using namespace rack;

extern Plugin* pluginInstance;
extern Model* modelFdam;
extern Model* modelMinotaur;
// rackbridge
extern Model* modelSend;
extern Model* modelRecv;
extern Model* modelLink;
extern Model* modelClocks;
extern Model* modelVoice;

// FDAM's settings, in <Rack user folder>/FDAM.json (kept there so existing setups carry over).
struct FdamSettings {
	// Folders the wavetable menus browse. Defaults to the Serum table folders
	// found on this machine.
	std::vector<std::string> wavetableRoots;
	void load();
	void save() const;
};
FdamSettings& fdamSettings();

// Panel text, drawn at runtime (Rack's SVG renderer skips <text>).
struct PanelLabel : widget::Widget {
	std::string text;
	float fontSize = 6.f;
	NVGcolor color = nvgRGB(0xd8, 0xd8, 0xd8);
	void draw(const DrawArgs& args) override;
};
// Centered on `centerMm`.
PanelLabel* addLabel(app::ModuleWidget* w, math::Vec centerMm, const std::string& text, float fontSize = 6.f,
                     NVGcolor color = nvgRGB(0xd8, 0xd8, 0xd8));
