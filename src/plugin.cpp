// d0pe.labs VCV Rack plugin: init, FDAM's settings, panel text.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "plugin.hpp"

Plugin* pluginInstance;

FdamSettings& fdamSettings() {
	static FdamSettings s;
	return s;
}

void FdamSettings::load() {
	const std::string path = asset::user("FDAM.json");
	json_error_t err;
	if (json_t* root = json_load_file(path.c_str(), 0, &err)) {
		if (json_t* roots = json_object_get(root, "wavetableRoots")) {
			size_t i;
			json_t* v;
			json_array_foreach(roots, i, v) if (json_is_string(v)) wavetableRoots.push_back(json_string_value(v));
		}
		json_decref(root);
		return;
	}
	// First run: offer the Serum table folders that exist here.
	std::string docs;
#if defined ARCH_WIN
	if (const char* up = std::getenv("USERPROFILE")) docs = std::string(up) + "/Documents";
#else
	if (const char* home = std::getenv("HOME")) docs = std::string(home) + "/Documents";
#endif
	for (const char* rel : {"/Xfer/Serum 2 Presets/Tables", "/Xfer/Serum Presets/Tables"})
		if (!docs.empty() && system::isDirectory(docs + rel)) wavetableRoots.push_back(docs + rel);
}

void FdamSettings::save() const {
	json_t* root = json_object();
	json_t* roots = json_array();
	for (const auto& r : wavetableRoots) json_array_append_new(roots, json_string(r.c_str()));
	json_object_set_new(root, "wavetableRoots", roots);
	json_dump_file(root, asset::user("FDAM.json").c_str(), JSON_INDENT(2));
	json_decref(root);
}

void init(Plugin* p) {
	pluginInstance = p;
	fdamSettings().load();
	p->addModel(modelFdam);
	p->addModel(modelMinotaur);
	p->addModel(modelSend);
	p->addModel(modelRecv);
	p->addModel(modelLink);
	p->addModel(modelClocks);
	p->addModel(modelVoice);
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
