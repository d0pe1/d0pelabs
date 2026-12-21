# rackbridge

Audio, MIDI and clock between **VCV Rack** (standalone) and a DAW on the same
computer, with each program on its own audio device. No multi-client ASIO driver,
virtual cable or loopback device: audio travels through shared memory, resampled
continuously so the two audio clocks can drift without clicks.

- **Audio both ways**: 16 buses each way, 16 channels per bus, about 5-20 ms.
- **MIDI into Rack**, stamped with the exact sample the DAW scheduled it on, so it
  is as tight as audio (no external MIDI path jitter).
- **Ableton Link clock** in Rack, with an automatic offset that puts Rack's beat on
  the DAW's audible grid.

**→ [The manual](docs/MANUAL.md)**: install, recipes, every module and plug-in,
troubleshooting.

## What's in it

| Part | Where | What |
| --- | --- | --- |
| Rack plugin | `src/`, `res/`, `plugin.json`, `Makefile` | **SEND**, **RECV** (audio), **VOICE** (MIDI → CV), **LINK** (Ableton Link clock) and its **CLOCKS** expander |
| VST3 plug-ins | `vst3/` | **rackbridge Receive**, **Send**, **MIDI**, **I/O** for the DAW |
| `rbcore` | `core/include/rb/` | Header-only C++17: the shared-memory stream, the resampler and drift controller, the Link timeline helpers. Reusable on its own. |
| Design notes | `docs/DESIGN.md` | How it works, why, and what was measured |
| Tools | `tools/` (see `tools/tools.md`) | Test and measurement programs used during development |

## Platforms

Developed and used on **Windows** with Ableton Live 12.

- The Rack plugin also builds and loads on **Linux** (checked on Ubuntu 24.04: no
  warnings, core tests pass, SEND/RECV/VOICE create their streams). **macOS** is
  untested.
- **LINK** and **CLOCKS** work with any Ableton Link app on any platform.
- **SEND**, **RECV** and **VOICE** need the VST3 side on the same machine. The VST3
  plug-ins are built for Windows only so far.

## Install

Rack plugin: from the VCV Library, or the `.vcvplugin` on the
[d0pe.labs release](https://github.com/d0pe1/d0pelabs/releases/latest). DAW plug-ins: the
`rackbridge.vst3` folder from the Windows bundle on the same release, into `C:\Program Files\Common Files\VST3\`.
Details in the [manual](docs/MANUAL.md#install).

## Build

Clone with the submodules (Ableton Link for the Rack plugin, the VST3 SDK for the
plug-ins):

```sh
git clone --recursive https://github.com/d0pe1/rackbridge.git
```

**Rack plugin** (Linux/macOS shell, or MSYS2 MINGW64 on Windows; needs the
[Rack SDK](https://vcvrack.com/manual/Building)):

```sh
make RACK_DIR=<path to Rack-SDK>          # build
make RACK_DIR=<path to Rack-SDK> dist     # dist/rackbridge-<version>-<platform>.vcvplugin
make RACK_DIR=<path to Rack-SDK> install  # into your Rack user folder
```

`make clean` deletes `build/`, which also holds the VST3 build below.

**VST3 plug-ins** (Windows, MSYS2 MINGW64 with CMake and Ninja):

```sh
cmake -S vst3 -B build/vst3 -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/vst3 --target rackbridge
# -> build/vst3/VST3/Release/rackbridge.vst3 (the SDK validator runs after each build)
```

**Core tests** (any C++17 compiler):

```sh
g++ -std=c++17 -O2 -Icore/include core/test/test_core.cpp -o build/test_core -static -ladvapi32   # Windows
g++ -std=c++17 -O2 -Icore/include core/test/test_core.cpp -o build/test_core -lpthread -lrt       # Linux
./build/test_core
```

They simulate two programs on drifting clocks (up to ±500 ppm, jittery block sizes,
restarts, overruns) and check lock time, ratio error, latency and THD+N, plus the
MIDI and clock paths. The VST3 plug-ins have an offline test host,
`tools/rbvst3host.cpp` (see `tools/tools.md`).

## Bugs and ideas

[Open an issue](https://github.com/d0pe1/rackbridge/issues/new/choose).

## License

GPL-3.0-or-later. Uses [Ableton Link](https://github.com/Ableton/link) (GPLv2 or
later) and the [VST3 SDK](https://github.com/steinbergmedia/vst3sdk) under its GPLv3
option. Ableton and Live are trademarks of Ableton AG, VST is a trademark of Steinberg Media
Technologies GmbH; rackbridge is not affiliated with either.
