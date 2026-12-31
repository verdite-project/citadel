/* The program's entry: reads the command line, sets up the PS2's stand-ins, and runs the game's main as
   the EE's main thread (port/platform/kernel.c). */
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/anisotropy.h"
#include "port/antialias.h"
#include "port/audio_dump.h"
#include "port/audio_out.h"
#include "port/automap.h"
#include "port/captures.h"
#include "port/crash_note.h"
#include "port/data_dir.h"
#include "port/debug_at.h"
#include "port/dev_menu.h"
#include "port/ee_heap.h"
#include "port/flash_recorder.h"
#include "port/fov.h"
#include "port/frame_profiler.h"
#include "port/game_speed.h"
#include "port/host.h"
#include "port/cheats.h"
#include "port/crosshair.h"
#include "port/difficulty.h"
#include "port/even_diagonals.h"
#include "port/gun_view.h"
#include "port/hud_fade.h"
#include "port/input.h"
#include "port/key_hints.h"
#include "port/key_script.h"
#include "port/log_ring.h"
#include "port/pacing.h"
#include "port/pickup_card.h"
#include "port/platform.h"
#include "port/play_priority.h"
#include "port/profile_run.h"
#include "port/quicksave.h"
#include "port/save_slots.h"
#include "port/saves.h"
#include "port/sanitize.h"
#include "port/savestate.h"
#include "port/screen_shader.h"
#include "port/settings.h"
#include "port/sound_driver.h"
#include "port/teleport.h"
#include "port/thread_name.h"
#include "port/vblank_list.h"
#include "port/version.h"
#include "port/widescreen.h"
#include "port/window.h"

#if PORT_ASAN
/* ASan's defaults for this program (ASAN_OPTIONS overrides them): no fake stacks, which would keep
   locals outside the EE threads' stacks, where they have no EE address (the game sends packets it builds
   on the stack by DMA); no leak check at exit */
const char *__asan_default_options(void) {
    return "detect_stack_use_after_return=0:detect_leaks=0";
}
#endif

PortOptions port_options;

int port_crosshair(void) { return port_options.crosshair; }
int port_difficulty(void) { return port_options.difficulty; }
int port_even_diagonals(void) { return port_options.even_diagonals; }
int port_modern_gun_view(void) { return port_options.modern_gun_view; }

/* (the developer menu's Log tab keeps the line too: port/include/port/log_ring.h) */
void port_log(const char *fmt, ...) {
    uint32_t mode = port_host_float_begin();
    char line[LOG_RING_LINE_BYTES];
    va_list args;

    fputs("[port] ", stderr);
    va_start(args, fmt);
    vfprintf(stderr, fmt, args);
    va_end(args);
    fputc('\n', stderr);
    va_start(args, fmt);
    vsnprintf(line, sizeof(line), fmt, args);
    va_end(args);
    log_ring_add(line);
    port_host_float_end(mode);
}

/* --audio-dump FILE[,PERIOD[,PPM]] (port/include/port/audio_dump.h) */
static void open_audio_dump(const char *spec) {
    char path[1024];
    const char *comma = strchr(spec, ',');
    size_t length = comma != NULL ? (size_t)(comma - spec) : strlen(spec);
    unsigned period = 0;
    int ppm = 0;

    if (length >= sizeof(path)) {
        port_log("audio dump: the file's name is too long");
        return;
    }
    memcpy(path, spec, length);
    path[length] = 0;
    if (comma != NULL) {
        char *end;

        period = (unsigned)strtoul(comma + 1, &end, 10);
        if (*end == ',') {
            ppm = (int)strtol(end + 1, NULL, 10);
        }
    }
    port_audio_dump_open(path, period, ppm);
}

static void usage(void) {
    fputs(
        "usage: citadel --disc PATH [--frames N] [--fast] [--headless] [--renderer scene|native|gs|none]\n"
        "               [--dump-frames DIR [--dump-every N] [--dump-from V]] [--trace-kernel]\n"
        "  --disc PATH        your Shadow Tower Abyss disc (SLPS-25217) as an .iso or .chd\n"
        "  --frames N         stop after N vblanks\n"
        "  --fast             do not hold the game to 59.94 vblanks a second\n"
        "  --headless         no window\n"
        "  --renderer NAME    scene: the scene renderer, Vulkan 1.3's rasteriser (the default); native: the\n"
        "                     port's Vulkan 1.1 compute renderer; gs: paraLLEl-GS, the reference; none: draw nothing\n"
        "  --scale 1-6        with --renderer scene: draw at 1 to 6 times the PS2's size (1; the menu's Resolution,\n"
        "                     live); auto: as large as the window shows it\n"
        "  --render-size WIDTHxHEIGHT  fixed native scene raster, from 640x448 through 3840x2160\n"
        "  --compare-renderers draw with the renderer chosen and paraLLEl-GS; --dump-frames writes each one's\n"
        "                     picture and says how they differ\n"
        "  --dump-frames DIR  write the pictures as PNG files in DIR (every Nth vblank's with --dump-every, from\n"
        "                     vblank V with --dump-from)\n"
        "  --dump-at V,V,...  with --dump-frames: only these vblanks' pictures\n"
        "  --clock YYYY-MM-DDTHH:MM:SS  the PS2's clock starts there and runs with the game (a run is the same\n"
        "                     every time); the host's time by default\n"
        "  --saves DIR        the memory card is the folder DIR/mc0 (the data folder's saves/mc0)\n"
        "  --ps2-scanout      draw for an interlaced TV, as the PS2 did (the even-line shift as the view turns, and\n"
        "                     the flicker filter)\n"
        "  --flicker-filter   the game's flicker filter, as on the PS2: the frame blended over itself half a pixel\n"
        "                     each way and a row lower, softening the picture (off)\n"
        "  --vu1 c|interp|check  (developers) VU1's programs in C (the default), interpreted, or both,\n"
        "                     compared run by run\n"
        "  --language ja|en   original Japanese disc text or built-in English by Mord of Swoonlight\n"
        "  --draw native|ps2  with --renderer scene: drawn from the game's own models, effects, 2D and screen passes\n"
        "                     (native, the default), or from what VU1 and the GS are given (ps2, to compare;\n"
        "                     docs/NATIVE_RECORDS.md)\n"
        "  --native-draw on|off  with --renderer scene: VU1's mesh batches drawn from their vertices and matrices\n"
        "                     by the GPU, not from the strips VU1 makes of them (on)\n"
        "  --frame-rate 30|60-360|screen with --renderer scene and --native-draw on: 60 draws a picture between\n"
        "                     each two of the game's frames, its 3D moved half way (60); above 60 more pictures\n"
        "                     between, as many as fit; screen, as many as the screen shows; 30 shows each frame\n"
        "                     twice, as the PS2 (docs/PACING.md)\n"
        "  --vsync            the window waits for the screen's refresh (off: shown at once, may tear); with\n"
        "                     --frame-rate screen the pictures between are timed by the refreshes\n"
        "  --adaptive-sync    for a VRR screen: VSync, the rate kept under the top of the screen's range\n"
        "  --game-speed N     the game's clock in play, 1 (the PS2's, the default) to 2 in quarters: 1.5 runs the\n"
        "                     play half again as fast; pauses, menus and movies, the music and sounds keep 1\n"
        "  --hud-fade WHAT    the HUD's fade when idle: off (the default, the PS2's), dim or hide; an attack,\n"
        "                     a spell, a hit or healing brings it back (docs/HUD_FADE.md)\n"
        "  --difficulty WHAT  original (the default), or citadel: kills raise the four body stats\n"
        "                     three quarters as much (docs/DIFFICULTY.md)\n"
        "  --crosshair WHAT   a sight, a cheat: off (the default), guns (a laser from a raised gun or crossbow)\n"
        "                     or always (the game's own crosshair in the middle)\n"
        "  --cheats WHAT[,WHAT] given once in play: equipment, items, stats or all (docs/CHEATS.md)\n"
        "  --invincible       no HP lost and no ailment caught, this run\n"
        "  --enemies-ignore   no creature notices the player, this run\n"
        "  --no-weight-limit  what is carried never slows or hurts, this run\n"
        "  --automap          a map of the area that fills in as you explore: M for the whole map, a minimap in\n"
        "                     a corner (docs/AUTOMAP.md)\n"
        "  --automap-cheats WHAT[,WHAT] the map also gives away: items, mechanisms, enemies,\n"
        "                     reveal (every area, whole)\n"
        "  --extended-stats   what the game keeps and never shows: F6's panel, the hit log, the health bar of the\n"
        "                     creature last hit (docs/EXTENDED_STATS.md)\n"
        "  --event V:ID       (developers) ask for the game's menu ID at vblank V, as a map script does\n"
        "  --trace-player N   (developers) log the player's position every N vblanks\n"
        "  --place V:X,Y,Z[,YAW] (developers) the player put at X,Y,Z facing YAW at vblank V (an F8 recording's\n"
        "                     state.txt position)\n"
        "  --kill V:ID        (developers) creature ID (its record's number) dies at vblank V, as from the player's\n"
        "                     last blow, or as soon after as it is there and no scene is playing\n"
        "  --start-area N     (developers) a new game begins in map file N, at its start (10, the first area)\n"
        "  --audio-dump FILE[,PERIOD[,PPM]] (developers) the sound written to FILE (a WAV) as a device would play\n"
        "                     it, PERIOD frames at a time (480) on a clock PPM faster (0), each line's own beside it\n"
        "                     (FILE.music.wav ...), its underruns logged; works headless, in place of the device\n"
        "  --record-gs FILE   (developers) record what the GS is given (from vblank V with --record-from V), for\n"
        "                     gs_replay and gs_census\n"
        "  --press V:B[+B][:H] hold buttons B from vblank V for H vblanks (6), e.g. 700:circle (repeatable)\n"
        "  --key V:INPUT[:H]  (developers) hold a key, mouse button or controller input through the bindings, e.g.\n"
        "                     700:E, 800:mouse.left, 900:pad.b:30 (repeatable; docs/CONTROLS.md)\n"
        "                     or the mouse in the menus: 700:move 320 200, 710:click, 720:wheel down 3\n"
        "  --menu-mouse on|off (developers) Mouse in Menus (on)\n"
        "  --stat-tooltips on|off (developers) Stat Tooltips (on)\n"
        "  --pickup-card on|off (developers) Pick-Up Card (on; with --press only when asked for)\n"
        "  --hold-item V:ITEM (developers) hold that item up from vblank V, as when picking it up (repeatable)\n"
        "  --bind ACTION:INPUT (developers) bind an action's first key or controller slot, by settings.json's name and\n"
        "                     --key's, e.g. interact:Left Shift (repeatable)\n"
        "  --key-hints symbols|keys|xbox|playstation|nintendo (developers) the names the game's help lines give its\n"
        "                     buttons, whatever device is in use (docs/CONTROLS.md)\n"
        "  --dev-menu-shot TAB@V[,...] (developers) open the F1 menu on TAB at vblank V and write the window to\n"
        "                     dev_TAB_V.png\n"
        "  --captures DIR     where F8's folders, profile runs and shots go (the data folder's captures)\n"
        "  --flash-recorder off|on|SECONDS  F8 writes the last SECONDS of pictures (2 with a window, else off)\n"
        "  --profile-at V:S:FILE (developers) a profile run from vblank V for S seconds, saved to FILE\n"
        "  --debug-at WHAT@V[,...] (developers) at vblank V as if a key were pressed: flash (F8), profiler\n"
        "                     (Shift+P), run, slowest, save (its Shift+H, U, B), shot (the window to a PNG),\n"
        "                     scale1 to scale6, scale-auto (the menu's Resolution),\n"
        "                     window-720, window-1440 (the window's size), quick-save, quick-load, state-save,\n"
        "                     state-load (F2, F4, F5, F7)\n"
        "  --state-save-at V[:SLOT],...  save a state at vblank V (to slot SLOT, 0 by default; docs/SAVE_STATES.md)\n"
        "  --state-load [V:]SLOT  load slot SLOT's state before the game starts (or at vblank V)\n"
        "  --quick-save-at V[:SLOT],...  a quick save at vblank V, or as soon after as the game is in play (save slot\n"
        "                     SLOT, 1 on; the current one by default; docs/QUICK_SAVES.md)\n"
        "  --quick-load [V:]SLOT|FILE,...  a quick load (a save slot's newest quick save, 0 the current\n"
        "                     slot's, or a save's file) at vblank V, wherever the game is\n"
        "  --save-slot N      the current save slot, 1 on\n"
        "  --card             the game's own memory card menus in place of the save slots' screens\n"
        "  --teleport [V:]MAP (developers) the player put at map file MAP's start at vblank V (0) or as soon after as\n"
        "                     the player is in control, keeping the game's progress (docs/QUICK_SAVES.md, Teleport)\n"
        "  --widescreen[=SHAPE]  a wider picture: 16:9 (bare), off, 16:10, 21:9, 32:9 or fill (the window's\n"
        "                     shape); the 3D world seen wider, as Holyland's (docs/WIDESCREEN.md)\n"
        "  --widescreen-hud-centred  with --widescreen, the HUD in the 4:3 middle, not at the picture's edges\n"
        "  --widescreen-menus-centred  with --widescreen, the menus in the 4:3 middle, not spread over the picture\n"
        "  --fov N            the 3D view's field across at 4:3, 30 to 120 degrees (75, the game's own; wider\n"
        "                     sees more at the sides, narrower zooms in; docs/FIELD_OF_VIEW.md)\n"
        "  --antialias MODE   the picture's anti-aliasing with the scene renderer: off (the default, the picture\n"
        "                     as drawn), fxaa or smaa (docs/ANTI_ALIASING.md)\n"
        "  --anisotropy N     anisotropic filtering with the scene renderer: up to N reads (1, off, the default:\n"
        "                     the PS2's bilinear; 2, 4, 8 or 16) along a pixel's footprint on a texture, for\n"
        "                     floors and walls at a grazing angle (docs/ANTI_ALIASING.md)\n"
        "  --screen-shader NAME  the picture drawn like a CRT or a tape shows it, with the scene renderer: off\n"
        "                     (the default), scanlines, crt, crt_curved, crt_hyllian or retro; their settings in\n"
        "                     settings.json (docs/SCREEN_SHADERS.md)\n"
        "In the window, F1 opens the developer menu (docs/DEV_MENU.md), Pause pauses the game, Shift+P shows the\n"
        "profiler (docs/PROFILING.md), F8 writes the flash recorder's pictures (docs/FLASH_RECORDER.md), F5 saves\n"
        "a state and F7 loads it (docs/SAVE_STATES.md), F2 quick saves and F4 loads (docs/QUICK_SAVES.md); the\n"
        "game's keys and these are rebound in settings.json (docs/CONTROLS.md).\n"
        "STA_PROFILE=1, STA_PROFILE_OUT=FILE and STA_PROFILE_SPIKE=MS record the frame profiler without the window.\n",
        stderr);
}

int port_whole_frame(void) {
    return !port_options.ps2_scanout;
}

int port_flicker_filter(void) {
    return port_options.flicker_filter || port_options.ps2_scanout;
}

static float flash_asked = -1.0f; /* --flash-recorder's seconds (-1: not given) */
static int start_area = -1;       /* --start-area (-1: not given) */
static const char *state_save_at; /* --state-save-at (NULL: not given) */
static const char *audio_dump;    /* --audio-dump FILE[,PERIOD[,PPM]] (NULL: not given) */
static const char *state_load;    /* --state-load (NULL: not given) */
static const char *quick_save_at; /* --quick-save-at (NULL: not given) */
static int save_slot_asked;       /* --save-slot was given */
static const char *quick_load;    /* --quick-load (NULL: not given) */

/* --clock YYYY-MM-DDTHH:MM:SS (Holyland's parse_clock): exactly that shape, digits where they go */
static int parse_clock(const char *text) {
    static const char shape[] = "0000-00-00T00:00:00";
    static const int at[6] = {0, 5, 8, 11, 14, 17}, digits[6] = {4, 2, 2, 2, 2, 2};
    int *f = port_options.clock_fields;

    if (strlen(text) != sizeof(shape) - 1) {
        return 0;
    }
    for (size_t k = 0; k < sizeof(shape) - 1; k++) {
        if (shape[k] == '0' ? !isdigit((unsigned char)text[k]) : text[k] != shape[k]) {
            return 0;
        }
    }
    for (int k = 0; k < 6; k++) {
        f[k] = 0;
        for (int d = 0; d < digits[k]; d++) {
            f[k] = f[k] * 10 + (text[at[k] + d] - '0');
        }
    }
    if (f[0] < 2000 ||
        f[0] > 2099 || f[1] < 1 || f[1] > 12 || f[2] < 1 || f[2] > 31 || f[3] < 0 || f[3] > 23 || f[4] < 0 ||
        f[4] > 59 || f[5] < 0 || f[5] > 59) {
        return 0;
    }
    port_options.clock_fixed = 1;
    return 1;
}

/* The options' defaults, before settings.json and the command line */
static void set_defaults(void) {
    port_options.renderer = PORT_RENDERER_SCENE;
    port_options.scale = 1;
    port_options.fov = PORT_FOV_GAME;
    port_options.anisotropy = PORT_ANISO_OFF;
    port_options.screen_look = port_screen_look_defaults();
    port_options.native_draw = 1;
    port_options.draw_native = 1;
    port_options.frame_rate = 60;
    port_options.game_speed_q = PORT_GAME_SPEED_LEAST_Q;
    port_options.hud_fade = PORT_HUD_FADE_OFF;
    port_options.pickup_card = 1;
    port_options.crosshair = PORT_CROSSHAIR_OFF;
    port_options.difficulty = PORT_DIFFICULTY_ORIGINAL;
    port_options.pause_when_open = 1;
    port_options.save_slot = 1;
    port_automap = port_automap_defaults();
    port_options.dump_every = 1;
}

/* --bind "ACTION:INPUT": the action's first slot for the keyboard or the controller, whichever the input is of */
static int bind_action(const char *spec) {
    const char *colon = strchr(spec, ':');
    char id[32];
    int action, binding;

    if (colon == NULL || (size_t)(colon - spec) >= sizeof(id)) {
        return 0;
    }
    memcpy(id, spec, (size_t)(colon - spec));
    id[colon - spec] = '\0';
    action = port_controls_action_from_id(id);
    if (action < 0 || !port_key_script_input(colon + 1, &binding)) {
        return 0;
    }
    port_controls_set_binding(action, BINDING_KIND(binding) >= BINDING_PAD ? BINDING_PAD_SLOT : 0, binding);
    return 1;
}

static void parse_options(int argc, char **argv) {
    int i;

    for (i = 1; i < argc; i++) {
        const char *arg = argv[i];

        if (strcmp(arg, "--disc") == 0 && i + 1 < argc) {
            port_options.disc = argv[++i];
        } else if (strcmp(arg, "--frames") == 0 && i + 1 < argc) {
            port_options.frames = strtoll(argv[++i], NULL, 10);
        } else if (strcmp(arg, "--fast") == 0) {
            port_options.fast = 1;
        } else if (strcmp(arg, "--headless") == 0) {
            port_options.headless = 1;
        } else if (strcmp(arg, "--audio-dump") == 0 && i + 1 < argc) {
            audio_dump = argv[++i];
        } else if (strcmp(arg, "--renderer") == 0 && i + 1 < argc) {
            const char *name = argv[++i];

            if (strcmp(name, "gs") == 0) {
                port_options.renderer = PORT_RENDERER_GS;
            } else if (strcmp(name, "native") == 0) {
                port_options.renderer = PORT_RENDERER_NATIVE;
            } else if (strcmp(name, "scene") == 0) {
                port_options.renderer = PORT_RENDERER_SCENE;
            } else if (strcmp(name, "none") == 0) {
                port_options.renderer = PORT_RENDERER_NONE;
            } else {
                usage();
                exit(2);
            }
        } else if (strcmp(arg, "--vu1") == 0 && i + 1 < argc) {
            const char *name = argv[++i];

            if (strcmp(name, "c") == 0) {
                port_options.vu1 = PORT_VU1_C;
            } else if (strcmp(name, "interp") == 0) {
                port_options.vu1 = PORT_VU1_INTERP;
            } else if (strcmp(name, "check") == 0) {
                port_options.vu1 = PORT_VU1_CHECK;
            } else {
                usage();
                exit(2);
            }
        } else if (strcmp(arg, "--widescreen") == 0) {
            port_options.widescreen = PORT_SHAPE_16_9;
        } else if (strcmp(arg, "--fov") == 0 && i + 1 < argc) {
            char *end = NULL;
            long fov = strtol(argv[++i], &end, 10);

            if (end == argv[i] || *end != '\0' || fov < PORT_FOV_LEAST || fov > PORT_FOV_MOST) {
                fprintf(stderr, "--fov wants %d to %d degrees, not %s\n", PORT_FOV_LEAST, PORT_FOV_MOST, argv[i]);
                exit(2);
            }
            port_options.fov = (int)fov;
        } else if (strcmp(arg, "--screen-shader") == 0 && i + 1 < argc) {
            int shader = port_screen_shader_from_name(argv[++i]);

            if (shader < 0) {
                fprintf(stderr, "--screen-shader wants off, scanlines, crt, crt_curved, crt_hyllian or retro, not %s\n",
                        argv[i]);
                exit(2);
            }
            port_options.screen_shader = shader;
        } else if (strcmp(arg, "--anisotropy") == 0 && i + 1 < argc) {
            char *end = NULL;
            long taps = strtol(argv[++i], &end, 10);

            if (end == argv[i] || *end != '\0' || !port_anisotropy_valid(taps)) {
                fprintf(stderr, "--anisotropy wants 1, 2, 4, 8 or 16, not %s\n", argv[i]);
                exit(2);
            }
            port_options.anisotropy = (int)taps;
        } else if (strcmp(arg, "--antialias") == 0 && i + 1 < argc) {
            int method = port_antialias_from_name(argv[++i]);

            if (method < 0) {
                fprintf(stderr, "--antialias wants off, fxaa or smaa, not %s\n", argv[i]);
                exit(2);
            }
            port_options.antialias = method;
        } else if (strcmp(arg, "--widescreen-hud-centred") == 0) {
            port_options.widescreen_hud = PORT_HUD_CENTRED;
        } else if (strcmp(arg, "--widescreen-menus-centred") == 0) {
            port_options.widescreen_menus = PORT_MENUS_CENTRED;
        } else if (strncmp(arg, "--widescreen=", 13) == 0) {
            port_options.widescreen = port_shape_from_name(arg + 13);
            if (port_options.widescreen < 0) {
                usage();
                exit(2);
            }
        } else if (strcmp(arg, "--language") == 0 && i + 1 < argc) {
            const char *value = argv[++i];
            if (strcmp(value, "en") != 0 && strcmp(value, "ja") != 0) {
                usage();
                exit(2);
            }
            port_options.english = strcmp(value, "en") == 0;
        } else if (strcmp(arg, "--draw") == 0 && i + 1 < argc) {
            const char *value = argv[++i];
            if (strcmp(value, "native") != 0 && strcmp(value, "ps2") != 0) {
                usage();
                exit(2);
            }
            port_options.draw_native = strcmp(value, "native") == 0;
        } else if (strcmp(arg, "--native-draw") == 0 && i + 1 < argc) {
            const char *value = argv[++i];

            if (strcmp(value, "on") == 0 || strcmp(value, "off") == 0) {
                port_options.native_draw = strcmp(value, "on") == 0;
            } else {
                usage();
                exit(2);
            }
        } else if (strcmp(arg, "--scale") == 0 && i + 1 < argc) {
            port_options.scale_auto = strcmp(argv[++i], "auto") == 0;
            port_options.scale = port_options.scale_auto ? 1 : (int)strtol(argv[i], NULL, 10);
            if (port_options.scale < 1 || port_options.scale > PORT_GS_SCALE_MOST) {
                usage();
                exit(2);
            }
        } else if (strcmp(arg, "--render-size") == 0 && i + 1 < argc) {
            const char *value = argv[++i];
            char *end;
            unsigned long width = strtoul(value, &end, 10);
            if (width < 640 || width > 3840 || (*end != 'x' && *end != 'X')) {
                fprintf(stderr, "--render-size expects WIDTHxHEIGHT from 640x448 through 3840x2160\n");
                exit(2);
            }
            const char *height_text = end + 1;
            unsigned long height = strtoul(height_text, &end, 10);
            if (height < 448 || height > 2160 || *end != '\0') {
                fprintf(stderr, "--render-size expects WIDTHxHEIGHT from 640x448 through 3840x2160\n");
                exit(2);
            }
            port_options.render_width = (uint32_t)width;
            port_options.render_height = (uint32_t)height;
        } else if (strcmp(arg, "--frame-rate") == 0 && i + 1 < argc) {
            char *end = NULL;
            long rate = strcmp(argv[++i], "screen") == 0 ? PORT_PACING_SCREEN : strtol(argv[i], &end, 10);

            if ((end != NULL && (end == argv[i] || *end != '\0')) || !port_pacing_valid(rate)) {
                fprintf(stderr, "--frame-rate wants 30, %d to %d or screen, not %s\n", PORT_PACING_LEAST,
                        PORT_PACING_MOST, argv[i]);
                exit(2);
            }
            port_options.frame_rate = (int)rate;
        } else if (strcmp(arg, "--game-speed") == 0 && i + 1 < argc) {
            char *end = NULL;
            double speed = strtod(argv[++i], &end);
            int quarters = end != argv[i] && *end == '\0' ? port_game_speed_quarters(speed) : 0;

            if (quarters == 0) {
                fprintf(stderr, "--game-speed wants 1 to 2 (in quarters), not %s\n", argv[i]);
                exit(2);
            }
            port_options.game_speed_q = quarters;
        } else if (strcmp(arg, "--hud-fade") == 0 && i + 1 < argc) {
            int fade = port_hud_fade_from_name(argv[++i]);

            if (fade < 0) {
                fprintf(stderr, "--hud-fade wants off, dim or hide, not %s\n", argv[i]);
                exit(2);
            }
            port_options.hud_fade = fade;
        } else if (strcmp(arg, "--difficulty") == 0 && i + 1 < argc) {
            int difficulty = port_difficulty_from_name(argv[++i]);

            if (difficulty < 0) {
                fprintf(stderr, "--difficulty wants original or citadel, not %s\n", argv[i]);
                exit(2);
            }
            port_options.difficulty = difficulty;
        } else if (strcmp(arg, "--crosshair") == 0 && i + 1 < argc) {
            int crosshair = port_crosshair_from_name(argv[++i]);

            if (crosshair < 0) {
                fprintf(stderr, "--crosshair wants off, guns or always, not %s\n", argv[i]);
                exit(2);
            }
            port_options.crosshair = crosshair;
        } else if (strcmp(arg, "--cheats") == 0 && i + 1 < argc) {
            if (!port_cheat_ask_names(argv[++i])) {
                fprintf(stderr, "--cheats wants equipment, items, stats or all, not %s\n", argv[i]);
                exit(2);
            }
        } else if (strcmp(arg, "--invincible") == 0) {
            port_cheat_set(PORT_CHEAT_INVINCIBLE, 1);
        } else if (strcmp(arg, "--enemies-ignore") == 0) {
            port_cheat_set(PORT_CHEAT_ENEMIES_IGNORE, 1);
        } else if (strcmp(arg, "--no-weight-limit") == 0) {
            port_cheat_set(PORT_CHEAT_NO_WEIGHT_LIMIT, 1);
        } else if (strcmp(arg, "--automap") == 0) {
            port_automap.enabled = 1;
        } else if (strcmp(arg, "--automap-cheats") == 0 && i + 1 < argc) {
            const char *what = argv[++i];

            port_automap.cheat_items = strstr(what, "items") != NULL;
            port_automap.cheat_mechanisms = strstr(what, "mechanisms") != NULL;
            port_automap.cheat_reveal = strstr(what, "reveal") != NULL;
            port_automap.cheat_enemies = strstr(what, "enemies") != NULL;
        } else if (strcmp(arg, "--extended-stats") == 0) {
            port_options.extended_stats = 1;
        } else if (strcmp(arg, "--pickup-card") == 0 && i + 1 < argc) {
            port_options.pickup_card = strcmp(argv[++i], "off") != 0;
            port_options.pickup_card_asked = 1;
        } else if (strcmp(arg, "--hold-item") == 0 && i + 1 < argc) {
            if (!port_pickup_card_add_test(argv[++i])) {
                fprintf(stderr, "--hold-item %s: not VBLANK:ITEM\n", argv[i]);
                exit(2);
            }
        } else if (strcmp(arg, "--vsync") == 0) {
            port_options.vsync = 1;
        } else if (strcmp(arg, "--adaptive-sync") == 0) {
            port_options.adaptive_sync = 1;
        } else if (strcmp(arg, "--compare-renderers") == 0) {
            port_options.compare_renderers = 1;
        } else if (strcmp(arg, "--dump-frames") == 0 && i + 1 < argc) {
            port_options.dump_frames = argv[++i];
        } else if (strcmp(arg, "--clock") == 0 && i + 1 < argc) {
            if (!parse_clock(argv[++i])) {
                fprintf(stderr, "--clock wants YYYY-MM-DDTHH:MM:SS (2000 to 2099), not %s\n", argv[i]);
                exit(2);
            }
        } else if (strcmp(arg, "--start-area") == 0 && i + 1 < argc) {
            char *end;
            long id = strtol(argv[++i], &end, 10);
            if (*end != '\0' || end == argv[i] || id < 0 || id > 159) {
                fprintf(stderr, "--start-area %s: not a map file's number (0 to 159)\n", argv[i]);
                exit(2);
            }
            start_area = (int)id;
        } else if (strcmp(arg, "--dump-at") == 0 && i + 1 < argc) {
            port_options.dump_at = argv[++i];
            if (!vblank_list_valid(port_options.dump_at)) {
                fprintf(stderr, "--dump-at %s: not V[,V|A-B...]\n", port_options.dump_at);
                exit(2);
            }
        } else if (strcmp(arg, "--dump-every") == 0 && i + 1 < argc) {
            port_options.dump_every = strtoll(argv[++i], NULL, 10);
        } else if (strcmp(arg, "--dump-from") == 0 && i + 1 < argc) {
            port_options.dump_from = strtoll(argv[++i], NULL, 10);
        } else if (strcmp(arg, "--event") == 0 && i + 1 < argc) {
            if (!port_dev_event_add(argv[++i])) {
                fprintf(stderr, "--event %s: not VBLANK:ID\n", argv[i]);
                exit(2);
            }
        } else if (strcmp(arg, "--saves") == 0 && i + 1 < argc) {
            port_options.saves = argv[++i];
        } else if (strcmp(arg, "--press") == 0 && i + 1 < argc) {
            if (!port_input_script_add(argv[++i])) {
                fprintf(stderr, "--press %s: not VBLANK:BUTTON[+BUTTON...][:HOLD]\n", argv[i]);
                exit(2);
            }
        } else if (strcmp(arg, "--key") == 0 && i + 1 < argc) {
            if (!port_key_script_add(argv[++i])) {
                fprintf(stderr, "--key %s: not VBLANK:INPUT[:HOLD]\n", argv[i]);
                exit(2);
            }
        } else if (strcmp(arg, "--menu-mouse") == 0 && i + 1 < argc) {
            PortControls controls = *port_controls();

            controls.menu_mouse = strcmp(argv[++i], "off") != 0;
            port_controls_set(&controls);
        } else if (strcmp(arg, "--stat-tooltips") == 0 && i + 1 < argc) {
            PortControls controls = *port_controls();

            controls.stat_tips = strcmp(argv[++i], "off") != 0;
            port_controls_set(&controls);
        } else if (strcmp(arg, "--bind") == 0 && i + 1 < argc) {
            if (!bind_action(argv[++i])) {
                fprintf(stderr, "--bind %s: not ACTION:INPUT\n", argv[i]);
                exit(2);
            }
        } else if (strcmp(arg, "--key-hints") == 0 && i + 1 < argc) {
            if (!port_key_hints_force(argv[++i])) {
                fprintf(stderr, "--key-hints %s: not symbols, keys, xbox, playstation or nintendo\n", argv[i]);
                exit(2);
            }
        } else if (strcmp(arg, "--dev-menu-shot") == 0 && i + 1 < argc) {
            if (!dev_menu_add_shots(argv[++i])) {
                fprintf(stderr, "--dev-menu-shot %s: not TAB@VBLANK[,...] (run, game, input, audio, kernel, picture, "
                                "log; a window is needed)\n", argv[i]);
                exit(2);
            }
        } else if (strcmp(arg, "--ps2-scanout") == 0) {
            port_options.ps2_scanout = 1;
        } else if (strcmp(arg, "--flicker-filter") == 0) {
            port_options.flicker_filter = 1;
        } else if (strcmp(arg, "--captures") == 0 && i + 1 < argc) {
            port_captures_set_folder(argv[++i]);
        } else if (strcmp(arg, "--flash-recorder") == 0 && i + 1 < argc) {
            if (!port_flash_parse(argv[++i], &flash_asked)) {
                fprintf(stderr, "--flash-recorder %s: not off, on or SECONDS (0 to %.0f)\n", argv[i],
                        (double)FLASH_SECONDS_MOST);
                exit(2);
            }
        } else if (strcmp(arg, "--profile-at") == 0 && i + 1 < argc) {
            if (!port_profile_run_at(argv[++i])) {
                fprintf(stderr, "--profile-at %s: not VBLANK:SECONDS:FILE\n", argv[i]);
                exit(2);
            }
        } else if (strcmp(arg, "--debug-at") == 0 && i + 1 < argc) {
            if (!port_debug_at_add(argv[++i])) {
                fprintf(stderr, "--debug-at %s: not WHAT@VBLANK[,...] (flash, profiler, run, slowest, save, shot; "
                                "at most %d)\n", argv[i], DEBUG_AT_MOST);
                exit(2);
            }
        } else if (strcmp(arg, "--record-gs") == 0 && i + 1 < argc) {
            port_options.record_gs = argv[++i];
        } else if (strcmp(arg, "--state-save-at") == 0 && i + 1 < argc) {
            state_save_at = argv[++i];
        } else if (strcmp(arg, "--state-load") == 0 && i + 1 < argc) {
            state_load = argv[++i];
        } else if (strcmp(arg, "--quick-save-at") == 0 && i + 1 < argc) {
            quick_save_at = argv[++i];
        } else if (strcmp(arg, "--quick-load") == 0 && i + 1 < argc) {
            quick_load = argv[++i];
        } else if (strcmp(arg, "--save-slot") == 0 && i + 1 < argc) {
            port_options.save_slot = atoi(argv[++i]);
            if (port_options.save_slot < 1 || port_options.save_slot > PORT_SAVE_SLOT_MOST) {
                fprintf(stderr, "--save-slot %s: not 1 to %d\n", argv[i], PORT_SAVE_SLOT_MOST);
                exit(2);
            }
            save_slot_asked = 1;
        } else if (strcmp(arg, "--card") == 0) {
            port_options.card_menus = 1;
        } else if (strcmp(arg, "--teleport") == 0 && i + 1 < argc) {
            if (!port_teleport_init(argv[++i])) {
                fprintf(stderr,
                        "--teleport %s: not [VBLANK:]MAP with a map on the disc (10 to 92: docs/QUICK_SAVES.md)\n",
                        argv[i]);
                exit(2);
            }
        } else if (strcmp(arg, "--record-from") == 0 && i + 1 < argc) {
            port_options.record_from = strtoll(argv[++i], NULL, 10);
        } else if (strcmp(arg, "--trace-kernel") == 0) {
            port_options.trace_kernel = 1;
        } else if (strcmp(arg, "--kill") == 0 && i + 1 < argc) {
            if (!port_dev_kill_init(argv[++i])) {
                fprintf(stderr, "--kill %s: not V:ID\n", argv[i]);
                exit(2);
            }
        } else if (strcmp(arg, "--place") == 0 && i + 1 < argc) {
            if (!port_dev_place_init(argv[++i])) {
                fprintf(stderr, "--place %s: not V:X,Y,Z[,YAW]\n", argv[i]);
                exit(2);
            }
        } else if (strcmp(arg, "--trace-player") == 0 && i + 1 < argc) {
            port_options.trace_player_every = strtoll(argv[++i], NULL, 10);
        } else {
            usage();
            exit(arg[0] == '-' && arg[1] == 'h' ? 0 : 2);
        }
    }
}

#ifdef _WIN32
#include <windows.h>
/* A crash on Windows says where it was (Holyland's crash_report): `llvm-addr2line -f -e citadel.exe ADDRESS` names
   the place. A crash in a driver or a Vulkan layer is not in citadel.exe: "module+offset" says which module. */
static void crash_where(const void *address, char *out, size_t size) {
    HMODULE module = NULL;
    char path[MAX_PATH] = "?";
    const char *name;

    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCSTR)address, &module) &&
        module != NULL) {
        GetModuleFileNameA(module, path, sizeof(path));
    }
    name = strrchr(path, '\\');
    snprintf(out, size, "%s+0x%llx", name != NULL ? name + 1 : path,
             (unsigned long long)((const char *)address - (const char *)module));
}

/* the callers, unwound from each module's .pdata (no symbols here: llvm-addr2line names citadel.exe's) */
static void crash_callers(const CONTEXT *crashed) {
#if defined(_M_X64) || defined(__x86_64__)
    CONTEXT context = *crashed;
    char where[MAX_PATH + 32];

    for (int depth = 0; depth < 32 && context.Rip != 0; depth++) {
        DWORD64 base = 0;
        PRUNTIME_FUNCTION function = RtlLookupFunctionEntry(context.Rip, &base, NULL);

        if (function == NULL) {
            context.Rip = *(DWORD64 *)context.Rsp; /* a leaf: the return address is on the stack */
            context.Rsp += 8;
        } else {
            void *handler_data = NULL;
            DWORD64 frame = 0;

            RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, context.Rip, function, &context, &handler_data, &frame, NULL);
        }
        if (context.Rip == 0) {
            break;
        }
        crash_where((const void *)context.Rip, where, sizeof(where));
        fprintf(stderr, "[port]   called from %p (%s)\n", (void *)context.Rip, where);
    }
#else
    (void)crashed;
#endif
}

static LONG WINAPI crash_report(EXCEPTION_POINTERS *e) {
    static volatile LONG reported;
    char where[MAX_PATH + 32];

    if (InterlockedExchange(&reported, 1) != 0) {
        return EXCEPTION_CONTINUE_SEARCH; /* (said once) */
    }

    crash_where(e->ExceptionRecord->ExceptionAddress, where, sizeof(where));
    fprintf(stderr, "[port] crashed: exception 0x%08lx at %p (%s)\n", (unsigned long)e->ExceptionRecord->ExceptionCode,
            e->ExceptionRecord->ExceptionAddress, where);
    fprintf(stderr, "[port] on thread %lu%s%s\n", (unsigned long)GetCurrentThreadId(),
            port_crash_note()[0] ? ", which was " : " (no note of what it was doing)", port_crash_note());
    if (e->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && e->ExceptionRecord->NumberParameters >= 2) {
        fprintf(stderr, "[port] (a %s of %p)\n", e->ExceptionRecord->ExceptionInformation[0] ? "write" : "read",
                (void *)e->ExceptionRecord->ExceptionInformation[1]);
    }
    crash_callers(e->ContextRecord);
    fflush(stderr);
    return EXCEPTION_CONTINUE_SEARCH;
}

/* The game runs on fibers of our own (port/platform/fiber.c): a crash on one never reaches the unhandled exception
   filter, which Windows calls from a thread's start, so the program ended with 0xC0000005 and not a word. The
   game's code handles no exceptions (an integer division is int_divide.c's, which goes first), so one there is the
   end: said here, as the filter would. */
static LONG WINAPI crash_on_fiber(EXCEPTION_POINTERS *e) {
    switch (e->ExceptionRecord->ExceptionCode) {
    case EXCEPTION_ACCESS_VIOLATION:
    case EXCEPTION_ILLEGAL_INSTRUCTION:
    case EXCEPTION_PRIV_INSTRUCTION:
    case EXCEPTION_IN_PAGE_ERROR:
    case EXCEPTION_INT_DIVIDE_BY_ZERO:
    case EXCEPTION_STACK_OVERFLOW:
        if (port_fiber_stack_has((const void *)(uintptr_t)e->ContextRecord->Rsp)) {
            return crash_report(e);
        }
        break;
    default:
        break;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

static const char *read_env(const char *name) {
    return getenv(name);
}

/* the log's first line: which build this is, and where the player's files are */
static void log_build(void) {
    port_log("Citadel %s%s(%s)%s; data folder %s", port_version, port_version[0] ? " " : "", port_build_rev,
             port_build_optimized ? "" : ", NOT OPTIMIZED: slow, a developer's Debug build", port_data_dir());
}

int main(int argc, char **argv) {
    port_name_thread("citadel"); /* (the game's thread: the frame profiler's lane) */
    port_play_process();         /* (Windows: out of power throttling; elsewhere nothing) */
    port_play_thread();          /* (the game's thread, in Windows's "Games" scheduling) */
#ifdef _WIN32
    SetUnhandledExceptionFilter(crash_report);
    AddVectoredExceptionHandler(0, crash_on_fiber); /* (last in line: int_divide.c's comes first) */
#endif
    /* settings.json and saves/ of the working folder (where they were until 2026-12-09) into a new data folder */
    data_dir_take_working_folder(data_dir_this_system(), read_env, ".");
    log_build();
    set_defaults();
    if (port_settings_kept(argc, argv)) {
        port_settings_load(); /* (the player's settings.json over the defaults; the command line over both) */
    }
    parse_options(argc, argv);
    if (port_options.render_width != 0 && (port_options.renderer != PORT_RENDERER_SCENE || !port_options.draw_native)) {
        fprintf(stderr, "--render-size requires --renderer scene --draw native\n");
        return 2;
    }
    port_frame_profiler_start();
    if (atexit(port_frame_profiler_stop) != 0) {
        port_log("no exit handler for the frame profiler (its CSV may be cut short)");
    }
    port_memory_init();
    port_address_init();
    ee_heap_reset();
    port_int_divide_init();
    port_disc_open(port_options.disc);
    if (port_options.english_disc) {
        port_log("game language: English patch detected. Use the original Japanese disc to switch languages.");
    } else {
        port_log("game language: %s", port_options.english ? "English (Mord of Swoonlight)" : "Japanese");
    }
    port_sound_driver_init();
    const PortGsDevice *gpu = port_gs_init();
    if (audio_dump != NULL) {
        open_audio_dump(audio_dump);
    }
    if (!port_options.headless && port_options.renderer != PORT_RENDERER_NONE) {
        if (port_window_open(gpu)) {
            port_settings_apply_window();
            port_gs_set_frame_rate(port_options.frame_rate); /* (the screen's rate known now: --frame-rate screen) */
            if (!port_audio_dump_on()) {
                port_audio_out_open(); /* sound with the window only: a headless run is silent */
            }
        } else {
            port_log("no window: running headless");
        }
    }
    /* the flash recorder: on with a window unless asked otherwise, off without one unless asked for */
    port_flash_set_seconds(flash_asked >= 0.0f ? flash_asked : port_window_is_open() ? FLASH_SECONDS_DEFAULT : 0.0f);
    if (start_area >= 0) {
        port_dev_set_start_area(start_area);
    }
    port_kernel_init();
    port_state_init(state_save_at, state_load);
    port_saves_start(!save_slot_asked);
    port_quick_init(quick_save_at, quick_load);
    return port_kernel_run(sta_game_main);
}
