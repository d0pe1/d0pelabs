// rackbridge CLOCKS: LINK expander with eight clock outputs at any rate.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Snap it to the right of a LINK (or of another CLOCKS). Each output's ticks are taken
// straight from the Link beat line, so x32 for a 32 PPQN sequencer, x3 triplets and /4
// bar clocks all stay phase-locked to Live, follow tempo changes at once, and start on
// the downbeat (rb::ClockEdge, core/include/rb/clock.hpp).
#include <rb/clock.hpp>

#include "rackbridge.hpp"

namespace {

constexpr int kOuts = 8;
const double kRates[] = {1 / 16.0, 1 / 8.0, 1 / 4.0, 1 / 3.0, 1 / 2.0, 1, 2, 3, 4, 6, 8, 12, 16, 24, 32, 48, 64, 96};
const std::vector<std::string> kRateNames = {"/16", "/8", "/4", "/3", "/2", "x1",  "x2",  "x3",  "x4",
                                             "x6",  "x8", "x12", "x16", "x24", "x32", "x48", "x64", "x96"};
constexpr int kNumRates = sizeof(kRates) / sizeof(kRates[0]);
const int kDefaultRate[kOuts] = {5, 6, 8, 10, 12, 13, 14, 2};  // x1 x2 x4 x8 x16 x24 x32 /4

}  // namespace

struct ClocksModule : Module {
	enum ParamId { ENUMS(RATE_PARAM, kOuts), NUM_PARAMS };
	enum OutputId { ENUMS(CLOCK_OUTPUT, kOuts), NUM_OUTPUTS };
	enum LightId { LINKED_LIGHT, NUM_LIGHTS };

	ClockMessage msgs[2];
	rb::ClockEdge edges[kOuts];
	int lightDiv = 0;

	ClocksModule() {
		config(NUM_PARAMS, 0, NUM_OUTPUTS, NUM_LIGHTS);
		for (int i = 0; i < kOuts; ++i) {
			configSwitch(RATE_PARAM + i, 0.f, float(kNumRates - 1), float(kDefaultRate[i]),
			             string::f("Clock %d rate (per beat)", i + 1), kRateNames);
			getParamQuantity(RATE_PARAM + i)->snapEnabled = true;
			configOutput(CLOCK_OUTPUT + i, string::f("Clock %d", i + 1));
		}
		configLight(LINKED_LIGHT, "Next to a LINK");
		leftExpander.producerMessage = &msgs[0];
		leftExpander.consumerMessage = &msgs[1];
	}

	void process(const ProcessArgs& args) override {
		Module* left = leftExpander.module;
		const bool linked = left && (left->model == modelLink || left->model == modelClocks);
		ClockMessage in;
		if (linked) in = *static_cast<const ClockMessage*>(leftExpander.consumerMessage);
		const bool ok = linked && in.valid;
		const double beat = in.beat + (in.hops + 1) * in.beatsPerSample;  // in step with LINK's own outputs

		for (int i = 0; i < kOuts; ++i) {
			const double rate = kRates[clamp(int(std::round(params[RATE_PARAM + i].getValue())), 0, kNumRates - 1)];
			const bool high = edges[i].process(beat, ok && in.run, rate, args.sampleTime);
			outputs[CLOCK_OUTPUT + i].setVoltage(high ? 10.f : 0.f);
		}

		// pass the beat line on to a further CLOCKS
		if (rightExpander.module && rightExpander.module->model == modelClocks) {
			ClockMessage* m = static_cast<ClockMessage*>(rightExpander.module->leftExpander.producerMessage);
			*m = in;
			m->valid = ok;
			m->hops = in.hops + 1;
			rightExpander.module->leftExpander.requestMessageFlip();
		}
		if (++lightDiv >= 512) {
			lightDiv = 0;
			lights[LINKED_LIGHT].setBrightness(ok);
		}
	}
};

// The selected rate, drawn next to its knob.
struct RateLabel : PanelLabel {
	Module* module = nullptr;
	int paramId = 0;
	void step() override {
		if (module) text = kRateNames[clamp(int(std::round(module->params[paramId].getValue())), 0, kNumRates - 1)];
		PanelLabel::step();
	}
};

struct ClocksWidget : ModuleWidget {
	ClocksWidget(ClocksModule* module) {
		setModule(module);
		setPanel(createPanel(asset::plugin(pluginInstance, "rackbridge/res/Clocks.svg")));
		const float cx = box.size.x / 2 / mm2px(1.f);

		addLabel(this, Vec(cx, 6.f), "CLOCKS", 9.f, nvgRGB(0xff, 0xff, 0xff));
		addLabel(this, Vec(cx, 11.f), "rackbridge", 5.5f, nvgRGB(0x90, 0x98, 0xa0));
		addChild(createLightCentered<SmallLight<GreenLight>>(mm2px(Vec(cx + 11.f, 6.f)), module, ClocksModule::LINKED_LIGHT));

		addLabel(this, Vec(cx - 9.f, 18.f), "RATE", 6.f, nvgRGB(0x90, 0x98, 0xa0));
		addLabel(this, Vec(cx + 9.f, 18.f), "OUT", 6.f, nvgRGB(0x90, 0x98, 0xa0));
		for (int i = 0; i < kOuts; ++i) {
			const float y = 26.f + 12.5f * i;
			RateLabel* l = new RateLabel;
			l->module = module;
			l->paramId = ClocksModule::RATE_PARAM + i;
			l->fontSize = 8.f;
			l->color = nvgRGB(0x6c, 0xe0, 0xa0);
			l->text = module ? "" : kRateNames[kDefaultRate[i]];
			l->box.size = mm2px(Vec(10.f, 4.f));
			l->box.pos = mm2px(Vec(cx, y)).minus(l->box.size.div(2));
			addChild(l);
			addParam(createParamCentered<RoundSmallBlackKnob>(mm2px(Vec(cx - 9.f, y)), module, ClocksModule::RATE_PARAM + i));
			addOutput(createOutputCentered<DarkPJ301MPort>(mm2px(Vec(cx + 9.f, y)), module, ClocksModule::CLOCK_OUTPUT + i));
		}
	}
};

Model* modelClocks = createModel<ClocksModule, ClocksWidget>("Clocks");
