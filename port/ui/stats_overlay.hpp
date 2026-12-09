// Extended stats over the game (port/include/port/stats.h, docs/EXTENDED_STATS.md), as Holyland's stats panel, hit
// log and health bar: in RmlUi, in the overlays' context (overlay.cpp), its document port/ui/res/stats.rml (look:
// stats.rcss). While extended stats are on:
//
//   the panel (F6)   the stats, base and with the equipment; the hands' attack; weight; the gauges; each ailment's
//                    level, time left, immunity and resistance; each piece of equipment's wear
//   the hit log      the hits of the last few seconds, dealt and taken, with the HP left
//   the bar          the health of the creature last hit, for a while after the hit
//
// It takes no input. The game's thread.
#pragma once

#include <memory>

namespace Rml {
class Context;
}

namespace ui {

class StatsOverlay {
  public:
    StatsOverlay();
    ~StatsOverlay();
    StatsOverlay(const StatsOverlay &) = delete;
    StatsOverlay &operator=(const StatsOverlay &) = delete;

    // Once, after Rml::Initialise and the fonts: its document loaded into context, hidden. False if it did not load.
    bool load(Rml::Context &context);
    // Each picture, before the context's Update: what it shows read again and the document's parts written where
    // they changed; shown or hidden as there is something to show
    void update();
    // Something of it shows (as update last found)
    bool shown() const;

    struct State; // (stats_overlay.cpp's own)

  private:
    std::unique_ptr<State> state_;
};

} // namespace ui
