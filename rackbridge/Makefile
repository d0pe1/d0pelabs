# rackbridge VCV Rack 2 plugin (the VST3 side builds with CMake from vst3/).
# Build (Linux/macOS shell, or MSYS2 MINGW64 on Windows), after
# `git submodule update --init third_party/link`:
#   make RACK_DIR=<path to Rack-SDK>          # build
#   make RACK_DIR=<path to Rack-SDK> dist     # .vcvplugin package in dist/
# `make install` copies the package into your Rack user folder.
# Note: `make clean` deletes build/, which also holds the CMake build of the
# VST3 plug-ins and the tools (rebuildable).
RACK_DIR ?= ../..

LINK_DIR := third_party/link

FLAGS += -Isrc -Icore/include
# Ableton Link (header-only) and its bundled standalone Asio, configured the way
# third_party/link/cmake_include/ConfigureAbletonLink.cmake + ConfigureAsioStandalone.cmake do.
FLAGS += -I$(LINK_DIR)/include -isystem $(LINK_DIR)/modules/asio-standalone/include
FLAGS += -DASIO_STANDALONE=1 -DASIO_NO_TYPEID=1 -DASIO_VERSION_NAMESPACE=link_asio_1_38_2
# rbcore and Link need C++17. compile.mk appends -std=c++11 after our CXXFLAGS but
# EXTRA_CXXFLAGS after that, so the later flag wins.
EXTRA_CXXFLAGS += -std=c++17 -Wno-multichar -Wno-unknown-pragmas

SOURCES += $(wildcard src/*.cpp)

DISTRIBUTABLES += res
DISTRIBUTABLES += LICENSE

include $(RACK_DIR)/arch.mk
ifdef ARCH_WIN
	FLAGS += -DLINK_PLATFORM_WINDOWS=1 -DINCL_EXTRA_HTON_FUNCTIONS=1 -D_WIN32_WINNT=0x0601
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
