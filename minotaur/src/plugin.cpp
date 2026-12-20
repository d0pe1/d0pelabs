// MINOTAUR VCV Rack plugin: init and panel text.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "plugin.hpp"

Plugin* pluginInstance;

void init(Plugin* p) {
	pluginInstance = p;
	p->addModel(modelMinotaur);
}

void PanelLabel::draw(const DrawArgs& args) {
	std::shared_ptr<window::Font> font = APP->window->loadFont(asset::system("res/fonts/DejaVuSans.ttf"));
	if (!font) return;
	nvgFontFaceId(args.vg, font->handle);
	nvgFontSize(args.vg, fontSize);
	nvgFillColor(args.vg, color);
	nvgTextAlign(args.vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
	nvgText(args.vg, box.size.x / 2, box.size.y / 2, text.c_str(), nullptr);
}

PanelLabel* addLabel(app::ModuleWidget* w, math::Vec centerMm, const std::string& text, float fontSize,
                     NVGcolor color) {
	PanelLabel* l = new PanelLabel;
	l->text = text;
	l->fontSize = fontSize;
	l->color = color;
	l->box.size = mm2px(math::Vec(24.f, 4.f));
	l->box.pos = mm2px(centerMm).minus(l->box.size.div(2));
	w->addChild(l);
	return l;
}
