// The automap over the game (port/include/port/automap.h, docs/AUTOMAP.md), as Holyland's automap view: in RmlUi, in
// the overlays' context (overlay.cpp), its document port/ui/res/automap.rml (look: automap.rcss). While the automap is
// on and the player in play: the minimap in a corner (port_automap's corner, size, zoom and opacity), and on M the
// full map, the explored part of the area fitted to the screen, the game held under it.
//
// It takes no input (M is the host's action). The game's thread.
#pragma once

#include <memory>

namespace Rml {
class Context;
}

namespace ui {

// once, after Rml::Initialise, before the document loads: the <automap-plan> element
void register_automap_element();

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
    // Something of it shows (as update last found)
    bool shown() const;

    struct State; // (automap_view.cpp's own)

  private:
    std::unique_ptr<State> state_;
};

} // namespace ui
