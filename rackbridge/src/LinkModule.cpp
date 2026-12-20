// rackbridge LINK: an Ableton Link clock for Rack.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Link is GPLv2-or-later (third_party/link); this plugin is GPLv3-or-later.
#include <ableton/Link.hpp>

#include <atomic>
#include <cmath>
#include <mutex>
#include <optional>

#include <rb/clock.hpp>

#include "rackbridge.hpp"
#include "timeline.hpp"

namespace {

// One Link instance per process, shared by every LINK module (and, inside a DAW,
// by every Rack Pro instance), so Rack shows up as one peer.
struct SharedLink {
	ableton::Link link{120.0};
	// captureAudioSessionState / commitAudioSessionState are not thread-safe; Rack may
	// run modules on several engine threads, so the audio side holds this (try_lock only).
	std::mutex audioMutex;
	std::atomic<int> enableVotes{0}, syncVotes{0};

	SharedLink() {
		link.setNumPeersCallback([](std::size_t n) { INFO("rackbridge LINK: %d peer(s)", int(n)); });
		link.setTempoCallback([](double bpm) { INFO("rackbridge LINK: tempo %.3f BPM", bpm); });
		link.setStartStopCallback([](bool playing) { INFO("rackbridge LINK: %s", playing ? "start" : "stop"); });
	}
};

std::mutex gLinkMutex;
SharedLink* gLink = nullptr;
int gLinkRefs = 0;

SharedLink* acquireLink() {
	std::lock_guard<std::mutex> lock(gLinkMutex);
	if (!gLink) gLink = new SharedLink;
	++gLinkRefs;
	return gLink;
}

void releaseLink() {
	std::lock_guard<std::mutex> lock(gLinkMutex);
	if (--gLinkRefs == 0) {
		delete gLink;  // joins Link's threads; never on the audio thread
		gLink = nullptr;
	}
}

const int kPpqn[] = {1, 2, 4, 8, 12, 16, 24, 48};

}  // namespace

struct LinkModule : Module, Serviced {
	// AUTO_PARAM is appended so older patches keep their param ids.
	enum ParamId { OFFSET_PARAM, PPQN_PARAM, QUANTUM_PARAM, SYNC_PARAM, ENABLE_PARAM, AUTO_PARAM, NUM_PARAMS };
	enum InputId { BPM_INPUT, START_INPUT, STOP_INPUT, NUM_INPUTS };
	enum OutputId { CLOCK_OUTPUT, RESET_OUTPUT, RUN_OUTPUT, BEAT_OUTPUT, BAR_OUTPUT, BPM_OUTPUT, NUM_OUTPUTS };
	enum LightId { ENABLED_LIGHT, PEERS_LIGHT, RUN_LIGHT, NUM_LIGHTS };

	SharedLink* shared;
	using SessionState = ableton::Link::SessionState;

	// Switching AUTO on/off (or a reset) moves the applied auto term at most this
	// fast, so the clock never jumps; the integrator itself is slower (2 ms/s).
	static constexpr double kApplySlewMsPerSec = 10.0;

	// --- audio thread ---
	std::optional<SessionState> state;
	rb::HostLine line;  // host time of each engine frame (the early-side smoother)
	rb::BeatMap map;  // frame -> beat, published for SEND when this module owns the timeline
	rb::AutoOffset autoOff;  // learned auto term
	double applied = 0;  // auto term in effect (ms)
	double followAuto = 0;  // owner's auto term, when another LINK owns the timeline
	int64_t lastCaptureFrame = INT64_MIN / 2;
	int64_t lastBar = INT64_MIN;
	rb::ClockEdge clockEdge;
	double lastBeat = 0;
	bool lastRun = false;
	// The start being waited for: its announced time (as a key) and the Link beat
	// (a bar line) the clock starts on.
	int64_t startKeyUs = INT64_MIN;
	double startBeat = 0;
	bool pendingStart = false, pendingStop = false;
	bool linkOn = false;
	size_t peers = 0;
	dsp::SchmittTrigger startTrig, stopTrig;
	dsp::PulseGenerator resetPulse;
	int divCounter = 0, publishCounter = 0;

	// --- shared with the UI / worker ---
	std::atomic<double> uiTempo{120.0};
	std::atomic<int> uiBeatInBar{1};
	std::atomic<bool> uiPlaying{false};
	std::atomic<bool> wantEnable{true}, wantSync{false};
	bool votedEnable = false, votedSync = false;  // worker only
	// sync: the worker reads the lateness SEND posted; the audio thread integrates it
	std::atomic<double> latMs{0};
	std::atomic<bool> latValid{false};
	std::atomic<int> latBus{0};
	std::atomic<int64_t> latAgeNs{0};
	std::atomic<double> uiApplied{0}, uiLearned{0};
	std::atomic<bool> uiOwner{false};
	std::atomic<double> loadLearned{-1};  // from JSON: start there at once
	std::atomic<bool> resetLearned{false};  // menu: forget, and ramp back to 0

	LinkModule() {
		config(NUM_PARAMS, NUM_INPUTS, NUM_OUTPUTS, NUM_LIGHTS);
		configParam(OFFSET_PARAM, -50.f, 50.f, 0.f, "Offset (manual, added to the auto offset)", " ms");
		configSwitch(PPQN_PARAM, 0.f, 7.f, 2.f, "Clock resolution",
		             {"1 PPQN", "2 PPQN", "4 PPQN", "8 PPQN", "12 PPQN", "16 PPQN", "24 PPQN", "48 PPQN"});
		getParamQuantity(PPQN_PARAM)->snapEnabled = true;
		configParam(QUANTUM_PARAM, 1.f, 16.f, 4.f, "Beats per bar (quantum)");
		getParamQuantity(QUANTUM_PARAM)->snapEnabled = true;
		configSwitch(SYNC_PARAM, 0.f, 1.f, 0.f, "Start/stop sync", {"Off", "On"});
		configSwitch(ENABLE_PARAM, 0.f, 1.f, 1.f, "Link", {"Off", "On"});
		configSwitch(AUTO_PARAM, 0.f, 1.f, 1.f, "Auto offset (from the lateness a rackbridge Receive measures)",
		             {"Off", "On"});
		configInput(BPM_INPUT, "Tempo CV (1 V/oct, 0 V = 120 BPM); sets the session tempo when connected");
		configInput(START_INPUT, "Start trigger");
		configInput(STOP_INPUT, "Stop trigger");
		configOutput(CLOCK_OUTPUT, "Clock (50 % gate at the selected PPQN)");
		configOutput(RESET_OUTPUT, "Reset (1 ms trigger at each bar start)");
		configOutput(RUN_OUTPUT, "Run gate");
		configOutput(BEAT_OUTPUT, "Beat phase (0-10 V ramp)");
		configOutput(BAR_OUTPUT, "Bar phase (0-10 V ramp)");
		configOutput(BPM_OUTPUT, "Tempo CV (1 V/oct, 0 V = 120 BPM)");
		configLight(ENABLED_LIGHT, "Link enabled");
		configLight(PEERS_LIGHT, "Peers connected");
		configLight(RUN_LIGHT, "Playing");
		shared = acquireLink();
		workerAdd(this);
	}

	~LinkModule() override {
		workerRemove(this);
		timelineRelease(this);
		if (votedEnable) shared->enableVotes--;
		if (votedSync) shared->syncVotes--;
		applyVotes();
		releaseLink();
	}

	// Worker thread: Link::enable is not real-time safe. Several LINK modules vote:
	// Link is on while any module wants it. Also picks up the freshest lateness a
	// receiver measured on one of this Rack's SEND buses.
	void service() override {
		double ms = 0;
		int bus = 0;
		int64_t age = 0;
		const bool ok = latenessFreshest(ms, bus, age, rb::nowNs());
		if (ok) {
			latMs.store(ms, std::memory_order_relaxed);
			latBus.store(bus, std::memory_order_relaxed);
			latAgeNs.store(age, std::memory_order_relaxed);
		}
		latValid.store(ok, std::memory_order_release);

		const bool e = wantEnable.load(), s = wantSync.load();
		if (e != votedEnable) {
			shared->enableVotes += e ? 1 : -1;
			votedEnable = e;
		}
		if (s != votedSync) {
			shared->syncVotes += s ? 1 : -1;
			votedSync = s;
		}
		applyVotes();
	}
	void applyVotes() {
		const bool e = shared->enableVotes.load() > 0, s = shared->syncVotes.load() > 0;
		if (shared->link.isEnabled() != e) shared->link.enable(e);
		if (shared->link.isStartStopSyncEnabled() != s) shared->link.enableStartStopSync(s);
	}

	void onSampleRateChange(const SampleRateChangeEvent& e) override { line.reset(); }

	static std::chrono::microseconds us(double t) { return std::chrono::microseconds(int64_t(std::floor(t))); }

	// The auto term: the timeline owner integrates the measured lateness; other LINK
	// modules follow the owner's value. `applied` slews toward what is wanted.
	void updateOffset(const ProcessArgs& args, bool owner) {
		const double dt = args.sampleTime;
		const double load = loadLearned.load(std::memory_order_relaxed);
		if (load >= 0) {
			loadLearned.store(-1, std::memory_order_relaxed);
			autoOff.set(load);
			applied = params[AUTO_PARAM].getValue() > 0.5f ? autoOff.value() : 0.0;  // start near the right value
		}
		if (resetLearned.exchange(false, std::memory_order_relaxed)) autoOff.set(0);
		const bool autoOn = params[AUTO_PARAM].getValue() > 0.5f;
		if (owner) {
			// Integrate only while the applied term is the learned one: the measurement
			// sees `applied`, not a value we are still ramping toward.
			const bool fresh = latValid.load(std::memory_order_acquire);
			autoOff.update(autoOn && map.valid && fresh && applied == autoOff.value(),
			               latMs.load(std::memory_order_relaxed), dt);
		}
		const double want = autoOn ? (owner ? autoOff.value() : followAuto) : 0.0;
		const double step = kApplySlewMsPerSec * dt;
		applied = std::fabs(want - applied) <= step ? want : applied + (want > applied ? step : -step);
	}

	void process(const ProcessArgs& args) override {
		ableton::Link& link = shared->link;
		const int64_t nowUs = link.clock().micros().count();  // QueryPerformanceCounter: cheap
		const int64_t frame = args.frame;

		// Host time of this frame: rb::HostLine (early-side line over the engine frame
		// count; see core/include/rb/sync.hpp). Engine frames are what SEND sees too.
		const bool newBlock = line.update(frame, nowUs, args.sampleRate);
		map.setLine(line);
		const bool owner = timelineClaim(this);
		updateOffset(args, owner);
		map.autoMs = applied;
		map.offsetUs = (params[OFFSET_PARAM].getValue() + applied) * 1000.0;
		const double hostUs = map.evalUs(frame);  // the time this frame's beat is taken at

		const double q = std::max(1.f, std::round(params[QUANTUM_PARAM].getValue()));
		const int ppqn = kPpqn[clamp(int(std::round(params[PPQN_PARAM].getValue())), 0, 7)];
		const bool sync = params[SYNC_PARAM].getValue() > 0.5f;
		wantEnable.store(params[ENABLE_PARAM].getValue() > 0.5f, std::memory_order_relaxed);
		wantSync.store(sync, std::memory_order_relaxed);

		if (startTrig.process(inputs[START_INPUT].getVoltage(), 0.1f, 1.f)) pendingStart = true, pendingStop = false;
		if (stopTrig.process(inputs[STOP_INPUT].getVoltage(), 0.1f, 1.f)) pendingStop = true, pendingStart = false;

		// Capture the session once per block (or every 256 samples); extrapolate in between.
		const bool wantTempo = inputs[BPM_INPUT].isConnected();
		if (!state || newBlock || frame - lastCaptureFrame >= 256 || q != map.quantum || pendingStart || pendingStop) {
			if (shared->audioMutex.try_lock()) {
				SessionState st = link.captureAudioSessionState();
				bool commit = false;
				if (wantTempo) {
					const double bpm = std::clamp(120.0 * std::pow(2.0, double(inputs[BPM_INPUT].getVoltage())), 20.0, 999.0);
					if (std::fabs(bpm - st.tempo()) > 0.005) {
						st.setTempo(bpm, us(hostUs));
						commit = true;
					}
				}
				if (pendingStart) {
					st.setIsPlayingAndRequestBeatAtTime(true, us(hostUs), 0.0, q);
					commit = true;
				} else if (pendingStop) {
					st.setIsPlaying(false, us(hostUs));
					commit = true;
				}
				if (commit) link.commitAudioSessionState(st);
				shared->audioMutex.unlock();
				state = st;
				lastCaptureFrame = frame;
				pendingStart = pendingStop = false;
				// The session is linear in time until the next capture: keep one point
				// of it (Link's API takes whole microseconds) and the tempo.
				map.refUs = std::floor(hostUs);
				map.refBeat = st.beatAtTime(us(map.refUs), q);
				map.tempo = st.tempo();
				map.quantum = q;
				if (!owner) {
					rb::BeatMap o;
					followAuto = timelineRead(o) ? o.autoMs : 0.0;
				}
			}
		}
		if (!state) return;

		const SessionState& st = *state;
		const double tempo = st.tempo();
		const double beat = map.beatAt(frame);  // exactly what SEND stamps with
		// Stamps are valid only with Link on and a peer to be in time with.
		map.valid = linkOn && peers > 0;
		if (owner && (++publishCounter >= 32 || newBlock)) {
			publishCounter = 0;
			timelinePublish(map);
		}
		double barPhase = std::fmod(beat, q);
		if (barPhase < 0) barPhase += q;
		// Start/stop take effect at Link's scheduled time, not when announced: Live with
		// launch quantization announces "playing" at once but starts at the next bar
		// (the yellow bar in Live's position display). hostUs is this frame's (offset)
		// time, so the clock starts exactly when Live's playback does.
		const bool scheduled = double(st.timeForIsPlaying().count()) <= hostUs;
		bool run = sync ? (st.isPlaying() == scheduled) : true;
		// Measured with tools/linkwatch (2026-12-19): Live announces "playing" for the
		// moment space is pressed, mid-bar, and then starts its own playback at the next
		// bar of the Link timeline (the yellow bar). So a start that lands mid-bar holds
		// the clock until that bar line; a start on a bar line (our START input, peers
		// that schedule with requestBeatAtStartPlayingTime) runs at once. Joining while a
		// peer already plays finds that bar line in the past and runs at once too.
		if (sync && st.isPlaying()) {
			const int64_t key = st.timeForIsPlaying().count();
			if (key != startKeyUs) {
				startKeyUs = key;
				const double sb = st.beatAtTime(st.timeForIsPlaying(), q);
				double ph = std::fmod(sb, q);
				if (ph < 0) ph += q;
				startBeat = (ph < 0.02 || ph > q - 0.02) ? std::round(sb / q) * q : std::ceil(sb / q) * q;
			}
			run = run && beat >= startBeat - 1e-9;
		}

		// Clock ticks: rb::ClockEdge (forward only, late-start catch-up; core/include/rb/clock.hpp).
		// Bars count forward only too: a small step back of the beat (a peer nudging the
		// timeline) must not fire a bar twice; a step back of more than a quarter beat
		// (transport relocated) re-arms.
		const bool clockHigh = clockEdge.process(beat, run, double(ppqn), args.sampleTime);
		const int64_t bar = int64_t(std::floor(beat / q));
		if (lastBar == INT64_MIN || !run) {
			lastBar = bar;  // module start or stopped: no edge
		} else if (beat < lastBeat - 0.25 || !lastRun) {
			// relocated or just started: fire now only if we are at the start of the bar
			lastBar = barPhase < 0.25 ? bar - 1 : bar;
		}
		if (run && bar > lastBar) {
			lastBar = bar;
			resetPulse.trigger(1e-3f);
		}
		lastBeat = beat;
		lastRun = run;

		// CLOCKS expanders on the right get the beat line (one sample later per hop).
		if (rightExpander.module && rightExpander.module->model == modelClocks) {
			ClockMessage* m = static_cast<ClockMessage*>(rightExpander.module->leftExpander.producerMessage);
			m->beat = beat;
			m->beatsPerSample = tempo / 60.0 * args.sampleTime;
			m->quantum = q;
			m->run = run;
			m->valid = true;
			m->hops = 0;
			rightExpander.module->leftExpander.requestMessageFlip();
		}

		outputs[CLOCK_OUTPUT].setVoltage(clockHigh ? 10.f : 0.f);
		outputs[RESET_OUTPUT].setVoltage(resetPulse.process(args.sampleTime) ? 10.f : 0.f);
		outputs[RUN_OUTPUT].setVoltage(run ? 10.f : 0.f);
		outputs[BEAT_OUTPUT].setVoltage(float((beat - std::floor(beat)) * 10.0));
		outputs[BAR_OUTPUT].setVoltage(float(barPhase / q * 10.0));
		outputs[BPM_OUTPUT].setVoltage(float(std::log2(tempo / 120.0)));

		if (++divCounter >= 512) {
			divCounter = 0;
			uiTempo.store(tempo, std::memory_order_relaxed);
			uiBeatInBar.store(int(std::floor(barPhase)) + 1, std::memory_order_relaxed);
			uiPlaying.store(run, std::memory_order_relaxed);
			linkOn = link.isEnabled();
			peers = link.numPeers();
			lights[ENABLED_LIGHT].setBrightness(linkOn);
			lights[PEERS_LIGHT].setBrightness(peers > 0);
			lights[RUN_LIGHT].setBrightness(run);
			uiApplied.store(applied, std::memory_order_relaxed);
			uiLearned.store(owner ? autoOff.value() : followAuto, std::memory_order_relaxed);
			uiOwner.store(owner, std::memory_order_relaxed);
		}
	}

	bool autoOn() { return params[AUTO_PARAM].getValue() > 0.5f; }

	std::string latenessText() {
		if (!latValid.load()) return "--";
		return string::f("%+.1f", latMs.load());
	}

	std::vector<std::string> displayLines() {
		const size_t np = shared->link.numPeers();
		return {string::f("%7.2f BPM", uiTempo.load()),
		        string::f("peers %d %s", int(np), shared->link.isEnabled() ? "" : "(off)"),
		        string::f("beat %d/%d %s", uiBeatInBar.load(), int(std::round(params[QUANTUM_PARAM].getValue())),
		                  uiPlaying.load() ? ">" : ""),
		        autoOn() ? string::f("auto %4.1f lat %s", uiApplied.load(), latenessText().c_str())
		                 : string::f("auto off lat %s", latenessText().c_str())};
	}

	json_t* dataToJson() override {
		json_t* root = json_object();
		const double pending = loadLearned.load();  // loaded but not yet picked up by process()
		// Rounded to 0.01 ms: the learned value creeps while Live plays, and a full-precision
		// float made the patch look changed all the time (and broke rack-mcp's fingerprints).
		const double ms = pending >= 0 ? pending : uiLearned.load();
		// Rounding alone was not enough: while Live plays the value still crept by
		// 0.02 ms between two reads, so rack-mcp's commits kept failing with
		// PATCH_CONFLICT. The saved value now moves only when the learned one has
		// drifted 0.5 ms from it (well below anything audible), in 0.1 ms steps.
		if (savedMs < 0.0 || std::fabs(ms - savedMs) >= 0.5) savedMs = std::round(ms * 10.0) / 10.0;
		json_object_set_new(root, "autoOffsetMs", json_real(savedMs));
		return root;
	}

	void dataFromJson(json_t* root) override {
		if (json_t* v = json_object_get(root, "autoOffsetMs")) {
			const double ms = std::max(0.0, json_number_value(v));
			loadLearned.store(ms);
			savedMs = ms;
		}
	}

	// The auto offset as last saved (UI thread only: dataToJson/dataFromJson).
	double savedMs = -1.0;
};

struct LinkWidget : ModuleWidget {
	LinkWidget(LinkModule* module) {
		setModule(module);
		setPanel(createPanel(asset::plugin(pluginInstance, "rackbridge/res/Link.svg")));
		const float cx = box.size.x / 2 / mm2px(1.f);

		addLabel(this, Vec(cx, 6.f), "LINK", 10.f, nvgRGB(0xff, 0xff, 0xff));
		addLabel(this, Vec(cx, 11.f), "rackbridge", 5.5f, nvgRGB(0x90, 0x98, 0xa0));

		TextScreen* screen = new TextScreen;
		screen->box.pos = mm2px(Vec(cx - 21.f, 14.f));
		screen->box.size = mm2px(Vec(42.f, 16.f));
		screen->fontSize = 9.5f;
		screen->lines = [module]() -> std::vector<std::string> {
			if (!module) return {" 120.00 BPM", "peers 0", "beat 1/4", "auto  0.0 lat --"};
			return module->displayLines();
		};
		addChild(screen);

		// params
		addLabel(this, Vec(cx - 14.f, 33.f), "OFFSET", 7.f);
		addParam(createParamCentered<RoundSmallBlackKnob>(mm2px(Vec(cx - 14.f, 39.f)), module, LinkModule::OFFSET_PARAM));
		addLabel(this, Vec(cx, 33.f), "PPQN", 7.f);
		addParam(createParamCentered<RoundSmallBlackKnob>(mm2px(Vec(cx, 39.f)), module, LinkModule::PPQN_PARAM));
		addLabel(this, Vec(cx + 14.f, 33.f), "BAR", 7.f);
		addParam(createParamCentered<RoundSmallBlackKnob>(mm2px(Vec(cx + 14.f, 39.f)), module, LinkModule::QUANTUM_PARAM));

		addLabel(this, Vec(cx - 18.f, 47.f), "LINK", 7.f);
		addParam(createParamCentered<CKSS>(mm2px(Vec(cx - 18.f, 53.f)), module, LinkModule::ENABLE_PARAM));
		addLabel(this, Vec(cx - 8.f, 47.f), "AUTO", 7.f);
		addParam(createParamCentered<CKSS>(mm2px(Vec(cx - 8.f, 53.f)), module, LinkModule::AUTO_PARAM));
		addLabel(this, Vec(cx + 16.f, 47.f), "START/STOP", 7.f);
		addParam(createParamCentered<CKSS>(mm2px(Vec(cx + 16.f, 53.f)), module, LinkModule::SYNC_PARAM));
		addChild(createLightCentered<SmallLight<GreenLight>>(mm2px(Vec(cx + 0.f, 53.f)), module, LinkModule::ENABLED_LIGHT));
		addChild(createLightCentered<SmallLight<BlueLight>>(mm2px(Vec(cx + 3.5f, 53.f)), module, LinkModule::PEERS_LIGHT));
		addChild(createLightCentered<SmallLight<YellowLight>>(mm2px(Vec(cx + 7.f, 53.f)), module, LinkModule::RUN_LIGHT));

		// inputs
		const float x3[3] = {cx - 14.f, cx, cx + 14.f};
		addLabel(this, Vec(x3[0], 62.f), "BPM", 7.f);
		addLabel(this, Vec(x3[1], 62.f), "START", 7.f);
		addLabel(this, Vec(x3[2], 62.f), "STOP", 7.f);
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(x3[0], 68.f)), module, LinkModule::BPM_INPUT));
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(x3[1], 68.f)), module, LinkModule::START_INPUT));
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(x3[2], 68.f)), module, LinkModule::STOP_INPUT));

		// outputs
		const char* names[6] = {"CLOCK", "RESET", "RUN", "BEAT", "BAR", "BPM"};
		for (int i = 0; i < 6; ++i) {
			const float x = x3[i % 3];
			const float y = 88.f + 18.f * (i / 3);
			addLabel(this, Vec(x, y - 6.f), names[i], 7.f);
			addOutput(createOutputCentered<DarkPJ301MPort>(mm2px(Vec(x, y)), module, LinkModule::CLOCK_OUTPUT + i));
		}
		addLabel(this, Vec(cx, 78.f), "OUTPUTS", 6.f, nvgRGB(0x90, 0x98, 0xa0));
	}

	void appendContextMenu(Menu* menu) override {
		LinkModule* m = dynamic_cast<LinkModule*>(module);
		if (!m) return;
		menu->addChild(new MenuSeparator);
		menu->addChild(createMenuLabel("Sync compensation"));
		const double manual = m->params[LinkModule::OFFSET_PARAM].getValue();
		menu->addChild(createMenuLabel(string::f("Auto offset: %.2f ms applied, %.2f ms learned%s", m->uiApplied.load(),
		                                         m->uiLearned.load(), m->autoOn() ? "" : " (AUTO off)")));
		menu->addChild(createMenuLabel(
		    string::f("Effective offset: %.2f ms (manual %+.2f)", manual + m->uiApplied.load(), manual)));
		if (m->latValid.load())
			menu->addChild(createMenuLabel(string::f("Measured lateness: %+.2f ms (bus %02d, %.1f s ago)", m->latMs.load(),
			                                         m->latBus.load(), m->latAgeNs.load() * 1e-9)));
		else
			menu->addChild(createMenuLabel("Measured lateness: none (no rackbridge Receive with a playing transport)"));
		if (!m->uiOwner.load()) menu->addChild(createMenuLabel("(follows the first LINK module's auto offset)"));
		menu->addChild(createMenuItem("Reset learned auto offset", "", [m]() { m->resetLearned.store(true); }));
	}
};

Model* modelLink = createModel<LinkModule, LinkWidget>("Link");
