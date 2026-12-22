// GROOVER module: the groove engine (groover/dsp/include/groover) behind a Rack panel.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A steady clock (1-96 PPQN) and a reset in; a grooved step trigger, gate and accent out, shaped
// by an Ableton .agr groove the user loads or by one of the factory swings.
//
// Threads: files are read and parsed, and the groove's profile is built, on the UI thread. The
// result is handed to the audio thread under a mutex the audio thread only try-locks; the engine
// adopts it by swapping vectors (Engine::setProfile), and the old slots come back in the hand-off
// to be freed on the UI thread. process() never allocates. Knobs and CV are read every 32 samples,
// jacks every sample. Patches save the parsed groove, not the file's path.
// Param, input and output IDs are append-only: never reorder them.
#include "plugin.hpp"

#include <groover/agr.hpp>
#include <groover/engine.hpp>
#include <groover/factory.hpp>
#include <groover/limits.hpp>

#include <osdialog.h>

#include <atomic>
#include <cstdio>
#include <mutex>

namespace {

const NVGcolor kViolet = nvgRGB(0x9d, 0x7b, 0xff);
const NVGcolor kAmber = nvgRGB(0xff, 0x9a, 0x4a);
const NVGcolor kRed = nvgRGB(0xff, 0x5a, 0x5a);
const NVGcolor kGreen = nvgRGB(0x6c, 0xe0, 0xa0);
const NVGcolor kDim = nvgRGB(0x9a, 0xa0, 0xa8);
const NVGcolor kWhite = nvgRGB(0xff, 0xff, 0xff);

// Saved by index: keep the order, append only.
constexpr int kPpqnCount = 13;
const int kPpqn[kPpqnCount] = {1, 2, 3, 4, 6, 8, 12, 16, 24, 32, 48, 64, 96};  // CLOCKS' rates of x1 and up
constexpr int kPpqnDefault = 8;                                                  // 24
constexpr int kStepCount = 6;
const char* const kStepNames[kStepCount] = {"1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32"};
const double kStepQuarters[kStepCount] = {1.0, 0.5, 1.0 / 3.0, 0.25, 1.0 / 6.0, 0.125};
constexpr int kStepDefault = 3;  // 1/16

constexpr long kMaxFileBytes = 16L << 20;

std::string gridName(int grid) {
	static const char* const n[6] = {"1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32"};
	return grid >= 0 && grid < 6 ? n[grid] : "unknown";
}

struct DynLabel : widget::Widget {
	std::function<std::string()> get;
	std::function<NVGcolor()> colour;
	float fontSize = 5.f;
	NVGcolor color = kDim;
	void draw(const DrawArgs& args) override {
		if (!get) return;
		std::shared_ptr<window::Font> font = APP->window->loadFont(asset::system("res/fonts/DejaVuSans.ttf"));
		if (!font) return;
		nvgFontFaceId(args.vg, font->handle);
		nvgFontSize(args.vg, fontSize);
		nvgFillColor(args.vg, colour ? colour() : color);
		nvgTextAlign(args.vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
		nvgText(args.vg, box.size.x / 2, box.size.y / 2, get().c_str(), nullptr);
	}
};
DynLabel* addDyn(app::ModuleWidget* w, math::Vec centerMm, float widthMm, std::function<std::string()> get,
                 float fontSize = 5.f, NVGcolor color = kDim) {
	DynLabel* l = new DynLabel;
	l->get = get;
	l->fontSize = fontSize;
	l->color = color;
	l->box.size = mm2px(math::Vec(widthMm, 4.f));
	l->box.pos = mm2px(centerMm).minus(l->box.size.div(2));
	w->addChild(l);
	return l;
}

} // namespace

struct Groover : Module {
	enum ParamId {
		TIMING_PARAM, RANDOM_PARAM, VELOCITY_PARAM, PPQN_PARAM, STEP_PARAM, GATE_PARAM,
		PARAMS_LEN
	};
	enum InputId {
		CLOCK_INPUT, RESET_INPUT, TIMING_INPUT, RANDOM_INPUT, VELOCITY_INPUT,
		INPUTS_LEN
	};
	enum OutputId {
		TRIG_OUTPUT, GATE_OUTPUT, ACCENT_OUTPUT,
		OUTPUTS_LEN
	};
	enum LightId {
		WAIT_LIGHT, STEP_LIGHT,
		LIGHTS_LEN
	};
	enum StatusKind { STATUS_NONE, STATUS_OK, STATUS_WARN, STATUS_ERROR };

	// Audio thread.
	groover::Engine engine;
	dsp::SchmittTrigger clockTrig, resetTrig;
	dsp::PulseGenerator trigPulse, stepFlash;
	dsp::ClockDivider paramDiv, uiDiv;
	float accent = 0.f;  // held from one step to the next
	int lastPpqn = -1, lastStep = -1;
	bool paramsDirty = true;

	// UI snapshot (audio thread writes, UI reads).
	std::atomic<bool> dWaiting{true};

	// The groove: written on the UI thread under handOff; the audio thread only try-locks to take
	// `pending`.
	std::mutex handOff;
	groover::Groove groove;      // what plays (or is about to): what the patch saves
	bool hasGroove = false;
	std::string source;          // file name it came from, "factory" or "patch"
	std::string status;          // the last load's outcome, for the display
	int statusKind = STATUS_NONE;
	groover::GrooveProfile pending;
	std::atomic<bool> pendingLoad{false};
	std::string lastDir;         // UI thread only

	Groover() {
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, LIGHTS_LEN);
		configParam(TIMING_PARAM, 0.f, 100.f, 100.f, "Timing (how far steps move toward the groove)", " %");
		configParam(RANDOM_PARAM, 0.f, 100.f, 0.f, "Random (timing jitter, up to a quarter of the groove's grid)", " %");
		configParam(VELOCITY_PARAM, 0.f, 100.f, 100.f, "Velocity (how much the groove's velocities shape ACCENT)", " %");
		std::vector<std::string> pn;
		for (int p : kPpqn) pn.push_back(string::f("%d PPQN", p));
		configSwitch(PPQN_PARAM, 0.f, kPpqnCount - 1, kPpqnDefault, "Clock in (pulses per quarter note)", pn);
		configSwitch(STEP_PARAM, 0.f, kStepCount - 1, kStepDefault, "Step length",
		             std::vector<std::string>(kStepNames, kStepNames + kStepCount));
		configParam(GATE_PARAM, 1.f, 100.f, 50.f, "Gate length", " % of a step");
		configInput(CLOCK_INPUT, "Clock (steady pulses, PPQN as set)");
		configInput(RESET_INPUT, "Reset (beat 1: the next step is step 1 of the groove)");
		configInput(TIMING_INPUT, "Timing CV (+10 % per volt, added to the knob)");
		configInput(RANDOM_INPUT, "Random CV (+10 % per volt, added to the knob)");
		configInput(VELOCITY_INPUT, "Velocity CV (+10 % per volt, added to the knob)");
		configOutput(TRIG_OUTPUT, "Step trigger (1 ms, 10 V)");
		configOutput(GATE_OUTPUT, "Step gate (10 V)");
		configOutput(ACCENT_OUTPUT, "Accent (0-10 V: the step's groove velocity, held until the next step)");
		configLight(WAIT_LIGHT, "Waiting for the first clock pulse");
		configLight(STEP_LIGHT, "Step");
		paramDiv.setDivision(32);
		uiDiv.setDivision(256);
		engine.setSampleRate(APP->engine->getSampleRate());
		engine.setSeed(random::u32());
		readParams();
	}

	void readParams() {
		auto amount = [&](int p, int in) {
			return (double)clamp(params[p].getValue() + 10.f * inputs[in].getVoltage(), 0.f, 100.f);
		};
		engine.setAmounts(amount(TIMING_PARAM, TIMING_INPUT), amount(RANDOM_PARAM, RANDOM_INPUT),
		                  amount(VELOCITY_PARAM, VELOCITY_INPUT));
		const int pi = clamp((int)std::lround(params[PPQN_PARAM].getValue()), 0, kPpqnCount - 1);
		if (pi != lastPpqn) {
			engine.setPpqn(kPpqn[pi]);
			lastPpqn = pi;
		}
		const int si = clamp((int)std::lround(params[STEP_PARAM].getValue()), 0, kStepCount - 1);
		if (si != lastStep) {
			engine.setStepQuarters(kStepQuarters[si]);
			lastStep = si;
		}
		engine.setGateFraction(params[GATE_PARAM].getValue() / 100.0);
	}

	void onSampleRateChange(const SampleRateChangeEvent& e) override { engine.setSampleRate(e.sampleRate); }

	void onReset(const ResetEvent& e) override {
		Module::onReset(e);
		install(nullptr, "", "", STATUS_NONE);
	}

	void process(const ProcessArgs& args) override {
		if (pendingLoad.load(std::memory_order_acquire)) {
			std::unique_lock<std::mutex> lock(handOff, std::try_to_lock);
			if (lock.owns_lock()) {
				engine.setProfile(pending);  // swaps: `pending` now holds the old slots
				pendingLoad = false;
				paramsDirty = true;          // the knobs, not the file, set the amounts
			}
		}
		if (paramDiv.process() || paramsDirty) {
			readParams();
			paramsDirty = false;
		}

		groover::EngineInput in;
		in.clock = clockTrig.process(inputs[CLOCK_INPUT].getVoltage(), 0.1f, 1.f);
		in.resetEdge = resetTrig.process(inputs[RESET_INPUT].getVoltage(), 0.1f, 1.f);
		const groover::EngineOutput o = engine.process(in);
		if (o.trigger) {
			trigPulse.trigger(1e-3f);
			stepFlash.trigger(0.05f);
			accent = o.accent;
		}
		outputs[TRIG_OUTPUT].setVoltage(trigPulse.process(args.sampleTime) ? 10.f : 0.f);
		outputs[GATE_OUTPUT].setVoltage(o.gate ? 10.f : 0.f);
		outputs[ACCENT_OUTPUT].setVoltage(10.f * accent);

		if (uiDiv.process()) {
			const float dt = args.sampleTime * uiDiv.getDivision();
			lights[WAIT_LIGHT].setBrightness(o.waiting ? 1.f : 0.f);
			lights[STEP_LIGHT].setBrightnessSmooth(stepFlash.process(dt) ? 1.f : 0.f, dt);
			dWaiting = o.waiting;
		}
	}

	// UI thread. `g` null clears (the engine then plays straight steps).
	void install(const groover::Groove* g, const std::string& from, const std::string& message, int kind) {
		groover::GrooveProfile p = g ? groover::makeProfile(*g) : groover::GrooveProfile{};
		std::lock_guard<std::mutex> lock(handOff);
		pending = std::move(p);  // frees the slots the engine handed back last time, here
		pendingLoad = true;
		hasGroove = g != nullptr;
		groove = g ? *g : groover::Groove{};
		source = from;
		status = message;
		statusKind = kind;
	}
	void setStatus(const std::string& message, int kind) {
		std::lock_guard<std::mutex> lock(handOff);
		status = message;
		statusKind = kind;
	}

	// UI thread. A failed load keeps the groove that is playing and says why.
	void loadFile(const std::string& path) {
		const std::string file = system::getFilename(path);
		std::string bytes;
		FILE* f = std::fopen(path.c_str(), "rb");  // Rack maps fopen to its UTF-8 variant
		if (!f) {
			setStatus(file + ": cannot open", STATUS_ERROR);
			return;
		}
		char buf[65536];
		size_t n;
		bool tooBig = false;
		while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) {
			bytes.append(buf, n);
			if ((long)bytes.size() > kMaxFileBytes) {
				tooBig = true;
				break;
			}
		}
		std::fclose(f);
		if (tooBig) {
			setStatus(file + ": too large for a groove", STATUS_ERROR);
			return;
		}
		groover::Groove g;
		const groover::AgrError e = groover::parseAgr(bytes, g);
		switch (e) {
			case groover::AgrError::None: break;
			case groover::AgrError::Binary:
				setStatus("UNSUPPORTED: binary .agr (newer Live)", STATUS_ERROR);
				return;
			case groover::AgrError::Gzip:
				setStatus("UNSUPPORTED: compressed .agr", STATUS_ERROR);
				return;
			default:
				setStatus(std::string("PARSE ERROR: ") + groover::agrErrorName(e), STATUS_ERROR);
				return;
		}
		const groover::GrooveCheck c = groover::checkGroove(g);
		if (c != groover::GrooveCheck::Ok) {
			setStatus(std::string("REJECTED: ") + groover::grooveCheckName(c), STATUS_ERROR);
			return;
		}
		if (g.name.empty()) g.name = system::getStem(path);
		if (groover::gridBeats(g.grid) <= 0.0)
			install(&g, file, "LOADED, unknown grid: plays straight", STATUS_WARN);
		else
			install(&g, file, "LOADED", STATUS_OK);
	}

	void loadFactory(int i) {
		const groover::Groove g = groover::factoryGroove(i);
		install(&g, "factory", "FACTORY SWING", STATUS_OK);
	}

	json_t* dataToJson() override {
		json_t* root = json_object();
		json_object_set_new(root, "version", json_integer(1));
		std::lock_guard<std::mutex> lock(handOff);
		if (!hasGroove) return root;
		json_t* g = json_object();
		json_object_set_new(g, "name", json_string(groove.name.c_str()));
		json_object_set_new(g, "source", json_string(source.c_str()));
		json_object_set_new(g, "grid", json_integer(groove.grid));
		json_object_set_new(g, "loopStart", json_real(groove.loopStart));
		json_object_set_new(g, "loopEnd", json_real(groove.loopEnd));
		json_object_set_new(g, "timing", json_real(groove.timing));
		json_object_set_new(g, "random", json_real(groove.random));
		json_object_set_new(g, "velocity", json_real(groove.velocity));
		json_object_set_new(g, "quantize", json_real(groove.quantize));
		json_t* notes = json_array();
		for (const groover::GrooveNote& n : groove.notes) {
			json_t* pair = json_array();
			json_array_append_new(pair, json_real(n.time));
			json_array_append_new(pair, json_integer(n.velocity));
			json_array_append_new(notes, pair);
		}
		json_object_set_new(g, "notes", notes);
		json_object_set_new(root, "groove", g);
		return root;
	}

	void dataFromJson(json_t* root) override {
		json_t* gj = json_object_get(root, "groove");
		if (!json_is_object(gj)) {
			install(nullptr, "", "", STATUS_NONE);
			return;
		}
		groover::Groove g;
		auto num = [&](const char* key, double& out) {
			json_t* v = json_object_get(gj, key);
			if (json_is_number(v)) out = json_number_value(v);
		};
		if (json_t* v = json_object_get(gj, "name")) if (json_is_string(v)) g.name = json_string_value(v);
		if (json_t* v = json_object_get(gj, "grid"))
			if (json_is_integer(v)) g.grid = (int)std::clamp<json_int_t>(json_integer_value(v), -1, 64);
		num("loopStart", g.loopStart);
		num("loopEnd", g.loopEnd);
		num("timing", g.timing);
		num("random", g.random);
		num("velocity", g.velocity);
		num("quantize", g.quantize);
		std::string from = "patch";
		if (json_t* v = json_object_get(gj, "source")) if (json_is_string(v)) from = json_string_value(v);
		json_t* notes = json_object_get(gj, "notes");
		const size_t count = json_array_size(notes);
		if (count > (size_t)groover::kMaxNotes) {
			install(nullptr, "", "REJECTED from patch: too many notes", STATUS_ERROR);
			return;
		}
		for (size_t i = 0; i < count; i++) {
			json_t* pair = json_array_get(notes, i);
			json_t* t = json_array_get(pair, 0);
			json_t* v = json_array_get(pair, 1);
			if (!json_is_number(t)) continue;
			groover::GrooveNote n;
			n.time = json_number_value(t);
			if (json_is_number(v)) n.velocity = (int)std::clamp(json_number_value(v), -1000.0, 1000.0);
			g.notes.push_back(n);
		}
		const groover::GrooveCheck c = groover::checkGroove(g);
		if (c != groover::GrooveCheck::Ok) {
			install(nullptr, "", std::string("REJECTED from patch: ") + groover::grooveCheckName(c), STATUS_ERROR);
			return;
		}
		install(&g, from, "LOADED from patch", STATUS_OK);
	}

	// For the display and menus (UI thread).
	struct View {
		bool hasGroove = false;
		std::string name, source, status, detail;
		int statusKind = STATUS_NONE;
		double timing = 0, random = 0, velocity = 0;
	};
	View view() {
		View v;
		std::lock_guard<std::mutex> lock(handOff);
		v.hasGroove = hasGroove;
		v.name = groove.name;
		v.source = source;
		v.status = status;
		v.statusKind = statusKind;
		v.timing = groove.timing;
		v.random = groove.random;
		v.velocity = groove.velocity;
		if (hasGroove)
			v.detail = string::f("%s grid · %g beats · %d notes", gridName(groove.grid).c_str(),
			                     groove.loopEnd - groove.loopStart, (int)groove.notes.size());
		return v;
	}
};

struct GrooverWidget : ModuleWidget {
	explicit GrooverWidget(Groover* module) {
		using G = Groover;
		setModule(module);
		setPanel(createPanel(asset::plugin(pluginInstance, "groover/res/Groover.svg")));
		addLabel(this, Vec(17.f, 4.4f), "GROOVER", 10.f, kWhite);
		addLabel(this, Vec(49.5f, 4.4f), "d0pe.labs", 6.f, kViolet);

		// Display: groove name, its shape, the last load's outcome, the clock state.
		const float cx = 30.48f;
		addDyn(this, Vec(cx, 14.f), 54.f, [module]() {
			if (!module) return std::string("Swing 16 62%");
			Groover::View v = module->view();
			return v.hasGroove ? v.name : std::string("no groove: straight steps");
		}, 6.f, kWhite);
		addDyn(this, Vec(cx, 18.8f), 54.f, [module]() {
			if (!module) return std::string("1/16 grid · 0.5 beats · 2 notes");
			Groover::View v = module->view();
			return v.hasGroove ? v.detail : std::string("right-click: Load groove…");
		}, 4.4f, kDim);
		DynLabel* st = addDyn(this, Vec(cx, 23.f), 54.f, [module]() {
			if (!module) return std::string("FACTORY SWING");
			Groover::View v = module->view();
			return v.status.empty() ? std::string("") : v.status;
		}, 4.6f);
		st->colour = [module]() {
			if (!module) return kGreen;
			switch (module->view().statusKind) {
				case Groover::STATUS_OK: return kGreen;
				case Groover::STATUS_WARN: return kAmber;
				case Groover::STATUS_ERROR: return kRed;
				default: return kDim;
			}
		};
		DynLabel* clk = addDyn(this, Vec(cx, 27.f), 54.f, [module]() {
			if (!module) return std::string("WAITING FOR CLOCK");
			return module->dWaiting ? std::string("WAITING FOR CLOCK") : std::string("RUNNING");
		}, 4.6f);
		clk->colour = [module]() { return (!module || module->dWaiting) ? kAmber : kDim; };

		// Amounts with their CV.
		addLabel(this, Vec(cx, 33.6f), "AMOUNTS", 5.2f, kViolet);
		const float kx[3] = {11.f, cx, 50.f};
		const int kp[3] = {G::TIMING_PARAM, G::RANDOM_PARAM, G::VELOCITY_PARAM};
		const int ki[3] = {G::TIMING_INPUT, G::RANDOM_INPUT, G::VELOCITY_INPUT};
		const char* const kl[3] = {"TIMING", "RANDOM", "VELOCITY"};
		for (int i = 0; i < 3; i++) {
			addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(kx[i], 41.f)), module, kp[i]));
			addLabel(this, Vec(kx[i], 48.4f), kl[i], 5.4f);
			addLabel(this, Vec(kx[i], 52.6f), "CV", 4.4f, kDim);
			addInput(createInputCentered<PJ301MPort>(mm2px(Vec(kx[i], 57.8f)), module, ki[i]));
		}

		// Steps.
		addLabel(this, Vec(cx, 67.4f), "STEPS", 5.2f, kViolet);
		addTextSwitch(this, Vec(12.f, 73.f), Vec(18.f, 5.f), module, G::PPQN_PARAM, nullptr, 4.6f);
		addLabel(this, Vec(12.f, 78.6f), "CLOCK IN", 4.6f, kDim);
		addTextSwitch(this, Vec(cx, 73.f), Vec(14.f, 5.f), module, G::STEP_PARAM, nullptr, 4.6f);
		addLabel(this, Vec(cx, 78.6f), "LENGTH", 4.6f, kDim);
		addParam(createParamCentered<RoundSmallBlackKnob>(mm2px(Vec(50.f, 72.6f)), module, G::GATE_PARAM));
		addLabel(this, Vec(50.f, 78.6f), "GATE", 4.6f, kDim);

		// Inputs.
		addLabel(this, Vec(11.f, 88.4f), "CLOCK", 5.f, kDim);
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(11.f, 95.f)), module, G::CLOCK_INPUT));
		addLabel(this, Vec(25.f, 88.4f), "RESET", 5.f, kDim);
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(25.f, 95.f)), module, G::RESET_INPUT));
		addLabel(this, Vec(39.f, 88.4f), "WAIT", 4.6f, kDim);
		addChild(createLightCentered<MediumLight<YellowLight>>(mm2px(Vec(39.f, 95.f)), module, G::WAIT_LIGHT));
		addLabel(this, Vec(51.f, 88.4f), "STEP", 4.6f, kDim);
		addChild(createLightCentered<MediumLight<WhiteLight>>(mm2px(Vec(51.f, 95.f)), module, G::STEP_LIGHT));

		// Outputs.
		const int op[3] = {G::TRIG_OUTPUT, G::GATE_OUTPUT, G::ACCENT_OUTPUT};
		const char* const ol[3] = {"TRIG", "GATE", "ACCENT"};
		for (int i = 0; i < 3; i++) {
			addLabel(this, Vec(kx[i], 109.4f), ol[i], 5.2f, kWhite);
			addOutput(createOutputCentered<PJ301MPort>(mm2px(Vec(kx[i], 116.6f)), module, op[i]));
		}
		addLabel(this, Vec(cx, 123.2f), "your groove, any clock", 4.2f, kDim);
	}

	void appendContextMenu(Menu* menu) override {
		Groover* m = getModule<Groover>();
		if (!m) return;
		menu->addChild(new MenuSeparator);
		menu->addChild(createMenuLabel("GROOVER"));
		menu->addChild(createMenuItem("Load groove (.agr)…", "", [=]() {
			osdialog_filters* filters = osdialog_filters_parse("Ableton groove (.agr):agr");
			char* path = osdialog_file(OSDIALOG_OPEN, m->lastDir.empty() ? nullptr : m->lastDir.c_str(), nullptr, filters);
			osdialog_filters_free(filters);
			if (!path) return;
			const std::string p = path;
			std::free(path);
			m->lastDir = system::getDirectory(p);
			m->loadFile(p);
		}));
		const Groover::View v = m->view();
		menu->addChild(createSubmenuItem("Factory swing", "", [=](Menu* sub) {
			for (int i = 0; i < groover::kFactoryCount; i++) {
				const std::string name = groover::factoryGroove(i).name;
				const bool current = v.hasGroove && v.source == "factory" && v.name == name;
				sub->addChild(createMenuItem(name, CHECKMARK(current), [=]() { m->loadFactory(i); }));
			}
		}));
		menu->addChild(createMenuItem("Clear (straight steps)", "", [=]() { m->install(nullptr, "", "CLEARED", Groover::STATUS_NONE); },
		                              !v.hasGroove));
		if (v.hasGroove) {
			menu->addChild(createMenuItem(
			    "Set the knobs to the groove's own amounts",
			    string::f("T %.0f · R %.0f · V %.0f", v.timing, v.random, v.velocity),
			    [=]() { setKnobs(m, v.timing, v.random, v.velocity); }));
			if (!v.source.empty()) menu->addChild(createMenuLabel("From: " + v.source));
		}
	}

	// One undo step.
	static void setKnobs(Groover* m, double timing, double random, double velocity) {
		auto* h = new history::ComplexAction;
		h->name = "GROOVER amounts";
		auto set = [&](int id, double value) {
			auto* a = new history::ParamChange;
			a->moduleId = m->id;
			a->paramId = id;
			a->oldValue = m->params[id].getValue();
			a->newValue = clamp((float)value, 0.f, 100.f);
			h->push(a);
			m->params[id].setValue(a->newValue);
		};
		set(Groover::TIMING_PARAM, timing);
		set(Groover::RANDOM_PARAM, random);
		set(Groover::VELOCITY_PARAM, velocity);
		APP->history->push(h);
	}
};

Model* modelGroover = createModel<Groover, GrooverWidget>("GROOVER");
