// rackbridge VOICE (LINK family): one MIDI channel from Live's "rackbridge MIDI" plug-in
// as CV, on the exact frame Live gave each event.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The plug-in sends a one-channel timeline stream ("midi") plus a ring of MIDI events,
// each stamped with the stream frame it belongs to (core/include/rb/midi.hpp). This
// module plays the timeline through rb::Receiver (drift-compensated like RECV) and fires
// each event of its channel when the frame it is playing reaches the event's frame:
// within one sample of where an audio sample written at the same offset would arrive
// (simulator: core/test/test_core.cpp, "midi events vs audio"). Polyphony 1 (default) is one
// voice with legato; 2-16 spread a channel's notes over poly cables (V/OCT, GATE, RETRIG,
// VEL, AT) with ROTATE / REUSE / RESET / MPE allocation, like VCV's MIDI-CV (issue #2).
// Several modules may listen to the same channel.
//
// With Live's transport running, events also carry their song position. Live computes
// ahead of what is heard by the set's overall delay compensation, so events arrive early
// or late depending on the set; an early one waits here until LINK's beat line (aligned
// to Live's audible grid by AUTO) reaches its position, so the gate lands on the grid.
// The context menu shows how early or late events arrive.
#include <rb/midi.hpp>
#include <rb/receiver.hpp>

#include <atomic>
#include <mutex>

#include "rackbridge.hpp"
#include "timeline.hpp"

struct Voice : Module, Serviced {
	enum ParamId { CHANNEL_PARAM, BEND_PARAM, ENUMS(CC_PARAM, 4), NUM_PARAMS };
	enum OutputId { VOCT_OUTPUT, GATE_OUTPUT, RETRIG_OUTPUT, VEL_OUTPUT, AT_OUTPUT, PB_OUTPUT, ENUMS(CC_OUTPUT, 4), NUM_OUTPUTS };
	enum LightId { LINKED_LIGHT, GATE_LIGHT, NUM_LIGHTS };

	// Threading as in RECV: the worker opens rx / ring under mtx; the audio thread only
	// try_locks and skips the frame while the worker holds it.
	rb::Receiver rx;
	rb::MidiRing ring;
	std::mutex mtx;
	std::atomic<bool> opened{false};
	int64_t lastTryNs = 0;  // worker only

	// audio thread
	rb::MidiRing::Cursor cur;
	bool cursorSet = false;
	uint64_t token = 0;
	rb::MidiVoice voice;
	rb::MidiPolyVoice poly;
	int polyphony = 1;  // 1: mono (legato); 2..16: poly cables. Right-click; saved with the patch.
	dsp::PulseGenerator retrig, retrigs[rb::MidiPolyVoice::kMax];
	int lightDiv = 0;
	// Events waiting for LINK's beat line (in order; untimed ones queue behind timed ones).
	static constexpr int kHeld = 512;
	struct Held {
		rb::MidiEvent e;
		double target;  // Link beat to fire at; -1e300: as soon as it is first in line
	};
	Held held[kHeld];
	int heldHead = 0, heldCount = 0;
	// How early (+) or late (-) the last timed note-on arrived against LINK's beat, in ms.
	std::atomic<double> uiLeadMs{0};
	std::atomic<bool> uiLeadValid{false};

	Voice() {
		config(NUM_PARAMS, 0, NUM_OUTPUTS, NUM_LIGHTS);
		configParam(CHANNEL_PARAM, 1.f, 16.f, 1.f, "MIDI channel");
		getParamQuantity(CHANNEL_PARAM)->snapEnabled = true;
		configParam(BEND_PARAM, 1.f, 24.f, 2.f, "Pitch bend range", " semitones");
		getParamQuantity(BEND_PARAM)->snapEnabled = true;
		for (int i = 0; i < 4; ++i) {
			configParam(CC_PARAM + i, 0.f, 127.f, float(i + 1), string::f("CC %c number", 'A' + i));
			getParamQuantity(CC_PARAM + i)->snapEnabled = true;
			configOutput(CC_OUTPUT + i, string::f("CC %c (0-10 V)", 'A' + i));
		}
		configOutput(VOCT_OUTPUT, "Pitch (1 V/oct, C4 = 0 V, pitch bend included)");
		configOutput(GATE_OUTPUT, "Gate (10 V while a note is held)");
		configOutput(RETRIG_OUTPUT, "Retrigger (1 ms at each new note)");
		configOutput(VEL_OUTPUT, "Velocity (0-10 V)");
		configOutput(AT_OUTPUT, "Aftertouch (channel or this note's poly pressure, 0-10 V)");
		configOutput(PB_OUTPUT, "Pitch bend (-5..+5 V)");
		configLight(LINKED_LIGHT, "Receiving from rackbridge MIDI in Live");
		configLight(GATE_LIGHT, "Gate");
		workerAdd(this);
	}

	~Voice() override {
		workerRemove(this);
		std::lock_guard<std::mutex> lock(mtx);
		rx.close();
		ring.close();
	}

	// Worker: open the timeline and the event ring; retry once a second until both are there.
	void service() override {
		if (opened.load()) return;
		const int64_t now = rb::nowNs();
		if (now - lastTryNs < 1'000'000'000) return;
		lastTryNs = now;
		std::lock_guard<std::mutex> lock(mtx);
		const bool ok = rx.open(rb::kMidiStream) && ring.open();
		if (ok) rx.setMarginMs(1.5f);
		opened.store(ok);
	}

	// Every event reaches both the mono voice and the poly allocator; the outputs show one.
	void fire(const rb::MidiEvent& e) {
		if (voice.apply(e)) retrig.trigger(1e-3f);
		poly.apply(e);
		const uint32_t started = poly.takeStarted();
		for (int k = 0; k < rb::MidiPolyVoice::kMax; ++k)
			if (started >> k & 1) retrigs[k].trigger(1e-3f);
	}

	json_t* dataToJson() override {
		json_t* root = json_object();
		json_object_set_new(root, "polyphony", json_integer(polyphony));
		json_object_set_new(root, "polyMode", json_integer(int(poly.mode)));
		return root;
	}
	void dataFromJson(json_t* root) override {
		if (json_t* j = json_object_get(root, "polyphony")) polyphony = clamp(int(json_integer_value(j)), 1, 16);
		if (json_t* j = json_object_get(root, "polyMode")) poly.mode = rb::MidiPolyVoice::Mode(clamp(int(json_integer_value(j)), 0, 5));
	}
	void onReset(const ResetEvent& e) override {
		Module::onReset(e);
		polyphony = 1;
		poly.mode = rb::MidiPolyVoice::ROTATE;
	}

	void process(const ProcessArgs& args) override {
		voice.setChannel(clamp(int(std::round(params[CHANNEL_PARAM].getValue())), 1, 16) - 1);
		voice.bendRange = params[BEND_PARAM].getValue();
		for (int i = 0; i < 4; ++i) voice.ccNum[i] = int(std::round(params[CC_PARAM + i].getValue()));
		poly.setChannel(voice.channel);
		poly.bendRange = voice.bendRange;
		poly.setVoices(polyphony);
		for (int i = 0; i < 4; ++i) poly.ccNum[i] = voice.ccNum[i];

		bool linked = false;
		if (opened.load(std::memory_order_acquire) && mtx.try_lock()) {
			float s = 0;
			float* out[1] = {&s};
			rx.process(out, 1, 1, args.sampleRate);
			const uint64_t t = rx.producerToken();
			if (!cursorSet || t != token) {  // first frame, or a new producer: start fresh
				ring.start(cur);
				cursorSet = true;
				token = t;
				voice.allOff();
				poly.allOff();
				heldCount = 0;
			}
			rb::BeatMap map;
			const bool beatLine = timelineRead(map) && map.valid && map.tempo > 0;
			const double nowBeat = beatLine ? map.beatAt(args.frame) : 0;
			double pos, rate;
			if (rx.blockSource(pos, rate)) {
				linked = true;
				rb::MidiEvent e;
				while (ring.peek(cur, e) && double(e.frame) <= pos + 0.5) {
					++cur.at;
					if (e.token != token) continue;
					double target = -1e300;
					if (beatLine && (e.flags & rb::MidiEvent::kBeatValid)) {
						const double d = rb::midiHoldBeats(e.beat, nowBeat, map.quantum, map.tempo);
						if ((e.status & 0xF0) == 0x90 && e.d2 > 0) {
							uiLeadMs.store(rb::wrapBeats(e.beat - nowBeat, map.quantum) * 60000.0 / map.tempo,
							               std::memory_order_relaxed);
							uiLeadValid.store(true, std::memory_order_relaxed);
						}
						if (d > 0) target = nowBeat + d;
					}
					if (heldCount == 0 && target == -1e300) {
						fire(e);
					} else if (heldCount < kHeld) {
						Held& h = held[(heldHead + heldCount++) % kHeld];
						h.e = e;
						h.target = target;
					} else {  // queue full: never drop an event
						fire(e);
					}
				}
			}
			// Release what LINK's beat has reached (all of it if the beat line is gone).
			while (heldCount > 0 && (!beatLine || held[heldHead].target <= nowBeat)) {
				fire(held[heldHead].e);
				heldHead = (heldHead + 1) % kHeld;
				--heldCount;
			}
			poly.flush();  // sorted modes deal this sample's note-ons out once
			const uint32_t started = poly.takeStarted();
			for (int k = 0; k < rb::MidiPolyVoice::kMax; ++k)
				if (started >> k & 1) retrigs[k].trigger(1e-3f);
			mtx.unlock();
		}

		const bool isPoly = polyphony > 1;
		const int n = isPoly ? poly.count() : 1;
		for (int o : {VOCT_OUTPUT, GATE_OUTPUT, RETRIG_OUTPUT, VEL_OUTPUT, AT_OUTPUT}) outputs[o].setChannels(n);
		const bool mpe = isPoly && poly.mode == rb::MidiPolyVoice::MPE;
		outputs[PB_OUTPUT].setChannels(mpe ? n : 1);
		if (isPoly) {
			for (int c = 0; c < n; ++c) {
				outputs[VOCT_OUTPUT].setVoltage(poly.voct(c), c);
				outputs[GATE_OUTPUT].setVoltage(poly.gate(c) ? 10.f : 0.f, c);
				outputs[RETRIG_OUTPUT].setVoltage(retrigs[c].process(args.sampleTime) ? 10.f : 0.f, c);
				outputs[VEL_OUTPUT].setVoltage(poly.velocity(c), c);
				outputs[AT_OUTPUT].setVoltage(poly.aftertouch(c), c);
				if (mpe) outputs[PB_OUTPUT].setVoltage(poly.bend(c) * 5.f, c);
			}
			if (!mpe) outputs[PB_OUTPUT].setVoltage(poly.bend() * 5.f);
			for (int i = 0; i < 4; ++i) outputs[CC_OUTPUT + i].setVoltage(poly.cc(i));
		} else {
			outputs[VOCT_OUTPUT].setVoltage(voice.voct());
			outputs[GATE_OUTPUT].setVoltage(voice.gate() ? 10.f : 0.f);
			outputs[RETRIG_OUTPUT].setVoltage(retrig.process(args.sampleTime) ? 10.f : 0.f);
			outputs[VEL_OUTPUT].setVoltage(voice.velocity());
			outputs[AT_OUTPUT].setVoltage(voice.aftertouch());
			outputs[PB_OUTPUT].setVoltage(voice.bend() * 5.f);
			for (int i = 0; i < 4; ++i) outputs[CC_OUTPUT + i].setVoltage(voice.cc(i));
		}
		if (++lightDiv >= 256) {
			lightDiv = 0;
			lights[LINKED_LIGHT].setBrightness(linked);
			lights[GATE_LIGHT].setBrightness(polyphony > 1 ? poly.anyGate() : voice.gate());
		}
	}
};

// The selected channel, drawn on the panel.
struct ChannelLabel : PanelLabel {
	Module* module = nullptr;
	void step() override {
		if (Voice* v = dynamic_cast<Voice*>(module)) {
			const int ch = int(std::round(v->params[Voice::CHANNEL_PARAM].getValue()));
			if (v->polyphony <= 1) text = string::f("CH %d", ch);
			else if (v->poly.mode == rb::MidiPolyVoice::MPE) text = string::f("MPE %d", v->polyphony);
			else text = string::f("CH %d ×%d", ch, v->polyphony);
		}
		PanelLabel::step();
	}
};

struct VoiceWidget : ModuleWidget {
	VoiceWidget(Voice* module) {
		setModule(module);
		setPanel(createPanel(asset::plugin(pluginInstance, "rackbridge/res/Voice.svg")));
		const float cx = box.size.x / 2 / mm2px(1.f);

		addLabel(this, Vec(cx, 6.f), "VOICE", 10.f, nvgRGB(0xff, 0xff, 0xff));
		addLabel(this, Vec(cx, 11.f), "rackbridge", 5.5f, nvgRGB(0x90, 0x98, 0xa0));
		addChild(createLightCentered<SmallLight<GreenLight>>(mm2px(Vec(cx + 15.f, 6.f)), module, Voice::LINKED_LIGHT));

		ChannelLabel* ch = new ChannelLabel;
		ch->module = module;
		ch->text = "CH 1";
		ch->fontSize = 11.f;
		ch->color = nvgRGB(0x6c, 0xe0, 0xa0);
		ch->box.size = mm2px(Vec(20.f, 6.f));
		ch->box.pos = mm2px(Vec(cx - 10.f, 15.f));
		addChild(ch);
		addParam(createParamCentered<RoundBlackKnob>(mm2px(Vec(cx - 8.f, 30.f)), module, Voice::CHANNEL_PARAM));
		addLabel(this, Vec(cx - 8.f, 37.f), "CHANNEL", 6.f);
		addParam(createParamCentered<RoundSmallBlackKnob>(mm2px(Vec(cx + 10.f, 30.f)), module, Voice::BEND_PARAM));
		addLabel(this, Vec(cx + 10.f, 37.f), "PB RANGE", 6.f);

		// outputs: two columns
		const char* names[6] = {"V/OCT", "GATE", "RETRIG", "VEL", "AT", "PB"};
		for (int i = 0; i < 6; ++i) {
			const float x = i % 2 ? cx + 9.f : cx - 9.f;
			const float y = 50.f + 13.f * (i / 2);
			addLabel(this, Vec(x, y - 5.5f), names[i], 6.f);
			addOutput(createOutputCentered<DarkPJ301MPort>(mm2px(Vec(x, y)), module, Voice::VOCT_OUTPUT + i));
		}
		addChild(createLightCentered<SmallLight<YellowLight>>(mm2px(Vec(cx, 63.f)), module, Voice::GATE_LIGHT));
		for (int i = 0; i < 4; ++i) {
			const float y = 92.f + 9.5f * i;
			addParam(createParamCentered<Trimpot>(mm2px(Vec(cx - 9.f, y)), module, Voice::CC_PARAM + i));
			addOutput(createOutputCentered<DarkPJ301MPort>(mm2px(Vec(cx + 9.f, y)), module, Voice::CC_OUTPUT + i));
		}
		addLabel(this, Vec(cx - 9.f, 86.5f), "CC #", 6.f);
		addLabel(this, Vec(cx + 9.f, 86.5f), "CC", 6.f);
	}

	void appendContextMenu(Menu* menu) override {
		Voice* m = getModule<Voice>();
		if (!m) return;
		menu->addChild(new MenuSeparator);
		std::vector<std::string> counts = {"1 (mono, legato)"};
		for (int i = 2; i <= 16; ++i) counts.push_back(string::f("%d voices", i));
		menu->addChild(createIndexSubmenuItem(
		    "Polyphony", counts, [=]() { return size_t(m->polyphony - 1); }, [=](size_t i) { m->polyphony = int(i) + 1; }));
		menu->addChild(createIndexSubmenuItem(
		    "Polyphony mode",
		    {"Rotate (round robin through the voices)", "Reuse (a note returns to its last voice)",
		     "Reset (always the lowest free voice)", "MPE (MIDI channel n plays voice n; CHANNEL is ignored)",
		     "Low → high (voice 1 = lowest note of the chord)", "High → low (voice 1 = highest note)"},
		    [=]() { return size_t(m->poly.mode); }, [=](size_t i) { m->poly.mode = rb::MidiPolyVoice::Mode(i); }));
		menu->addChild(createMenuLabel("Poly: V/OCT, GATE, RETRIG, VEL, AT carry one channel per voice; PB too in MPE"));
		menu->addChild(new MenuSeparator);
		menu->addChild(createMenuLabel("Timing against LINK's beat (transport running)"));
		if (!m->uiLeadValid.load()) {
			menu->addChild(createMenuLabel("no timed note yet (needs LINK and a running transport)"));
			return;
		}
		const double ms = m->uiLeadMs.load();
		menu->addChild(createMenuLabel(ms >= 0 ? string::f("notes arrive %.2f ms early: held, land on the grid", ms)
		                                       : string::f("notes arrive %.2f ms late: Live's delay compensation is "
		                                                   "smaller than the round trip", -ms)));
	}
};

Model* modelVoice = createModel<Voice, VoiceWidget>("Voice");
