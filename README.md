# rackbridge

Audio and clock between VCV Rack standalone and Ableton Live on one Windows machine,
with no multi-client ASIO driver. Each program keeps its own audio device. Audio
travels through shared memory, with drift-compensating resampling. GPLv3.

- `core/include/rb/` — `rbcore`, header-only C++17. Contains the shared-memory stream
  (`stream.hpp`), the Sender, and the Receiver with its ASRC and drift controller
  (`receiver.hpp`).
- `rack/` — VCV Rack plugin: LINK (Ableton Link clock), SEND, RECV.
- `vst3/` — VST3 plugins for Live: rackbridge Send / Receive.
- `docs/DESIGN.md` — how it works and why.
- `tools/tools.md` — the helper programs.

Streams are named `bus01` … `bus16`. A SEND on bus 3 in Rack is heard by every
Receive set to bus 3 in Live, and the other way round.

## Build and test the core

MSYS2 MINGW64:

```sh
g++ -std=c++17 -O2 -Icore/include core/test/test_core.cpp -o build/test_core.exe -static -ladvapi32
./build/test_core.exe
```
