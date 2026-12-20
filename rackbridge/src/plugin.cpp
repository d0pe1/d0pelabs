// rackbridge VCV Rack plugin: init, the background worker, panel text widgets.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "plugin.hpp"

#include <rb/stream.hpp>

#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

Plugin* pluginInstance;

void init(Plugin* p) {
	pluginInstance = p;
	p->addModel(modelSend);
	p->addModel(modelRecv);
	p->addModel(modelLink);
	p->addModel(modelClocks);
	p->addModel(modelVoice);
}

std::string sendBusName(int bus) { return rb::busStreamName(rb::Dir::ToLive, bus); }
std::string recvBusName(int bus) { return rb::busStreamName(rb::Dir::ToRack, bus); }

// --- worker -----------------------------------------------------------------------
// The thread runs only while at least one module is registered, so it is always
// joined from a module destructor and never during DLL unload (loader lock).

namespace {
std::mutex gLifeMutex;  // serialises add/remove (thread start/stop)
std::mutex gListMutex;  // guards gList; held while services run
std::condition_variable gCv;
std::vector<Serviced*> gList;
std::thread gThread;
bool gRunning = false;  // guarded by gListMutex

void workerLoop() {
	std::unique_lock<std::mutex> lock(gListMutex);
	while (gRunning) {
		for (Serviced* s : gList) s->service();
		gCv.wait_for(lock, std::chrono::milliseconds(10));
	}
}
}  // namespace

void workerAdd(Serviced* s) {
	std::lock_guard<std::mutex> life(gLifeMutex);
	{
		std::lock_guard<std::mutex> lock(gListMutex);
		gList.push_back(s);
		if (gRunning) return;
		gRunning = true;
	}
	gThread = std::thread(workerLoop);
}

void workerRemove(Serviced* s) {
	std::lock_guard<std::mutex> life(gLifeMutex);
	bool stop = false;
	{
		std::lock_guard<std::mutex> lock(gListMutex);
		gList.erase(std::remove(gList.begin(), gList.end(), s), gList.end());
		if (gList.empty() && gRunning) {
			gRunning = false;
			stop = true;
		}
	}
	if (stop) {
		gCv.notify_all();
		if (gThread.joinable()) gThread.join();
	}
}

// --- text widgets -------------------------------------------------------------------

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
	l->box.size = mm2px(math::Vec(16.f, 4.f));
	l->box.pos = mm2px(centerMm).minus(l->box.size.div(2));
	w->addChild(l);
	return l;
}

void TextScreen::draw(const DrawArgs& args) {
	nvgBeginPath(args.vg);
	nvgRoundedRect(args.vg, 0, 0, box.size.x, box.size.y, 2.f);
	nvgFillColor(args.vg, nvgRGB(0x08, 0x0c, 0x10));
	nvgFill(args.vg);
	nvgStrokeColor(args.vg, nvgRGB(0x40, 0x48, 0x50));
	nvgStrokeWidth(args.vg, 0.8f);
	nvgStroke(args.vg);
	Widget::draw(args);
}

void TextScreen::drawLayer(const DrawArgs& args, int layer) {
	if (layer == 1 && lines) {
		std::shared_ptr<window::Font> font =
		    APP->window->loadFont(asset::system("res/fonts/ShareTechMono-Regular.ttf"));
		if (font) {
			nvgFontFaceId(args.vg, font->handle);
			nvgFontSize(args.vg, fontSize);
			nvgFillColor(args.vg, nvgRGB(0x6c, 0xe0, 0xa0));
			nvgTextAlign(args.vg, NVG_ALIGN_LEFT | NVG_ALIGN_TOP);
			float y = 3.f;
			for (const std::string& s : lines()) {
				nvgText(args.vg, 4.f, y, s.c_str(), nullptr);
				y += fontSize * 1.15f;
			}
		}
	}
	Widget::drawLayer(args, layer);
}
