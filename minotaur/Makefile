# MINOTAUR VCV Rack plugin. The DSP headers live in dsp/include (no Rack dependency).
RACK_DIR ?= ../..

FLAGS += -Isrc -Idsp/include
EXTRA_CXXFLAGS += -std=c++17

SOURCES += $(wildcard src/*.cpp)

DISTRIBUTABLES += res
DISTRIBUTABLES += presets
DISTRIBUTABLES += LICENSE

include $(RACK_DIR)/plugin.mk
