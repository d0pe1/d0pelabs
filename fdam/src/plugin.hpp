// FDAM VCV Rack plugin.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <rack.hpp>

using namespace rack;

extern Plugin* pluginInstance;
extern Model* modelFdam;

// Plugin-wide settings, in <Rack user folder>/FDAM.json.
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
