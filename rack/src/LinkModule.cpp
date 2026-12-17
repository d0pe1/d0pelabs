// rackbridge LINK: an Ableton Link clock for Rack.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Link is GPLv2-or-later (third_party/link); this plugin is GPLv3-or-later.
#include <ableton/Link.hpp>

#include <atomic>
#include <cmath>
#include <mutex>
#include <optional>

#include "plugin.hpp"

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
	enum ParamId { OFFSET_PARAM, PPQN_PARAM, QUANTUM_PARAM, SYNC_PARAM, ENABLE_PARAM, NUM_PARAMS };
	enum InputId { BPM_INPUT, START_INPUT, STOP_INPUT, NUM_INPUTS };
	enum OutputId { CLOCK_OUTPUT, RESET_OUTPUT, RUN_OUTPUT, BEAT_OUTPUT, BAR_OUTPUT, BPM_OUTPUT, NUM_OUTPUTS };
	enum LightId { ENABLED_LIGHT, PEERS_LIGHT, RUN_LIGHT, NUM_LIGHTS };

	SharedLink* shared;
	using SessionState = ableton::Link::SessionState;

	// --- audio thread ---
	std::optional<SessionState> state;
	double sr = 0;
	int64_t counter = 0;  // samples processed
	int64_t lastCallUs = 0;
	double baseUs = 0;  // smoothed host time of sample `baseN`
	int64_t baseN = 0;
	int64_t lastCaptureN = 0;
	int64_t lastBar = INT64_MIN, lastTick = 0;
	double lastBeat = 0;
	bool lastRun = false;
	bool pendingStart = false, pendingStop = false;
	dsp::SchmittTrigger startTrig, stopTrig;
	dsp::PulseGenerator resetPulse;
	int divCounter = 0;

	// --- shared with the UI / worker ---
	std::atomic<double> uiTempo{120.0};
	std::atomic<int> uiBeatInBar{1};
	std::atomic<bool> uiPlaying{false};
	std::atomic<bool> wantEnable{true}, wantSync{false};
	bool votedEnable = false, votedSync = false;  // worker only

	LinkModule() {
		config(NUM_PARAMS, NUM_INPUTS, NUM_OUTPUTS, NUM_LIGHTS);
		configParam(OFFSET_PARAM, -50.f, 50.f, 0.f, "Offset (output latency compensation)", " ms");
		configSwitch(PPQN_PARAM, 0.f, 7.f, 2.f, "Clock resolution",
		             {"1 PPQN", "2 PPQN", "4 PPQN", "8 PPQN", "12 PPQN", "16 PPQN", "24 PPQN", "48 PPQN"});
		getParamQuantity(PPQN_PARAM)->snapEnabled = true;
		configParam(QUANTUM_PARAM, 1.f, 16.f, 4.f, "Beats per bar (quantum)");
		getParamQuantity(QUANTUM_PARAM)->snapEnabled = true;
		configSwitch(SYNC_PARAM, 0.f, 1.f, 0.f, "Start/stop sync", {"Off", "On"});
		configSwitch(ENABLE_PARAM, 0.f, 1.f, 1.f, "Link", {"Off", "On"});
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
		if (votedEnable) shared->enableVotes--;
		if (votedSync) shared->syncVotes--;
		applyVotes();
		releaseLink();
	}

	// Worker thread: Link::enable is not real-time safe. Several LINK modules vote:
	// Link is on while any module wants it.
	void service() override {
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

	void onSampleRateChange(const SampleRateChangeEvent& e) override { sr = 0; }

	static std::chrono::microseconds us(double t) { return std::chrono::microseconds(int64_t(std::floor(t))); }

	// Beat at a fractional microsecond time (Link's API takes whole microseconds).
	static double beatAt(const SessionState& st, double t, double q) {
		const double whole = std::floor(t);
		return st.beatAtTime(us(whole), q) + (t - whole) * st.tempo() / 60e6;
	}

	void process(const ProcessArgs& args) override {
		ableton::Link& link = shared->link;
		const int64_t nowUs = link.clock().micros().count();  // QueryPerformanceCounter: cheap
		const int64_t n = ++counter;
		const int64_t gap = nowUs - lastCallUs;
		lastCallUs = nowUs;

		// Host time of this sample: a line through the sample count, `baseUs` at sample
		// `baseN`, advancing 1/sr per sample. Rack calls process() once per sample, in
		// bursts of one host block each; a pause between calls marks a block start,
		// where the line is compared with the clock. A host can wake late (and then
		// catch up with blocks back to back) but never early, so the line follows the
		// EARLY side of the measurements: an early block pulls it down at once, a
		// late one only nudges it up (0.05 % of the error per block, enough to follow
		// a sample clock that runs slow against the system clock by 100s of ppm).
		// A symmetric filter would chase late wakes and move the beat backwards.
		const double usPerSample = 1e6 / args.sampleRate;
		bool newBlock = false;
		const double err = double(nowUs) - (baseUs + double(n - baseN) * usPerSample);
		// (Inside a burst the line runs ahead of the clock by up to one block, so
		// only a block start may count as "early".)
		if (sr != args.sampleRate || err > 100000.0 || (gap > 250 && err < -100000.0)) {
			// first call, new rate, or a stall / host restart: jump
			sr = args.sampleRate;
			baseUs = double(nowUs);
			baseN = n;
			newBlock = true;
		} else if (gap > 250) {
			baseUs += err < 0 ? 0.5 * err : 0.0005 * err;
			newBlock = true;
		}
		// Keep `baseN` recent so the double stays exact.
		if (n - baseN > (int64_t(1) << 24)) {
			baseUs += double(n - baseN) * usPerSample;
			baseN = n;
		}
		const double offsetUs = params[OFFSET_PARAM].getValue() * 1000.0;
		const double hostUs = baseUs + double(n - baseN) * usPerSample + offsetUs;

		const double q = std::max(1.f, std::round(params[QUANTUM_PARAM].getValue()));
		const int ppqn = kPpqn[clamp(int(std::round(params[PPQN_PARAM].getValue())), 0, 7)];
		const bool sync = params[SYNC_PARAM].getValue() > 0.5f;
		wantEnable.store(params[ENABLE_PARAM].getValue() > 0.5f, std::memory_order_relaxed);
		wantSync.store(sync, std::memory_order_relaxed);

		if (startTrig.process(inputs[START_INPUT].getVoltage(), 0.1f, 1.f)) pendingStart = true, pendingStop = false;
		if (stopTrig.process(inputs[STOP_INPUT].getVoltage(), 0.1f, 1.f)) pendingStop = true, pendingStart = false;

		// Capture the session once per block (or every 256 samples); extrapolate in between.
		const bool wantTempo = inputs[BPM_INPUT].isConnected();
		if (!state || newBlock || n - lastCaptureN >= 256 || pendingStart || pendingStop) {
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
				lastCaptureN = n;
				pendingStart = pendingStop = false;
			}
		}
		if (!state) return;

		const SessionState& st = *state;
		const double tempo = st.tempo();
		const double beat = beatAt(st, hostUs, q);
		double barPhase = std::fmod(beat, q);
		if (barPhase < 0) barPhase += q;
		const bool run = sync ? st.isPlaying() : true;

		// Edges count forward only: a small step back of the beat (a peer nudging the
		// timeline) must not fire a tick or a bar twice. A big step back (more than
		// a quarter beat: transport relocated) re-arms both.
		const double tick = beat * ppqn;
		const int64_t tickIdx = int64_t(std::floor(tick));
		const double tickFrac = tick - std::floor(tick);
		const int64_t bar = int64_t(std::floor(beat / q));
		if (lastBar == INT64_MIN || !run) {
			lastTick = tickIdx;  // module start or stopped: no edge
			lastBar = bar;
		} else if (beat < lastBeat - 0.25 || !lastRun) {
			// relocated or just started: fire now only if we are at the start of a tick / bar
			lastTick = tickFrac < 0.25 ? tickIdx - 1 : tickIdx;
			lastBar = barPhase * ppqn < 0.25 ? bar - 1 : bar;
		}
		if (run && tickIdx > lastTick) lastTick = tickIdx;
		if (run && bar > lastBar) {
			lastBar = bar;
			resetPulse.trigger(1e-3f);
		}
		const bool clockHigh = run && tickIdx == lastTick && tickFrac < 0.5;
		lastBeat = beat;
		lastRun = run;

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
			uiPlaying.store(st.isPlaying(), std::memory_order_relaxed);
			lights[ENABLED_LIGHT].setBrightness(link.isEnabled());
			lights[PEERS_LIGHT].setBrightness(link.numPeers() > 0);
			lights[RUN_LIGHT].setBrightness(run);
		}
	}

	std::vector<std::string> displayLines() {
		const size_t peers = shared->link.numPeers();
		return {string::f("%7.2f BPM", uiTempo.load()),
		        string::f("peers %d %s", int(peers), shared->link.isEnabled() ? "" : "(off)"),
		        string::f("beat %d/%d %s", uiBeatInBar.load(), int(std::round(params[QUANTUM_PARAM].getValue())),
		                  uiPlaying.load() ? ">" : "")};
	}
};

struct LinkWidget : ModuleWidget {
	LinkWidget(LinkModule* module) {
		setModule(module);
		setPanel(createPanel(asset::plugin(pluginInstance, "res/Link.svg")));
		const float cx = box.size.x / 2 / mm2px(1.f);

		addLabel(this, Vec(cx, 6.f), "LINK", 10.f, nvgRGB(0xff, 0xff, 0xff));
		addLabel(this, Vec(cx, 11.f), "rackbridge", 5.5f, nvgRGB(0x90, 0x98, 0xa0));

		TextScreen* screen = new TextScreen;
		screen->box.pos = mm2px(Vec(cx - 21.f, 14.f));
		screen->box.size = mm2px(Vec(42.f, 14.f));
		screen->fontSize = 10.f;
		screen->lines = [module]() -> std::vector<std::string> {
			if (!module) return {" 120.00 BPM", "peers 0", "beat 1/4"};
			return module->displayLines();
		};
		addChild(screen);

		// params
		addLabel(this, Vec(cx - 14.f, 33.f), "OFFSET");
		addParam(createParamCentered<RoundSmallBlackKnob>(mm2px(Vec(cx - 14.f, 39.f)), module, LinkModule::OFFSET_PARAM));
		addLabel(this, Vec(cx, 33.f), "PPQN");
		addParam(createParamCentered<RoundSmallBlackKnob>(mm2px(Vec(cx, 39.f)), module, LinkModule::PPQN_PARAM));
		addLabel(this, Vec(cx + 14.f, 33.f), "BAR");
		addParam(createParamCentered<RoundSmallBlackKnob>(mm2px(Vec(cx + 14.f, 39.f)), module, LinkModule::QUANTUM_PARAM));

		addLabel(this, Vec(cx - 12.f, 47.f), "LINK");
		addParam(createParamCentered<CKSS>(mm2px(Vec(cx - 12.f, 53.f)), module, LinkModule::ENABLE_PARAM));
		addLabel(this, Vec(cx + 12.f, 47.f), "START/STOP");
		addParam(createParamCentered<CKSS>(mm2px(Vec(cx + 12.f, 53.f)), module, LinkModule::SYNC_PARAM));
		addChild(createLightCentered<SmallLight<GreenLight>>(mm2px(Vec(cx - 4.f, 51.f)), module, LinkModule::ENABLED_LIGHT));
		addChild(createLightCentered<SmallLight<BlueLight>>(mm2px(Vec(cx, 51.f)), module, LinkModule::PEERS_LIGHT));
		addChild(createLightCentered<SmallLight<YellowLight>>(mm2px(Vec(cx + 4.f, 51.f)), module, LinkModule::RUN_LIGHT));

		// inputs
		const float x3[3] = {cx - 14.f, cx, cx + 14.f};
		addLabel(this, Vec(x3[0], 62.f), "BPM");
		addLabel(this, Vec(x3[1], 62.f), "START");
		addLabel(this, Vec(x3[2], 62.f), "STOP");
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(x3[0], 68.f)), module, LinkModule::BPM_INPUT));
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(x3[1], 68.f)), module, LinkModule::START_INPUT));
		addInput(createInputCentered<PJ301MPort>(mm2px(Vec(x3[2], 68.f)), module, LinkModule::STOP_INPUT));

		// outputs
		const char* names[6] = {"CLOCK", "RESET", "RUN", "BEAT", "BAR", "BPM"};
		for (int i = 0; i < 6; ++i) {
			const float x = x3[i % 3];
			const float y = 88.f + 18.f * (i / 3);
			addLabel(this, Vec(x, y - 6.f), names[i]);
			addOutput(createOutputCentered<DarkPJ301MPort>(mm2px(Vec(x, y)), module, LinkModule::CLOCK_OUTPUT + i));
		}
		addLabel(this, Vec(cx, 78.f), "OUTPUTS", 6.f, nvgRGB(0x90, 0x98, 0xa0));
	}
};

Model* modelLink = createModel<LinkModule, LinkWidget>("Link");
