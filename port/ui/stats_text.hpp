// Extended stats' parts written as RML (stats_text.cpp), for the overlay (stats_overlay.hpp): the panel from a
// snapshot, the hit log and the creature's bar from the hits (port/include/port/stats.h). Only text: no RmlUi, no
// game; the tests call them alone. The game's thread.
#pragma once

#include <cstdint>
#include <span>
#include <string>

extern "C" {
#include "port/stats.h"
}

namespace ui {

// A name the overlay's font can draw: the game's when it is plain ASCII, else "Item N"
std::string stats_item_name(int item, const char *name);
// A count of game frames as time: "45 s", "2:05"
std::string stats_frames_text(int frames);

// The panel: the stats (base and with the equipment), attack, weight, gauges, ailments, equipment
std::string stats_panel_rml(const PortStatsSnapshot &snapshot);
// The hit log: a line a hit, oldest first ("Hit 34", "Took 12", the HP left, "killed")
std::string stats_hit_log_rml(std::span<const PortStatsHit> hits);
// The creature's bar: its HP left of its most, as a bar and numbers
std::string stats_target_rml(const PortStatsHit &target);

} // namespace ui
