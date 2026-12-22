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
	p->addModel(modelRacktravox);
	p->addModel(modelMama64);
	p->addModel(modelSubmarinicon);
	p->addModel(modelGroover);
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

void TextSwitch::draw(const DrawArgs& args) {
	std::string t;
	if (get) t = get();
	else if (engine::ParamQuantity* pq = getParamQuantity()) t = pq->getDisplayValueString();
	std::shared_ptr<window::Font> font = APP->window->loadFont(asset::system("res/fonts/DejaVuSans.ttf"));
	if (!font) return;
	// A faint frame says "clickable"; brighter while hovered.
	nvgBeginPath(args.vg);
	nvgRoundedRect(args.vg, 0.5f, 0.5f, box.size.x - 1.f, box.size.y - 1.f, 1.5f);
	nvgStrokeColor(args.vg, nvgTransRGBA(color, APP->event->hoveredWidget == this ? 200 : 60));
	nvgStrokeWidth(args.vg, 0.6f);
	nvgStroke(args.vg);
	nvgFontFaceId(args.vg, font->handle);
	nvgFontSize(args.vg, fontSize);
	nvgFillColor(args.vg, color);
	nvgTextAlign(args.vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
	nvgText(args.vg, box.size.x / 2, box.size.y / 2, t.c_str(), nullptr);
}

void TextSwitch::onDragStart(const DragStartEvent& e) {
	app::Switch::onDragStart(e);
	if (e.button == GLFW_MOUSE_BUTTON_LEFT) APP->scene->rack->setTouchedParam(this); // MIDI-Map learn
}

TextSwitch* addTextSwitch(app::ModuleWidget* w, math::Vec centerMm, math::Vec sizeMm, engine::Module* module, int paramId,
                          std::function<std::string()> get, float fontSize) {
	TextSwitch* s = createParam<TextSwitch>(math::Vec(), module, paramId);
	s->box.size = mm2px(sizeMm);
	s->box.pos = mm2px(centerMm).minus(s->box.size.div(2));
	s->get = get;
	s->fontSize = fontSize;
	w->addParam(s);
	return s;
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
