// MINOTAUR VCV Rack plugin.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <rack.hpp>

using namespace rack;

extern Plugin* pluginInstance;
extern Model* modelMinotaur;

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
