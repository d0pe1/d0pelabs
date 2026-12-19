// rackbridge VCV Rack plugin: the beat timeline LINK and SEND share.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// LINK evaluates its outputs through an rb::BeatMap (engine frame -> host time ->
// Link beat, offset included) and publishes it here; SEND stamps its stream frames
// with the same map, so a stamp says which beat Rack's sequencers play at that frame.
// The other way, SEND's worker posts the lateness a receiver measured on its bus, and
// LINK's worker picks the freshest. Process-wide: one map per plugin instance (a Rack
// Pro hosted twice in one DAW process shares it).
#pragma once
#include <rb/sync.hpp>

// The first LINK module that runs owns the map; others follow its auto term.
// Real-time safe. True if `owner` publishes the map.
bool timelineClaim(const void* owner);
// Gives the map up (invalid until another LINK claims it). Not on the audio thread.
void timelineRelease(const void* owner);
void timelinePublish(const rb::BeatMap& m);
// False when no LINK module has published a map.
bool timelineRead(rb::BeatMap& m);

// Lateness a receiver measured on `bus` (1-16) at time `atNs` (rb::nowNs clock).
void latenessPost(int bus, double ms, int64_t atNs);
// The freshest posted lateness younger than rb::kLatenessMaxAgeNs.
bool latenessFreshest(double& ms, int& bus, int64_t& ageNs, int64_t now);
