# rackbridge VCV Rack 2 plugin.
# Build (MSYS2 MINGW64 shell):
#   make -C rack RACK_DIR=/c/temp/GitHub/vcv-lab/vendor/Rack-SDK
#   make -C rack RACK_DIR=... dist
# Do NOT run `make install`: it copies into the production Rack user folder.
RACK_DIR ?= ../../vcv-lab/vendor/Rack-SDK

LINK_DIR := ../third_party/link

FLAGS += -Isrc -I../core/include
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

# The repository LICENSE (GPLv3), copied in so `make dist` packs it inside the plugin folder.
all: LICENSE
LICENSE: ../LICENSE
	cp $< $@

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
