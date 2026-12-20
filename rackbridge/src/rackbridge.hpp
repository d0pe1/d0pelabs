// rackbridge modules (d0pe.labs plugin): what they share. The plugin instance, the models and
// the panel label helpers are the plugin's (src/plugin.hpp).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "plugin.hpp"

#include <functional>
#include <string>

// LINK -> CLOCKS expander message (Rack expander buffers: one sample per hop). The
// receiver adds (hops + 1) * beatsPerSample to `beat` to be in step with LINK.
struct ClockMessage {
	double beat = 0;  // LINK's beat at its frame (offsets applied: what its CLOCK uses)
	double beatsPerSample = 0;
	double quantum = 4;
	bool run = false;
	bool valid = false;  // false until LINK has a session state
	int hops = 0;  // expanders between LINK and the sender of this message
};

// Stream level convention: the stream carries floats where ±1.0 is the DAW's full
// scale. Rack audio is ±5 V, so SEND divides by kVoltsPerUnit and RECV multiplies.
constexpr float kVoltsPerUnit = 5.f;

// Stream names: SEND writes "tolive01".."tolive16", RECV reads "torack01".."torack16".
std::string sendBusName(int bus);
std::string recvBusName(int bus);

// One plugin-wide background thread (~100 Hz) for everything that must not run on
// the audio thread: opening shared memory, enabling Link, logging. Modules
// register in their constructor and unregister first thing in their destructor;
// after workerRemove returns, service() is never called on that object again.
struct Serviced {
	virtual ~Serviced() {}
	virtual void service() = 0;
};
void workerAdd(Serviced* s);
void workerRemove(Serviced* s);

// A small dark screen with monospaced text lines, filled by a callback.
struct TextScreen : widget::Widget {
	std::function<std::vector<std::string>()> lines;
	float fontSize = 9.f;
	void draw(const DrawArgs& args) override;
	void drawLayer(const DrawArgs& args, int layer) override;
};
