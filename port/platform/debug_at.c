/* --debug-at WHAT@VBLANK[,...] (port/include/port/debug_at.h): a table of the actions by name, and the asked-for
   ones in vblank order. */
#include <stdlib.h>
#include <string.h>

#include "port/auto_scale.h"
#include "port/automap.h"
#include "port/debug_at.h"
#include "port/flash_recorder.h"
#include "port/menu_sounds.h"
#include "port/overlay.h"
#include "port/platform.h"
#include "port/problem_report.h"
#include "port/quicksave.h"
#include "port/savestate.h"
#include "port/stats.h"
#include "port/window.h"

static void do_flash(void) {
    port_flash_record();
}

static void do_profiler(void) {
    port_overlay_profiler_show(!port_overlay_profiler_shown());
}

static void do_run(void) {
    port_overlay_profiler_key('H');
}

static void do_slowest(void) {
    port_overlay_profiler_key('U');
}

static void do_save(void) {
    port_overlay_profiler_key('B');
}

static void do_shot(void) {
    port_window_request_shot();
}

static void do_report(void) {
    port_report_start();
}

static void do_automap(void) {
    port_automap_toggle_full_for_tools();
}

static void do_map_in(void) {
    port_overlay_automap_press("zoom-in");
}

static void do_map_out(void) {
    port_overlay_automap_press("zoom-out");
}

static void do_map_up(void) {
    port_overlay_automap_press("floor-up");
}

static void do_map_down(void) {
    port_overlay_automap_press("floor-down");
}

static void do_map_fit(void) {
    port_overlay_automap_press("fit");
}

static void do_map_next(void) {
    port_overlay_automap_press("next");
}
static void do_map_point(void) {
    port_overlay_automap_press("point");
}
static void do_map_way(void) {
    port_overlay_automap_press("way");
}
static void do_map_go(void) {
    port_overlay_automap_press("go");
}
static void do_map_back(void) {
    port_overlay_automap_press("back");
}
static void do_map_home(void) {
    port_overlay_automap_press("home");
}
static void do_map_reveal(void) {
    port_automap.cheat_reveal = !port_automap.cheat_reveal;
}

static void do_stats(void) {
    port_stats_toggle_panel();
}

static void do_menu(void) {
    port_overlay_menu_show(NULL);
}

static void do_menu_down(void) {
    port_overlay_menu_press("down");
}

static void do_menu_right(void) {
    port_overlay_menu_press("right");
}

static void do_menu_next(void) {
    port_overlay_menu_press("next_tab");
}

static void do_menu_confirm(void) {
    port_overlay_menu_press("confirm");
}

static void do_setup(void) {
    port_overlay_menu_setup(); /* (the first-start setup: its pages are walked with menu-down, menu-confirm, ...) */
}

static void do_menu_sound(void) {
    port_log("menu sound: %s", port_menu_sound(PORT_MENU_SOUND_CONFIRM) ? "played" : "not played");
}

static void do_menu_playstation(void) {
    port_overlay_menu_press("pad-playstation"); /* (as if a PlayStation controller were used: its pictures) */
}

/* The menu's Resolution at N, or PORT_SCALE_AUTO (applied at the next vblank's start) */
static void scale_to(int scale) {
    if (!port_gs_set_scale(scale)) {
        port_log("debug-at: this renderer does not change its scale live (%dx at the next start)", scale);
    }
}

static void do_window_720(void) {
    port_window_set_size(1280, 720);
}

static void do_window_1440(void) {
    port_window_set_size(2560, 1440);
}

static void do_scale_auto(void) {
    scale_to(PORT_SCALE_AUTO);
}

static void do_scale1(void) {
    scale_to(1);
}

static void do_scale2(void) {
    scale_to(2);
}

static void do_scale3(void) {
    scale_to(3);
}

static void do_scale4(void) {
    scale_to(4);
}

static void do_scale5(void) {
    scale_to(5);
}

static void do_scale6(void) {
    scale_to(6);
}

/* F2, F4, F5 and F7 as the keys ask (port/platform/window_sdl.c): the quick saves to the menu's slot, the states to
   slot 0 */
static void do_quick_save(void) {
    port_quick_request_save(port_options.quick_slot);
}

static void do_quick_load(void) {
    port_quick_request_load(port_options.quick_slot);
}

static void do_state_save(void) {
    port_state_request_save(0);
}

static void do_state_load(void) {
    port_state_request_load(0);
}

static const struct {
    const char *name;
    void (*act)(void);
} actions[] = {
    {"flash", do_flash},
    {"profiler", do_profiler},
    {"run", do_run},
    {"slowest", do_slowest},
    {"save", do_save},
    {"shot", do_shot},
    {"report", do_report},
    {"stats", do_stats},
    {"automap", do_automap},
    {"map-in", do_map_in},
    {"map-out", do_map_out},
    {"map-up", do_map_up},
    {"map-down", do_map_down},
    {"map-fit", do_map_fit},
    {"map-next", do_map_next},
    {"map-point", do_map_point},
    {"map-way", do_map_way},
    {"map-go", do_map_go},
    {"map-back", do_map_back},
    {"map-home", do_map_home},
    {"map-dump", port_automap_dump},
    {"map-reveal", do_map_reveal},
    {"menu", do_menu},
    {"menu-down", do_menu_down},
    {"menu-right", do_menu_right},
    {"menu-next", do_menu_next},
    {"menu-confirm", do_menu_confirm},
    {"menu-playstation", do_menu_playstation},
    {"menu-sound", do_menu_sound},
    {"setup", do_setup},
    {"window-720", do_window_720},
    {"window-1440", do_window_1440},
    {"scale-auto", do_scale_auto},
    {"scale1", do_scale1},
    {"scale2", do_scale2},
    {"scale3", do_scale3},
    {"scale4", do_scale4},
    {"scale5", do_scale5},
    {"scale6", do_scale6},
    {"quick-save", do_quick_save},
    {"quick-load", do_quick_load},
    {"state-save", do_state_save},
    {"state-load", do_state_load},
};

static struct {
    uint64_t vblank;
    void (*act)(void);
} due[DEBUG_AT_MOST];
static int due_count, due_next;

/* One "WHAT@VBLANK" of length n into the table; 1 when understood */
static int add_one(const char *entry, size_t n) {
    const char *at = memchr(entry, '@', n);
    char *end;
    unsigned long long vblank;
    size_t name_bytes;
    int i, place;

    if (at == NULL || due_count >= DEBUG_AT_MOST) {
        return 0;
    }
    name_bytes = (size_t)(at - entry);
    vblank = strtoull(at + 1, &end, 10);
    if (end == at + 1 || end != entry + n) {
        return 0;
    }
    for (i = 0; i < (int)(sizeof(actions) / sizeof(actions[0])); i++) {
        if (strlen(actions[i].name) == name_bytes && memcmp(actions[i].name, entry, name_bytes) == 0) {
            break;
        }
    }
    if (i == (int)(sizeof(actions) / sizeof(actions[0]))) {
        return 0;
    }
    /* kept in vblank order, those at the same vblank in the order given */
    for (place = due_count; place > 0 && due[place - 1].vblank > vblank; place--) {
        due[place] = due[place - 1];
    }
    due[place].vblank = vblank;
    due[place].act = actions[i].act;
    due_count++;
    return 1;
}

int port_debug_at_add(const char *spec) {
    const char *at = spec;

    for (;;) {
        const char *comma = strchr(at, ',');
        size_t n = comma != NULL ? (size_t)(comma - at) : strlen(at);

        if (!add_one(at, n)) {
            return 0;
        }
        if (comma == NULL) {
            return 1;
        }
        at = comma + 1;
    }
}

void port_debug_at_vblank(uint64_t vblank) {
    while (due_next < due_count && due[due_next].vblank <= vblank) {
        due[due_next++].act();
    }
}
