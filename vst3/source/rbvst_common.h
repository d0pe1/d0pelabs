// rackbridge VST3: helpers shared by Receive and Send.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "base/source/fstreamer.h"
#include "pluginterfaces/base/ustring.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "public.sdk/source/vst/vstparameters.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace rbvst {

using namespace Steinberg;
using namespace Steinberg::Vst;

#define RBVST_VERSION "0.1.0"

constexpr int kNumBuses = 16;

inline std::string busStream(int bus) {
	char b[8];
	std::snprintf(b, sizeof b, "bus%02d", std::clamp(bus, 1, kNumBuses));
	return b;
}

// Plain <-> normalized for a parameter with `steps` steps starting at `min`.
inline int stepFromNorm(double v, int steps, int min = 0) {
	return min + std::clamp(int(std::floor(std::clamp(v, 0.0, 1.0) * steps + 0.5)), 0, steps);
}
inline double normFromStep(int plain, int steps, int min = 0) {
	return steps > 0 ? std::clamp(double(plain - min) / steps, 0.0, 1.0) : 0.0;
}

// First number in a string ("bus 03" -> 3, "3/4" -> 3, "2.5 ms" -> 2.5).
inline bool firstNumber(const char* s, double& v) {
	for (; *s; ++s) {
		if ((*s >= '0' && *s <= '9') || ((*s == '-' || *s == '+' || *s == '.') && s[1] >= '0' && s[1] <= '9')) {
			char* end = nullptr;
			v = std::strtod(s, &end);
			return end != s;
		}
	}
	return false;
}

// A range parameter whose display string comes from two plain-value functions.
// Discrete parameters (stepCount > 0) round to the nearest step.
class FormatParameter : public RangeParameter {
public:
	using ToText = void (*)(double plain, char* buf, size_t n);
	using FromText = bool (*)(const char* text, double& plain);

	FormatParameter(const TChar* title, ParamID id, const TChar* units, double min, double max, double def,
	                int32 steps, int32 flags, ToText to, FromText from = nullptr)
	: RangeParameter(title, id, units, min, max, def, steps, flags), to_(to), from_(from) {
		setPrecision(2);
	}

	void toString(ParamValue norm, String128 string) const SMTG_OVERRIDE {
		char buf[64];
		to_(toPlain(norm), buf, sizeof buf);
		UString(string, 128).fromAscii(buf);
	}
	bool fromString(const TChar* string, ParamValue& norm) const SMTG_OVERRIDE {
		char buf[64];
		UString(const_cast<TChar*>(string), 128).toAscii(buf, sizeof buf);
		double plain;
		if (from_) {
			if (!from_(buf, plain)) return false;
		} else if (!firstNumber(buf, plain)) {
			return false;
		}
		norm = toNormalized(std::clamp(plain, getMin(), getMax()));
		return true;
	}
	ParamValue toPlain(ParamValue norm) const SMTG_OVERRIDE {
		norm = std::clamp(norm, 0.0, 1.0);
		if (info.stepCount > 0) return getMin() + std::floor(norm * info.stepCount + 0.5);
		return getMin() + norm * (getMax() - getMin());
	}
	ParamValue toNormalized(ParamValue plain) const SMTG_OVERRIDE {
		double span = getMax() - getMin();
		if (span <= 0) return 0;
		return std::clamp((plain - getMin()) / span, 0.0, 1.0);
	}

private:
	ToText to_;
	FromText from_;
};

// Text conversions shared by the two plug-ins.
inline void textBus(double v, char* b, size_t n) { std::snprintf(b, n, "bus %02d", int(v)); }
inline void textOnOff(double v, char* b, size_t n) { std::snprintf(b, n, "%s", v >= 0.5 ? "on" : "off"); }
inline bool parseOnOff(const char* s, double& v) {
	std::string t(s);
	for (auto& ch : t) ch = char(std::tolower(static_cast<unsigned char>(ch)));
	if (t.find("on") != std::string::npos) return v = 1, true;
	if (t.find("off") != std::string::npos) return v = 0, true;
	return firstNumber(s, v);
}

// Last value of each changed parameter in this block (the plug-ins are not
// sample-accurate: every parameter is a setting, not a signal).
template <class Fn>
void forEachParamChange(IParameterChanges* changes, Fn&& fn) {
	if (!changes) return;
	const int32 n = changes->getParameterCount();
	for (int32 i = 0; i < n; ++i) {
		IParamValueQueue* q = changes->getParameterData(i);
		if (!q || q->getPointCount() <= 0) continue;
		int32 offset;
		ParamValue v;
		if (q->getPoint(q->getPointCount() - 1, offset, v) == kResultTrue) fn(q->getParameterId(), v);
	}
}

inline void sendOutputParam(IParameterChanges* out, ParamID id, double norm) {
	if (!out) return;
	int32 index = 0;
	if (IParamValueQueue* q = out->addParameterData(id, index)) q->addPoint(0, norm, index);
}

// Shares a stream object between the audio thread and a worker thread without
// the audio thread ever waiting. rb::Sender / rb::Receiver open() and close() are
// not real-time safe (they map shared memory), so only the worker calls them, and
// it holds the guard while it does. The audio thread only try-locks: if the
// worker is busy reopening, the audio thread skips the stream for that block.
class StreamGuard {
public:
	bool tryEnter() { return !busy_.exchange(true, std::memory_order_acquire); }
	void leave() { busy_.store(false, std::memory_order_release); }
	void lock() {
		while (busy_.exchange(true, std::memory_order_acquire))
			std::this_thread::sleep_for(std::chrono::microseconds(100));
	}
	void unlock() { leave(); }

private:
	std::atomic<bool> busy_{false};
};

// Calls `tick` every `periodMs` on its own thread until stopped.
class Worker {
public:
	~Worker() { stop(); }
	void start(std::function<void()> tick, int periodMs) {
		stop();
		run_ = true;
		thread_ = std::thread([this, tick, periodMs] {
			std::unique_lock<std::mutex> lk(m_);
			while (run_) {
				lk.unlock();
				tick();
				lk.lock();
				cv_.wait_for(lk, std::chrono::milliseconds(periodMs), [this] { return !run_; });
			}
		});
	}
	void stop() {
		{
			std::lock_guard<std::mutex> lk(m_);
			run_ = false;
		}
		cv_.notify_all();
		if (thread_.joinable()) thread_.join();
	}

private:
	std::thread thread_;
	std::mutex m_;
	std::condition_variable cv_;
	bool run_ = false;
};

// State chunk: magic, version, then the normalized input parameters in order.
template <size_t N>
tresult writeParamState(IBStream* state, int32 magic, const std::atomic<double> (&values)[N]) {
	if (!state) return kInvalidArgument;
	IBStreamer s(state, kLittleEndian);
	if (!s.writeInt32(magic) || !s.writeInt32(1) || !s.writeInt32(int32(N))) return kResultFalse;
	for (size_t i = 0; i < N; ++i)
		if (!s.writeDouble(values[i].load())) return kResultFalse;
	return kResultOk;
}

template <size_t N>
tresult readParamState(IBStream* state, int32 magic, double (&out)[N]) {
	if (!state) return kInvalidArgument;
	IBStreamer s(state, kLittleEndian);
	int32 m = 0, version = 0, count = 0;
	if (!s.readInt32(m) || m != magic || !s.readInt32(version) || version < 1 || !s.readInt32(count) || count < 0)
		return kResultFalse;
	for (int32 i = 0; i < count; ++i) {
		double v;
		if (!s.readDouble(v)) return kResultFalse;
		if (size_t(i) < N) out[i] = std::clamp(v, 0.0, 1.0);  // newer versions may append parameters
	}
	return kResultOk;
}

}  // namespace rbvst
