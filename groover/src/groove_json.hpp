// GROOVER: a groove in a patch, through jansson and back. Needs only jansson (Rack's, or any),
// so tests/test_json.cpp can check it without Rack.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Format (the module's "data"):
//   {"version": 1, "groove": {"name", "source", "grid", "loopStart", "loopEnd", "timing",
//    "random", "velocity", "quantize", "notes": [[time, velocity], ...]}}
// No "groove" means no groove. Reals are written by jansson with 17 significant digits, so
// every double comes back bit for bit.
#pragma once

#include <jansson.h>

#include <groover/agr.hpp>
#include <groover/limits.hpp>

#include <algorithm>
#include <climits>
#include <cmath>
#include <string>

namespace groover {

// The "groove" object.
inline json_t* grooveToJson(const Groove& g, const std::string& source) {
	json_t* o = json_object();
	json_object_set_new(o, "name", json_string(g.name.c_str()));
	json_object_set_new(o, "source", json_string(source.c_str()));
	json_object_set_new(o, "grid", json_integer(g.grid));
	json_object_set_new(o, "loopStart", json_real(g.loopStart));
	json_object_set_new(o, "loopEnd", json_real(g.loopEnd));
	json_object_set_new(o, "timing", json_real(g.timing));
	json_object_set_new(o, "random", json_real(g.random));
	json_object_set_new(o, "velocity", json_real(g.velocity));
	json_object_set_new(o, "quantize", json_real(g.quantize));
	json_t* notes = json_array();
	for (const GrooveNote& n : g.notes) {
		json_t* pair = json_array();
		json_array_append_new(pair, json_real(n.time));
		json_array_append_new(pair, json_integer(n.velocity));
		json_array_append_new(notes, pair);
	}
	json_object_set_new(o, "notes", notes);
	return o;
}

struct GrooveFromJson {
	bool present = false;              // the data held a groove object
	GrooveCheck check = GrooveCheck::Ok;  // usable only if present and Ok
	Groove groove;
	std::string source;
};

// `data` is the module's whole "data" object. Fields of the wrong type keep their defaults;
// notes that are not [number, number] pairs are skipped (a bare [time] gets velocity 127).
inline GrooveFromJson grooveFromJson(json_t* data) {
	GrooveFromJson r;
	json_t* o = json_object_get(data, "groove");
	if (!json_is_object(o)) return r;
	r.present = true;
	Groove& g = r.groove;
	auto num = [&](const char* key, double& out) {
		json_t* v = json_object_get(o, key);
		if (json_is_number(v)) out = json_number_value(v);
	};
	if (json_t* v = json_object_get(o, "name"))
		if (json_is_string(v)) g.name = json_string_value(v);
	if (json_t* v = json_object_get(o, "source"))
		if (json_is_string(v)) r.source = json_string_value(v);
	double grid = -1.0;
	num("grid", grid);
	g.grid = std::isfinite(grid) ? int(std::lround(std::clamp(grid, -1.0, 64.0))) : -1;
	num("loopStart", g.loopStart);
	num("loopEnd", g.loopEnd);
	num("timing", g.timing);
	num("random", g.random);
	num("velocity", g.velocity);
	num("quantize", g.quantize);
	json_t* notes = json_object_get(o, "notes");
	if (json_array_size(notes) > static_cast<size_t>(kMaxNotes)) {
		r.check = GrooveCheck::TooManyNotes;  // refused before anything is allocated for them
		return r;
	}
	g.notes.reserve(json_array_size(notes));
	for (size_t i = 0; i < json_array_size(notes); i++) {
		json_t* pair = json_array_get(notes, i);
		json_t* t = json_array_get(pair, 0);
		json_t* v = json_array_get(pair, 1);
		if (!json_is_number(t)) continue;
		GrooveNote n;
		n.time = json_number_value(t);
		if (json_is_number(v)) {
			const double vel = json_number_value(v);
			if (std::isfinite(vel)) n.velocity = int(std::lround(std::clamp(vel, double(INT_MIN), double(INT_MAX))));
		}
		g.notes.push_back(n);
	}
	r.check = checkGroove(g);
	return r;
}

} // namespace groover
