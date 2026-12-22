# d0pe.labs VCV Rack 2 plugin: FDAM, MINOTAUR, RACKTRAVOX, MAMA64, SUBMARINICON, GROOVER and the rackbridge modules.
# Build (Linux/macOS shell, or MSYS2 MINGW64 on Windows), after
# `git submodule update --init --recursive rackbridge/third_party/link`:
#   make RACK_DIR=<path to Rack-SDK>          # build
#   make RACK_DIR=<path to Rack-SDK> dist     # .vcvplugin package in dist/
# Each module family keeps its own DSP, tests and tools in its folder (fdam/, minotaur/,
# racktravox/, mama64/, submarinicon/, groover/, rackbridge/; rackbridge's VST3 plug-ins for the DAW build with CMake from rackbridge/vst3/).
# The shared plugin code (init, panel text) is in src/.
RACK_DIR ?= ../..

FLAGS += -Isrc -Ifdam/dsp/include -Iminotaur/dsp/include -Iminotaur/src -Iracktravox/dsp/include -Imama64/dsp/include -Isubmarinicon/dsp/include -Igroover/dsp/include -Irackbridge/src -Irackbridge/core/include

# rackbridge: Ableton Link (header-only) and its bundled standalone Asio, configured the way
# Link's cmake_include/ConfigureAbletonLink.cmake + ConfigureAsioStandalone.cmake do.
LINK_DIR := rackbridge/third_party/link
FLAGS += -I$(LINK_DIR)/include -isystem $(LINK_DIR)/modules/asio-standalone/include
FLAGS += -DASIO_STANDALONE=1 -DASIO_NO_TYPEID=1 -DASIO_VERSION_NAMESPACE=link_asio_1_38_2

# C++17 for all. compile.mk appends -std=c++11 after our CXXFLAGS but EXTRA_CXXFLAGS after that.
EXTRA_CXXFLAGS += -std=c++17 -Wno-multichar -Wno-unknown-pragmas

SOURCES += $(wildcard src/*.cpp)
SOURCES += fdam/src/Fdam.cpp
SOURCES += minotaur/src/Minotaur.cpp
SOURCES += racktravox/src/Racktravox.cpp
SOURCES += mama64/src/Mama64.cpp
SOURCES += submarinicon/src/Submarinicon.cpp
SOURCES += groover/src/Groover.cpp
SOURCES += $(wildcard rackbridge/src/*.cpp)

DISTRIBUTABLES += fdam/res
DISTRIBUTABLES += minotaur/res
DISTRIBUTABLES += racktravox/res
DISTRIBUTABLES += mama64/res
DISTRIBUTABLES += submarinicon/res
DISTRIBUTABLES += groover/res
DISTRIBUTABLES += rackbridge/res
DISTRIBUTABLES += presets
DISTRIBUTABLES += LICENSE

include $(RACK_DIR)/arch.mk
ifdef ARCH_WIN
	FLAGS += -DLINK_PLATFORM_WINDOWS=1 -DINCL_EXTRA_HTON_FUNCTIONS=1 -D_WIN32_WINNT=0x0601
	# Mixed-case Windows headers in Link (<WS2tcpip.h>...) for case-sensitive cross builds.
	FLAGS += -Irackbridge/compat/win
	LDFLAGS += -lws2_32 -liphlpapi -lwinmm -ladvapi32
endif
ifdef ARCH_MAC
	FLAGS += -DLINK_PLATFORM_MACOSX=1
endif
ifdef ARCH_LIN
	FLAGS += -DLINK_PLATFORM_LINUX=1
	LDFLAGS += -lpthread -latomic -lrt
endif

include $(RACK_DIR)/plugin.mk

# Headless tests of every family: make RACK_DIR=<path to Rack-SDK> test
# MINOTAUR's state and preset tests and GROOVER's JSON test take jansson from the SDK's libRack (Linux: LD_LIBRARY_PATH;
# Windows: Rack's folder on PATH).
TEST_CXX = $(CXX) -std=c++17 -O2 -Wall -Wextra
RACK_ABS = $(abspath $(RACK_DIR))
test:
	mkdir -p fdam/build minotaur/build rackbridge/build
	cd fdam && $(TEST_CXX) -Idsp/include tests/test_dsp.cpp -o build/test_dsp && ./build/test_dsp
	cd minotaur && $(TEST_CXX) -Idsp/include tests/test_seq.cpp -o build/test_seq && ./build/test_seq
	cd minotaur && $(TEST_CXX) -Idsp/include tests/test_voice.cpp -o build/test_voice && ./build/test_voice
	cd minotaur && $(TEST_CXX) -Idsp/include -Isrc -I$(RACK_ABS)/dep/include tests/test_state.cpp -o build/test_state -L$(RACK_ABS) -lRack && LD_LIBRARY_PATH=$(RACK_ABS) ./build/test_state
	cd minotaur && $(TEST_CXX) -Idsp/include -Isrc -Itools -I$(RACK_ABS)/dep/include tests/test_presets.cpp -o build/test_presets -L$(RACK_ABS) -lRack && LD_LIBRARY_PATH=$(RACK_ABS) ./build/test_presets ../presets/MINOTAUR
	cd rackbridge && $(TEST_CXX) -Icore/include core/test/test_core.cpp -o build/test_core -lpthread -lrt && ./build/test_core
	cd rackbridge && $(TEST_CXX) -Icore/include core/test/test_midi_poly.cpp -o build/test_midi_poly && ./build/test_midi_poly
	mkdir -p racktravox/build
	cd racktravox && $(TEST_CXX) -Idsp/include tests/test_engine.cpp -o build/test_engine && ./build/test_engine
	cd racktravox && $(TEST_CXX) -Idsp/include tests/test_instrument.cpp -o build/test_instrument && ./build/test_instrument
	cd racktravox && $(TEST_CXX) -Idsp/include tests/test_stage4.cpp -o build/test_stage4 && ./build/test_stage4
	mkdir -p mama64/build
	cd mama64 && $(TEST_CXX) -Idsp/include tests/test_timing.cpp -o build/test_timing && ./build/test_timing
	cd mama64 && $(TEST_CXX) -Idsp/include -I../fdam/dsp/include tests/test_voice.cpp -o build/test_voice && ./build/test_voice
	cd mama64 && $(TEST_CXX) -Idsp/include tests/test_lanes.cpp -o build/test_lanes && ./build/test_lanes
	cd mama64 && $(TEST_CXX) -Idsp/include tests/test_print.cpp -o build/test_print && ./build/test_print
	cd mama64 && $(TEST_CXX) -Idsp/include -I../fdam/dsp/include tests/test_instrument.cpp -o build/test_instrument && ./build/test_instrument
	mkdir -p submarinicon/build
	cd submarinicon && $(TEST_CXX) -Idsp/include tests/test_clock.cpp -o build/test_clock && ./build/test_clock tests/fixtures/events_145.csv
	cd submarinicon && $(TEST_CXX) -Idsp/include tests/test_pitch.cpp -o build/test_pitch && ./build/test_pitch
	cd submarinicon && $(TEST_CXX) -Idsp/include -I../fdam/dsp/include tests/test_instrument.cpp -o build/test_instrument && ./build/test_instrument
	cd submarinicon && $(TEST_CXX) -Idsp/include -I../fdam/dsp/include tests/test_panel.cpp -o build/test_panel && ./build/test_panel
	cd submarinicon && $(TEST_CXX) -Idsp/include -I../fdam/dsp/include tests/test_sequence.cpp -o build/test_sequence && ./build/test_sequence
	cd submarinicon && $(TEST_CXX) -Idsp/include -I../fdam/dsp/include tests/test_voices.cpp -o build/test_voices && ./build/test_voices
	mkdir -p groover/build
	cd groover && $(TEST_CXX) -Idsp/include tests/test_agr.cpp -o build/test_agr && ./build/test_agr
	cd groover && $(TEST_CXX) -Idsp/include tests/test_engine.cpp -o build/test_engine && ./build/test_engine
	cd groover && $(TEST_CXX) -Idsp/include tests/test_factory.cpp -o build/test_factory && ./build/test_factory
	cd groover && $(TEST_CXX) -Idsp/include -Isrc -I$(RACK_ABS)/dep/include tests/test_json.cpp -o build/test_json -L$(RACK_ABS) -lRack && LD_LIBRARY_PATH=$(RACK_ABS) ./build/test_json

.PHONY: test
