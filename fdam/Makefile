# FDAM VCV Rack 2 plugin.
# Build (Linux/macOS shell, or MSYS2 MINGW64 on Windows):
#   make RACK_DIR=<path to Rack-SDK>          # build
#   make RACK_DIR=<path to Rack-SDK> dist     # .vcvplugin package in dist/
# `make install` copies the package into your Rack user folder.
RACK_DIR ?= ../..

FLAGS += -Isrc -Idsp/include
# compile.mk appends -std=c++11 after our CXXFLAGS but EXTRA_CXXFLAGS after that.
EXTRA_CXXFLAGS += -std=c++17

SOURCES += $(wildcard src/*.cpp)

DISTRIBUTABLES += res
DISTRIBUTABLES += presets
DISTRIBUTABLES += LICENSE

include $(RACK_DIR)/plugin.mk
