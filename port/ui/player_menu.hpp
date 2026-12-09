// The player menu (F1, or a controller's L3 + R3; docs/PLAYER_MENU.md), as Holyland's player UI: the settings in
// sections down a sidebar, the section's rows, the focused row's help, and the keys along the bottom. Its document is
// port/ui/res/menu.rml (look: menu.rcss), in the overlays' context (overlay.cpp); its rows settings_rows.hpp's, its
// moving about menu_model.hpp's.
//
//   Up / Down (W / S), d-pad, left stick      the row before / after
//   Left / Right (A / D)                      the value before / after
//   Enter / Space, Cross (A)                  opens a choice's list, turns a toggle over, does an action
//   Esc / Backspace, Circle (B)               closes the list, then the menu
//   Q / E, Tab, Page Up / Down, L1 / R1       the section before / after
//   F1, Start, L3 + R3                        closes the menu
//   the mouse                                 over a row focuses it, a click is Enter, the arrows step, the right
//                                             button is Back, a click on a section shows it
//
// While it is open the game sees no input and stands still (port_overlay_holds_game). All on the game's thread.
//
// The first-start setup (setup_model.hpp, setup_view.hpp) shows in the same window, with body.setup: at the start of
// play when it is due (settings.json's setup_version), and from Display's Run Setup Again. While it shows, the game
// is held still whatever Pause While Open says, and F1 does not close it (its own pages do).
#pragma once

#include <memory>
#include <string_view>

union SDL_Event;

namespace Rml {
class Context;
}

namespace ui {

class PlayerMenu {
  public:
    PlayerMenu();
    ~PlayerMenu();
    PlayerMenu(const PlayerMenu &) = delete;
    PlayerMenu &operator=(const PlayerMenu &) = delete;

    // Once, after Rml::Initialise and the fonts: its document loaded into context, hidden. False if it did not load.
    bool load(Rml::Context &context);
    // Its keys: F1 and L3 + R3 open and close it; while it is open, every key, button, mouse and controller event.
    // True when it took the event, which nothing else may see.
    bool event(const SDL_Event &event);
    // Opens it on the tab of that id (nullptr: where it was last), or closes it
    void open(const char *tab_id);
    void close();
    // One of its inputs by name, as if pressed while it is open: up, down, left, right, confirm, back, next_tab,
    // previous_tab (--debug-at's). False for another name, or with the menu closed.
    bool press(std::string_view input);
    bool shown() const;
    // The first-start setup (setup_model.hpp) shows in its place: it holds the game whatever Pause While Open says
    bool in_setup() const;
    // (--debug-at's setup) The setup opened on its first page, as at a first start
    void run_setup();
    // Each picture it shows, before the context's Update: its rows written again where they changed
    void update();
    // (each frame, before the overlays decide whether to draw) The "how to open" hint (menu_hint.hpp) shown or
    // hidden: true while it shows
    bool update_hint();

    struct State; // (player_menu.cpp's own)

  private:
    std::unique_ptr<State> state_;
};

} // namespace ui
