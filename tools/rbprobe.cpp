// rbprobe: the "other process" for rackbridge tests, paced in real time.
// SPDX-License-Identifier: GPL-3.0-or-later
//
//   rbprobe send <bus> [opts]            send a sine (ch 1) and a click every 0.5 s (ch 2)
//   rbprobe recv <bus> [opts]            receive, print stats every second, measure at the end
//   rbprobe loop <busOut> <busIn> [opts] both at once: round trip through Rack or a plug-in
//   rbprobe stat <bus>                   print the stream header (who is there)
//
// opts: --secs N (30)  --block B (128)  --rate R (48000)  --freq F (997)
//       --channels C (2)  --margin MS (1.5)  --fixed (no auto margin)  --json
//       send only: --stamp-bpm BPM (publish beat stamps of a fake, Link-free timeline:
//       frame n plays beat n / rate * BPM / 60)  --epoch NS (rb::nowNs time of frame 0)
// stat also prints the sync fields: feature bits, the beat stamp, the measured lateness.
// <bus> is 1..16 or a raw stream name. Numbers name the bus the way Rack uses it:
// send and loop <busOut> write tolive<NN>; recv and loop <busIn> read torack<NN>; stat reads tolive<NN>.
//
// Build (MSYS2 MINGW64):
//   g++ -std=c++17 -O2 -Icore/include tools/rbprobe.cpp -o build/rbprobe.exe -static -ladvapi32 -lwinmm

#include <rb/receiver.hpp>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <mmsystem.h>
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
#endif

namespace {

struct Opts {
	double secs = 30, rate = 48000, freq = 997, margin = 1.5;
	int block = 128, channels = 2;
	bool fixed = false, json = false;
	double stampBpm = 0;  // send: stamp beats of a fake timeline (no Link): beat = (t - epoch) * bpm / 60
	int64_t epoch = 0;  // send: start of the schedule and of that timeline (rb::nowNs clock); 0 = now
};

// rbprobe plays Rack's part: a number names the bus in the direction Rack would use it
// (send: to Live, recv: to Rack); anything else is a raw stream name ("torack03").
std::string busName(const std::string& s, rb::Dir d) {
	char* end = nullptr;
	long n = std::strtol(s.c_str(), &end, 10);
	if (end && *end == 0 && n >= 1 && n <= 16) return rb::busStreamName(d, int(n));
	return s;
}

// Calls `fn(k)` at k * period after start, on an absolute schedule (no drift build-up).
class Pacer {
public:
	explicit Pacer(double periodSec) : period_(periodSec) {
#ifdef _WIN32
		timer_ = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
		if (!timer_) timer_ = CreateWaitableTimerW(nullptr, FALSE, nullptr);
#endif
		start_ = rb::nowNs();
	}
	~Pacer() {
#ifdef _WIN32
		if (timer_) CloseHandle(timer_);
#endif
	}
	// Waits until tick k is due.
	void waitFor(int64_t k) {
		int64_t due = start_ + int64_t(double(k) * period_ * 1e9);
		for (;;) {
			int64_t left = due - rb::nowNs();
			if (left <= 0) return;
#ifdef _WIN32
			if (left > 200'000 && timer_) {
				LARGE_INTEGER li;
				li.QuadPart = -(left - 100'000) / 100;  // 100 ns units, relative
				SetWaitableTimer(timer_, &li, 0, nullptr, nullptr, FALSE);
				WaitForSingleObject(timer_, INFINITE);
				continue;
			}
#endif
			if (left > 200'000) std::this_thread::sleep_for(std::chrono::nanoseconds(left - 100'000));
			else std::this_thread::yield();
		}
	}
	int64_t start() const { return start_; }
	void setStart(int64_t ns) { start_ = ns; }

private:
	double period_;
	int64_t start_;
#ifdef _WIN32
	HANDLE timer_ = nullptr;
#endif
};

// --- measurement --------------------------------------------------------------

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

double fitBestDb(const float* y, size_t n, double cps, double spanPpm, double* ppm, double* amp) {
	double lo = cps * (1 - spanPpm * 1e-6), hi = cps * (1 + spanPpm * 1e-6);
	const double g = 0.6180339887498949;
	double a = hi - g * (hi - lo), b = lo + g * (hi - lo);
	double fa = fitResidualDb(y, n, a), fb = fitResidualDb(y, n, b);
	for (int i = 0; i < 50; ++i) {
		if (fa < fb) hi = b, b = a, fb = fa, a = hi - g * (hi - lo), fa = fitResidualDb(y, n, a);
		else lo = a, a = b, fa = fb, b = lo + g * (hi - lo), fb = fitResidualDb(y, n, b);
	}
	double best = (a + b) / 2;
	*ppm = (best / cps - 1) * 1e6;
	return fitResidualDb(y, n, best, amp);
}

struct Measure {
	double worstDb = 0, medianDb = 0, pitchPpm = 0, wobblePpm = 0, levelDb = -300;
	int windows = 0;
};

// THD+N in 100 ms windows; the sine must be present in every window.
Measure measure(const std::vector<float>& y, double rate, double freq) {
	Measure m;
	size_t win = size_t(rate / 10);
	std::vector<double> dbs;
	double sum = 0, sum2 = 0, ampSum = 0;
	for (size_t at = 0; at + win <= y.size(); at += win) {
		double ppm, amp = 0;
		double db = fitBestDb(y.data() + at, win, freq / rate, 300.0, &ppm, &amp);
		dbs.push_back(db);
		sum += ppm, sum2 += ppm * ppm, ampSum += amp;
	}
	m.windows = int(dbs.size());
	if (!m.windows) return m;
	std::vector<double> sorted = dbs;
	std::sort(sorted.begin(), sorted.end());
	m.worstDb = sorted.back();
	m.medianDb = sorted[sorted.size() / 2];
	m.pitchPpm = sum / m.windows;
	m.wobblePpm = std::sqrt(std::max(0.0, sum2 / m.windows - m.pitchPpm * m.pitchPpm));
	m.levelDb = 20 * std::log10(ampSum / m.windows / std::sqrt(2.0) + 1e-30);
	return m;
}

// --- modes ----------------------------------------------------------------------

std::atomic<bool> g_stop{false};

int runSend(const std::string& bus, const Opts& o, std::atomic<uint64_t>* clickAt = nullptr) {
	rb::Sender tx;
	auto st = tx.open(bus, uint32_t(o.channels), o.rate);
	if (st != rb::Sender::Status::Ok) {
		std::fprintf(stderr, "send %s: %s\n", bus.c_str(),
		             st == rb::Sender::Status::NameInUse ? "name in use (another producer is live)" : "cannot open");
		return 2;
	}
	Pacer pace(o.block / o.rate);
	if (o.epoch) pace.setStart(o.epoch);  // frame n is due at epoch + n / rate
	std::vector<std::vector<float>> buf(size_t(o.channels), std::vector<float>(size_t(o.block)));
	std::vector<const float*> in(size_t(o.channels));
	uint64_t n = 0;
	const uint64_t clickEvery = uint64_t(o.rate / 2);
	int64_t blocks = int64_t(o.secs * o.rate / o.block);
	for (int64_t k = 0; k < blocks && !g_stop; ++k) {
		pace.waitFor(k);
		if (o.stampBpm > 0) {
			// The producer side of the sync measurement, Link-free: frame n "plays" at
			// its scheduled time epoch + n / rate, on a timeline with beat 0 at epoch.
			rb::BeatStamp st;
			st.frame = tx.nextFrame();
			st.beat = double(n) / o.rate * o.stampBpm / 60.0;
			st.tempo = o.stampBpm;
			st.quantum = 4;
			st.valid = true;
			tx.publishStamp(st);
		}
		for (int i = 0; i < o.block; ++i, ++n) {
			buf[0][size_t(i)] = float(0.5 * std::sin(2 * rb::kPi * o.freq * double(n) / o.rate));
			if (o.channels > 1) buf[1][size_t(i)] = (n % clickEvery == 0) ? 0.9f : 0.f;
			for (int c = 2; c < o.channels; ++c) buf[size_t(c)][size_t(i)] = 0.f;
			if (clickAt && n % clickEvery == 0) clickAt->store(n);
		}
		for (int c = 0; c < o.channels; ++c) in[size_t(c)] = buf[size_t(c)].data();
		tx.write(in.data(), uint32_t(o.channels), uint32_t(o.block));
		if (tx.status() != rb::Sender::Status::Ok) {
			std::fprintf(stderr, "send %s: lost the stream to another producer\n", bus.c_str());
			return 2;
		}
	}
	return 0;
}

struct RecvResult {
	rb::ReceiverStats stats;
	Measure m;
	double clickLatencyMs = -1;  // loop mode: send→receive of the click, median
	uint32_t lateUnderruns = 0;
};

RecvResult runRecv(const std::string& bus, const Opts& o, bool quiet, const int64_t* sendStartNs = nullptr) {
	RecvResult r;
	rb::Receiver rx;
	if (!rx.open(bus)) {
		std::fprintf(stderr, "recv %s: cannot open\n", bus.c_str());
		return r;
	}
	rx.setMarginMs(o.margin);
	rx.setAutoMargin(!o.fixed);
	Pacer pace(o.block / o.rate);
	std::vector<float> l(size_t(o.block)), rgt(size_t(o.block)), rec;
	std::vector<double> clickLat;
	float* out[2] = {l.data(), rgt.data()};
	int64_t blocks = int64_t(o.secs * o.rate / o.block);
	int64_t recordFrom = blocks - int64_t(std::min(10.0, o.secs / 2) * o.rate / o.block);
	int64_t settleAt = int64_t(std::min(10.0, o.secs / 3) * o.rate / o.block);
	uint32_t underrunsAtSettle = 0;
	uint64_t m = 0;  // frames received
	float prev = 0;
	for (int64_t k = 0; k < blocks && !g_stop; ++k) {
		pace.waitFor(k);
		rx.process(out, 2, uint32_t(o.block), o.rate);
		if (k == settleAt) underrunsAtSettle = rx.stats().underruns;
		if (k >= recordFrom) rec.insert(rec.end(), l.begin(), l.end());
		if (sendStartNs) {
			// click edge on ch 2: its send time is known from the shared wall clock
			for (int i = 0; i < o.block; ++i) {
				if (rgt[size_t(i)] > 0.45f && prev <= 0.45f && k > settleAt) {
					double tRecv = double(pace.start() - *sendStartNs) * 1e-9 + double(m + uint64_t(i)) / o.rate;
					double period = 0.5;
					double tSent = std::floor(tRecv / period) * period;  // last click sent at or before
					clickLat.push_back((tRecv - tSent) * 1000.0);
				}
				prev = rgt[size_t(i)];
			}
		}
		m += uint64_t(o.block);
		if (!quiet && k % int64_t(o.rate / o.block) == 0) {
			auto s = rx.stats();
			std::printf("t=%5.1fs  %s  latency %6.2f ms  ppm %+8.2f  margin %5.2f/%5.2f ms  blocks %u/%u  underruns %u\n",
			            double(k) * o.block / o.rate,
			            !s.producerAlive ? "no producer" : (s.locked ? "locked     " : "acquiring  "), s.latencyMs, s.ppm,
			            s.marginMs, s.targetMarginMs, s.producerBurst, s.consumerBurst, s.underruns);
			std::fflush(stdout);
		}
	}
	r.stats = rx.stats();
	r.lateUnderruns = r.stats.underruns - underrunsAtSettle;
	r.m = measure(rec, o.rate, o.freq);
	if (!clickLat.empty()) {
		std::sort(clickLat.begin(), clickLat.end());
		r.clickLatencyMs = clickLat[clickLat.size() / 2];
	}
	return r;
}

void printResult(const char* what, const std::string& bus, const RecvResult& r, const Opts& o) {
	const auto& s = r.stats;
	if (o.json) {
		std::printf("{\"mode\":\"%s\",\"bus\":\"%s\",\"producerAlive\":%s,\"locked\":%s,\"latencyMs\":%.3f,"
		            "\"roundTripMs\":%.3f,\"ppm\":%.3f,\"marginMs\":%.3f,\"targetMarginMs\":%.3f,\"producerBurst\":%u,"
		            "\"consumerBurst\":%u,\"underruns\":%u,\"lateUnderruns\":%u,\"resyncs\":%u,\"thdnWorstDb\":%.2f,"
		            "\"thdnMedianDb\":%.2f,\"pitchPpm\":%.3f,\"wobblePpm\":%.3f,\"levelDbFs\":%.2f,\"windows\":%d}\n",
		            what, bus.c_str(), s.producerAlive ? "true" : "false", s.locked ? "true" : "false", s.latencyMs,
		            r.clickLatencyMs, s.ppm, s.marginMs, s.targetMarginMs, s.producerBurst, s.consumerBurst, s.underruns,
		            r.lateUnderruns, s.resyncs, r.m.worstDb, r.m.medianDb, r.m.pitchPpm, r.m.wobblePpm, r.m.levelDb,
		            r.m.windows);
		return;
	}
	std::printf("\n%s %s: %s, latency %.2f ms", what, bus.c_str(), s.locked ? "locked" : "NOT locked", s.latencyMs);
	if (r.clickLatencyMs >= 0) std::printf(", round trip %.2f ms (click)", r.clickLatencyMs);
	std::printf("\n  drift correction %+.2f ppm, margin %.2f ms (target %.2f), blocks %u -> %u\n", s.ppm, s.marginMs,
	            s.targetMarginMs, s.producerBurst, s.consumerBurst);
	std::printf("  underruns %u (after settling %u), resyncs %u\n", s.underruns, r.lateUnderruns, s.resyncs);
	std::printf("  sine %.0f Hz: level %.1f dBFS, THD+N median %.1f dB, worst %.1f dB (%d x 100 ms), pitch %+.2f ppm, wobble %.2f ppm\n",
	            o.freq, r.m.levelDb, r.m.medianDb, r.m.worstDb, r.m.windows, r.m.pitchPpm, r.m.wobblePpm);
}

int runStat(const std::string& bus) {
	rb::Stream s;
	if (!s.open(bus)) {
		std::fprintf(stderr, "cannot open %s\n", bus.c_str());
		return 2;
	}
	auto* h = s.header();
	int64_t now = rb::nowNs();
	int64_t p = h->producerNs.load(), c = h->consumerNs.load();
	std::printf("%s: producer %s (token %016llx, %.0f ms ago), %u ch @ %.0f Hz, block %u, writePos %llu, session %u; consumer %s\n",
	            s.name().c_str(), h->producerToken.load() && now - p < rb::kStaleNs ? "LIVE" : "none",
	            (unsigned long long)h->producerToken.load(), p ? (now - p) / 1e6 : -1.0, h->channels.load(),
	            h->sampleRate.load(), h->burstFrames.load(), (unsigned long long)h->writePos.load(), h->session.load(),
	            c && now - c < rb::kStaleNs ? "LIVE" : "none");
	const uint32_t feat = h->features.load();
	std::printf("  sync features 0x%x (%s%s)\n", feat, feat & rb::kFeatureBeatStamp ? "beat stamps" : "no stamps",
	            feat & rb::kFeatureLateness ? ", lateness" : "");
	rb::BeatStamp st;
	if (rb::readBeatStamp(h, st)) {
		const double behind = double(int64_t(h->writePos.load() - st.frame)) / std::max(1.0, h->sampleRate.load()) * 1e3;
		if (st.valid)
			std::printf("  stamp: frame %llu (%.1f ms before writePos) = beat %.4f, %.3f BPM, quantum %.0f\n",
			            (unsigned long long)st.frame, behind, st.beat, st.tempo, st.quantum);
		else
			std::printf("  stamp: invalid (no LINK, Link off or no peer)\n");
	} else {
		std::printf("  stamp: none\n");
	}
	double ms = 0;
	int64_t age = 0;
	if (rb::readLateness(h, now, ms, age))
		std::printf("  lateness: %+.3f ms, measured %.2f s ago%s\n", ms, age * 1e-9,
		            age < rb::kLatenessMaxAgeNs ? "" : " (stale: LINK ignores it)");
	else
		std::printf("  lateness: none published\n");
	return 0;
}

}  // namespace

int main(int argc, char** argv) {
	if (argc < 3) {
		std::fprintf(stderr,
		             "usage: rbprobe send|recv|stat <bus> [opts]\n       rbprobe loop <busOut> <busIn> [opts]\n"
		             "opts: --secs N --block B --rate R --freq F --channels C --margin MS --fixed --json\n"
		             "      send: --stamp-bpm BPM --epoch NS\n");
		return 1;
	}
	std::string mode = argv[1];
	std::vector<std::string> pos;
	Opts o;
	for (int i = 2; i < argc; ++i) {
		std::string a = argv[i];
		auto next = [&]() { return i + 1 < argc ? std::atof(argv[++i]) : 0.0; };
		if (a == "--secs") o.secs = next();
		else if (a == "--block") o.block = int(next());
		else if (a == "--rate") o.rate = next();
		else if (a == "--freq") o.freq = next();
		else if (a == "--channels") o.channels = std::max(1, std::min(16, int(next())));
		else if (a == "--margin") o.margin = next();
		else if (a == "--fixed") o.fixed = true;
		else if (a == "--json") o.json = true;
		else if (a == "--stamp-bpm") o.stampBpm = next();
		else if (a == "--epoch") o.epoch = i + 1 < argc ? std::strtoll(argv[++i], nullptr, 10) : 0;
		else pos.push_back(a);
	}
#ifdef _WIN32
	timeBeginPeriod(1);
	SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
#endif
	if (mode == "stat") return runStat(busName(pos[0], rb::Dir::ToLive));
	if (mode == "send") return runSend(busName(pos[0], rb::Dir::ToLive), o);
	if (mode == "recv") {
		RecvResult r = runRecv(busName(pos[0], rb::Dir::ToRack), o, o.json);
		printResult("recv", busName(pos[0], rb::Dir::ToRack), r, o);
		return r.stats.locked && r.lateUnderruns == 0 ? 0 : 3;
	}
	if (mode == "loop" && pos.size() >= 2) {
		std::string out = busName(pos[0], rb::Dir::ToLive), in = busName(pos[1], rb::Dir::ToRack);
		int64_t sendStart = 0;
		std::atomic<bool> started{false};
		std::thread t([&] {
#ifdef _WIN32
			SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
#endif
			sendStart = rb::nowNs();
			started = true;
			runSend(out, o);
		});
		while (!started) std::this_thread::yield();
		RecvResult r = runRecv(in, o, o.json, &sendStart);
		g_stop = true;
		t.join();
		printResult("loop", out + "->" + in, r, o);
		return r.stats.locked && r.lateUnderruns == 0 ? 0 : 3;
	}
	std::fprintf(stderr, "unknown mode %s\n", mode.c_str());
	return 1;
}
