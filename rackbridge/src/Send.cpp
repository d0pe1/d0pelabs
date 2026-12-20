// rackbridge SEND: up to 16 channels from Rack to Live (stream tolive<NN>).
// SPDX-License-Identifier: GPL-3.0-or-later
#include <rb/stream.hpp>

#include <atomic>
#include <mutex>

#include "rackbridge.hpp"
#include "timeline.hpp"

struct Send : Module, Serviced {
	enum ParamId { BUS_PARAM, NUM_PARAMS };
	// Inputs 9-16 come after POLY so patches from the 8-input version keep their cables.
	enum InputId { ENUMS(IN_INPUT, 8), POLY_INPUT, ENUMS(IN9_INPUT, 8), NUM_INPUTS };
	static int inId(int i) { return i < 8 ? IN_INPUT + i : IN9_INPUT + i - 8; }
	enum OutputId { NUM_OUTPUTS };
	enum LightId { OK_LIGHT, INUSE_LIGHT, LISTEN_LIGHT, NUM_LIGHTS };

	// Threading: the worker opens/closes `sender` (rare: bus change, retry after
	// "name in use"); the audio thread writes frames and calls setFormat, which is
	// only atomic stores. Both hold `mtx`; the audio thread only try_locks, so it
	// never blocks: it skips the frame while the worker reopens.
	rb::Sender sender;
	std::mutex mtx;
	std::atomic<int> openBus{0};  // bus `sender` was opened on (written under mtx)
	double curRate = 0;  // rate given to the sender (guarded by mtx)

	std::atomic<int> wantBus{1};
	std::atomic<int> wantChannels{2};
	std::atomic<double> wantRate{48000.0};
	std::atomic<int> status{int(rb::Sender::Status::Closed)};
	std::atomic<bool> listening{false};
	int64_t lastTryNs = 0;  // worker only
	int lightCounter = 0;
	int stampCounter = 0;

	Send() {
		config(NUM_PARAMS, NUM_INPUTS, NUM_OUTPUTS, NUM_LIGHTS);
		configParam(BUS_PARAM, 1.f, 16.f, 1.f, "Bus");
		getParamQuantity(BUS_PARAM)->snapEnabled = true;
		for (int i = 0; i < 16; ++i) configInput(inId(i), string::f("Channel %d", i + 1));
		configInput(POLY_INPUT, "Polyphonic (overrides 1-16, up to 16 channels)");
		configLight(OK_LIGHT, "Sending");
		configLight(INUSE_LIGHT, "Bus name in use by another sender");
		configLight(LISTEN_LIGHT, "A receiver is listening");
		workerAdd(this);
	}

	~Send() override {
		workerRemove(this);
		std::lock_guard<std::mutex> lock(mtx);
		sender.close();
	}

	int bus() { return clamp(int(std::round(params[BUS_PARAM].getValue())), 1, 16); }

	void process(const ProcessArgs& args) override {
		const int b = bus();
		float frame[rb::kMaxChannels] = {};
		int ch;
		if (inputs[POLY_INPUT].isConnected()) {
			ch = clamp(inputs[POLY_INPUT].getChannels(), 1, int(rb::kMaxChannels));
			for (int c = 0; c < ch; ++c) frame[c] = inputs[POLY_INPUT].getVoltage(c) / kVoltsPerUnit;
		} else {
			ch = 2;
			for (int i = 0; i < 16; ++i) {
				if (!inputs[inId(i)].isConnected()) continue;
				ch = std::max(ch, i + 1);
				frame[i] = inputs[inId(i)].getVoltage() / kVoltsPerUnit;
			}
		}
		wantBus.store(b, std::memory_order_relaxed);
		wantChannels.store(ch, std::memory_order_relaxed);
		wantRate.store(args.sampleRate, std::memory_order_relaxed);

		const bool updateLights = ++lightCounter >= 512;
		if (mtx.try_lock()) {
			if (openBus == b && sender.status() == rb::Sender::Status::Ok) {
				// Channel count or rate change: setFormat only bumps the session
				// (atomic stores), so it is done here, on the audio thread.
				if (uint32_t(ch) != sender.channels() || args.sampleRate != curRate) {
					sender.setFormat(uint32_t(ch), args.sampleRate);
					curRate = args.sampleRate;
				}
				if (++stampCounter >= 32) {
					// Which Link beat this frame plays at: LINK's own mapping (offset
					// included), evaluated at this engine frame. No LINK: invalid.
					stampCounter = 0;
					rb::BeatStamp st;
					st.frame = sender.nextFrame();
					rb::BeatMap m;
					if (timelineRead(m) && m.valid) {
						st.beat = m.beatAt(args.frame);
						st.tempo = m.tempo;
						st.quantum = m.quantum;
						st.valid = true;
					}
					sender.publishStamp(st);
				}
				sender.writeFrame(frame);
			}
			status.store(int(sender.status()), std::memory_order_relaxed);
			if (updateLights) listening.store(sender.consumerConnected(), std::memory_order_relaxed);
			mtx.unlock();
		}
		if (updateLights) {
			lightCounter = 0;
			const float dt = args.sampleTime * 512;
			const int st = status.load(std::memory_order_relaxed);
			lights[OK_LIGHT].setSmoothBrightness(st == int(rb::Sender::Status::Ok) && openBus == b, dt);
			lights[INUSE_LIGHT].setSmoothBrightness(st == int(rb::Sender::Status::NameInUse) ||
			                                            st == int(rb::Sender::Status::Error),
			                                        dt);
			lights[LISTEN_LIGHT].setSmoothBrightness(listening.load(std::memory_order_relaxed), dt);
		}
	}

	// Worker thread: (re)open on a bus change, retry once a second after a failure.
	// Also forwards the lateness a receiver measured on this bus to LINK. (Only this
	// thread opens or closes `sender`, so reading its header here is safe.)
	void service() override {
		const int b = wantBus.load(std::memory_order_relaxed);
		const int st = status.load(std::memory_order_relaxed);
		const int64_t now = rb::nowNs();
		double ms = 0;
		int64_t age = 0;
		if (st == int(rb::Sender::Status::Ok) && sender.lateness(ms, now, rb::kLatenessMaxAgeNs, &age))
			latenessPost(openBus.load(), ms, now - age);
		// No lock just to look: a held lock makes the audio thread skip a frame.
		const bool reopen = openBus.load() != b;
		if (!reopen && st == int(rb::Sender::Status::Ok)) return;
		if (!reopen && now - lastTryNs < 1'000'000'000) return;
		lastTryNs = now;
		std::lock_guard<std::mutex> lock(mtx);
		const double rate = wantRate.load(std::memory_order_relaxed);
		sender.open(sendBusName(b), uint32_t(wantChannels.load(std::memory_order_relaxed)), rate);
		openBus = b;
		curRate = rate;
		status.store(int(sender.status()), std::memory_order_relaxed);
	}

	std::string statusText() {
		switch (rb::Sender::Status(status.load(std::memory_order_relaxed))) {
			case rb::Sender::Status::Ok: return "sending";
			case rb::Sender::Status::NameInUse: return "name in use";
			case rb::Sender::Status::Error: return "error";
			default: return "closed";
		}
	}
};

struct SendWidget : ModuleWidget {
	SendWidget(Send* module) {
		setModule(module);
		setPanel(createPanel(asset::plugin(pluginInstance, "rackbridge/res/Send.svg")));
		const float cx = box.size.x / 2 / mm2px(1.f);  // panel centre in mm

		addLabel(this, Vec(cx, 6.f), "SEND", 10.f, nvgRGB(0xff, 0xff, 0xff));
		addLabel(this, Vec(cx, 11.f), "rackbridge", 5.5f, nvgRGB(0x90, 0x98, 0xa0));

		addLabel(this, Vec(cx, 16.5f), "BUS", 7.f);
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(cx, 24.f)), module, Send::BUS_PARAM));

		TextScreen* screen = new TextScreen;
		screen->box.pos = mm2px(Vec(cx - 20.f, 31.5f));
		screen->box.size = mm2px(Vec(40.f, 9.f));
		screen->fontSize = 9.f;
		screen->lines = [module]() -> std::vector<std::string> {
			if (!module) return {"tolive01", "sending"};
			return {sendBusName(module->bus()) + string::f("  %dch", module->wantChannels.load()),
			        module->statusText()};
		};
		addChild(screen);

		const float lx[3] = {cx - 14.f, cx, cx + 14.f};  // same layout as RECV
		addChild(createLightCentered<MediumLight<GreenLight>>(mm2px(Vec(lx[0], 60.f)), module, Send::OK_LIGHT));
		addChild(createLightCentered<MediumLight<RedLight>>(mm2px(Vec(lx[1], 60.f)), module, Send::INUSE_LIGHT));
		addChild(createLightCentered<MediumLight<YellowLight>>(mm2px(Vec(lx[2], 60.f)), module, Send::LISTEN_LIGHT));
		addLabel(this, Vec(lx[0], 64.f), "OK", 6.f);
		addLabel(this, Vec(lx[1], 64.f), "IN USE", 6.f);
		addLabel(this, Vec(lx[2], 64.f), "LISTEN", 6.f);

		for (int i = 0; i < 16; ++i) {
			const float x = cx - 18.f + 12.f * (i % 4);
			const float y = 73.f + 10.5f * (i / 4);
			addLabel(this, Vec(x, y - 5.f), string::f("%d", i + 1), 6.f);
			addInput(createInputCentered<PJ301MPort>(mm2px(Vec(x, y)), module, Send::inId(i)));
		}
		addLabel(this, Vec(cx, 110.f), "POLY", 7.f);
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(cx, 116.f)), module, Send::POLY_INPUT));
		addLabel(this, Vec(cx, 123.5f), "to Live · ±5 V = full scale", 5.f, nvgRGB(0x90, 0x98, 0xa0));
	}
};

Model* modelSend = createModel<Send, SendWidget>("Send");
