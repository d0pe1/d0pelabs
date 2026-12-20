// linkpeer: an Ableton Link test peer for the rackbridge LINK module.
// SPDX-License-Identifier: GPL-3.0-or-later
//
//   linkpeer [--bpm 128] [--secs 30] [--bus N] [--ppqn 4] [--quantum 4] [--ref-ch N] [--force]
//
//   --ref-ch N: also compares each channel-1 rising edge with the latest channel-N edge in the
//   same stream, in frames (exact: host timing cancels), e.g. a sequencer trigger vs LINK CLOCK.
//
// 1. Safety: before joining Link it listens passively (no Link instance, receive
//    only) to the Link discovery multicast group, 224.76.78.75 / ff12::8080 port 20808,
//    for 3 s. Any packet means another Link peer is up (e.g. a production Live
//    session), whose tempo this test would change, so it refuses unless --force.
// 2. Joins Link, waits for a peer (the module under test), then sets --bpm. It aborts
//    if more than one peer appears.
// 3. With --bus, it reads that rbcore stream RAW (no resampling), as written by a
//    Rack SEND whose inputs are LINK's outputs: 1 CLOCK, 2 RESET, 3 RUN, 4 BEAT,
//    5 BAR, 6 BPM (stream units x 5 = volts). It timestamps each frame from the
//    producer's write time and its position in the host block, then reports the
//    clock rate, the BPM CV, and how far each clock / reset rising edge is from
//    the peer's own beat grid, in ms.
//
// Build (MSYS2 MINGW64, from the repo root):
//   g++ -std=c++17 -O2 -Icore/include -Ithird_party/link/include
//       -isystem third_party/link/modules/asio-standalone/include
//       -DLINK_PLATFORM_WINDOWS=1 -DINCL_EXTRA_HTON_FUNCTIONS=1 -D_WIN32_WINNT=0x0601
//       -DASIO_STANDALONE=1 -DASIO_NO_TYPEID=1 -Wno-multichar
//       tools/linkpeer.cpp -o build/linkpeer.exe -static -lws2_32 -liphlpapi -lwinmm -ladvapi32
#include <ableton/Link.hpp>
#include <rb/stream.hpp>

#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>

#include <algorithm>
#include <map>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

namespace {

struct Opts {
	double bpm = 128, secs = 30;
	int bus = 0, ppqn = 4;
	double quantum = 4;
	bool force = false;
	int refCh = 0;  // --ref-ch N (1-based): also compare channel 1's edges with this channel's, in frames
};

// Passive listen on the Link discovery group. Returns the number of packets seen.
int listenForLinkTraffic(double seconds) {
	WSADATA wsa;
	WSAStartup(MAKEWORD(2, 2), &wsa);
	std::vector<SOCKET> socks;
	int joined = 0;

	ULONG size = 1 << 16;
	std::vector<char> buf(size);
	auto* aa = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data());
	if (GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr, aa, &size) != NO_ERROR)
		aa = nullptr;

	SOCKET s4 = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	if (s4 != INVALID_SOCKET) {
		BOOL on = TRUE;
		setsockopt(s4, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&on), sizeof(on));
		sockaddr_in a{};
		a.sin_family = AF_INET;
		a.sin_port = htons(20808);
		a.sin_addr.s_addr = htonl(INADDR_ANY);
		if (bind(s4, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == 0) {
			for (auto* p = aa; p; p = p->Next)
				for (auto* u = p->FirstUnicastAddress; u; u = u->Next) {
					if (u->Address.lpSockaddr->sa_family != AF_INET) continue;
					ip_mreq m{};
					inet_pton(AF_INET, "224.76.78.75", &m.imr_multiaddr);
					m.imr_interface = reinterpret_cast<sockaddr_in*>(u->Address.lpSockaddr)->sin_addr;
					if (setsockopt(s4, IPPROTO_IP, IP_ADD_MEMBERSHIP, reinterpret_cast<const char*>(&m), sizeof(m)) == 0)
						++joined;
				}
			socks.push_back(s4);
		} else {
			std::printf("warning: cannot bind udp/20808 (v4): %d\n", WSAGetLastError());
			closesocket(s4);
		}
	}
	SOCKET s6 = socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
	if (s6 != INVALID_SOCKET) {
		BOOL on = TRUE;
		setsockopt(s6, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&on), sizeof(on));
		sockaddr_in6 a{};
		a.sin6_family = AF_INET6;
		a.sin6_port = htons(20808);
		a.sin6_addr = in6addr_any;
		if (bind(s6, reinterpret_cast<sockaddr*>(&a), sizeof(a)) == 0) {
			for (auto* p = aa; p; p = p->Next) {
				if (!p->Ipv6IfIndex) continue;
				ipv6_mreq m{};
				inet_pton(AF_INET6, "ff12::8080", &m.ipv6mr_multiaddr);
				m.ipv6mr_interface = p->Ipv6IfIndex;
				if (setsockopt(s6, IPPROTO_IPV6, IPV6_ADD_MEMBERSHIP, reinterpret_cast<const char*>(&m), sizeof(m)) == 0)
					++joined;
			}
			socks.push_back(s6);
		} else {
			closesocket(s6);
		}
	}
	std::printf("safety check: listening on %d multicast memberships for %.0f s ...\n", joined, seconds);
	if (joined == 0) {
		std::printf("safety check: could not join the Link group; cannot prove the network is quiet\n");
		for (SOCKET s : socks) closesocket(s);
		return -1;
	}
	int packets = 0;
	const int64_t end = rb::nowNs() + int64_t(seconds * 1e9);
	while (rb::nowNs() < end) {
		fd_set fds;
		FD_ZERO(&fds);
		for (SOCKET s : socks) FD_SET(s, &fds);
		timeval tv{0, 100000};
		if (select(0, &fds, nullptr, nullptr, &tv) > 0) {
			for (SOCKET s : socks) {
				if (!FD_ISSET(s, &fds)) continue;
				char pkt[2048];
				sockaddr_storage from{};
				int fl = sizeof(from);
				int n = recvfrom(s, pkt, sizeof(pkt), 0, reinterpret_cast<sockaddr*>(&from), &fl);
				if (n > 0) {
					char host[INET6_ADDRSTRLEN] = "?";
					getnameinfo(reinterpret_cast<sockaddr*>(&from), fl, host, sizeof(host), nullptr, 0, NI_NUMERICHOST);
					if (packets < 5) std::printf("  Link packet from %s (%d bytes)\n", host, n);
					++packets;
				}
			}
		}
	}
	for (SOCKET s : socks) closesocket(s);
	return packets;
}

struct Stat {
	std::vector<double> v;
	void add(double x) { v.push_back(x); }
	double mean() const {
		double s = 0;
		for (double x : v) s += x;
		return v.empty() ? 0 : s / v.size();
	}
	double sd() const {
		double m = mean(), s = 0;
		for (double x : v) s += (x - m) * (x - m);
		return v.size() < 2 ? 0 : std::sqrt(s / (v.size() - 1));
	}
	double maxAbs() const {
		double m = 0;
		for (double x : v) m = std::max(m, std::fabs(x));
		return m;
	}
};

}  // namespace

int main(int argc, char** argv) {
	Opts o;
	for (int i = 1; i < argc; ++i) {
		std::string a = argv[i];
		auto next = [&]() { return i + 1 < argc ? std::atof(argv[++i]) : 0.0; };
		if (a == "--bpm") o.bpm = next();
		else if (a == "--secs") o.secs = next();
		else if (a == "--bus") o.bus = int(next());
		else if (a == "--ppqn") o.ppqn = int(next());
		else if (a == "--quantum") o.quantum = next();
		else if (a == "--force") o.force = true;
		else if (a == "--ref-ch") o.refCh = int(next());
		else {
			std::fprintf(stderr, "usage: linkpeer [--bpm 128] [--secs 30] [--bus N] [--ppqn 4] [--quantum 4] [--ref-ch N] [--force]\n");
			return 2;
		}
	}
	std::setvbuf(stdout, nullptr, _IONBF, 0);

	if (!o.force) {
		int seen = listenForLinkTraffic(3.0);
		if (seen != 0) {
			std::printf("ABORT: %s. Another Link peer may be running (e.g. Live); not joining.\n",
			            seen < 0 ? "network not checked" : "Link traffic seen");
			return 3;
		}
		std::printf("safety check: no Link traffic, network is quiet\n");
	}

	ableton::Link link(o.bpm);
	link.enable(true);
	std::printf("joined Link at %.2f BPM; waiting for a peer ...\n", o.bpm);
	const int64_t waitEnd = rb::nowNs() + 60'000'000'000LL;
	while (link.numPeers() == 0 && rb::nowNs() < waitEnd) std::this_thread::sleep_for(std::chrono::milliseconds(20));
	if (link.numPeers() == 0) {
		std::printf("ABORT: no peer within 60 s\n");
		return 4;
	}
	if (link.numPeers() > 1) {
		link.enable(false);
		std::printf("ABORT: %zu peers (expected only the module under test)\n", link.numPeers());
		return 3;
	}
	{
		auto st = link.captureAppSessionState();
		std::printf("peer joined; session tempo %.3f BPM; setting %.3f BPM\n", st.tempo(), o.bpm);
		st.setTempo(o.bpm, link.clock().micros());
		link.commitAppSessionState(st);
	}

	// Link time (QPC micros) minus rbcore time (steady_clock ns / 1000), smallest-gap sample.
	double clockOffsetUs = 0;
	{
		int64_t bestGap = INT64_MAX;
		for (int i = 0; i < 200; ++i) {
			int64_t a = rb::nowNs();
			int64_t l = link.clock().micros().count();
			int64_t b = rb::nowNs();
			if (b - a < bestGap) {
				bestGap = b - a;
				clockOffsetUs = double(l) - (double(a) + double(b)) / 2e3;
			}
		}
	}

	rb::Stream stream;
	if (o.bus > 0) {
		const std::string name = rb::busStreamName(rb::Dir::ToLive, o.bus);  // what Rack's SEND writes
		if (!stream.open(name)) {
			std::printf("ABORT: cannot open stream %s\n", name.c_str());
			return 5;
		}
		std::printf("reading %s raw\n", name.c_str());
	}

	// settle 2 s, then measure
	std::this_thread::sleep_for(std::chrono::seconds(2));

	Stat clockErrMs, clockErrIdealMs, resetErrMs, bpmCv;
	std::vector<std::pair<uint64_t, double>> blockStarts;  // (frame, ns) of each observed host block
	uint64_t clockEdges = 0, resetEdges = 0, frames = 0;
	float prevClock = 0, prevReset = 0;
	bool primed = false;  // the first frame read only sets the previous levels (it is mid-gate, not an edge)
	uint64_t r = 0;
	int64_t lastPt = 0;
	uint64_t blockFrame = 0;
	double blockNs = 0;
	double rate = 0;
	bool haveStream = stream.isOpen();
	struct Edge {
		uint64_t frame;
		double rawNs;
		bool reset;
	};
	std::vector<Edge> edges;
	std::vector<uint64_t> refEdges;  // --ref-ch rising edges, stream frames
	float prevRef = 0;
	if (haveStream) r = stream.header()->writePos.load(std::memory_order_acquire);

	const int64_t t0 = rb::nowNs();
	const int64_t tEnd = t0 + int64_t(o.secs * 1e9);
	int64_t nextReport = t0 + 1'000'000'000;
	uint64_t firstFrame = r;
	while (rb::nowNs() < tEnd) {
		if (link.numPeers() > 1) {
			link.enable(false);
			std::printf("ABORT: a second peer appeared; left the session\n");
			return 3;
		}
		if (haveStream) {
			rb::StreamHeader* h = stream.header();
			uint64_t w = h->writePos.load(std::memory_order_acquire);
			if (w != r) {
				const int64_t pt = h->producerNs.load(std::memory_order_relaxed);
				rate = h->sampleRate.load(std::memory_order_relaxed);
				const uint32_t ch = h->channels.load(std::memory_order_relaxed);
				if (w - r > rb::kCapacity / 2) r = w - 1;  // fell behind: skip
				if (lastPt == 0 || pt - lastPt > 250'000) {  // a new host block starts at frame r
					blockFrame = r;
					blockNs = double(pt);
					blockStarts.push_back({r, double(pt)});
				}
				lastPt = pt;
				for (; r < w; ++r) {
					const float* f = stream.data() + size_t(r & rb::kMask) * rb::kMaxChannels;
					const float clk = ch > 0 ? f[0] * 5.f : 0.f, rst = ch > 1 ? f[1] * 5.f : 0.f;
					const double tNs = blockNs + double(r - blockFrame) * 1e9 / rate;
					if (primed && clk > 1.f && prevClock <= 1.f) edges.push_back({r, tNs, false});
					if (primed && rst > 1.f && prevReset <= 1.f) edges.push_back({r, tNs, true});
					if (o.refCh > 0 && uint32_t(o.refCh) <= ch) {
						const float ref = f[o.refCh - 1] * 5.f;
						if (primed && ref > 1.f && prevRef <= 1.f) refEdges.push_back(r);
						prevRef = ref;
					}
					prevClock = clk;
					prevReset = rst;
					primed = true;
					if (ch > 5) bpmCv.add(f[5] * 5.f);
					++frames;
				}
			}
		} else {
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
		}
		if (rb::nowNs() >= nextReport) {
			nextReport += 1'000'000'000;
			auto st = link.captureAppSessionState();
			std::printf("t=%4.1fs peers %zu tempo %.3f beat %.2f frames %llu\n", (rb::nowNs() - t0) / 1e9, link.numPeers(),
			            st.tempo(), st.beatAtTime(link.clock().micros(), o.quantum), (unsigned long long)frames);
		}
	}

	auto st = link.captureAppSessionState();
	const double tempo = st.tempo();
	const double msPerBeat = 60000.0 / tempo;
	std::printf("\nsession tempo %.3f BPM, peers %zu\n", tempo, link.numPeers());
	if (!haveStream || frames == 0 || rate <= 0) {
		std::printf("no stream data analysed\n");
		return haveStream ? 6 : 0;
	}

	// Ideal schedule of the producer's host: rackhost renders block k when it is due, so
	// observed starts are only ever late. Lower envelope of (start - frame/rate) = on time.
	double idealOffNs = 1e300;
	for (auto& b : blockStarts) idealOffNs = std::min(idealOffNs, b.second - double(b.first) * 1e9 / rate);
	Stat lateness;
	for (auto& b : blockStarts) lateness.add((b.second - double(b.first) * 1e9 / rate - idealOffNs) / 1e6);

	auto errMs = [&](double tNs, double unitBeats) {
		const double tUs = tNs / 1e3 + clockOffsetUs;
		const double whole = std::floor(tUs);
		const double beat = st.beatAtTime(std::chrono::microseconds(int64_t(whole)), o.quantum) +
		                    (tUs - whole) * tempo / 60e6;
		const double u = beat / unitBeats;
		return (u - std::round(u)) * unitBeats * msPerBeat;
	};
	for (auto& e : edges) {
		const double idealNs = idealOffNs + double(e.frame) * 1e9 / rate;
		if (e.reset) {
			++resetEdges;
			resetErrMs.add(errMs(e.rawNs, o.quantum));
		} else {
			++clockEdges;
			clockErrMs.add(errMs(e.rawNs, 1.0 / o.ppqn));
			clockErrIdealMs.add(errMs(idealNs, 1.0 / o.ppqn));
			const double ei = clockErrIdealMs.v.back();
			if (std::fabs(ei) > 5.0)
				std::printf("  outlier: clock edge at %.3f s (stream time): %+.3f ms vs ideal, %+.3f ms vs observed\n",
				            double(e.frame - firstFrame) / rate, ei, clockErrMs.v.back());
		}
	}
	const double secs = double(frames) / rate;
	const double cv = bpmCv.mean();
	std::printf("stream: %llu frames = %.2f s at %.0f Hz, %zu host blocks, block lateness mean %.3f ms max %.3f ms\n",
	            (unsigned long long)frames, secs, rate, blockStarts.size(), lateness.mean(), lateness.maxAbs());
	std::printf("BPM CV: %.5f V -> %.3f BPM (expected %.5f V)\n", cv, 120.0 * std::pow(2.0, cv),
	            std::log2(tempo / 120.0));
	// Rate from the first to the last clock edge, in stream frames (the producer's sample clock).
	uint64_t f0 = 0, f1 = 0;
	for (auto& e : edges)
		if (!e.reset) {
			if (!f0) f0 = e.frame;
			f1 = e.frame;
		}
	const double expect = tempo / 60.0 * o.ppqn;
	const double edgeRate = f1 > f0 ? double(clockEdges - 1) * rate / double(f1 - f0) : 0;
	std::printf("clock: %llu rising edges; %.4f /s first..last edge (expected %.4f /s at %d PPQN, %+.0f ppm)\n",
	            (unsigned long long)clockEdges, edgeRate, expect, o.ppqn, (edgeRate / expect - 1) * 1e6);
	std::printf("clock edge vs peer grid (block-observed time): mean %+.3f ms, sd %.3f ms, max |%.3f| ms\n",
	            clockErrMs.mean(), clockErrMs.sd(), clockErrMs.maxAbs());
	std::printf("clock edge vs peer grid (ideal host schedule): mean %+.3f ms, sd %.3f ms, max |%.3f| ms\n",
	            clockErrIdealMs.mean(), clockErrIdealMs.sd(), clockErrIdealMs.maxAbs());
	std::printf("reset: %llu edges, vs bar starts: mean %+.3f ms, max |%.3f| ms\n", (unsigned long long)resetEdges,
	            resetErrMs.mean(), resetErrMs.maxAbs());
	if (o.refCh > 0) {
		// Same stream, same sample clock: host timing cancels, so this is exact to the frame.
		// Channel 1 edge minus the nearest channel-N edge at or before it (frames).
		Stat d;
		std::map<int64_t, int> hist;
		size_t j = 0;
		uint64_t unmatched = 0;
		for (auto& e : edges) {
			if (e.reset) continue;
			while (j + 1 < refEdges.size() && refEdges[j + 1] <= e.frame) ++j;
			if (refEdges.empty() || refEdges[j] > e.frame || e.frame - refEdges[j] > uint64_t(rate / 10)) {
				++unmatched;
				continue;
			}
			const int64_t df = int64_t(e.frame - refEdges[j]);
			d.add(double(df));
			++hist[df];
		}
		std::printf("ch1 edge - ch%d edge (same stream): %zu pairs, %llu unmatched, mean %+.3f frames, min %+.0f, max %+.0f\n",
		            o.refCh, d.v.size(), (unsigned long long)unmatched, d.mean(),
		            d.v.empty() ? 0.0 : *std::min_element(d.v.begin(), d.v.end()),
		            d.v.empty() ? 0.0 : *std::max_element(d.v.begin(), d.v.end()));
		for (auto& [k, n] : hist) std::printf("  %+lld frames: %d\n", (long long)k, n);
	}
	(void)firstFrame;
	return 0;
}
