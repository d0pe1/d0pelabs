// Windows only: create a virtual MIDI port (teVirtualMIDI, installed with loopMIDI; the
// user's loopMIDI ports are not touched) and play MIDI transport into whatever opens it:
// wait, Start, 24 ppqn clock at a tempo, a note-on, Stop. For testing MINOTAUR's MIDI input
// in Rack end to end (pick "MINOTAUR test" under right-click > MIDI input).
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Build (MSYS2 MINGW64): g++ -std=c++17 -O2 tools/midi_clock.cpp -o build/midi_clock -static
// Use: ./build/midi_clock [waitSeconds=10] [playSeconds=30] [bpm=120]
#include <windows.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

typedef void* (__cdecl* CreatePortEx2)(LPCWSTR, void*, void*, DWORD, DWORD);
typedef BOOL(__cdecl* SendData)(void*, const BYTE*, DWORD);
typedef void(__cdecl* ClosePort)(void*);

int main(int argc, char** argv) {
	const double wait = argc > 1 ? std::atof(argv[1]) : 10.0, play = argc > 2 ? std::atof(argv[2]) : 30.0;
	const double bpm = argc > 3 ? std::atof(argv[3]) : 120.0;
	HMODULE dll = LoadLibraryW(L"teVirtualMIDI64.dll");
	if (!dll) {
		std::fprintf(stderr, "teVirtualMIDI64.dll not found (comes with loopMIDI)\n");
		return 1;
	}
	auto create = reinterpret_cast<CreatePortEx2>(GetProcAddress(dll, "virtualMIDICreatePortEx2"));
	auto send = reinterpret_cast<SendData>(GetProcAddress(dll, "virtualMIDISendData"));
	auto close = reinterpret_cast<ClosePort>(GetProcAddress(dll, "virtualMIDIClosePort"));
	if (!create || !send || !close) return 1;
	void* port = create(L"MINOTAUR test", nullptr, nullptr, 512, 1 | 12); // PARSE_RX | INSTANTIATE_BOTH
	if (!port) {
		std::fprintf(stderr, "could not create the port\n");
		return 1;
	}
	std::printf("port \"MINOTAUR test\" open; Start in %.0f s\n", wait);
	std::fflush(stdout);
	std::this_thread::sleep_for(std::chrono::duration<double>(wait));
	const BYTE start = 0xFA, clock = 0xF8, stop = 0xFC, note[3] = {0x90, 67, 100};
	send(port, &start, 1);
	send(port, note, 3); // G4: root up a fifth (needs a scale on)
	std::printf("Start, clock at %.0f BPM for %.0f s\n", bpm, play);
	std::fflush(stdout);
	const auto t0 = std::chrono::steady_clock::now();
	const double tick = 60.0 / bpm / 24.0;
	long n = 0;
	for (;;) {
		const auto due = t0 + std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(tick * double(n)));
		std::this_thread::sleep_until(due);
		if (tick * double(n) >= play) break;
		send(port, &clock, 1);
		n++;
	}
	send(port, &stop, 1);
	std::printf("Stop after %ld clocks\n", n);
	std::this_thread::sleep_for(std::chrono::seconds(2));
	close(port);
	return 0;
}
