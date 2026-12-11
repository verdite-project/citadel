/* --debug-at WHAT@VBLANK[,...] (developers, tests): at that vblank, as if a key were pressed, for checking the
   developers' tools without anyone at the keyboard (Holyland's KF4_DEBUG_AT):

     flash      F8: the flash recorder writes its ring (port/include/port/flash_recorder.h)
     profiler   Shift+P: the profiler shown, or hidden (port/include/port/overlay.h)
     run        Shift+H in the profiler: a profile run started, or stopped
     slowest    Shift+U in the profiler: its timeline's picture the slowest, or the newest again
     save       Shift+B in the profiler: the profile run saved to the captures folder
     shot       the window as shown, overlays and all, to the captures folder: shot_<vblank>_<time>.png
     report     a problem report made (port/include/port/problem_report.h)
     automap    M: the automap's full map shown, or hidden (port/include/port/automap.h)
     stats      F6: extended stats' panel shown, or hidden (port/include/port/stats.h)
     menu       the player menu opened (the game going on, for pictures), or closed (port/include/port/overlay.h)
     menu-down, menu-right, menu-next, menu-confirm
                the menu's Down, Right, the next section, Enter
     quick-save, quick-load
                F2, F4: a quick save to the menu's slot, or a load from it (port/include/port/quicksave.h)
     state-save, state-load
                F5, F7: a save state to slot 0, or a load from it (port/include/port/savestate.h)

   port/platform/debug_at.c. The game's thread. */
#ifndef PORT_DEBUG_AT_H
#define PORT_DEBUG_AT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* One --debug-at's list: 1 when every entry is understood (at most DEBUG_AT_MOST in all) */
#define DEBUG_AT_MOST 32
int port_debug_at_add(const char *spec);

/* Each vblank (port_gs_vblank, before the picture is shown): what is due, done */
void port_debug_at_vblank(uint64_t vblank);

#ifdef __cplusplus
}
#endif

#endif
