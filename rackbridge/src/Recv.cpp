// rackbridge RECV: a stream from Live (torack<NN>) into Rack, drift-compensated by rb::Receiver.
// SPDX-License-Identifier: GPL-3.0-or-later
#include <rb/receiver.hpp>

#include <atomic>
#include <mutex>

#include "rackbridge.hpp"

struct Recv : Module, Serviced {
	enum ParamId { BUS_PARAM, MARGIN_PARAM, AUTO_PARAM, NUM_PARAMS };
	enum InputId { NUM_INPUTS };
	// Outputs 9-16 come after POLY so patches from the 8-output version keep their cables.
	enum OutputId { ENUMS(OUT_OUTPUT, 8), POLY_OUTPUT, ENUMS(OUT9_OUTPUT, 8), NUM_OUTPUTS };
	static int outId(int i) { return i < 8 ? OUT_OUTPUT + i : OUT9_OUTPUT + i - 8; }
	enum LightId { ALIVE_LIGHT, LOCKED_LIGHT, UNDERRUN_LIGHT, NUM_LIGHTS };

	// Threading as in SEND: the worker opens `rx` (bus change, retry), holding `mtx`;
	// the audio thread calls rx.process() under try_lock and outputs silence for the
	// few frames the worker holds it. The stats are atomics inside rb::Receiver.
	rb::Receiver rx;
	std::mutex mtx;
	std::atomic<int> openBus{0};
	std::atomic<int> wantBus{1};
	std::atomic<bool> logStats{false};
	int64_t lastTryNs = 0, lastLogNs = 0;  // worker only

	// audio thread
	float lastMargin = -1.f;
	int lastAuto = -1;
	int channels = 0;
	uint32_t lastUnderruns = 0;
	int divCounter = 0;
	dsp::PulseGenerator underrunPulse;

	Recv() {
		config(NUM_PARAMS, NUM_INPUTS, NUM_OUTPUTS, NUM_LIGHTS);
		configParam(BUS_PARAM, 1.f, 16.f, 1.f, "Bus");
		getParamQuantity(BUS_PARAM)->snapEnabled = true;
		configParam(MARGIN_PARAM, 0.5f, 20.f, 1.5f, "Safety margin", " ms");
		configSwitch(AUTO_PARAM, 0.f, 1.f, 1.f, "Auto margin (grows by half after an underrun)", {"Off", "On"});
		for (int i = 0; i < 16; ++i) configOutput(outId(i), string::f("Channel %d", i + 1));
		configOutput(POLY_OUTPUT, "Polyphonic (all stream channels)");
		configLight(ALIVE_LIGHT, "Sender alive");
		configLight(LOCKED_LIGHT, "Locked (drift loop settled)");
		configLight(UNDERRUN_LIGHT, "Underrun");
		workerAdd(this);
	}

	~Recv() override {
		workerRemove(this);
		std::lock_guard<std::mutex> lock(mtx);
		rx.close();
	}

	int bus() { return clamp(int(std::round(params[BUS_PARAM].getValue())), 1, 16); }

	void process(const ProcessArgs& args) override {
		const int b = bus();
		wantBus.store(b, std::memory_order_relaxed);
		float buf[rb::kMaxChannels] = {};
		float* ptrs[rb::kMaxChannels];
		for (uint32_t c = 0; c < rb::kMaxChannels; ++c) ptrs[c] = &buf[c];

		const bool slow = ++divCounter >= 256;
		if (mtx.try_lock()) {
			if (openBus.load(std::memory_order_relaxed) == b) {
				// Setters are atomic stores; apply only on change, so auto mode can grow the margin.
				const float margin = params[MARGIN_PARAM].getValue();
				const int autoOn = params[AUTO_PARAM].getValue() > 0.5f;
				if (autoOn != lastAuto || margin != lastMargin) {
					rx.setAutoMargin(autoOn);
					rx.setMarginMs(margin);
					lastAuto = autoOn;
					lastMargin = margin;
				}
				// One frame per call; rbcore finds Rack's block bursts from the time gaps.
				rx.process(ptrs, rb::kMaxChannels, 1, args.sampleRate);
				if (slow) {
					const rb::ReceiverStats s = rx.stats();
					channels = int(s.channels);
					if (s.underruns != lastUnderruns) {
						lastUnderruns = s.underruns;
						underrunPulse.trigger(0.2f);
					}
					lights[ALIVE_LIGHT].setBrightness(s.producerAlive);
					lights[LOCKED_LIGHT].setBrightness(s.producerAlive && s.locked);
				}
			}
			mtx.unlock();
		}

		for (int i = 0; i < 16; ++i) outputs[outId(i)].setVoltage(buf[i] * kVoltsPerUnit);
		const int pc = clamp(channels, 1, int(rb::kMaxChannels));
		outputs[POLY_OUTPUT].setChannels(pc);
		for (int c = 0; c < pc; ++c) outputs[POLY_OUTPUT].setVoltage(buf[c] * kVoltsPerUnit, c);

		if (slow) {
			lights[UNDERRUN_LIGHT].setBrightness(underrunPulse.process(args.sampleTime * divCounter) ? 1.f : 0.f);
			divCounter = 0;
		}
	}

	void service() override {
		const int b = wantBus.load(std::memory_order_relaxed);
		const int64_t now = rb::nowNs();
		if (openBus.load() != b && now - lastTryNs > 200'000'000) {
			lastTryNs = now;
			std::lock_guard<std::mutex> lock(mtx);
			openBus = rx.open(recvBusName(b)) ? b : 0;
		}
		if (logStats.load() && now - lastLogNs > 5'000'000'000LL) {
			lastLogNs = now;
			const rb::ReceiverStats s = rx.stats();
			INFO("rackbridge RECV %s: alive %d locked %d ch %u rate %.0f latency %.3f ms ppm %+.2f margin "
			     "%.3f/%.3f ms blocks %u/%u underruns %u overruns %u resyncs %u",
			     recvBusName(b).c_str(), s.producerAlive, s.locked, s.channels, s.producerRate, s.latencyMs, s.ppm,
			     s.marginMs, s.targetMarginMs, s.producerBurst, s.consumerBurst, s.underruns, s.overruns,
			     s.resyncs);
		}
	}

	std::vector<std::string> statLines() {
		const rb::ReceiverStats s = rx.stats();
		std::vector<std::string> l;
		l.push_back(recvBusName(bus()) + string::f(" %2uch %4.1fk", s.channels, s.producerRate / 1000.0));
		l.push_back(string::f("lat %6.2f ms", s.latencyMs));
		l.push_back(string::f("ppm %+7.2f", s.ppm));
		l.push_back(string::f("mrg %4.1f/%4.1f", s.marginMs, rx.marginMs()));
		l.push_back(string::f("und %u ovr %u", s.underruns, s.overruns));
		l.push_back(!s.producerAlive ? "no sender" : (s.locked ? "alive locked" : "alive acquiring"));
		return l;
	}

	json_t* dataToJson() override {
		json_t* root = json_object();
		json_object_set_new(root, "logStats", json_boolean(logStats.load()));
		return root;
	}
	void dataFromJson(json_t* root) override {
		json_t* j = json_object_get(root, "logStats");
		if (j) logStats.store(json_boolean_value(j));
	}
};

struct RecvWidget : ModuleWidget {
	RecvWidget(Recv* module) {
		setModule(module);
		setPanel(createPanel(asset::plugin(pluginInstance, "rackbridge/res/Recv.svg")));
		const float cx = box.size.x / 2 / mm2px(1.f);

		addLabel(this, Vec(cx, 6.f), "RECV", 10.f, nvgRGB(0xff, 0xff, 0xff));
		addLabel(this, Vec(cx, 11.f), "rackbridge", 5.5f, nvgRGB(0x90, 0x98, 0xa0));

		addLabel(this, Vec(cx - 15.f, 16.5f), "BUS", 7.f);
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(cx - 15.f, 23.f)), module, Recv::BUS_PARAM));
		addLabel(this, Vec(cx, 16.5f), "MARGIN", 7.f);
		addParam(createParamCentered<RoundSmallBlackKnob>(mm2px(Vec(cx, 23.f)), module, Recv::MARGIN_PARAM));
		addLabel(this, Vec(cx + 15.f, 16.5f), "AUTO", 7.f);
		addParam(createParamCentered<CKSS>(mm2px(Vec(cx + 15.f, 23.f)), module, Recv::AUTO_PARAM));

		TextScreen* screen = new TextScreen;
		screen->box.pos = mm2px(Vec(cx - 21.f, 30.f));
		screen->box.size = mm2px(Vec(42.f, 25.f));
		screen->fontSize = 10.f;
		screen->lines = [module]() -> std::vector<std::string> {
			if (!module) return {"torack01 2ch 48.0k", "lat   6.00 ms", "ppm   +0.00", "mrg  1.5/ 1.5", "und 0 ovr 0", "alive locked"};
			return module->statLines();
		};
		addChild(screen);

		const float lx[3] = {cx - 14.f, cx, cx + 14.f};
		addChild(createLightCentered<MediumLight<GreenLight>>(mm2px(Vec(lx[0], 60.f)), module, Recv::ALIVE_LIGHT));
		addChild(createLightCentered<MediumLight<BlueLight>>(mm2px(Vec(lx[1], 60.f)), module, Recv::LOCKED_LIGHT));
		addChild(createLightCentered<MediumLight<RedLight>>(mm2px(Vec(lx[2], 60.f)), module, Recv::UNDERRUN_LIGHT));
		addLabel(this, Vec(lx[0], 64.f), "ALIVE", 6.f);
		addLabel(this, Vec(lx[1], 64.f), "LOCK", 6.f);
		addLabel(this, Vec(lx[2], 64.f), "UNDER", 6.f);

		for (int i = 0; i < 16; ++i) {
			const float x = cx - 18.f + 12.f * (i % 4);
			const float y = 73.f + 10.5f * (i / 4);
			addLabel(this, Vec(x, y - 5.f), string::f("%d", i + 1), 6.f);
			addOutput(createOutputCentered<DarkPJ301MPort>(mm2px(Vec(x, y)), module, Recv::outId(i)));
		}
		addLabel(this, Vec(cx, 110.f), "POLY", 7.f);
		addOutput(createOutputCentered<DarkPJ301MPort>(mm2px(Vec(cx, 116.f)), module, Recv::POLY_OUTPUT));
		addLabel(this, Vec(cx, 123.5f), "from Live · full scale = ±5 V", 5.f, nvgRGB(0x90, 0x98, 0xa0));
	}

	void appendContextMenu(Menu* menu) override {
		Recv* module = getModule<Recv>();
		if (!module) return;
		menu->addChild(new MenuSeparator);
		menu->addChild(createMenuLabel("Stream (" + recvBusName(module->bus()) + ")"));
		for (const std::string& s : module->statLines()) menu->addChild(createMenuLabel(s));
		menu->addChild(createBoolMenuItem(
		    "Log stats to the Rack log every 5 s", "", [=]() { return module->logStats.load(); },
		    [=](bool v) { module->logStats.store(v); }));
	}
};

Model* modelRecv = createModel<Recv, RecvWidget>("Recv");
