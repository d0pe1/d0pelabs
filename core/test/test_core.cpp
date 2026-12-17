// rackbridge core tests: two virtual audio clocks sharing one stream.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Each scenario runs a producer and a consumer on independent simulated clocks
// (nominal rate, ppm offset, block size, timestamp jitter) through a real named
// stream, then checks: no underruns once settled, the rate correction matches the
// true clock ratio, latency stays near the floor the block sizes allow, and a sine
// survives the bridge (THD+N in 100 ms windows, pitch error and wobble).

#include <rb/receiver.hpp>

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
	std::printf("%d/%d scenarios passed\n", i - failed, i);
	return failed ? 1 : 0;
}
