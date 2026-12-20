# d0pe.labs VCV Rack 2 plugin: FDAM and MINOTAUR.
# Build (Linux/macOS shell, or MSYS2 MINGW64 on Windows):
#   make RACK_DIR=<path to Rack-SDK>          # build
#   make RACK_DIR=<path to Rack-SDK> dist     # .vcvplugin package in dist/
# Each module keeps its own DSP, tests and tools in its folder (fdam/, minotaur/); the shared
# plugin code (init, panel text) is in src/.
RACK_DIR ?= ../..

FLAGS += -Isrc -Ifdam/dsp/include -Iminotaur/dsp/include -Iminotaur/src
# compile.mk appends -std=c++11 after our CXXFLAGS but EXTRA_CXXFLAGS after that.
EXTRA_CXXFLAGS += -std=c++17

SOURCES += $(wildcard src/*.cpp)
SOURCES += fdam/src/Fdam.cpp
SOURCES += minotaur/src/Minotaur.cpp

DISTRIBUTABLES += fdam/res
DISTRIBUTABLES += minotaur/res
DISTRIBUTABLES += presets
DISTRIBUTABLES += LICENSE

include $(RACK_DIR)/plugin.mk
