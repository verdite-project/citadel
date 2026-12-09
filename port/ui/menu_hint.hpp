// The "how to open" hint, as Holyland's (its docs/port/PLAYER_UI.md, "The hint"): at each start, until the player
// opens the menu, a small plate in the top right corner shows its keys and "Settings": F1, or L3 + R3 as the
// controller's own pictures. It shows for 8 s from the start of play (two seconds of the game's clock), with the
// controller's keys if one is connected, and for 5 s whenever a controller is connected later; it follows the input in
// use while it shows. Opening the menu hides it for the rest of the run. Never under a pad script (--press): test
// runs' pictures stay as they were. The game's thread.
#pragma once

#include <cstdint>
#include <string>

#include "pad_glyphs.hpp"

namespace ui {

class MenuHint {
  public:
    static constexpr uint64_t START_VBLANKS = 120; // the game's clock at the start of play (2 s)
    static constexpr uint64_t SHOW_MS = 8000;      // at the start
    static constexpr uint64_t AGAIN_MS = 5000;     // a controller connected later

    // Once a frame: the game's clock (port_vblank_count) and the host's (SDL_GetTicks); whether a controller is
    // connected (and its family) when the hint first shows
    void tick(uint64_t vblank, uint64_t now_ms, bool pad_connected, PadFamily family);
    // A controller was connected
    void pad_connected(uint64_t now_ms, PadFamily family);
    // The input in use changed while it shows: a key (pad false) or a controller's button
    void used(bool pad, PadFamily family);
    // The menu was opened: never again this run
    void found();
    // Never at all (a scripted run)
    void disable();

    bool shown(uint64_t now_ms) const;
    // Not yet started, and not disabled: tick will look for the start of play
    bool waiting() const { return !started_ && !disabled_; }
    // The plate's contents as RML: the keys, then "Settings"
    std::string rml() const;

  private:
    bool started_ = false, found_ = false, disabled_ = false;
    uint64_t until_ms_ = 0;
    bool pad_ = false;
    PadFamily family_ = PadFamily::xbox;
};

} // namespace ui
