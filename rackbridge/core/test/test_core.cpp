// rackbridge core tests: two virtual audio clocks sharing one stream.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Each scenario runs a producer and a consumer on independent simulated clocks
// (nominal rate, ppm offset, block size, timestamp jitter) through a real named
// stream, then checks: no underruns once settled, the rate correction matches the
// true clock ratio, latency stays near the floor the block sizes allow, and a sine
// survives the bridge (THD+N in 100 ms windows, pitch error and wobble).

#include <rb/clock.hpp>
#include <rb/midi.hpp>
#include <rb/receiver.hpp>
#include <rb/sync.hpp>

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

#ifdef _WIN32
#include <process.h>
#define getpid _getpid
#endif

namespace {

struct Scenario {
	const char* name;
	double prodRate, consRate;
	double prodPpm, consPpm;
	int prodBlock, consBlock;
	bool prodPerSample, consPerSample;  // Rack-style per-sample calls within a burst
	double jitterMs;  // callback timestamp jitter, uniform ±
	double marginMs;
	double seconds;
	double restartAt;  // producer restart time, or < 0
};

struct Result {
	bool ok = true;
	double thdnDb = 0;  // worst window
	double pitchPpm = 0, wobblePpm = 0;  // mean and spread of the per-window fitted pitch
	double corrPpm = 0, wantPpm = 0;
	double latencyMs = 0, floorMs = 0, marginMs = 0;
	uint32_t underruns = 0, lateUnderruns = 0;
};

// Residual (dB re signal) of a least-squares sine fit at a fixed frequency.
double fitResidualDb(const float* y, size_t n, double cps) {
	double ss = 0, cc = 0, sc = 0, sy = 0, cy = 0;
	for (size_t i = 0; i < n; ++i) {
		double ph = 2 * rb::kPi * cps * double(i);
		double s = std::sin(ph), c = std::cos(ph);
		ss += s * s;
		cc += c * c;
		sc += s * c;
		sy += s * y[i];
		cy += c * y[i];
	}
	double det = ss * cc - sc * sc;
	double a = (sy * cc - cy * sc) / det, b = (cy * ss - sy * sc) / det;
	double res = 0, sig = 0;
	for (size_t i = 0; i < n; ++i) {
		double ph = 2 * rb::kPi * cps * double(i);
		double f = a * std::sin(ph) + b * std::cos(ph);
		res += (y[i] - f) * (y[i] - f);
		sig += f * f;
	}
	return 10 * std::log10(res / sig + 1e-30);
}

// Fits the frequency as well (golden section within ±spanPpm of `cps`).
double fitBestDb(const float* y, size_t n, double cps, double spanPpm, double* ppm) {
	double lo = cps * (1 - spanPpm * 1e-6), hi = cps * (1 + spanPpm * 1e-6);
	const double g = 0.6180339887498949;
	double a = hi - g * (hi - lo), b = lo + g * (hi - lo);
	double fa = fitResidualDb(y, n, a), fb = fitResidualDb(y, n, b);
	for (int i = 0; i < 50; ++i) {
		if (fa < fb) {
			hi = b, b = a, fb = fa, a = hi - g * (hi - lo), fa = fitResidualDb(y, n, a);
		} else {
			lo = a, a = b, fa = fb, b = lo + g * (hi - lo), fb = fitResidualDb(y, n, b);
		}
	}
	double best = (a + b) / 2;
	*ppm = (best / cps - 1) * 1e6;
	return fitResidualDb(y, n, best);
}

Result run(const Scenario& sc, int index) {
	Result r;
	std::string name = "test." + std::to_string(getpid()) + "." + std::to_string(index);
	rb::Sender tx;
	rb::Receiver rx;
	std::mt19937 rng(1234 + index);
	std::uniform_real_distribution<double> jit(-sc.jitterMs * 1e-3, sc.jitterMs * 1e-3);

	const double pTrue = sc.prodRate * (1 + sc.prodPpm * 1e-6);
	const double cTrue = sc.consRate * (1 + sc.consPpm * 1e-6);
	const int64_t t0 = 1'000'000'000;  // virtual epoch, ns
	auto ns = [&](double t) { return t0 + int64_t(t * 1e9); };

	if (tx.open(name, 2, sc.prodRate, ns(0)) != rb::Sender::Status::Ok || !rx.open(name)) {
		std::printf("  could not open stream %s\n", name.c_str());
		r.ok = false;
		return r;
	}
	rx.setMarginMs(sc.marginMs);
	rx.setAutoMargin(false);

	const double f = 997.0;
	uint64_t pn = 0;  // producer sample index
	int64_t pk = 0, ck = 0;  // callback counts
	bool restarted = false;
	const double recordFrom = sc.seconds - 2.0;
	const double settleAt = (sc.restartAt >= 0 ? sc.restartAt : 0) + 10.0;
	uint32_t underrunsAtSettle = 0;
	bool settled = false;
	std::vector<float> rec, bl(sc.consBlock), br(sc.consBlock), pl(sc.prodBlock), pr(sc.prodBlock);

	for (;;) {
		double tp = double(pk) * sc.prodBlock / pTrue;
		double tc = double(ck) * sc.consBlock / cTrue;
		if (std::min(tp, tc) > sc.seconds) break;
		if (tp <= tc) {
			if (!restarted && sc.restartAt >= 0 && tp >= sc.restartAt) {
				restarted = true;
				tx.close();
				if (tx.open(name, 2, sc.prodRate, ns(tp)) != rb::Sender::Status::Ok) {
					std::printf("  restart failed\n");
					r.ok = false;
					return r;
				}
			}
			int64_t now = ns(tp + jit(rng));
			for (int i = 0; i < sc.prodBlock; ++i, ++pn) {
				double ph = 2 * rb::kPi * f * double(pn) / sc.prodRate;
				pl[i] = float(0.5 * std::sin(ph));
				pr[i] = float(0.5 * std::cos(ph));
				if (sc.prodPerSample) {
					float frame[2] = {pl[i], pr[i]};
					tx.writeFrame(frame, now + i * 200);
				}
			}
			if (!sc.prodPerSample) {
				const float* in[2] = {pl.data(), pr.data()};
				tx.write(in, 2, uint32_t(sc.prodBlock), now);
			}
			++pk;
		} else {
			int64_t now = ns(tc + jit(rng));
			if (sc.consPerSample) {
				for (int i = 0; i < sc.consBlock; ++i) {
					float* out[2] = {&bl[i], &br[i]};
					rx.process(out, 2, 1, sc.consRate, now + i * 300);
				}
			} else {
				float* out[2] = {bl.data(), br.data()};
				rx.process(out, 2, uint32_t(sc.consBlock), sc.consRate, now);
			}
			if (!settled && tc >= settleAt) {
				settled = true;
				underrunsAtSettle = rx.stats().underruns;
			}
			if (tc >= recordFrom) rec.insert(rec.end(), bl.begin(), bl.end());
			++ck;
		}
	}

	rb::ReceiverStats s = rx.stats();
	r.underruns = s.underruns;
	r.lateUnderruns = s.underruns - underrunsAtSettle;
	r.corrPpm = s.ppm;
	r.wantPpm = ((pTrue / cTrue) / (sc.prodRate / sc.consRate) - 1) * 1e6;
	r.latencyMs = s.latencyMs;
	r.marginMs = s.marginMs;
	// Floor: a producer block, a consumer block, the filter's look-ahead, the margin.
	r.floorMs = (sc.prodBlock / sc.prodRate + sc.consBlock / sc.consRate) * 1000.0 +
	            rb::SincTable::kHalf * 1000.0 / sc.prodRate + sc.marginMs;

	const double cps = f * (pTrue / sc.prodRate) / cTrue;
	const size_t win = size_t(sc.consRate / 10);  // 100 ms
	double sum = 0, sum2 = 0;
	int nw = 0;
	r.thdnDb = -300;
	for (size_t at = 0; at + win <= rec.size(); at += win, ++nw) {
		double ppm;
		double db = fitBestDb(rec.data() + at, win, cps, 50.0, &ppm);
		r.thdnDb = std::max(r.thdnDb, db);
		sum += ppm;
		sum2 += ppm * ppm;
	}
	r.pitchPpm = sum / nw;
	r.wobblePpm = std::sqrt(std::max(0.0, sum2 / nw - r.pitchPpm * r.pitchPpm));

	if (r.lateUnderruns) r.ok = false;
	if (std::fabs(r.corrPpm - r.wantPpm) > 3.0) r.ok = false;
	if (std::fabs(r.pitchPpm) > 3.0) r.ok = false;
	if (r.latencyMs > r.floorMs + 1.0) r.ok = false;
	if (r.thdnDb > -90.0) r.ok = false;
	if (!s.locked) r.ok = false;
	return r;
}

// processChannels: a 4-channel stream, each channel a different sine. Reading from
// channel 2 must give channels 3/4 (pair 2); reading from channel 3 gives channel 4
// and silence for the missing 5th.
bool runChannelOffset() {
	std::string name = "test." + std::to_string(getpid()) + ".offset";
	rb::Sender tx;
	rb::Receiver rx, rxEdge;
	const int64_t t0 = 1'000'000'000;
	const double rate = 48000;
	const int block = 256;
	if (tx.open(name, 4, rate, t0) != rb::Sender::Status::Ok || !rx.open(name) || !rxEdge.open(name)) {
		std::printf("  could not open stream %s\n", name.c_str());
		return false;
	}
	const double freq[4] = {311.0, 523.0, 997.0, 1499.0};
	std::vector<std::vector<float>> in(4, std::vector<float>(block));
	std::vector<float> a(block), b(block), e0(block), e1(block), recA, recB, recE0;
	float maxE1 = 0;
	uint64_t n = 0;
	const int blocks = int(4.0 * rate / block);
	for (int k = 0; k < blocks; ++k) {
		int64_t now = t0 + int64_t(double(k) * block / rate * 1e9);
		for (int i = 0; i < block; ++i, ++n)
			for (int c = 0; c < 4; ++c) in[c][i] = float(0.25 * std::sin(2 * rb::kPi * freq[c] * double(n) / rate));
		const float* ip[4] = {in[0].data(), in[1].data(), in[2].data(), in[3].data()};
		tx.write(ip, 4, block, now);
		float* op[2] = {a.data(), b.data()};
		rx.processChannels(op, 2, 2, block, rate, now + 100'000);
		float* ep[2] = {e0.data(), e1.data()};
		rxEdge.processChannels(ep, 3, 2, block, rate, now + 100'000);
		if (k >= blocks / 2) {
			recA.insert(recA.end(), a.begin(), a.end());
			recB.insert(recB.end(), b.begin(), b.end());
			recE0.insert(recE0.end(), e0.begin(), e0.end());
			for (float v : e1) maxE1 = std::max(maxE1, std::fabs(v));
		}
	}
	const size_t win = size_t(rate / 10);
	double ppm, worst = -300;
	for (size_t at = 0; at + win <= recA.size(); at += win) {
		worst = std::max(worst, fitBestDb(recA.data() + at, win, freq[2] / rate, 50, &ppm));
		worst = std::max(worst, fitBestDb(recB.data() + at, win, freq[3] / rate, 50, &ppm));
		worst = std::max(worst, fitBestDb(recE0.data() + at, win, freq[3] / rate, 50, &ppm));
	}
	auto rms = [](const std::vector<float>& v) {
		double s = 0;
		for (float x : v) s += double(x) * x;
		return std::sqrt(s / double(v.size()));
	};
	// a 0.25-amplitude sine has rms 0.177; a wrong channel would fit at -0 dB
	const bool levels = std::fabs(rms(recA) - 0.1768) < 0.01 && std::fabs(rms(recB) - 0.1768) < 0.01;
	const bool ok = worst < -90.0 && levels && maxE1 == 0.f;
	std::printf("%-4s %-31s THD+N %6.1f dB (pair 2 and edge), rms %.4f / %.4f, missing channel peak %g\n",
	            ok ? "ok" : "FAIL", "channel offset (pair 2)", worst, rms(recA), rms(recB), double(maxE1));
	return ok;
}

// --- sync compensation ------------------------------------------------------------
//
// Rack (per-sample SEND + the LINK mapping: HostLine, BeatMap, AutoOffset) and the
// DAW (block Receive + LatenessMeter) on virtual clocks, with a shared Link timeline
// given by plain formulas (no Link networking). The DAW's ppq at a block is the
// timeline's beat at the block's time plus the host output delay D: the assumption
// the measurement rests on (docs/DESIGN.md).
//
// Truth is measured independently of the stamps and of the receiver's internals:
// SEND carries a 0.5 Hz sine/cosine pair, so the source frame heard at each DAW block
// is decoded from the audio itself, and the beat Rack played at that frame is looked
// up in a per-frame record of LINK's beat. truth = wrap(ppq - thatBeat) in ms.

// Piecewise-constant tempo. A peer only knows a tempo change once it has happened,
// so a time evaluated ahead of "now" uses the timeline known now (as with Link).
struct Timeline {
	struct Seg {
		double at, beat, tempo;  // from time `at` (s): beat(t) = beat + (t - at) * tempo / 60
	};
	std::vector<Seg> segs;
	const Seg& known(double now) const {
		size_t i = 0;
		while (i + 1 < segs.size() && segs[i + 1].at <= now) ++i;
		return segs[i];
	}
	double beat(double t, double now) const {
		const Seg& s = known(now);
		return s.beat + (t - s.at) * s.tempo / 60.0;
	}
	double tempo(double now) const { return known(now).tempo; }
	void changeTempo(double at, double bpm) { segs.push_back({at, beat(at, at), bpm}); }
};

struct SyncScenario {
	const char* name;
	double truthMs;  // total lateness before compensation (sets the host output delay)
	int rackBlock, liveBlock;
	double rackJitterMs, liveJitterMs, rackPpm, marginMs, seconds;
	double tempoAt, tempoTo;  // DAW tempo change at (s), or < 0
	double stopAt, startAt;  // DAW transport stop / start (s), or < 0
};

struct SyncResult {
	bool ok = true;
	double hostDelayMs = 0, truthStart = 0, measuredStart = 0, errStart = 0;  // before AUTO is on
	double errEnd = 0, truthEnd = 0, convSec = -1, overshootMs = 0, maxSlew = 0, offsetEnd = 0;
	double worstAfterEvents = 0;  // |truth| once settled after the tempo change / restart
	double transientMs = 0;  // |truth| in the 100 ms after a tempo change
	double autoMoveAfterEvents = 0;  // how far the auto term moved after the first event
};

constexpr double kAutoFrom = 6.0;  // AUTO switched on here; before that the offset is 0

SyncResult runSync(const SyncScenario& sc, int index, double hostDelayMs, bool autoOn, double seconds) {
	SyncResult r;
	r.hostDelayMs = hostDelayMs;
	const std::string name = "test." + std::to_string(getpid()) + ".sync" + std::to_string(index) + (autoOn ? "" : "c");
	rb::Sender tx;
	rb::Receiver rx;
	rb::LatenessMeter meter;
	const double sr = 48000, q = 4, D = hostDelayMs * 1e-3;
	const double pTrue = sr * (1 + sc.rackPpm * 1e-6), cTrue = sr;
	const int64_t t0 = 1'000'000'000;
	auto ns = [&](double t) { return t0 + int64_t(std::llround(t * 1e9)); };
	auto absUs = [&](double t) { return (t + t0 * 1e-9) * 1e6; };
	std::mt19937 rng(777 + index);
	std::uniform_real_distribution<double> uni(-1.0, 1.0);

	Timeline tl;
	tl.segs.push_back({0.0, 1000.0, 145.0});
	if (sc.tempoAt >= 0) tl.changeTempo(sc.tempoAt, sc.tempoTo);
	auto linkBeat = [&](double us, double now) { return tl.beat(us * 1e-6 - t0 * 1e-9, now); };

	if (tx.open(name, 2, sr, ns(0)) != rb::Sender::Status::Ok || !rx.open(name)) {
		std::printf("  could not open stream %s\n", name.c_str());
		r.ok = false;
		return r;
	}
	rx.setMarginMs(sc.marginMs);
	rx.setAutoMargin(false);

	rb::HostLine line;
	rb::BeatMap map;
	rb::AutoOffset autoOff;
	map.valid = true;
	map.quantum = q;
	std::vector<double> beatHist(size_t(seconds * pTrue) + 8192, 0.0);
	int64_t rackFrame = 123456, lastCapture = INT64_MIN / 2;
	uint64_t sframe = 0;
	double lastWorker = -1, latMs = 0;
	bool latValid = false;
	int64_t pk = 0, ck = 0;
	std::vector<float> l(size_t(sc.liveBlock)), rr(size_t(sc.liveBlock));

	struct Pt {
		double t, truth, published, offset;
		bool truthOk, pubOk;
	};
	std::vector<Pt> live;
	std::vector<std::pair<double, double>> offs;  // (t, auto term) per Rack block

	for (;;) {
		const double tp = double(pk) * sc.rackBlock / pTrue, tc = double(ck) * sc.liveBlock / cTrue;
		if (std::min(tp, tc) > seconds) break;
		if (tp <= tc) {
			// Rack: one host block of per-sample process() calls: LINK, then SEND.
			const int64_t now = ns(tp + uni(rng) * sc.rackJitterMs * 1e-3);
			if (tp - lastWorker >= 0.01) {  // the plug-in worker polls at 100 Hz
				lastWorker = tp;
				latValid = tx.lateness(latMs, now);
			}
			const bool integrate = autoOn && tp >= kAutoFrom;
			for (int i = 0; i < sc.rackBlock; ++i, ++sframe) {
				const int64_t frame = rackFrame++;
				const int64_t callNs = now + i * 200;
				const bool newBlock = line.update(frame, callNs / 1000, sr);
				map.setLine(line);
				const double a = autoOff.update(integrate && latValid, latMs, 1.0 / sr);
				map.autoMs = a;
				map.offsetUs = a * 1000.0;
				if (newBlock || frame - lastCapture >= 256) {  // LINK captures the session
					map.refUs = std::floor(map.evalUs(frame));
					map.refBeat = linkBeat(map.refUs, tp);
					map.tempo = tl.tempo(tp);
					lastCapture = frame;
				}
				const double beat = map.beatAt(frame);
				beatHist[sframe] = beat;
				if (sframe % 32 == 0) {
					rb::BeatStamp st;
					st.frame = tx.nextFrame();
					st.beat = beat;
					st.tempo = map.tempo;
					st.quantum = q;
					st.valid = true;
					tx.publishStamp(st);
				}
				const double ph = 2 * rb::kPi * 0.5 * double(sframe) / sr;
				const float fr[2] = {float(0.5 * std::sin(ph)), float(0.5 * std::cos(ph))};
				tx.writeFrame(fr, callNs);
			}
			offs.push_back({double(sframe) / sr, autoOff.value()});  // Rack's own sample clock
			++pk;
		} else {
			// DAW: one block of Receive, then the measurement.
			const int64_t now = ns(tc + uni(rng) * sc.liveJitterMs * 1e-3);
			float* out[2] = {l.data(), rr.data()};
			rx.process(out, 2, uint32_t(sc.liveBlock), sr, now);
			const bool playing = !(sc.stopAt >= 0 && tc >= sc.stopAt && tc < sc.startAt);
			// The DAW's song position: Link phase-aligned, but a whole number of bars
			// away from Link's beat count, and a different number after a restart.
			const double shift = (sc.startAt >= 0 && tc >= sc.startAt) ? -1008.0 : -996.0;
			const double ppq = linkBeat(absUs(tc + D), tc) + shift;
			const double tempo = tl.tempo(tc);
			meter.process(rx, playing, ppq, tempo, now);

			Pt pt{tc, 0, 0, autoOff.value(), false, false};
			if (playing && std::hypot(l[0], rr[0]) > 0.05f) {
				const double P = 2 * sr;  // frames per period of the 0.5 Hz pair
				double ph = std::atan2(double(l[0]), double(rr[0]));
				if (ph < 0) ph += 2 * rb::kPi;
				const double nmod = ph / (2 * rb::kPi) * P;
				const double w = double(tx.nextFrame());
				const double pos = w - std::fmod(w - nmod + 64 * P, P);
				const int64_t i0 = int64_t(std::floor(pos));
				if (i0 >= 0 && size_t(i0 + 1) < sframe) {
					const double fb = beatHist[size_t(i0)] + (pos - double(i0)) * (beatHist[size_t(i0 + 1)] - beatHist[size_t(i0)]);
					pt.truth = rb::wrapBeats(ppq - fb, q) * 60000.0 / tempo;
					pt.truthOk = true;
				}
			}
			pt.pubOk = meter.latest(pt.published, now);
			live.push_back(pt);
			++ck;
		}
	}

	// Mean truth over [a, b) and the published value at b.
	auto meanTruth = [&](double a, double b) {
		double s = 0;
		int n = 0;
		for (const Pt& p : live)
			if (p.truthOk && p.t >= a && p.t < b) s += p.truth, ++n;
		return n ? s / n : NAN;
	};
	auto publishedAt = [&](double b) {
		double v = NAN;
		for (const Pt& p : live)
			if (p.t < b && p.pubOk) v = p.published;
		return v;
	};
	const double preEnd = autoOn ? kAutoFrom : seconds;
	r.truthStart = meanTruth(preEnd - 1.0, preEnd);
	r.measuredStart = publishedAt(preEnd);
	r.errStart = r.measuredStart - r.truthStart;
	if (!autoOn) return r;

	r.truthEnd = meanTruth(seconds - 1.0, seconds);
	r.errEnd = publishedAt(seconds) - r.truthEnd;
	r.offsetEnd = offs.back().second;
	// Convergence: the last time |truth| >= 0.5 ms before the first disturbance.
	double firstEvent = seconds;
	if (sc.tempoAt >= 0) firstEvent = std::min(firstEvent, sc.tempoAt);
	if (sc.stopAt >= 0) firstEvent = std::min(firstEvent, sc.stopAt);
	double lastOut = kAutoFrom;
	for (const Pt& p : live) {
		if (p.t < kAutoFrom || p.t >= firstEvent || !p.truthOk) continue;
		if (std::fabs(p.truth) >= 0.5) lastOut = p.t;
		r.overshootMs = std::max(r.overshootMs, -p.truth);  // Rack starts late: overshoot is early
	}
	r.convSec = lastOut - kAutoFrom;
	// After the disturbances: once the meter's window has refilled (2 s), |truth| must
	// stay small, and no overshoot anywhere. Excluded from the overshoot: the first
	// 100 ms after a tempo change, when Rack is heard playing what it computed before
	// the change was known (physics, not the loop: latency x tempo ratio; reported).
	for (const Pt& p : live) {
		if (!p.truthOk || p.t < kAutoFrom) continue;
		const bool transient = sc.tempoAt >= 0 && p.t >= sc.tempoAt && p.t < sc.tempoAt + 0.1;
		if (transient) {
			r.transientMs = std::max(r.transientMs, std::fabs(p.truth));
			continue;
		}
		r.overshootMs = std::max(r.overshootMs, -p.truth);
		const bool settledAfter = (sc.tempoAt >= 0 && p.t >= sc.tempoAt + 2.0 && (sc.stopAt < 0 || p.t < sc.stopAt)) ||
		                          (sc.startAt >= 0 && p.t >= sc.startAt + 2.0);
		if (settledAfter) r.worstAfterEvents = std::max(r.worstAfterEvents, std::fabs(p.truth));
	}
	if (sc.tempoAt >= 0 || sc.stopAt >= 0) {
		const double ev = sc.tempoAt >= 0 ? sc.tempoAt : sc.stopAt;
		double at = NAN;
		for (const auto& o : offs) {
			if (o.first < ev) continue;
			if (std::isnan(at)) at = o.second;
			r.autoMoveAfterEvents = std::max(r.autoMoveAfterEvents, std::fabs(o.second - at));
		}
	}
	for (size_t i = 1; i < offs.size(); ++i) {
		const double dt = offs[i].first - offs[i - 1].first;
		if (dt > 0) r.maxSlew = std::max(r.maxSlew, std::fabs(offs[i].second - offs[i - 1].second) / dt);
	}

	r.ok = std::fabs(r.errStart) <= 0.3 && std::fabs(r.errEnd) <= 0.3 && r.convSec >= 0 && r.convSec <= 20.0 &&
	       r.overshootMs <= 1.0 && r.maxSlew <= rb::AutoOffset::kSlewMsPerSec * (1 + 1e-6) &&
	       std::fabs(r.truthEnd) < 0.5 && r.worstAfterEvents < 1.0 && r.autoMoveAfterEvents < 1.0;
	return r;
}

// Unit checks of the header fields: an old producer (no feature bit) gives no stamp;
// stamps round-trip; invalid stamps stop the measurement; lateness ages out.
bool runSyncFields() {
	bool ok = true;
	const std::string name = "test." + std::to_string(getpid()) + ".fields";
	rb::Stream raw;
	if (!raw.open(name)) return false;
	rb::StreamHeader* h = raw.header();
	rb::BeatStamp st;
	ok &= !rb::readBeatStamp(h, st);  // like a version-1 producer: features 0
	rb::Sender tx;
	ok &= tx.open(name, 2, 48000, 1'000'000'000) == rb::Sender::Status::Ok;
	ok &= rb::readBeatStamp(h, st) && !st.valid;  // a fresh producer clears the stamp
	rb::BeatStamp w;
	w.frame = 123456789012ull, w.beat = 4321.125, w.tempo = 97.5, w.quantum = 3, w.valid = true;
	tx.publishStamp(w);
	ok &= rb::readBeatStamp(h, st) && st.valid && st.frame == w.frame && st.beat == w.beat && st.tempo == w.tempo &&
	      st.quantum == w.quantum;
	h->stampSeq.fetch_add(1);  // a writer died mid-write: readers give up, the next write recovers
	ok &= !rb::readBeatStamp(h, st);
	tx.publishStamp(w);
	ok &= rb::readBeatStamp(h, st) && st.valid;
	double ms = 0;
	ok &= !tx.lateness(ms, 1'000'000'000);
	rb::writeLateness(h, 12.375, 5'000'000'000);
	ok &= tx.lateness(ms, 6'000'000'000) && ms == 12.375;  // 1 s old
	ok &= !tx.lateness(ms, 7'500'000'000);  // 2.5 s old
	ok &= (h->features.load() & (rb::kFeatureBeatStamp | rb::kFeatureLateness)) == 3u;
	ok &= std::fabs(rb::wrapBeats(5.9, 4) - 1.9) < 1e-12 && std::fabs(rb::wrapBeats(-2.1, 4) - 1.9) < 1e-12 &&
	      std::fabs(rb::wrapBeats(2.0, 4) + 2.0) < 1e-12;
	tx.close();
	ok &= rb::readBeatStamp(h, st) && !st.valid;  // closing producer withdraws its stamp
	std::printf("%-4s %-31s stamp seqlock, feature bits, lateness age, wrap\n", ok ? "ok" : "FAIL", "sync header fields");
	return ok;
}

// No LINK (stamps invalid): the receiver must not publish anything.
bool runSyncNoLink() {
	const std::string name = "test." + std::to_string(getpid()) + ".nolink";
	rb::Sender tx;
	rb::Receiver rx;
	rb::LatenessMeter meter;
	const int64_t t0 = 1'000'000'000;
	if (tx.open(name, 2, 48000, t0) != rb::Sender::Status::Ok || !rx.open(name)) return false;
	std::vector<float> in(256, 0.25f), a(128), b(128);
	const float* ip[2] = {in.data(), in.data()};
	float* op[2] = {a.data(), b.data()};
	for (int k = 0; k < 2 * 48000 / 128; ++k) {
		const int64_t now = t0 + int64_t(k * 128 / 48000.0 * 1e9);
		if (k % 2 == 0) {
			rb::BeatStamp st;  // valid = false
			st.frame = tx.nextFrame();
			tx.publishStamp(st);
			tx.write(ip, 2, 256, now);
		}
		rx.process(op, 2, 128, 48000, now + 100'000);
		meter.process(rx, true, double(k), 120.0, now + 100'000);
	}
	double ms;
	const bool ok = !tx.lateness(ms, t0 + 2'000'000'000) && !meter.latest(ms, t0 + 2'000'000'000);
	std::printf("%-4s %-31s no stamp -> nothing published\n", ok ? "ok" : "FAIL", "sync without LINK");
	return ok;
}

// rb::MidiVoice: channel filter, last-note priority with legato return, pitch bend in
// V/OCT, velocity, aftertouch, CC by number, all-notes-off.
bool runMidiVoice() {
	rb::MidiVoice v;
	v.channel = 2;
	v.ccNum[0] = 74;
	auto ev = [](uint8_t s, int a, int b) { return rb::MidiEvent{0, 0, 0.0, s, uint8_t(a), uint8_t(b), 0, 0}; };
	bool ok = true;
	auto expect = [&](bool c, const char* what) {
		if (!c) std::printf("     MidiVoice: %s\n", what);
		ok = ok && c;
	};
	expect(!v.apply(ev(0x90, 60, 100)) && !v.gate(), "other channel ignored");
	expect(v.apply(ev(0x92, 72, 127)) && v.gate() && std::fabs(v.voct() - 1.f) < 1e-6f, "note 72 -> +1 V, gate");
	expect(std::fabs(v.velocity() - 10.f) < 1e-4f, "velocity 127 -> 10 V");
	expect(v.apply(ev(0x92, 67, 64)) && std::fabs(v.voct() - 7 / 12.f) < 1e-6f, "second note takes over");
	expect(!v.apply(ev(0x82, 67, 0)) && v.gate() && std::fabs(v.voct() - 1.f) < 1e-6f, "release: legato back to 72");
	v.apply(ev(0xE2, 0, 127));  // bend 16256 -> +0.984
	expect(std::fabs(v.voct() - (1.f + (16256 - 8192) / 8192.f * 2 / 12.f)) < 1e-5f, "pitch bend +2 st range in V/OCT");
	v.apply(ev(0xB2, 74, 127));
	expect(std::fabs(v.cc(0) - 10.f) < 1e-4f, "CC 74 on output A");
	v.apply(ev(0xD2, 64, 0));
	expect(std::fabs(v.aftertouch() - 64 / 127.f * 10.f) < 1e-4f, "channel pressure");
	v.apply(ev(0x92, 70, 0));  // note-on velocity 0 = off (not held: no change)
	expect(v.gate(), "velocity-0 note-on of a note not held leaves 72");
	v.apply(ev(0xB2, 123, 0));
	expect(!v.gate(), "all notes off");
	// Issue #5: switching channel releases notes held on the previous channel.
	v.channel = 0;
	expect(v.apply(ev(0x90, 60, 100)) && v.gate(), "channel 0: note 60 held");
	v.setChannel(1);
	expect(!v.gate(), "setChannel(1) releases the note held on channel 0");
	expect(!v.apply(ev(0x80, 60, 0)) && !v.gate(), "a note-off on the old channel is ignored");
	expect(v.apply(ev(0x91, 60, 100)) && v.gate(), "a fresh note-on on channel 1 gates");
	v.setChannel(1);
	expect(v.gate(), "setChannel to the same channel releases nothing");
	// Issue #6 regression: legato return restores the held note's own velocity and poly
	// pressure. Fresh voice: the one above still carries a pitch bend.
	rb::MidiVoice w;
	w.channel = 2;
	expect(w.apply(ev(0x92, 60, 32)) && w.gate() && std::fabs(w.velocity() - 32 / 127.f * 10.f) < 1e-4f,
	       "legato repro: C4 vel 32");
	w.apply(ev(0xA2, 60, 20));
	expect(std::fabs(w.aftertouch() - 20 / 127.f * 10.f) < 1e-4f, "legato repro: C4 poly 20");
	expect(w.apply(ev(0x92, 64, 112)) && std::fabs(w.voct() - 4 / 12.f) < 1e-6f &&
	           std::fabs(w.velocity() - 112 / 127.f * 10.f) < 1e-4f,
	       "legato repro: E4 vel 112 takes over");
	w.apply(ev(0xA2, 64, 100));
	expect(std::fabs(w.aftertouch() - 100 / 127.f * 10.f) < 1e-4f, "legato repro: E4 poly 100");
	expect(!w.apply(ev(0x82, 64, 0)) && w.gate() && std::fabs(w.voct()) < 1e-6f &&
	           std::fabs(w.velocity() - 32 / 127.f * 10.f) < 1e-4f &&
	           std::fabs(w.aftertouch() - 20 / 127.f * 10.f) < 1e-4f,
	       "legato return: no retrigger, gate, V/OCT 0, C4 vel and poly restored");
	// Poly pressure for a held background note is stored and applies on the legato return;
	// the sounding note's own poly pressure stays live meanwhile.
	rb::MidiVoice u;
	u.channel = 2;
	u.apply(ev(0x92, 60, 32));
	u.apply(ev(0xA2, 60, 20));
	u.apply(ev(0x92, 64, 112));
	u.apply(ev(0xA2, 64, 100));
	expect(std::fabs(u.aftertouch() - 100 / 127.f * 10.f) < 1e-4f, "background poly: E4 poly 100 live");
	u.apply(ev(0xA2, 60, 90));  // C4 is held but not sounding
	expect(std::fabs(u.aftertouch() - 100 / 127.f * 10.f) < 1e-4f &&
	           std::fabs(u.velocity() - 112 / 127.f * 10.f) < 1e-4f,
	       "background poly: C4 change leaves E4 vel/AT alone");
	expect(!u.apply(ev(0x82, 64, 0)) && u.gate() && std::fabs(u.voct()) < 1e-6f &&
	           std::fabs(u.velocity() - 32 / 127.f * 10.f) < 1e-4f &&
	           std::fabs(u.aftertouch() - 90 / 127.f * 10.f) < 1e-4f,
	       "background poly: restored C4 keeps its updated poly 90");
	// Channel pressure still applies across a legato return: aftertouch follows
	// max(channel pressure, restored poly pressure).
	u.apply(ev(0xD2, 50, 0));
	expect(std::fabs(u.aftertouch() - 90 / 127.f * 10.f) < 1e-4f, "channel pressure 50 below restored poly 90");
	u.apply(ev(0xD2, 110, 0));
	expect(std::fabs(u.aftertouch() - 110 / 127.f * 10.f) < 1e-4f, "channel pressure 110 above restored poly 90");
	// Releasing a background note leaves the sounding note's velocity and AT intact.
	rb::MidiVoice z;
	z.channel = 2;
	z.apply(ev(0x92, 60, 32));
	z.apply(ev(0xA2, 60, 20));
	z.apply(ev(0x92, 64, 112));
	z.apply(ev(0xA2, 64, 100));
	expect(!z.apply(ev(0x82, 60, 0)) && z.gate() && std::fabs(z.voct() - 4 / 12.f) < 1e-6f &&
	           std::fabs(z.velocity() - 112 / 127.f * 10.f) < 1e-4f &&
	           std::fabs(z.aftertouch() - 100 / 127.f * 10.f) < 1e-4f,
	       "background note-off leaves E4 vel/AT intact");
	// Holding by song position vs the Link beat (phase within a 4-beat bar, 120 BPM).
	expect(std::fabs(rb::midiHoldBeats(9.05, 1.0, 4, 120) - 0.05) < 1e-9, "event 0.05 beat ahead (song pos 9.05 vs Link 1.0): hold 0.05");
	expect(rb::midiHoldBeats(8.95, 1.0, 4, 120) == 0, "event behind the Link beat: fire now");
	expect(rb::midiHoldBeats(10.0, 1.0, 4, 120) == 0, "a whole beat (0.5 s) ahead is implausible: fire now");
	expect(std::fabs(rb::midiHoldBeats(4.02, 3.98, 4, 120) - 0.04) < 1e-9, "across the bar line: hold 0.04");
	std::printf("%-4s %-31s legato restore, bend, CC, pressure, all-notes-off\n", ok ? "ok" : "FAIL", "midi voice");
	return ok;
}

// MIDI events on the stream timeline (rb/midi.hpp): Live-like producer (128-frame
// blocks, +150 ppm) writes an impulse on channel 0 at each event's frame and pushes
// the event stamped with that frame; Rack-like consumer (per-sample, 256 bursts)
// fires each event at the first output frame whose stream position reaches it. After
// the drift loop settles, every event must fire within 1 sample of its impulse.
bool runMidiTiming() {
	const std::string name = "test." + std::to_string(getpid()) + ".midi";
	rb::Sender tx;
	rb::Receiver rx;
	rb::MidiRing ring;
	const double pRate = 48000, pTrue = pRate * (1 + 150e-6), cRate = 48000;
	const int64_t t0 = 1'000'000'000;
	auto ns = [&](double t) { return t0 + int64_t(t * 1e9); };
	if (tx.open(name, 2, pRate, ns(0)) != rb::Sender::Status::Ok || !rx.open(name) ||
	    !ring.open(name + ".events")) {
		std::printf("FAIL midi timing: cannot open\n");
		return false;
	}
	rx.setMarginMs(1.5);
	rb::MidiRing::Cursor cur;
	ring.start(cur);
	std::mt19937 rng(77);
	const int pB = 128, cB = 256;
	std::vector<float> l(pB), r(pB, 0.f);
	int64_t pk = 0, ck = 0, cFrame = 0;
	uint64_t nextEvent = 9600;  // producer frame of the next event (every ~0.2 s, random offset)
	std::vector<int64_t> fired, peaks;
	float prev2 = 0, prev1 = 0;
	const double secs = 30, settle = 10;
	for (;;) {
		const double tp = double(pk) * pB / pTrue, tc = double(ck) * cB / cRate;
		if (std::min(tp, tc) > secs) break;
		if (tp <= tc) {
			const uint64_t f0 = tx.nextFrame();
			std::fill(l.begin(), l.end(), 0.f);
			while (nextEvent < f0 + pB) {
				l[size_t(nextEvent - f0)] = 1.f;
				rb::MidiEvent e{nextEvent, tx.token(), 0.0, 0x90, 60, 100, 0, 0};
				ring.push(e);
				nextEvent += 9600 + std::uniform_int_distribution<int>(0, 127)(rng);
			}
			const float* in[2] = {l.data(), r.data()};
			tx.write(in, 2, pB, ns(tp));
			++pk;
		} else {
			const int64_t now = ns(tc);
			for (int i = 0; i < cB; ++i, ++cFrame) {
				float a = 0, b = 0;
				float* out[2] = {&a, &b};
				rx.process(out, 2, 1, cRate, now + i * 300);
				double pos, rate;
				if (rx.blockSource(pos, rate)) {
					rb::MidiEvent e;
					while (ring.peek(cur, e) && double(e.frame) <= pos + 0.5) {
						if (e.token == rx.producerToken() && tc > settle) fired.push_back(cFrame);
						++cur.at;
					}
				}
				// impulse peak: the previous sample is a local maximum above 0.5
				if (tc > settle && prev1 > 0.5f && prev1 >= prev2 && prev1 > a) peaks.push_back(cFrame - 1);
				prev2 = prev1;
				prev1 = a;
			}
			++ck;
		}
	}
	int matched = 0, worst = 0;
	for (int64_t f : fired) {
		int best = 1 << 30;
		for (int64_t q : peaks) best = std::min<int>(best, int(std::llabs(q - f)));
		if (best <= 1) ++matched;
		worst = std::max(worst, best);
	}
	const bool ok = fired.size() > 90 && matched == int(fired.size()) && peaks.size() >= fired.size();
	std::printf("%-4s %-31s %zu events, %d within 1 sample of their audio impulse, worst %d samples\n",
	            ok ? "ok" : "FAIL", "midi events vs audio, +150 ppm", fired.size(), matched, worst);
	return ok;
}

// rb::ClockEdge: a 145 BPM beat line at 48 kHz; counts rising edges between two beats.
// `runFrom`: the beat at which the clock first sees run (a late start announcement);
// `jumpAt`/`jumpTo`: the beat moves to `jumpTo` once it passes `jumpAt`;
// `rateAt`/`rate2`: the rate changes there.
struct EdgeRun {
	double rate = 32, beats = 4, runFrom = 0, jumpAt = -1, jumpTo = 0, rateAt = -1, rate2 = 0;
};
std::vector<double> clockEdges(const EdgeRun& e) {
	const double sr = 48000, bps = 145.0 / 60.0;
	rb::ClockEdge c;
	std::vector<double> edges;
	bool prev = false, jumped = false;
	double off = 0;
	for (int64_t n = -480; ; ++n) {
		double beat = n / sr * bps + off;
		if (e.jumpAt >= 0 && !jumped && beat >= e.jumpAt) jumped = true, off += e.jumpTo - beat, beat = e.jumpTo;
		if (beat >= e.beats && (jumped || e.jumpAt < 0)) break;
		const double rate = e.rateAt >= 0 && beat >= e.rateAt ? e.rate2 : e.rate;
		const bool g = c.process(beat, beat >= e.runFrom, rate, 1 / sr);
		if (g && !prev) edges.push_back(beat);
		prev = g;
	}
	return edges;
}

bool runClockEdge() {
	bool all = true;
	auto report = [&](const char* name, bool ok, const std::string& detail) {
		std::printf("%-4s %-31s %s\n", ok ? "ok" : "FAIL", name, detail.c_str());
		all = all && ok;
	};
	{  // steady x32: one edge per tick, on time (within a sample)
		const std::vector<double> ed = clockEdges({});
		double worst = 0;
		for (size_t k = 0; k < ed.size(); ++k) worst = std::max(worst, std::fabs(ed[k] - k / 32.0));
		const double worstMs = worst / (145.0 / 60.0) * 1000;
		report("clock x32, 4 beats", ed.size() == 128 && worstMs < 0.03,
		       std::to_string(ed.size()) + " edges (want 128), worst " + std::to_string(worstMs) + " ms");
	}
	{  // start announced 20 ms late (0.048 beat = 1.5 ticks at x32): skipped ticks burst in
		EdgeRun e;
		e.runFrom = 0.048, e.beats = 2;
		const std::vector<double> ed = clockEdges(e);
		const bool onTime = ed.size() > 3 && std::fabs(ed[3] - 3 / 32.0) < 1e-3;
		report("clock x32, start 20 ms late", ed.size() == 64 && onTime,
		       std::to_string(ed.size()) + " edges in 2 beats (want 64), 4th on its tick: " + (onTime ? "yes" : "no"));
	}
	{  // divide: every 4 beats, on beats 0 and 4
		EdgeRun e;
		e.rate = 0.25, e.beats = 8;
		const std::vector<double> ed = clockEdges(e);
		report("clock /4, 8 beats", ed.size() == 2 && ed[0] < 1e-3 && std::fabs(ed[1] - 4) < 1e-3,
		       std::to_string(ed.size()) + " edges (want 2, on beats 0 and 4)");
	}
	{  // start mid-beat (beat 2.6): no burst, next tick on time
		EdgeRun e;
		e.rate = 4, e.runFrom = 2.6;
		const std::vector<double> ed = clockEdges(e);
		report("clock x4, start mid-beat", ed.size() == 5 && std::fabs(ed[0] - 2.75) < 1e-3,
		       std::to_string(ed.size()) + " edges (want 5, first on 2.75)");
	}
	{  // rate change x4 -> x8 at beat 1.1: no extra edge, then x8 ticks
		EdgeRun e;
		e.rate = 4, e.beats = 2, e.rateAt = 1.1, e.rate2 = 8;
		const std::vector<double> ed = clockEdges(e);
		report("clock x4 -> x8 at beat 1.1", ed.size() == 12, std::to_string(ed.size()) + " edges (want 5 + 7: x8 ticks from 1.125)");
	}
	{  // a peer nudges the timeline back 0.01 beat at x32: no tick twice
		EdgeRun e;
		e.jumpAt = 1.505, e.jumpTo = 1.495, e.beats = 2;
		const std::vector<double> ed = clockEdges(e);
		report("clock x32, nudge back 0.01 beat", ed.size() == 64, std::to_string(ed.size()) + " edges (want 64)");
	}
	{  // relocate back to beat 0 at beat 3: counts from 0 again
		EdgeRun e;
		e.rate = 1, e.jumpAt = 3.0005, e.jumpTo = 0, e.beats = 2;
		const std::vector<double> ed = clockEdges(e);
		report("clock x1, relocate 3 -> 0", ed.size() == 6, std::to_string(ed.size()) + " edges (want 4 + 2)");
	}
	return all;
}

}  // namespace

int main() {
	const Scenario scenarios[] = {
	    // name                          prodSR  consSR  pPpm  cPpm  pB   cB   pPS    cPS    jit   margin secs restart
	    {"same clock, 256/128",           48000, 48000, 0,    0,    256, 128, false, false, 0.0,  1.5,  30, -1},
	    {"+200 ppm, Rack per-sample send", 48000, 48000, 200,  0,    256, 128, true,  false, 0.05, 1.5,  40, -1},
	    {"-500 ppm, 64 vs 512, jitter",   48000, 48000, 0,    500,  64,  512, false, false, 0.3,  1.5,  40, -1},
	    {"-500 ppm, 512/512",             48000, 48000, 0,    500,  512, 512, false, false, 0.1,  1.5,  40, -1},
	    {"44.1k -> 48k, +80 ppm",         44100, 48000, 80,   0,    128, 256, false, false, 0.1,  1.5,  40, -1},
	    {"48k -> 44.1k, -60 ppm",         48000, 44100, -60,  0,    256, 128, false, false, 0.1,  1.5,  40, -1},
	    {"Live -> Rack per-sample recv",  48000, 48000, -150, 0,    128, 256, false, true,  0.1,  1.5,  40, -1},
	    {"producer restart at 15 s",      48000, 48000, 100,  0,    256, 256, true,  false, 0.1,  1.5,  40, 15},
	    {"tight: 64/64",                  48000, 48000, 50,   0,    64,  64,  false, false, 0.05, 0.5,  30, -1},
	};
	int failed = 0, i = 0;
	for (const Scenario& sc : scenarios) {
		Result r = run(sc, i++);
		std::printf("%-4s %-31s THD+N %6.1f dB  pitch %+5.2f ppm  wobble %5.2f ppm  corr %+8.2f (want %+8.2f)  latency %5.2f ms (floor %5.2f)  margin %5.2f ms  underruns %u (late %u)\n",
		            r.ok ? "ok" : "FAIL", sc.name, r.thdnDb, r.pitchPpm, r.wobblePpm, r.corrPpm, r.wantPpm,
		            r.latencyMs, r.floorMs, r.marginMs, r.underruns, r.lateUnderruns);
		if (!r.ok) ++failed;
	}
	++i;
	if (!runChannelOffset()) ++failed;

	// Sync compensation. Rack's blocks are per-sample SEND bursts; the DAW's blocks are
	// whole. The host output delay is calibrated so the total lateness before
	// compensation is `truthMs` (a short run with AUTO off measures the bridge's part).
	const SyncScenario syncs[] = {
	    // name                          truth rackB liveB rJit  lJit  ppm   margin secs tempoAt to    stop  start
	    {"sync 5 ms, 64/64",              5.0,  64,   64,   0.05, 0.05, 50,   0.5,   30,  -1,     0,    -1,   -1},
	    {"sync 12 ms, 256/128",           12.0, 256,  128,  0.05, 0.05, 200,  1.5,   30,  -1,     0,    -1,   -1},
	    {"sync 30 ms, 64 vs 512, jitter", 30.0, 64,   512,  0.05, 0.3,  0,    1.5,   30,  -1,     0,    -1,   -1},
	    {"sync 12 ms, tempo + stop/start", 12.0, 256, 128,  0.05, 0.05, 200,  1.5,   48,  28,     97.5, 34,   37},
	};
	int si = 100;
	for (const SyncScenario& sc : syncs) {
		const SyncResult cal = runSync(sc, si, 0.0, false, 4.0);
		const double base = cal.truthStart;
		const double delay = std::max(0.0, sc.truthMs - base);
		const SyncResult r = runSync(sc, si++, delay, true, sc.seconds);
		++i;
		std::printf("%-4s %-31s D %5.2f ms: truth %6.2f measured %6.2f (err %+6.3f)  converged %5.2f s  overshoot %4.2f ms  "
		            "slew max %4.2f ms/s  end: auto %6.2f ms, truth %+5.2f (err %+6.3f)",
		            r.ok ? "ok" : "FAIL", sc.name, delay, r.truthStart, r.measuredStart, r.errStart, r.convSec,
		            r.overshootMs, r.maxSlew, r.offsetEnd, r.truthEnd, r.errEnd);
		if (sc.tempoAt >= 0 || sc.stopAt >= 0)
			std::printf("\n     after tempo change/restart: |truth| <= %4.2f ms once settled, auto moved %4.2f ms, "
			            "tempo-change transient %4.2f ms (first 100 ms)",
			            r.worstAfterEvents, r.autoMoveAfterEvents, r.transientMs);
		std::printf("\n");
		if (!r.ok) ++failed;
	}
	++i;
	if (!runSyncFields()) ++failed;
	++i;
	if (!runSyncNoLink()) ++failed;
	++i;
	if (!runClockEdge()) ++failed;
	++i;
	if (!runMidiTiming()) ++failed;
	++i;
	if (!runMidiVoice()) ++failed;
	std::printf("%d/%d scenarios passed\n", i - failed, i);
	return failed ? 1 : 0;
}
