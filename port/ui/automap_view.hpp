// The automap over the game (port/include/port/automap.h, docs/AUTOMAP.md): in RmlUi, in the overlays' context
// (overlay.cpp), its document port/ui/res/automap.rml (look: automap.rcss). While the automap is on and the player in
// play: the minimap in a corner (port_automap's corner, size, zoom and opacity), and on M the full map, the game held
// under it: one named place at a time (automap_places.hpp), moved, zoomed and looked at floor by floor, and from one
// through its ways into the next.
//
// The map's triangles are made when what they show changes (automap_chart.hpp); between, each picture only moves them
// and turns the arrow, the ones between the game's frames too (follow), so that the map runs at the screen's rate.
// The game's thread.
#pragma once

#include <SDL3/SDL_events.h>

#include <memory>
#include <string_view>

#include "ui_frame.hpp"

namespace Rml {
class Context;
}

namespace ui {

class Recorder;

// once, after Rml::Initialise, before the document loads: the map's elements. recorder: what draws them
void register_automap_elements(Recorder &recorder);

class AutomapView {
  public:
    AutomapView();
    ~AutomapView();
    AutomapView(const AutomapView &) = delete;
    AutomapView &operator=(const AutomapView &) = delete;

    // Once, after the fonts: its document loaded into context, hidden. False if it did not load.
    bool load(Rml::Context &context);
    // Each picture, before the context's Update: what shows, where and how
    void update();
    // After the context's Render, and for each picture drawn again: the recorded map moved to where the player is now
    void follow(Frame &frame);
    // Something of it shows (as update last found)
    bool shown() const;
    // The full map's keys, mouse and controller, while it holds the game: true, the event is the map's
    bool event(const SDL_Event &event);
    // as if that were pressed once ("left", "zoom-in", "floor-up", ...): the test pictures. False: no such input
    bool press(std::string_view input);

    struct State; // (automap_view.cpp's own)

  private:
    std::unique_ptr<State> state_;
};

} // namespace ui
