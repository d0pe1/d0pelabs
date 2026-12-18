// linkwatch: a read-only Ableton Link observer. Logs every start/stop a peer
// announces: when it arrived, the time it is scheduled for, and where both fall
// in the bar. Never commits session state, so it cannot change the tempo or the
// transport of a running Live set.
// SPDX-License-Identifier: GPL-3.0-or-later
//
//   linkwatch [--secs 60] [--quantum 4]
//
// Build (MSYS2 MINGW64, from the repo root):
//   g++ -std=c++17 -O2 -Ithird_party/link/include
//       -isystem third_party/link/modules/asio-standalone/include
//       -DLINK_PLATFORM_WINDOWS=1 -DINCL_EXTRA_HTON_FUNCTIONS=1 -D_WIN32_WINNT=0x0601
//       -DASIO_STANDALONE=1 -DASIO_NO_TYPEID=1 -Wno-multichar
//       tools/linkwatch.cpp -o build/linkwatch.exe -static -lws2_32 -liphlpapi -lwinmm -ladvapi32
#include <ableton/Link.hpp>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

int main(int argc, char** argv) {
	double secs = 60, q = 4;
	for (int i = 1; i + 1 < argc; i++) {
		if (!std::strcmp(argv[i], "--secs")) secs = std::atof(argv[++i]);
		else if (!std::strcmp(argv[i], "--quantum")) q = std::atof(argv[++i]);
	}
	ableton::Link link(120.0);
	link.enableStartStopSync(true);
	link.enable(true);
	std::printf("linkwatch: observing for %.0f s, quantum %.0f (read-only)\n", secs, q);
	std::fflush(stdout);

	auto phaseOf = [&](double beat) {
		double p = std::fmod(beat, q);
		return p < 0 ? p + q : p;
	};
	bool havePrev = false, prevPlaying = false;
	long long prevSched = 0;
	std::size_t prevPeers = 0;
	const auto t0 = std::chrono::steady_clock::now();
	while (std::chrono::steady_clock::now() - t0 < std::chrono::duration<double>(secs)) {
		const auto now = link.clock().micros();
		const auto st = link.captureAppSessionState();
		const std::size_t peers = link.numPeers();
		if (peers != prevPeers) {
			std::printf("[%9.3f s] peers %zu, tempo %.2f\n", now.count() / 1e6, peers, st.tempo());
			prevPeers = peers;
		}
		const bool playing = st.isPlaying();
		const long long sched = st.timeForIsPlaying().count();
		if (!havePrev || playing != prevPlaying || sched != prevSched) {
			const double bNow = st.beatAtTime(now, q), bSched = st.beatAtTime(st.timeForIsPlaying(), q);
			std::printf("[%9.3f s] %s  scheduled %+8.1f ms from now | beat now %.3f (bar phase %.3f) | beat at scheduled %.3f (bar phase %.3f)\n",
			            now.count() / 1e6, playing ? "PLAYING" : "stopped", (sched - now.count()) / 1000.0, bNow,
			            phaseOf(bNow), bSched, phaseOf(bSched));
			std::fflush(stdout);
			havePrev = true;
			prevPlaying = playing;
			prevSched = sched;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(2));
	}
	link.enable(false);
	return 0;
}
