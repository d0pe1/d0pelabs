# d0pe.labs VCV Rack 2 plugin: FDAM, MINOTAUR and the rackbridge modules.
# Build (Linux/macOS shell, or MSYS2 MINGW64 on Windows), after
# `git submodule update --init --recursive rackbridge/third_party/link`:
#   make RACK_DIR=<path to Rack-SDK>          # build
#   make RACK_DIR=<path to Rack-SDK> dist     # .vcvplugin package in dist/
# Each module family keeps its own DSP, tests and tools in its folder (fdam/, minotaur/,
# rackbridge/; rackbridge's VST3 plug-ins for the DAW build with CMake from rackbridge/vst3/).
# The shared plugin code (init, panel text) is in src/.
RACK_DIR ?= ../..

FLAGS += -Isrc -Ifdam/dsp/include -Iminotaur/dsp/include -Iminotaur/src -Irackbridge/src -Irackbridge/core/include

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
SOURCES += $(wildcard rackbridge/src/*.cpp)

DISTRIBUTABLES += fdam/res
DISTRIBUTABLES += minotaur/res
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
