// rbvst3host: offline real-time test host for the rackbridge VST3 plug-ins.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Loads the built rackbridge.vst3 with the VST3 SDK hosting helpers, instantiates
// "rackbridge Receive" and "rackbridge Send", and processes blocks paced by the
// wall clock (rbcore timestamps with it). tools/rbprobe.exe is the other process.
//
//   rbvst3host <rackbridge.vst3> <rbprobe.exe> [--secs 30] [--block 128] [--rate 48000]
//              [--only receive|send|loop|sync]
//
// receive: rbprobe sends a 997 Hz sine (+ a click on ch 2) on bus05. Checks THD+N,
//          level, latency, drift and underruns over --secs after a 10 s settle, then
//          PAIR, MIX add/replace, a BUS change (bus07 and back), a setActive cycle,
//          and getState/setState round trips plus the parameter strings.
// send:    feeds a sine into Send on bus06 and rbprobe receives and measures it.
//          Then THRU, a BUS change (bus06 released, bus08 live), "name in use" on
//          bus09 and its automatic retry, a setActive cycle, state round trips.
// loop:    Receive bus07 -> Send bus08 in one host block chain; rbprobe loop 7 8
//          measures the round trip.
// sync:    rbprobe send 10 --stamp-bpm 145 stamps a Link-free timeline; this host feeds
//          Receive a ProcessContext (ppq, tempo, playing) from it with a host output
//          delay D (12, 30, stopped, 5 ms). Receive's published lateness must match the
//          truth taken from the click times within 0.3 ms.
// Exit code 0 when every check passed.
//
// Build: cmake --build build/vst3 --target rbvst3host (see vst3/CMakeLists.txt).

#include "public.sdk/source/common/memorystream.h"
#include "public.sdk/source/vst/hosting/eventlist.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/hosting/module.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"
#include "public.sdk/source/vst/hosting/plugprovider.h"
#include "public.sdk/source/vst/hosting/processdata.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstevents.h"
#include "pluginterfaces/vst/ivstmidicontrollers.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"

#include <rb/midi.hpp>
#include <rb/receiver.hpp>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <random>
#include <thread>
#include <vector>

#include <mmsystem.h>
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace {

// Parameter IDs (mirror vst3/source/rbvst_ids.h; the host only knows the binary).
namespace rx {
enum : ParamID { kBus = 0, kPair, kMargin, kAuto, kMix, kLatency = 100, kDrift, kUnderruns, kStatus, kLateness };
}
namespace io_ {
enum : ParamID { kToRackBus = 0, kFromRackBus, kMargin, kAuto };
}
namespace tx {
enum : ParamID { kBus = 0, kThru, kPair, kStatus = 100, kListening, kSync };
}
double busNorm(int bus) { return (bus - 1) / 15.0; }
double pairNorm(int pair) { return (pair - 1) / 7.0; }

int g_failed = 0, g_checks = 0;
void check(bool ok, const char* fmt, ...) {
	++g_checks;
	if (!ok) ++g_failed;
	std::printf("  [%s] ", ok ? " ok " : "FAIL");
	va_list ap;
	va_start(ap, fmt);
	std::vprintf(fmt, ap);
	va_end(ap);
	std::printf("\n");
	std::fflush(stdout);
}

// --- pacing (same scheme as rbprobe) ---------------------------------------------

class Pacer {
public:
	explicit Pacer(double periodSec) : period_(periodSec) {
		timer_ = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
		if (!timer_) timer_ = CreateWaitableTimerW(nullptr, FALSE, nullptr);
		start_ = rb::nowNs();
	}
	~Pacer() {
		if (timer_) CloseHandle(timer_);
	}
	void restart() {
		start_ = rb::nowNs();
		k_ = 0;
	}
	// Scheduled (not actual) start time of the block the last next() waited for: the
	// host's sample clock, as a DAW derives its song position from it.
	int64_t lastDue() const { return start_ + int64_t(double(k_ - 1) * period_ * 1e9); }
	// Waits until the next tick is due.
	void next() {
		int64_t due = start_ + int64_t(double(k_++) * period_ * 1e9);
		for (;;) {
			int64_t left = due - rb::nowNs();
			if (left <= 0) return;
			if (left > 200'000 && timer_) {
				LARGE_INTEGER li;
				li.QuadPart = -(left - 100'000) / 100;
				SetWaitableTimer(timer_, &li, 0, nullptr, nullptr, FALSE);
				WaitForSingleObject(timer_, INFINITE);
				continue;
			}
			std::this_thread::yield();
		}
	}

private:
	double period_;
	int64_t start_;
	int64_t k_ = 0;
	HANDLE timer_ = nullptr;
};

// --- measurement (same fit as rbprobe / test_core) --------------------------------

double fitResidualDb(const float* y, size_t n, double cps, double* amp = nullptr) {
	double ss = 0, cc = 0, sc = 0, sy = 0, cy = 0;
	for (size_t i = 0; i < n; ++i) {
		double ph = 2 * rb::kPi * cps * double(i);
		double s = std::sin(ph), c = std::cos(ph);
		ss += s * s, cc += c * c, sc += s * c, sy += s * y[i], cy += c * y[i];
	}
	double det = ss * cc - sc * sc;
	if (det == 0) return 0;
	double a = (sy * cc - cy * sc) / det, b = (cy * ss - sy * sc) / det;
	if (amp) *amp = std::sqrt(a * a + b * b);
	double res = 0, sig = 0;
	for (size_t i = 0; i < n; ++i) {
		double ph = 2 * rb::kPi * cps * double(i);
		double f = a * std::sin(ph) + b * std::cos(ph);
		res += (y[i] - f) * (y[i] - f);
		sig += f * f;
	}
	return 10 * std::log10(res / (sig + 1e-30) + 1e-30);
}

double fitBestDb(const float* y, size_t n, double cps, double spanPpm, double* amp) {
	double lo = cps * (1 - spanPpm * 1e-6), hi = cps * (1 + spanPpm * 1e-6);
	const double g = 0.6180339887498949;
	double a = hi - g * (hi - lo), b = lo + g * (hi - lo);
	double fa = fitResidualDb(y, n, a), fb = fitResidualDb(y, n, b);
	for (int i = 0; i < 50; ++i) {
		if (fa < fb) hi = b, b = a, fb = fa, a = hi - g * (hi - lo), fa = fitResidualDb(y, n, a);
		else lo = a, a = b, fa = fb, b = lo + g * (hi - lo), fb = fitResidualDb(y, n, b);
	}
	return fitResidualDb(y, n, (a + b) / 2, amp);
}

struct Thd {
	double worst = 0, median = 0, amp = 0;
	double worstAt = 0;  // seconds into `y`
	int windows = 0;
};
// THD+N of a sine at `freq` in 100 ms windows.
Thd thdn(const std::vector<float>& y, double rate, double freq) {
	Thd t;
	size_t win = size_t(rate / 10);
	std::vector<double> dbs;
	double ampSum = 0, worst = -1e9;
	for (size_t at = 0; at + win <= y.size(); at += win) {
		double amp = 0;
		dbs.push_back(fitBestDb(y.data() + at, win, freq / rate, 300.0, &amp));
		if (dbs.back() > worst) worst = dbs.back(), t.worstAt = double(at) / rate;
		ampSum += amp;
	}
	t.windows = int(dbs.size());
	if (!t.windows) return t;
	std::sort(dbs.begin(), dbs.end());
	t.worst = dbs.back();
	t.median = dbs[dbs.size() / 2];
	t.amp = ampSum / t.windows;
	return t;
}

double peak(const std::vector<float>& y) {
	float p = 0;
	for (float v : y) p = std::max(p, std::fabs(v));
	return p;
}

std::string ascii(const String128 s) {
	std::string r;
	for (int i = 0; i < 128 && s[i]; ++i) r += char(s[i] < 128 ? s[i] : '?');
	return r;
}

// --- a hosted plug-in ---------------------------------------------------------------

struct Plug {
	std::unique_ptr<PlugProvider> provider;
	IPtr<IComponent> comp;
	IPtr<IAudioProcessor> proc;
	IPtr<IEditController> ctl;
	HostProcessData data;
	ParameterChanges inCh{16}, outCh{16};
	ProcessContext ctx{};
	std::map<ParamID, double> out;  // latest value of each output parameter
	int32 block = 128;
	double rate = 48000;
	bool active = false;

	bool create(const VST3::Hosting::PluginFactory& f, const std::string& name) {
		for (auto& ci : f.classInfos()) {
			if (ci.name() != name || ci.category() != kVstAudioEffectClass) continue;
			provider = std::make_unique<PlugProvider>(f, ci, true);
			if (!provider->initialize()) return false;
			comp = provider->getComponentPtr();
			ctl = provider->getControllerPtr();
			if (!comp || !ctl) return false;
			IAudioProcessor* p = nullptr;
			if (comp->queryInterface(IAudioProcessor::iid, reinterpret_cast<void**>(&p)) != kResultOk || !p)
				return false;
			proc = owned(p);
			return true;
		}
		return false;
	}
	bool prepare(double sampleRate, int32 blockSize) {
		rate = sampleRate;
		block = blockSize;
		SpeakerArrangement st = SpeakerArr::kStereo;
		if (proc->setBusArrangements(&st, 1, &st, 1) != kResultOk) return false;
		ProcessSetup setup{kRealtime, kSample32, block, rate};
		if (proc->setupProcessing(setup) != kResultOk) return false;
		comp->activateBus(kAudio, kInput, 0, true);
		comp->activateBus(kAudio, kOutput, 0, true);
		if (!data.prepare(*comp, block, kSample32)) return false;
		ctx.sampleRate = rate;
		data.processContext = &ctx;
		data.inputParameterChanges = &inCh;
		data.outputParameterChanges = &outCh;
		data.processMode = kRealtime;
		return true;
	}
	void activate() {
		comp->setActive(true);
		proc->setProcessing(true);
		active = true;
	}
	void deactivate() {
		proc->setProcessing(false);
		comp->setActive(false);
		active = false;
	}
	// Queued for the next process() call, and shown to the controller, as a host does.
	void setParam(ParamID id, double v) {
		int32 qi = 0, pi = 0;
		if (IParamValueQueue* q = inCh.addParameterData(id, qi)) q->addPoint(0, v, pi);
		ctl->setParamNormalized(id, v);
	}
	// One block: in/out are stereo, `block` frames (in may be null).
	void process(const float* inL, const float* inR, float* outL, float* outR) {
		data.numSamples = block;
		float* const* ib = data.inputs[0].channelBuffers32;
		for (int i = 0; i < block; ++i) {
			ib[0][i] = inL ? inL[i] : 0.f;
			ib[1][i] = inR ? inR[i] : 0.f;
		}
		data.inputs[0].silenceFlags = 0;
		proc->process(data);
		ctx.projectTimeSamples += block;
		float* const* ob = data.outputs[0].channelBuffers32;
		std::copy_n(ob[0], block, outL);
		std::copy_n(ob[1], block, outR);
		for (int32 i = 0; i < outCh.getParameterCount(); ++i) {
			IParamValueQueue* q = outCh.getParameterData(i);
			int32 off;
			ParamValue v;
			if (q && q->getPointCount() > 0 && q->getPoint(q->getPointCount() - 1, off, v) == kResultOk) {
				out[q->getParameterId()] = v;
				ctl->setParamNormalized(q->getParameterId(), v);
			}
		}
		inCh.clearQueue();
		outCh.clearQueue();
	}
	double plain(ParamID id) { return ctl->normalizedParamToPlain(id, out.count(id) ? out[id] : 0.0); }
	std::string text(ParamID id, double norm) {
		String128 s{};
		ctl->getParamStringByValue(id, norm, s);
		return ascii(s);
	}
	std::string outText(ParamID id) { return text(id, out.count(id) ? out[id] : 0.0); }
	std::vector<char> state() {
		IPtr<MemoryStream> m = owned(new MemoryStream);
		comp->getState(m);
		return std::vector<char>(m->getData(), m->getData() + m->getSize());
	}
	bool setState(const std::vector<char>& bytes) {
		IPtr<MemoryStream> m = owned(new MemoryStream);
		int32 written = 0;
		m->write(const_cast<char*>(bytes.data()), int32(bytes.size()), &written);
		m->seek(0, IBStream::kIBSeekSet, nullptr);
		return comp->setState(m) == kResultOk;
	}
	~Plug() {
		if (active) deactivate();
		data.unprepare();
		proc = nullptr;
		comp = nullptr;
		ctl = nullptr;
		provider.reset();
	}
};

// --- external process ------------------------------------------------------------

struct Child {
	PROCESS_INFORMATION pi{};
	HANDLE readPipe = nullptr;
	bool ok = false;

	// Starts `cmd`; with capture, its stdout goes to a pipe read by output().
	bool start(const std::string& cmd, bool capture) {
		STARTUPINFOA si{};
		si.cb = sizeof si;
		HANDLE writePipe = nullptr;
		if (capture) {
			SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
			if (!CreatePipe(&readPipe, &writePipe, &sa, 1 << 16)) return false;
			SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);
			si.dwFlags = STARTF_USESTDHANDLES;
			si.hStdOutput = writePipe;
			si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
			si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
		}
		std::vector<char> line(cmd.begin(), cmd.end());
		line.push_back(0);
		ok = CreateProcessA(nullptr, line.data(), nullptr, nullptr, capture, 0, nullptr, nullptr, &si, &pi) != 0;
		if (writePipe) CloseHandle(writePipe);
		return ok;
	}
	// Waits for exit; returns stdout and the exit code.
	std::string output(DWORD& code, DWORD timeoutMs = 60000) {
		std::string s;
		if (!ok) return s;
		if (readPipe) {
			char buf[4096];
			DWORD n;
			while (ReadFile(readPipe, buf, sizeof buf, &n, nullptr) && n) s.append(buf, n);
		}
		WaitForSingleObject(pi.hProcess, timeoutMs);
		GetExitCodeProcess(pi.hProcess, &code);
		return s;
	}
	void kill() {
		if (ok) {
			TerminateProcess(pi.hProcess, 0);
			WaitForSingleObject(pi.hProcess, 5000);
		}
	}
	~Child() {
		if (ok) {
			kill();
			CloseHandle(pi.hProcess);
			CloseHandle(pi.hThread);
		}
		if (readPipe) CloseHandle(readPipe);
	}
};

double jsonNum(const std::string& js, const char* key) {
	std::string k = std::string("\"") + key + "\":";
	size_t at = js.find(k);
	if (at == std::string::npos) return NAN;
	at += k.size();
	if (js.compare(at, 4, "true") == 0) return 1;
	if (js.compare(at, 5, "false") == 0) return 0;
	return std::atof(js.c_str() + at);
}

// Producer state of a stream, read directly from the shared header.
struct StreamInfo {
	bool producerLive = false;
	uint64_t token = 0;
	double rate = 0;
};
StreamInfo streamInfo(const std::string& name) {
	StreamInfo si;
	rb::Stream s;
	if (!s.open(name)) return si;
	auto* h = s.header();
	si.token = h->producerToken.load();
	si.producerLive = si.token != 0 && rb::nowNs() - h->producerNs.load() < 100'000'000;
	si.rate = h->sampleRate.load();
	return si;
}

// Seconds a fresh receiver gets before it is measured: the drift loop starts fast
// (0.2 Hz) and glides down over 5 s (docs/DESIGN.md), so the pitch still moves
// inside a 100 ms window for the first few seconds.
constexpr double kSettle = 10.0;  // the core tests and rbprobe settle 10 s too

struct Opts {
	double secs = 30, rate = 48000;  // measured seconds, after kSettle
	int block = 128;
	std::string only;
	std::string plugin, probe;
};

// Runs `seconds` of paced blocks through `p`; `fn(k, inL, inR)` fills the input
// before each block, `after(k, outL, outR)` sees the output.
template <class In, class After>
void runPaced(Plug& p, Pacer& pace, double seconds, In&& fn, After&& after) {
	std::vector<float> il(size_t(p.block)), ir(size_t(p.block)), ol(size_t(p.block)), orr(size_t(p.block));
	const int64_t blocks = int64_t(seconds * p.rate / p.block);
	for (int64_t k = 0; k < blocks; ++k) {
		pace.next();
		fn(k, il.data(), ir.data());
		p.process(il.data(), ir.data(), ol.data(), orr.data());
		if (!after(k, ol, orr)) break;
	}
}

// Runs until `cond` holds (checked after each block) or `maxSec` passes; returns
// the seconds it took, or -1.
template <class In, class Cond>
double runUntil(Plug& p, Pacer& pace, double maxSec, In&& fn, Cond&& cond) {
	double took = -1;
	runPaced(p, pace, maxSec, fn, [&](int64_t k, const std::vector<float>& l, const std::vector<float>& r) {
		if (cond(l, r)) {
			took = double(k + 1) * p.block / p.rate;
			return false;
		}
		return true;
	});
	return took;
}

// --- state round trip + strings (both plug-ins) --------------------------------------

void stateRoundTrip(const VST3::Hosting::PluginFactory& f, const char* name, Plug& p, const std::vector<ParamID>& ids,
                    const Opts& o) {
	std::vector<char> a = p.state();
	Plug q;
	bool made = q.create(f, name) && q.prepare(o.rate, o.block);
	check(made && q.setState(a), "%s: setState accepts getState (%zu bytes)", name, a.size());
	if (!made) return;
	bool same = true;
	for (ParamID id : ids) {
		double x = p.ctl->getParamNormalized(id), y = q.ctl->getParamNormalized(id);
		if (std::fabs(x - y) > 1e-12) {
			same = false;
			std::printf("    param %u: %.6f vs %.6f\n", id, x, y);
		}
	}
	check(same, "%s: restored parameters equal the saved ones", name);
	check(q.state() == a, "%s: getState after setState is byte-identical", name);
	std::vector<char> bad = a;
	bad[0] ^= 0x5a;
	check(!q.setState(bad), "%s: setState rejects a chunk with a wrong magic", name);
}

// --- receive -----------------------------------------------------------------------

void testReceive(const VST3::Hosting::PluginFactory& f, const Opts& o) {
	std::printf("\n== rackbridge Receive (rbprobe send 5) ==\n");
	Child probe;
	std::string cmd = o.probe + " send 5 --secs 600 --block 256 --channels 4";
	check(probe.start(cmd, false), "started: %s", cmd.c_str());
	std::this_thread::sleep_for(std::chrono::milliseconds(300));

	Plug p;
	if (!p.create(f, "rackbridge Receive") || !p.prepare(o.rate, o.block)) {
		check(false, "create + prepare rackbridge Receive");
		return;
	}
	check(p.proc->getLatencySamples() == 0, "reports 0 latency samples to the host");
	p.activate();
	p.setParam(rx::kBus, busNorm(5));
	Pacer pace(o.block / o.rate);

	// Host input carries a 1499 Hz tone: in replace mode it must not reach the output.
	uint64_t n = 0;
	auto feed = [&](int64_t, float* l, float* r) {
		for (int i = 0; i < o.block; ++i, ++n) {
			l[i] = float(0.25 * std::sin(2 * rb::kPi * 1499.0 * double(n) / o.rate));
			r[i] = 0.f;
		}
	};

	// Phase A: steady reception.
	const double settle = kSettle, total = kSettle + o.secs;
	std::vector<float> recL, recR;
	double underrunsAtSettle = 0;
	const int64_t settleBlock = int64_t(settle * o.rate / o.block);
	runPaced(p, pace, total, feed, [&](int64_t k, const std::vector<float>& l, const std::vector<float>& r) {
		if (k == settleBlock) underrunsAtSettle = p.plain(rx::kUnderruns);
		if (k >= settleBlock) {
			recL.insert(recL.end(), l.begin(), l.end());
			recR.insert(recR.end(), r.begin(), r.end());
		}
		return true;
	});
	// Only cheap checks run between blocks: a host never stalls its audio thread,
	// so every fit happens after processing has stopped (`later`).
	std::vector<std::function<void()>> later;
	int clicks = 0;
	for (size_t i = 1; i < recR.size(); ++i)
		if (recR[i] > 0.45f && recR[i - 1] <= 0.45f) ++clicks;
	const double measured = double(recL.size()) / o.rate;
	const double lateUnderruns = p.plain(rx::kUnderruns) - underrunsAtSettle;
	std::printf("  outputs: latency %s, drift %s, underruns %s, status %s\n", p.outText(rx::kLatency).c_str(),
	            p.outText(rx::kDrift).c_str(), p.outText(rx::kUnderruns).c_str(), p.outText(rx::kStatus).c_str());
	check(measured >= 30.0, "measured %.1f s (>= 30 s)", measured);
	later.push_back([&recL, &o, measured] {
		Thd t = thdn(recL, o.rate, 997.0);
		double amp1499 = 0;
		fitResidualDb(recL.data(), recL.size(), 1499.0 / o.rate, &amp1499);
		std::printf("  steady %.1f s: THD+N median %.1f dB, worst %.1f dB at t=%.1f s (%d x 100 ms), level %.2f dBFS\n",
		            measured, t.median, t.worst, kSettle + t.worstAt, t.windows, 20 * std::log10(t.amp / std::sqrt(2.0)));
		check(t.median < -90 && t.worst < -80, "steady: THD+N median %.1f dB < -90, worst %.1f dB < -80", t.median,
		      t.worst);
		check(std::fabs(20 * std::log10(t.amp / 0.5)) < 0.1, "steady: sine amplitude %.4f (sent 0.5)", t.amp);
		check(amp1499 < 1e-5, "replace mode: host input absent from the output (1499 Hz amplitude %.2g)", amp1499);
	});
	check(std::abs(clicks - int(measured * 2)) <= 1, "ch 2 (clicks) mapped to the right output: %d clicks in %.1f s",
	      clicks, measured);
	check(lateUnderruns == 0, "underruns after settling: %.0f (total %.0f)", lateUnderruns, p.plain(rx::kUnderruns));
	check(p.plain(rx::kStatus) == 2, "status: %s", p.outText(rx::kStatus).c_str());
	double lat = p.plain(rx::kLatency);
	check(lat > 0.5 && lat < 30, "latency %.2f ms within 0.5..30 ms", lat);
	check(std::fabs(p.plain(rx::kDrift)) < 200, "drift %.1f ppm (same clock: small)", p.plain(rx::kDrift));

	// Records a phase into (L, R); the buffers are reserved up front.
	auto record = [&](std::vector<float>& L, std::vector<float>& R, double sec) {
		L.clear(), R.clear();
		L.reserve(size_t((sec + 1) * o.rate)), R.reserve(size_t((sec + 1) * o.rate));
		runPaced(p, pace, sec, feed, [&](int64_t, const std::vector<float>& l, const std::vector<float>& r) {
			L.insert(L.end(), l.begin(), l.end());
			R.insert(R.end(), r.begin(), r.end());
			return true;
		});
	};
	auto tail = [&](const std::vector<float>& v, double sec) {
		size_t n = std::min(v.size(), size_t(sec * o.rate));
		return std::vector<float>(v.end() - n, v.end());
	};

	// Phase B: PAIR 2 (rbprobe sends silence on ch 3/4).
	std::vector<float> bL, bR;
	p.setParam(rx::kPair, pairNorm(2));
	record(bL, bR, 1.5);
	double pk = std::max(peak(tail(bL, 1.0)), peak(tail(bR, 1.0)));
	check(pk == 0 && p.plain(rx::kStatus) == 2, "PAIR 3/4: silent (peak %.2g), producer still locked (status %s)", pk,
	      p.outText(rx::kStatus).c_str());
	p.setParam(rx::kPair, pairNorm(1));

	// Phase C: MIX add.
	std::vector<float> cL, cR;
	p.setParam(rx::kMix, 1.0);
	record(cL, cR, 1.5);
	later.push_back([&, cl = tail(cL, 1.0)] {
		double a997 = 0, a1499 = 0;
		fitResidualDb(cl.data(), cl.size(), 997.0 / o.rate, &a997);
		fitResidualDb(cl.data(), cl.size(), 1499.0 / o.rate, &a1499);
		check(std::fabs(a1499 - 0.25) < 1e-3 && std::fabs(a997 - 0.5) < 5e-3,
		      "MIX add: input 1499 Hz amplitude %.4f (0.25) + stream 997 Hz %.4f (0.5)", a1499, a997);
	});
	p.setParam(rx::kMix, 0.0);

	// Phase D: BUS change to an empty bus and back.
	std::vector<float> dL, dR;
	p.setParam(rx::kBus, busNorm(7));
	record(dL, dR, 1.5);
	check(p.plain(rx::kStatus) == 0 && peak(tail(dL, 0.5)) == 0, "BUS -> bus 07 (empty): status %s, output silent",
	      p.outText(rx::kStatus).c_str());
	p.setParam(rx::kBus, busNorm(5));
	double back = runUntil(p, pace, 3.0, feed, [&](const std::vector<float>& l, const std::vector<float>&) {
		return peak(l) > 0.4;
	});
	check(back > 0, "BUS -> bus 05 again: audio back after %.0f ms", back * 1000);
	record(dL, dR, kSettle + 2);
	check(p.plain(rx::kStatus) == 2, "BUS -> bus 05 again: status %s %.0f s later", p.outText(rx::kStatus).c_str(),
	      kSettle);
	later.push_back([&, dl = tail(dL, 2.0)] {
		Thd acq = thdn(dL, o.rate, 997.0);
		std::printf("  (BUS change, re-acquisition: worst window %.1f dB at %.1f s)\n", acq.worst, acq.worstAt);
		Thd tb = thdn(dl, o.rate, 997.0);
		check(tb.worst < -80, "after the BUS change, %.0f-%.0f s on: THD+N worst %.1f dB, median %.1f dB",
		      kSettle, kSettle + 2, tb.worst, tb.median);
	});

	// Phase E: setActive(false) / setActive(true).
	std::vector<float> eL, eR;
	p.deactivate();
	p.activate();
	pace.restart();
	back = runUntil(p, pace, 3.0, feed, [&](const std::vector<float>& l, const std::vector<float>&) {
		return peak(l) > 0.4;
	});
	check(back > 0, "setActive(false/true): audio back after %.0f ms", back * 1000);
	record(eL, eR, kSettle + 2);
	later.push_back([&, el = tail(eL, 2.0)] {
		Thd acq = thdn(eL, o.rate, 997.0);
		std::printf("  (setActive cycle, re-acquisition: worst window %.1f dB at %.1f s)\n", acq.worst, acq.worstAt);
		Thd te = thdn(el, o.rate, 997.0);
		check(te.worst < -80, "after the setActive cycle, %.0f-%.0f s on: THD+N worst %.1f dB, median %.1f dB",
		      kSettle, kSettle + 2, te.worst, te.median);
	});

	// Phase F: state and strings.
	p.setParam(rx::kMargin, (4.5 - 0.5) / 19.5);
	p.setParam(rx::kAuto, 0.0);
	p.setParam(rx::kMix, 1.0);
	p.setParam(rx::kPair, pairNorm(3));
	runPaced(p, pace, 0.05, feed, [](int64_t, const std::vector<float>&, const std::vector<float>&) { return true; });
	stateRoundTrip(f, "rackbridge Receive", p, {rx::kBus, rx::kPair, rx::kMargin, rx::kAuto, rx::kMix}, o);

	struct S {
		ParamID id;
		double norm;
		const char* want;
	} strs[] = {
	    {rx::kBus, busNorm(3), "bus 03"},          {rx::kPair, pairNorm(2), "3/4"},
	    {rx::kMargin, (2.5 - 0.5) / 19.5, "2.5 ms"}, {rx::kAuto, 1.0, "on"},
	    {rx::kMix, 0.0, "replace"},                {rx::kMix, 1.0, "add"},
	    {rx::kStatus, 1.0, "locked"},              {rx::kStatus, 0.0, "no producer"},
	};
	for (auto& s : strs) {
		std::string got = p.text(s.id, s.norm);
		check(got == s.want, "string of param %u at %.3f: \"%s\" (want \"%s\")", s.id, s.norm, got.c_str(), s.want);
	}
	struct P {
		ParamID id;
		const char16_t* text;
		double want;
	} parses[] = {{rx::kBus, u"bus 03", busNorm(3)},
	              {rx::kPair, u"3/4", pairNorm(2)},
	              {rx::kMargin, u"2.5 ms", (2.5 - 0.5) / 19.5},
	              {rx::kMix, u"add", 1.0}};
	for (auto& s : parses) {
		ParamValue v = -1;
		p.ctl->getParamValueByString(s.id, (TChar*)s.text, v);
		check(std::fabs(v - s.want) < 1e-9, "parse param %u: %.4f (want %.4f)", s.id, v, s.want);
	}
	p.deactivate();
	probe.kill();
	std::printf("  -- analysis (after processing stopped) --\n");
	for (auto& fn : later) fn();
}

// --- send --------------------------------------------------------------------------

void testSend(const VST3::Hosting::PluginFactory& f, const Opts& o) {
	std::printf("\n== rackbridge Send (rbprobe recv 6) ==\n");
	Plug p;
	if (!p.create(f, "rackbridge Send") || !p.prepare(o.rate, o.block)) {
		check(false, "create + prepare rackbridge Send");
		return;
	}
	check(p.proc->getLatencySamples() == 0, "reports 0 latency samples to the host");
	p.activate();
	p.setParam(tx::kBus, busNorm(6));
	Pacer pace(o.block / o.rate);
	uint64_t n = 0;
	auto feed = [&](int64_t, float* l, float* r) {
		for (int i = 0; i < o.block; ++i, ++n) {
			double ph = 2 * rb::kPi * 997.0 * double(n) / o.rate;
			l[i] = float(0.5 * std::sin(ph));
			r[i] = float(0.5 * std::cos(ph));
		}
	};
	auto none = [](int64_t, const std::vector<float>&, const std::vector<float>&) { return true; };
	runPaced(p, pace, 0.3, feed, none);
	StreamInfo s6 = streamInfo("torack06");
	check(s6.producerLive && s6.rate == o.rate, "torack06 has a live producer at %.0f Hz", s6.rate);

	Child probe;
	char cmd[512];
	std::snprintf(cmd, sizeof cmd, "%s recv 6 --secs %.0f --block 256 --json", o.probe.c_str(), o.secs + 10);  // rbprobe settles 10 s
	check(probe.start(cmd, true), "started: %s", cmd);

	// THRU: output equals input exactly; "receiver listening" comes up.
	bool thruExact = true, sawListening = false;
	std::vector<float> lastIn(size_t(o.block));
	runPaced(
	    p, pace, o.secs + 11.5,
	    [&](int64_t k, float* l, float* r) {
		    feed(k, l, r);
		    std::copy_n(l, o.block, lastIn.begin());
	    },
	    [&](int64_t, const std::vector<float>& l, const std::vector<float>&) {
		    if (l != lastIn) thruExact = false;
		    if (p.plain(tx::kListening) >= 0.5) sawListening = true;
		    return true;
	    });
	DWORD code = 99;
	std::string js = probe.output(code);
	std::printf("  rbprobe: %s", js.c_str());
	check(code == 0, "rbprobe recv exit code %lu (0 = locked, no underruns after settling)", code);
	double worst = jsonNum(js, "thdnWorstDb"), median = jsonNum(js, "thdnMedianDb"),
	       level = jsonNum(js, "levelDbFs");
	check(median < -90 && worst < -80, "received THD+N median %.1f dB < -90, worst %.1f dB < -80", median, worst);
	check(std::fabs(level - 20 * std::log10(0.5 / std::sqrt(2.0))) < 0.1, "received level %.2f dBFS (sent -9.03)",
	      level);
	check(jsonNum(js, "lateUnderruns") == 0, "receiver underruns after settling: %.0f (total %.0f)",
	      jsonNum(js, "lateUnderruns"), jsonNum(js, "underruns"));
	std::printf("  receiver latency %.2f ms, drift %+.2f ppm, %d windows\n", jsonNum(js, "latencyMs"),
	            jsonNum(js, "ppm"), int(jsonNum(js, "windows")));
	check(thruExact, "THRU on: output identical to input in every block");
	check(sawListening, "output 'receiver listening' was yes while rbprobe received (now %s, rbprobe exited)", p.outText(tx::kListening).c_str());
	check(p.plain(tx::kStatus) == 1, "status: %s", p.outText(tx::kStatus).c_str());

	// THRU off.
	p.setParam(tx::kThru, 0.0);
	std::vector<float> lastL;
	runPaced(p, pace, 0.1, feed, [&](int64_t, const std::vector<float>& l, const std::vector<float>&) {
		lastL = l;
		return true;
	});
	check(peak(lastL) == 0, "THRU off: output silent");
	p.setParam(tx::kThru, 1.0);

	// BUS change: bus06 released, bus08 live.
	p.setParam(tx::kBus, busNorm(8));
	StreamInfo a, b;
	const double moved = runUntil(p, pace, 2.0, feed, [&](const std::vector<float>&, const std::vector<float>&) {
		a = streamInfo("torack06");
		b = streamInfo("torack08");
		return a.token == 0 && b.producerLive;
	});
	runPaced(p, pace, 0.5, feed, none);
	const uint64_t later = streamInfo("torack06").token;  // and nobody takes it back
	check(moved > 0 && later == 0 && p.plain(tx::kStatus) == 1,
	      "BUS -> bus 08 after %.0f ms: torack06 released (token %llx), torack08 live %d, status %s", moved * 1000,
	      (unsigned long long)a.token, int(b.producerLive), p.outText(tx::kStatus).c_str());

	// Name in use: another producer holds bus09.
	rb::Sender other;
	std::atomic<bool> stop{false};
	bool got = other.open("torack09", 2, o.rate) == rb::Sender::Status::Ok;
	check(got, "a second producer claims torack09");
	std::thread holder([&] {
		std::vector<float> z(128, 0.f);
		const float* in[2] = {z.data(), z.data()};
		while (!stop) {
			other.write(in, 2, 128);
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
		}
	});
	p.setParam(tx::kBus, busNorm(9));
	runPaced(p, pace, 0.5, feed, none);
	check(p.plain(tx::kStatus) == 2, "BUS -> bus 09 (taken): status %s", p.outText(tx::kStatus).c_str());
	stop = true;
	holder.join();
	other.close();
	double took = runUntil(p, pace, 3.0, feed, [&](const std::vector<float>&, const std::vector<float>&) {
		return p.plain(tx::kStatus) == 1;
	});
	check(took > 0 && streamInfo("torack09").producerLive, "torack09 freed: Send claims it after %.0f ms (retry), status %s",
	      took * 1000, p.outText(tx::kStatus).c_str());

	// setActive(false/true).
	p.deactivate();
	check(streamInfo("torack09").token == 0, "setActive(false) releases torack09");
	p.activate();
	pace.restart();
	runPaced(p, pace, 0.3, feed, none);
	check(streamInfo("torack09").producerLive && p.plain(tx::kStatus) == 1, "setActive(true): torack09 live again, status %s",
	      p.outText(tx::kStatus).c_str());

	p.setParam(tx::kThru, 0.0);
	runPaced(p, pace, 0.05, feed, none);
	stateRoundTrip(f, "rackbridge Send", p, {tx::kBus, tx::kThru}, o);
	check(p.text(tx::kBus, busNorm(9)) == "bus 09" && p.text(tx::kThru, 1.0) == "on" &&
	          p.text(tx::kStatus, 2 / 4.0) == "name in use" && p.text(tx::kListening, 1.0) == "yes",
	      "Send strings: \"%s\", \"%s\", \"%s\", \"%s\"", p.text(tx::kBus, busNorm(9)).c_str(),
	      p.text(tx::kThru, 1.0).c_str(), p.text(tx::kStatus, 2 / 4.0).c_str(), p.text(tx::kListening, 1.0).c_str());
}

// --- midi: rackbridge MIDI stamps each event with its stream frame -------------------

// A note-on / note-off on channel 3, CC1 and pitch bend through IMidiMapping, at known
// sample offsets in known blocks; the event ring must hold them with frame = the
// timeline stream's frame at block start + offset, in time order, with the right bytes
// and the song position (ppq at block start + offset, transport running).
void testMidi(const VST3::Hosting::PluginFactory& f, const Opts& o) {
	std::printf("\n== rackbridge MIDI: events stamped with stream frames ==\n");
	Plug p;
	if (!p.create(f, "rackbridge MIDI")) {
		check(false, "create rackbridge MIDI");
		return;
	}
	SpeakerArrangement st = SpeakerArr::kStereo;
	check(p.proc->setBusArrangements(nullptr, 0, &st, 1) == kResultOk, "no audio inputs, one stereo output");
	ProcessSetup setup{kRealtime, kSample32, o.block, o.rate};
	p.proc->setupProcessing(setup);
	p.comp->activateBus(kAudio, kOutput, 0, true);
	p.comp->activateBus(kEvent, kInput, 0, true);
	p.data.prepare(*p.comp, o.block, kSample32);
	EventList events;
	p.data.inputEvents = &events;
	p.data.processContext = &p.ctx;
	p.data.inputParameterChanges = &p.inCh;
	p.data.outputParameterChanges = &p.outCh;

	ParamID cc1 = 0, bend = 0;
	IMidiMapping* mm = nullptr;
	const bool mapped = p.ctl->queryInterface(IMidiMapping::iid, reinterpret_cast<void**>(&mm)) == kResultOk && mm &&
	                    mm->getMidiControllerAssignment(0, 2, 1, cc1) == kResultTrue &&
	                    mm->getMidiControllerAssignment(0, 2, kPitchBend, bend) == kResultTrue;
	if (mm) mm->release();
	check(mapped, "IMidiMapping: channel 3 CC1 -> param %u, pitch bend -> param %u", cc1, bend);
	p.activate();

	rb::Stream timeline;
	rb::MidiRing ring;
	rb::MidiRing::Cursor cur;
	bool ok = timeline.open("midi") && ring.open();
	ring.start(cur);
	struct Want {
		uint64_t frame;
		uint8_t status, d1, d2;
		double beat;
	};
	std::vector<Want> want;
	Pacer pace(o.block / o.rate);
	for (int k = 0; k < 200; ++k) {
		pace.next();
		events.clear();
		const uint64_t f0 = timeline.header()->writePos.load();
		// transport running at 120 BPM: song position = blocks so far
		p.ctx.state = ProcessContext::kPlaying | ProcessContext::kTempoValid | ProcessContext::kProjectTimeMusicValid;
		p.ctx.tempo = 120;
		p.ctx.projectTimeMusic = k * o.block * 2.0 / o.rate;
		auto beatAt = [&](int32 off) { return p.ctx.projectTimeMusic + off * 2.0 / o.rate; };
		auto note = [&](bool on, int32 off) {
			Event e{};
			e.busIndex = 0;
			e.sampleOffset = off;
			e.type = on ? Event::kNoteOnEvent : Event::kNoteOffEvent;
			if (on) e.noteOn = {2, 64, 0, 0.8f, 0, -1};
			else e.noteOff = {2, 64, 0.f, -1, 0};
			events.addEvent(e);
			want.push_back({f0 + uint64_t(off), uint8_t(on ? 0x92 : 0x82), 64, uint8_t(on ? 102 : 0), beatAt(off)});
		};
		auto param = [&](ParamID id, int32 off, double v, Want w) {
			int32 qi = 0, pi = 0;
			if (IParamValueQueue* q = p.inCh.addParameterData(id, qi)) q->addPoint(off, v, pi);
			w.frame = f0 + uint64_t(off);
			w.beat = beatAt(off);
			want.push_back(w);
		};
		if (k == 100) note(true, 37);
		if (k == 110) param(cc1, 50, 0.5, {0, 0xB2, 1, 64, 0});
		if (k == 115) param(bend, 0, 0.75, {0, 0xE2, 0, 0, 0});
		if (k == 130) note(false, 5);
		p.data.numSamples = o.block;
		p.proc->process(p.data);
		p.inCh.clearQueue();
		p.outCh.clearQueue();
	}
	// bend 0.75 * 16383 = 12287: LSB 127, MSB 95
	want[2].d1 = 12287 & 127;
	want[2].d2 = 12287 >> 7;
	int got = 0, bad = 0;
	rb::MidiEvent e;
	while (ok && ring.peek(cur, e)) {
		++cur.at;
		if (got < int(want.size())) {
			const Want& w = want[size_t(got)];
			if (e.frame != w.frame || e.status != w.status || e.d1 != w.d1 || e.d2 != w.d2 ||
			    !(e.flags & rb::MidiEvent::kBeatValid) || std::fabs(e.beat - w.beat) > 1e-9) {
				++bad;
				std::printf("    event %d: frame %llu status %02X %d %d, want frame %llu %02X %d %d\n", got,
				            (unsigned long long)e.frame, e.status, e.d1, e.d2, (unsigned long long)w.frame, w.status, w.d1,
				            w.d2);
			}
		}
		++got;
	}
	check(ok && got == int(want.size()) && bad == 0, "%d events in the ring (want %zu), %d wrong frame, bytes or song position", got,
	      want.size(), bad);
	check(timeline.header()->channels.load() == 1, "timeline stream: 1 channel");
	p.deactivate();
	check(streamInfo("midi").token == 0, "deactivate releases the midi stream");
}

// --- io: rackbridge I/O, 32 input pairs to Rack and 32 output pairs from Rack --------

// Inputs: a different ramp on five pairs spread over buses A and B; torack01/02 must
// carry each on the right channel, sample for sample. Outputs: an in-process producer
// on tolive03 with a channel-coded DC level and FROM RACK set to bus 03; outputs
// A 1/2 .. A 15/16 must show it once the receiver has locked, bus C's stay silent.
void testIO(const VST3::Hosting::PluginFactory& f, const Opts& o) {
	std::printf("\n== rackbridge I/O: inputs to torack01/02, outputs from tolive03 ==\n");
	Plug p;
	if (!p.create(f, "rackbridge I/O")) {
		check(false, "create rackbridge I/O");
		return;
	}
	const int32 nb = p.comp->getBusCount(kAudio, kInput), no = p.comp->getBusCount(kAudio, kOutput);
	check(nb == 32 && no == 32 && p.comp->getBusCount(kEvent, kInput) == 1, "32 input pairs, 32 output pairs, MIDI in");
	BusInfo bi{};
	p.comp->getBusInfo(kAudio, kInput, 9, bi);
	std::string name9 = ascii(bi.name);
	check(name9 == "to Rack B 3/4", "input 10 is named \"%s\"", name9.c_str());
	std::vector<SpeakerArrangement> st(32, SpeakerArr::kStereo);
	check(p.proc->setBusArrangements(st.data(), 32, st.data(), 32) == kResultOk, "all-stereo arrangement accepted");
	ProcessSetup setup{kRealtime, kSample32, o.block, o.rate};
	p.proc->setupProcessing(setup);
	for (int32 i = 0; i < 32; ++i) {
		p.comp->activateBus(kAudio, kInput, i, true);
		p.comp->activateBus(kAudio, kOutput, i, true);
	}
	p.data.prepare(*p.comp, o.block, kSample32);
	p.data.processContext = &p.ctx;
	p.data.inputParameterChanges = &p.inCh;
	p.data.outputParameterChanges = &p.outCh;
	p.activate();
	p.setParam(io_::kFromRackBus, 2 / 12.0);  // A = bus 03

	rb::Sender rack;  // plays Rack's SEND on tolive03
	std::this_thread::sleep_for(std::chrono::milliseconds(100));
	const struct { int in, ch; } used[5] = {{0, 0}, {1, 3}, {3, 6}, {8, 0}, {15, 15}};  // input pair, channel in its bus
	int64_t frame = 0;
	std::vector<float> lvl(16);
	for (int c = 0; c < 16; ++c) lvl[size_t(c)] = 0.01f * float(c + 1);
	Pacer pace(o.block / o.rate);
	double outErr = 0;
	bool outSeen = false, aSilent = true;
	for (int k = 0; k < int(4.0 * o.rate / o.block); ++k) {
		pace.next();
		if (k == 2) rack.open("tolive03", 16, o.rate);
		if (rack.status() == rb::Sender::Status::Ok) {
			for (int i = 0; i < o.block; ++i) rack.writeFrame(lvl.data());
		}
		for (int32 i = 0; i < 32; ++i)
			for (int c = 0; c < 2; ++c) std::fill_n(p.data.inputs[i].channelBuffers32[c], o.block, 0.f);
		for (const auto& u : used)
			for (int i = 0; i < o.block; ++i)
				p.data.inputs[u.in].channelBuffers32[u.ch % 2][i] = float((frame + i) % 1000) * 1e-3f + 0.001f * float(u.in);
		p.data.numSamples = o.block;
		p.proc->process(p.data);
		frame += o.block;
		if (k > int(3.0 * o.rate / o.block)) {  // locked by now
			for (int pr = 0; pr < 8; ++pr)
				for (int c = 0; c < 2; ++c) {
					const float v = p.data.outputs[pr].channelBuffers32[c][o.block / 2];
					outErr = std::max(outErr, double(std::fabs(v - lvl[size_t(2 * pr + c)])));
					outSeen = true;
					if (p.data.outputs[16 + pr].channelBuffers32[c][o.block / 2] != 0.f) aSilent = false;
				}
		}
		p.inCh.clearQueue();
		p.outCh.clearQueue();
	}
	check(outSeen && outErr < 1e-4 && aSilent,
	      "FROM RACK = bus 03: outputs A 1/2..15/16 carry tolive03 channels 1-16 (max error %.2g), C (bus 05) silent",
	      outErr);

	// The last block of each input bus, read back from the stream.
	int bad = 0;
	for (int b = 0; b < 2; ++b) {
		rb::Stream s;
		if (!s.open(b == 0 ? "torack01" : "torack02")) {
			++bad;
			continue;
		}
		const uint64_t w = s.header()->writePos.load();
		const int64_t f0 = frame - o.block;
		for (int i = 0; i < o.block; ++i) {
			const float* fr = s.data() + size_t((w - uint64_t(o.block) + uint64_t(i)) & rb::kMask) * rb::kMaxChannels;
			for (const auto& u : used) {
				if (u.in / 8 != b) continue;
				const int ch = 2 * (u.in % 8) + u.ch % 2;
				const float want = float((f0 + i) % 1000) * 1e-3f + 0.001f * float(u.in);
				if (fr[ch] != want) ++bad;
			}
		}
		if (s.header()->channels.load() != 16) ++bad;
	}
	check(bad == 0, "input pairs land on their bus and channel, sample for sample (%d wrong)", bad);
	rack.close();
	p.deactivate();
	check(streamInfo("torack01").token == 0 && streamInfo("torack02").token == 0, "deactivate releases torack01-04");
}

// --- shared: three Sends on one bus, sample-aligned -----------------------------------

// Every Send gets the same signal (a function of the host frame), so the stream must
// carry identical samples on each member's pair. Calls come in random order per cycle,
// as a host's worker threads would make them.
void testShared(const VST3::Hosting::PluginFactory& f, const Opts& o) {
	std::printf("\n== shared bus: Sends on pairs 1/2, 3/4, 7/8 of bus 11 ==\n");
	const int pairs[3] = {1, 2, 4};
	Plug p[3];
	for (int k = 0; k < 3; ++k) {
		if (!p[k].create(f, "rackbridge Send") || !p[k].prepare(o.rate, o.block)) {
			check(false, "create + prepare Send %d", k);
			return;
		}
		p[k].activate();
		p[k].setParam(tx::kBus, busNorm(11));
		p[k].setParam(tx::kPair, (pairs[k] - 1) / 7.0);
	}
	std::vector<float> z(size_t(o.block), 0.f), oL(size_t(o.block)), oR(size_t(o.block));
	auto sig = [](int64_t g) { return 0.001f * float((g * 7919) % 997 + 1); };
	std::mt19937 rng(7);
	int64_t cycle = 0;
	// One host cycle: each member in random order (skip[k]: member k is not processed).
	// time: 0 none, 1 continuous time shared by all, 2 continuous time shifted per member.
	auto run = [&](int cycles, int time, double skipProb) {
		std::vector<float> l(size_t(o.block)), r(size_t(o.block));
		for (int c = 0; c < cycles; ++c, ++cycle) {
			for (int i = 0; i < o.block; ++i) {
				l[size_t(i)] = sig(cycle * o.block + i);
				r[size_t(i)] = -l[size_t(i)];
			}
			int order[3] = {0, 1, 2};
			std::shuffle(order, order + 3, rng);
			for (int k : order) {
				if (k == 1 && std::uniform_real_distribution<double>(0, 1)(rng) < skipProb) continue;
				ProcessContext& ctx = p[k].ctx;
				ctx.state = time ? ProcessContext::kContTimeValid : 0;
				ctx.continousTimeSamples = cycle * o.block + (time == 2 ? 64 * k : 0);
				p[k].process(l.data(), r.data(), oL.data(), oR.data());
			}
		}
	};
	// Compares the pairs over the last `frames` frames of the stream; with `bGaps`,
	// member 1's silent blocks (skipped cycles) are not counted as errors.
	auto compare = [&](int64_t frames, bool bGaps, int& bad, int64_t& seen) {
		bad = 0;
		seen = 0;
		rb::Stream s;
		if (!s.open("torack11")) return;
		const uint64_t w = s.header()->writePos.load();
		const uint32_t ch = s.header()->channels.load();
		for (uint64_t i = w - uint64_t(frames); i < w; ++i) {
			const float* fr = s.data() + size_t(i & rb::kMask) * rb::kMaxChannels;
			const float a = fr[0];
			if (a == 0) continue;
			++seen;
			if (fr[1] != -a || fr[6] != a || fr[7] != -a) ++bad;
			if (fr[2] == 0 && bGaps) continue;
			if (fr[2] != a || fr[3] != -a) ++bad;
		}
		if (ch != 8) bad += 1000000;
	};
	run(20, 0, 0);  // parameters reach the plug-ins, the workers join the bus
	std::this_thread::sleep_for(std::chrono::milliseconds(200));
	run(20, 0, 0);
	check(p[0].plain(tx::kStatus) == 1 && p[1].plain(tx::kStatus) == 1 && p[2].plain(tx::kStatus) == 1,
	      "all three joined bus 11: %s / %s / %s", p[0].outText(tx::kStatus).c_str(), p[1].outText(tx::kStatus).c_str(),
	      p[2].outText(tx::kStatus).c_str());

	int bad;
	int64_t seen;
	run(1000, 0, 0);
	compare(1000 * o.block, false, bad, seen);
	check(seen > 900 * o.block && bad == 0, "no host time, random order: %lld frames, %d misaligned", (long long)seen, bad);

	run(1000, 1, 0);  // a shared host time: trusted after 500 cycles
	std::this_thread::sleep_for(std::chrono::milliseconds(100));
	run(10, 1, 0);
	check(p[0].outText(tx::kSync) == "continuous time", "host time that agrees is trusted: sync %s",
	      p[0].outText(tx::kSync).c_str());
	run(1000, 1, 0.2);  // member 1 skips a fifth of the cycles
	compare(1000 * o.block, true, bad, seen);
	check(seen > 900 * o.block && bad == 0, "trusted time, one member skips 20 %% of cycles: %lld frames, %d misaligned",
	      (long long)seen, bad);

	run(1000, 2, 0);  // a time shifted per member (latency compensation): dropped
	std::this_thread::sleep_for(std::chrono::milliseconds(100));
	run(10, 2, 0);
	compare(1000 * o.block, false, bad, seen);
	check(p[0].outText(tx::kSync) == "by order" && bad == 0, "time that differs per member is dropped: sync %s, %d misaligned",
	      p[0].outText(tx::kSync).c_str(), bad);

	p[1].setParam(tx::kPair, (pairs[0] - 1) / 7.0);  // ask for a pair that is taken
	run(5, 0, 0);
	std::this_thread::sleep_for(std::chrono::milliseconds(100));
	run(5, 0, 0);
	check(p[1].plain(tx::kStatus) == 4, "second Send asking for pair 1/2: status %s", p[1].outText(tx::kStatus).c_str());
	for (Plug& q : p) q.deactivate();
	check(streamInfo("torack11").token == 0, "last member leaving releases torack11");
}

// --- loop: Receive bus07 -> Send bus08 ----------------------------------------------

void testLoop(const VST3::Hosting::PluginFactory& f, const Opts& o) {
	std::printf("\n== loop: rbprobe loop 7 8 through Receive bus07 -> Send bus08 ==\n");
	Plug r, s;
	if (!r.create(f, "rackbridge Receive") || !r.prepare(o.rate, o.block) || !s.create(f, "rackbridge Send") ||
	    !s.prepare(o.rate, o.block)) {
		check(false, "create + prepare both plug-ins");
		return;
	}
	r.activate();
	s.activate();
	r.setParam(rx::kBus, busNorm(7));
	s.setParam(tx::kBus, busNorm(8));
	const double secs = 20;
	Child probe;
	char cmd[512];
	std::snprintf(cmd, sizeof cmd, "%s loop 7 8 --secs %.0f --block 256 --json", o.probe.c_str(), secs);
	check(probe.start(cmd, true), "started: %s", cmd);
	Pacer pace(o.block / o.rate);
	std::vector<float> l(size_t(o.block)), rr(size_t(o.block)), l2(size_t(o.block)), r2(size_t(o.block));
	const int64_t blocks = int64_t((secs + 1.0) * o.rate / o.block);
	for (int64_t k = 0; k < blocks; ++k) {
		pace.next();
		r.process(nullptr, nullptr, l.data(), rr.data());
		s.process(l.data(), rr.data(), l2.data(), r2.data());
	}
	DWORD code = 99;
	std::string js = probe.output(code);
	std::printf("  rbprobe: %s", js.c_str());
	check(code == 0, "rbprobe loop exit code %lu", code);
	check(jsonNum(js, "thdnWorstDb") < -80, "round trip THD+N worst %.1f dB, median %.1f dB",
	      jsonNum(js, "thdnWorstDb"), jsonNum(js, "thdnMedianDb"));
	std::printf("  round trip (click) %.2f ms; Receive latency %s, Send listening %s\n", jsonNum(js, "roundTripMs"),
	            r.outText(rx::kLatency).c_str(), s.outText(tx::kListening).c_str());
}

// --- sync: Receive measures how late the producer's beat is heard ----------------------
//
// No Link anywhere: rbprobe stamps its frames with a fake timeline (frame n plays
// beat n / rate * BPM / 60, frame 0 at --epoch), and this host feeds Receive a
// ProcessContext from the same timeline: ppq at a block = beat(block's scheduled time
// + D) minus whole bars, where D is a configurable host output delay. The truth comes
// from the audio: rbprobe's click m (frame m * rate / 2) is scheduled at epoch + m *
// 0.5 s and is heard at the click's output sample time + D.


struct SyncPhase {
	const char* what;
	double secs, delayMs;
	bool playing;
	double ppqShift;  // whole bars between the timeline's beat and the "song position"
};

void testSync(const VST3::Hosting::PluginFactory& f, const Opts& o) {
	std::printf("\n== sync: Receive bus10, rbprobe send 10 --stamp-bpm 145 (no Link) ==\n");
	const double bpm = 145;
	const int64_t epoch = rb::nowNs() + 500'000'000;
	Child probe;
	char cmd[512];
	std::snprintf(cmd, sizeof cmd, "%s send 10 --secs 600 --block 256 --stamp-bpm %.1f --epoch %lld", o.probe.c_str(),
	              bpm, (long long)epoch);
	check(probe.start(cmd, false), "started: %s", cmd);
	Plug p;
	if (!p.create(f, "rackbridge Receive") || !p.prepare(o.rate, o.block)) {
		check(false, "create + prepare rackbridge Receive");
		return;
	}
	check(p.proc->getLatencySamples() == 0, "reports 0 latency samples to the host");
	p.activate();
	p.setParam(rx::kBus, busNorm(10));
	rb::Stream hdr;  // to read what Receive publishes, as SEND in Rack does
	check(hdr.open("tolive10"), "tolive10 header mapped for reading");
	auto beatAt = [&](int64_t ns) { return double(ns - epoch) * 1e-9 * bpm / 60.0; };

	Pacer pace(o.block / o.rate);
	const double base = 4 * std::floor(beatAt(rb::nowNs()) / 4);
	auto none = [](int64_t, const std::vector<float>&, const std::vector<float>&) { return true; };
	// Settle the receiver (drift loop) with the transport stopped.
	runPaced(p, pace, kSettle, [&](int64_t, float* l, float* r) {
		std::fill_n(l, o.block, 0.f), std::fill_n(r, o.block, 0.f);
		p.ctx.state = ProcessContext::kTempoValid | ProcessContext::kProjectTimeMusicValid;
		p.ctx.tempo = bpm;
	}, none);
	check(p.plain(rx::kLateness) <= -250 && p.outText(rx::kLateness) == "n/a",
	      "transport stopped: no measurement (Lateness \"%s\")", p.outText(rx::kLateness).c_str());

	const SyncPhase phases[] = {
	    {"D 12 ms", 8, 12, true, 0},
	    {"D 30 ms", 6, 30, true, 0},
	    {"stopped", 3, 30, false, 0},
	    {"restart, D 5 ms, song position moved 2 bars", 6, 5, true, -8},
	};
	for (const SyncPhase& ph : phases) {
		const double D = ph.delayMs * 1e-3;
		std::vector<float> recR;
		int64_t t0 = 0;
		recR.reserve(size_t((ph.secs + 1) * o.rate));
		runPaced(
		    p, pace, ph.secs,
		    [&](int64_t k, float* l, float* r) {
			    std::fill_n(l, o.block, 0.f), std::fill_n(r, o.block, 0.f);
			    const int64_t tk = pace.lastDue();
			    if (k == 0) t0 = tk;
			    p.ctx.state = ProcessContext::kTempoValid | ProcessContext::kProjectTimeMusicValid |
			                  (ph.playing ? ProcessContext::kPlaying : 0);
			    p.ctx.tempo = bpm;
			    p.ctx.projectTimeMusic = beatAt(tk + int64_t(D * 1e9)) - base + ph.ppqShift;
		    },
		    [&](int64_t, const std::vector<float>&, const std::vector<float>& r) {
			    recR.insert(recR.end(), r.begin(), r.end());
			    return true;
		    });
		double pub = 0;
		int64_t age = -1;
		const bool have = rb::readLateness(hdr.header(), rb::nowNs(), pub, age);
		if (!ph.playing) {
			check(have && age > rb::kLatenessMaxAgeNs, "%s %.0f s: header lateness %.2f s old (> 2 s: LINK ignores it)",
			      ph.what, ph.secs, age * 1e-9);
			check(p.outText(rx::kLateness) == "n/a", "%s: Lateness parameter \"%s\"", ph.what,
			      p.outText(rx::kLateness).c_str());
			continue;
		}
		// Truth from the clicks of the last half of the phase.
		std::vector<double> truth;
		for (size_t i = size_t(ph.secs / 2 * o.rate); i + 1 < recR.size(); ++i) {
			if (!(recR[i] > 0.45f && recR[i] >= recR[i - 1] && recR[i] > recR[i + 1])) continue;
			const double a = recR[i - 1], b = recR[i], c = recR[i + 1];
			const double frac = 0.5 * (a - c) / (a - 2 * b + c);  // parabolic peak
			const int64_t heard = t0 + int64_t((double(i) + frac) / o.rate * 1e9) + int64_t(D * 1e9);
			const int64_t m = (heard - epoch) / 500'000'000;  // the last click scheduled before
			truth.push_back(double(heard - (epoch + m * 500'000'000)) * 1e-6);
		}
		std::sort(truth.begin(), truth.end());
		const double t = truth.empty() ? NAN : truth[truth.size() / 2];
		const double spread = truth.empty() ? NAN : truth.back() - truth.front();
		std::printf("  %s: truth %.3f ms (median of %zu clicks, spread %.3f ms), published %.3f ms (%.0f ms old), "
		            "parameter %s, Receive latency %s\n",
		            ph.what, t, truth.size(), spread, pub, age * 1e-6, p.outText(rx::kLateness).c_str(),
		            p.outText(rx::kLatency).c_str());
		check(have && age < 200'000'000, "%s: lateness published (%.0f ms old)", ph.what, age * 1e-6);
		check(truth.size() >= 4 && std::fabs(pub - t) < 0.3, "%s: published %.3f ms vs truth %.3f ms (|err| %.3f < 0.3)",
		      ph.what, pub, t, std::fabs(pub - t));
		check(std::fabs(p.plain(rx::kLateness) - pub) < 0.05, "%s: Lateness parameter %.3f ms matches the header",
		      ph.what, p.plain(rx::kLateness));
	}
	check(p.proc->getLatencySamples() == 0, "still reports 0 latency samples");
	p.deactivate();
	probe.kill();
}

}  // namespace

int main(int argc, char** argv) {
	Opts o;
	std::vector<std::string> pos;
	for (int i = 1; i < argc; ++i) {
		std::string a = argv[i];
		auto next = [&]() { return i + 1 < argc ? std::string(argv[++i]) : std::string(); };
		if (a == "--secs") o.secs = std::atof(next().c_str());
		else if (a == "--block") o.block = std::atoi(next().c_str());
		else if (a == "--rate") o.rate = std::atof(next().c_str());
		else if (a == "--only") o.only = next();
		else pos.push_back(a);
	}
	if (pos.size() < 2) {
		std::fprintf(stderr, "usage: rbvst3host <rackbridge.vst3> <rbprobe.exe> [--secs 30] [--block 128] "
		                     "[--rate 48000] [--only receive|send|loop|sync]\n");
		return 1;
	}
	o.plugin = pos[0];
	o.probe = pos[1];
	if (o.secs < 30) std::printf("note: --secs %.0f measures less than 30 s\n", o.secs);

	timeBeginPeriod(1);
	SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);

	HostApplication host;
	PluginContextFactory::instance().setPluginContext(&host);
	std::string err;
	auto module = VST3::Hosting::Module::create(o.plugin, err);
	if (!module) {
		std::fprintf(stderr, "cannot load %s: %s\n", o.plugin.c_str(), err.c_str());
		return 1;
	}
	auto factory = module->getFactory();
	for (auto& ci : factory.classInfos())
		std::printf("class: %s [%s] %s %s\n", ci.name().c_str(), ci.category().c_str(),
		            ci.subCategoriesString().c_str(), ci.ID().toString().c_str());

	if (o.only.empty() || o.only == "receive") testReceive(factory, o);
	if (o.only.empty() || o.only == "send") testSend(factory, o);
	if (o.only.empty() || o.only == "loop") testLoop(factory, o);
	if (o.only.empty() || o.only == "shared") testShared(factory, o);
	if (o.only.empty() || o.only == "io") testIO(factory, o);
	if (o.only.empty() || o.only == "midi") testMidi(factory, o);
	if (o.only.empty() || o.only == "sync") testSync(factory, o);

	std::printf("\n%d/%d checks passed\n", g_checks - g_failed, g_checks);
	return g_failed ? 1 : 0;
}
