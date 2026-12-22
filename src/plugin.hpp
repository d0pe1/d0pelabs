// d0pe.labs VCV Rack plugin: what the modules share.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <rack.hpp>

using namespace rack;

extern Plugin* pluginInstance;
extern Model* modelFdam;
extern Model* modelMinotaur;
extern Model* modelRacktravox;
extern Model* modelMama64;
extern Model* modelSubmarinicon;
extern Model* modelGroover;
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
// A switch parameter shown as panel text (a mode name). Click steps to the next value and wraps;
// right-click is Rack's parameter menu, and MIDI-Map and other mappers learn it like any switch.
// `get` gives the text (default: the parameter's display value).
struct TextSwitch : app::Switch {
	std::function<std::string()> get;
	float fontSize = 4.2f;
	NVGcolor color = nvgRGB(0xff, 0x9a, 0x4a);
	void draw(const DrawArgs& args) override;
	void onDragStart(const DragStartEvent& e) override;
};
// Centered on `centerMm`, `sizeMm` big (the click area).
TextSwitch* addTextSwitch(app::ModuleWidget* w, math::Vec centerMm, math::Vec sizeMm, engine::Module* module, int paramId,
                          std::function<std::string()> get = nullptr, float fontSize = 4.2f);

// The wavetable browser FDAM and SUBMARINICON share: the folders listed in the plugin's settings
// (FDAM.json), their subfolders as submenus, .wav files as items, long lists paged. `isCurrent`
// ticks the loaded file; `pick` loads one.
void appendWavetableBrowser(ui::Menu* menu, std::function<bool(const std::string&)> isCurrent,
                            std::function<void(const std::string&)> pick);
// The list of wavetable folders: remove one, add one (a folder dialog).
void appendWavetableFolders(ui::Menu* menu);
// "Serum 2 Presets/Tables" for a long folder path.
std::string wavetableFolderLabel(const std::string& path);

// Centered on `centerMm`.
PanelLabel* addLabel(app::ModuleWidget* w, math::Vec centerMm, const std::string& text, float fontSize = 6.f,
                     NVGcolor color = nvgRGB(0xd8, 0xd8, 0xd8));
