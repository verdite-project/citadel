// The developer menu's tabs (port/ui/dev_menu_tabs.cpp) and what the menu's shell (port/ui/dev_menu.cpp) gives them.
// The shell owns the window, the tab bar, the footer, opening and closing, and the Session: what the menu keeps
// between pictures. Each tab is one function that draws its sections into the tab's scrolling area.
//
// To add a tab: write its function in dev_menu_tabs.cpp and add a row to the tabs table there. To add a section to a
// tab: call heading(), then draw rows with row_label() before each widget so the labels line up.
//
// Game's thread only (port/include/port/dev_menu.h).
#ifndef PORT_UI_DEV_MENU_TABS_H
#define PORT_UI_DEV_MENU_TABS_H

#include "imgui.h"

#include <port/gs_backend.h>

namespace dev_menu {

// what the menu keeps between pictures: the tabs read and change it
struct Session {
    bool paused;            // the game stands still (Run > Pause, the Pause key)
    bool pause_while_open;  // the game stands still while the menu is open
    int step_vblanks;       // vblanks still to let through while held (Run > Step)
    bool show_fps;          // the pictures-a-second counter, top right, with the menu closed too
    PortGsFrame picture;    // the last picture scanned out (the Picture tab's screenshot)

    static const int FRAME_RING = 240;
    float frame_ms[FRAME_RING]; // the time between the last pictures shown, oldest at frame_next
    int frame_next;
    int frame_count;        // pictures timed so far (more than FRAME_RING once the ring is full)
};

struct Tab {
    const char *name;
    void (*draw)(Session &session);
};

extern const Tab tabs[];
extern const int tab_count;

// ---- What the shell gives the tabs (dev_menu.cpp) ----
// a section's title, in the menu's heading colour
void heading(const char *title);
// a row's label in the label column; the widget that follows sits beside it
void row_label(const char *label);
// the help line under the tabs, when the last widget is hovered or has the keyboard / controller focus
void help(const char *text);
// a line in the footer for a few seconds (a screenshot written, a request refused); good: green, else red
void report(bool good, const char *format, ...) __attribute__((format(printf, 2, 3)));
// the time between the last pictures shown
struct FrameTimes {
    int count;      // pictures timed (at most the count asked for)
    float mean_ms;  // 0 when none
    float worst_ms;
};
FrameTimes frame_times(const Session &session, int count);

// the menu's colours
extern const ImVec4 colour_title;
extern const ImVec4 colour_dim;
extern const ImVec4 colour_good;
extern const ImVec4 colour_bad;

} // namespace dev_menu

#endif
