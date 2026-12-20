// wtscan: load every .wav under the given folders as an FDAM wavetable and
// report what fails, the frame counts, and how long loading takes.
// SPDX-License-Identifier: GPL-3.0-or-later
//
//   wtscan [--threads 4] FOLDER...
//
// Build (MSYS2 MINGW64, from the repo root):
//   g++ -std=c++17 -O2 -Idsp/include tools/wtscan.cpp -o build/wtscan.exe -static
#include <fdam/wavetable.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

int main(int argc, char** argv) {
	int threads = 4;  // CPU-bound: at most 4 workers on this machine
	std::vector<std::string> roots;
	for (int i = 1; i < argc; i++) {
		if (!std::strcmp(argv[i], "--threads") && i + 1 < argc) threads = std::max(1, std::min(4, std::atoi(argv[++i])));
		else roots.push_back(argv[i]);
	}
	std::vector<fs::path> files;
	for (const auto& r : roots) {
		std::error_code ec;
		for (auto it = fs::recursive_directory_iterator(fs::u8path(r), ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
			if (ec) break;
			if (it->is_regular_file()) {
				std::string ext = it->path().extension().u8string();
				for (char& c : ext) c = char(std::tolower((unsigned char)c));
				if (ext == ".wav") files.push_back(it->path());
			}
		}
	}
	std::printf("wtscan: %zu .wav files under %zu folder(s), %d threads\n", files.size(), roots.size(), threads);

	std::atomic<size_t> next{0};
	std::mutex m;
	std::map<std::string, int> errors;
	std::vector<std::string> failed;
	std::map<int, int> frameCounts;
	std::vector<double> ms;
	int nonFinite = 0;
	auto work = [&] {
		for (size_t i; (i = next++) < files.size();) {
			const std::string p = files[i].u8string();
			std::string err;
			const auto t0 = std::chrono::steady_clock::now();
			auto b = fdam::WavetableBank::fromWav(p, &err);
			const double t = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
			bool finite = true;
			if (b)
				for (int f = 0; f < b->frames() && finite; f++)
					for (int L = 0; L < fdam::WavetableBank::kLevels && finite; L++)
						for (int n = 0; n < 64 && finite; n++) finite = std::isfinite(b->sample(f, L, n / 64.f));
			std::lock_guard<std::mutex> lock(m);
			ms.push_back(t);
			if (!b) {
				errors[err]++;
				if (failed.size() < 20) failed.push_back(p + "  (" + err + ")");
			}
			else {
				frameCounts[b->frames() >= 64 ? 64 : b->frames() >= 16 ? 16 : b->frames() >= 2 ? 2 : 1]++;
				if (!finite) nonFinite++;
			}
		}
	};
	const auto t0 = std::chrono::steady_clock::now();
	std::vector<std::thread> pool;
	for (int i = 0; i < threads; i++) pool.emplace_back(work);
	for (auto& t : pool) t.join();
	const double total = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();

	std::sort(ms.begin(), ms.end());
	size_t ok = 0;
	for (auto& [k, v] : frameCounts) ok += size_t(v);
	std::printf("loaded %zu / %zu in %.1f s; non-finite samples in %d tables\n", ok, files.size(), total, nonFinite);
	std::printf("frames: 1: %d, 2-15: %d, 16-63: %d, 64 (incl. thinned): %d\n", frameCounts[1], frameCounts[2], frameCounts[16],
	            frameCounts[64]);
	if (!ms.empty())
		std::printf("load time per table: median %.1f ms, 95th %.1f ms, max %.1f ms\n", ms[ms.size() / 2], ms[ms.size() * 95 / 100],
		            ms.back());
	for (auto& [e, n] : errors) std::printf("failed: %d x %s\n", n, e.c_str());
	for (auto& f : failed) std::printf("  %s\n", f.c_str());
	return 0;
}
