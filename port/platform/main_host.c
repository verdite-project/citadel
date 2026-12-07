/* The program's entry: reads the command line, sets up the PS2's stand-ins, and runs the game's main as
   the EE's main thread (port/platform/kernel.c). */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/audio_out.h"
#include "port/dev_menu.h"
#include "port/ee_heap.h"
#include "port/host.h"
#include "port/input.h"
#include "port/log_ring.h"
#include "port/platform.h"
#include "port/window.h"
#include "port/sanitize.h"
#include "port/sound_driver.h"

#if PORT_ASAN
/* ASan's defaults for this program (ASAN_OPTIONS overrides them): no fake stacks, which would keep
   locals outside the EE threads' stacks, where they have no EE address (the game sends packets it builds
   on the stack by DMA); no leak check at exit */
const char *__asan_default_options(void) {
    return "detect_stack_use_after_return=0:detect_leaks=0";
}
#endif

PortOptions port_options;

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

static void usage(void) {
    fputs("usage: citadel --disc PATH [--frames N] [--fast] [--headless] [--renderer native|gs|none]\n"
          "               [--dump-frames DIR [--dump-every N] [--dump-from V]] [--trace-kernel]\n"
          "  --disc PATH        your Shadow Tower Abyss disc (SLPS-25217) as an .iso or .chd\n"
          "  --frames N         stop after N vblanks\n"
          "  --fast             do not hold the game to 59.94 vblanks a second\n"
          "  --headless         no window\n"
          "  --renderer NAME    native: the port's Vulkan 1.1 renderer (the default); gs: paraLLEl-GS, the\n"
          "                     reference; none: draw nothing\n"
          "  --compare-renderers draw with both; --dump-frames writes each one's picture and says how they differ\n"
          "  --dump-frames DIR  write the pictures as PNG files in DIR (every Nth vblank's with --dump-every, from\n"
          "                     vblank V with --dump-from)\n"
          "  --saves DIR        the memory card is the folder DIR/mc0 (saves/mc0)\n"
          "  --ps2-scanout      draw for an interlaced TV, as the PS2 did (the even-line shift as the view turns)\n"
          "  --event V:ID       (developers) ask for the game's menu ID at vblank V, as a map script does\n"
          "  --trace-player N   (developers) log the player's position every N vblanks\n"
          "  --press V:B[+B][:H] hold buttons B from vblank V for H vblanks (6), e.g. 700:circle (repeatable)\n"
          "  --dev-menu-shot TAB@V[,...] (developers) open the F1 menu on TAB at vblank V and write the window to\n"
          "                     dev_TAB_V.png\n"
          "In the window, F1 opens the developer menu (docs/DEV_MENU.md) and Pause pauses the game.\n",
            stderr);
}

int port_whole_frame(void) {
    return !port_options.ps2_scanout;
}

static void parse_options(int argc, char **argv) {
    int i;

    port_options.renderer = PORT_RENDERER_NATIVE;
    port_options.dump_every = 1;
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
        } else if (strcmp(arg, "--renderer") == 0 && i + 1 < argc) {
            const char *name = argv[++i];

            if (strcmp(name, "gs") == 0) {
                port_options.renderer = PORT_RENDERER_GS;
            } else if (strcmp(name, "native") == 0) {
                port_options.renderer = PORT_RENDERER_NATIVE;
            } else if (strcmp(name, "none") == 0) {
                port_options.renderer = PORT_RENDERER_NONE;
            } else {
                usage();
                exit(2);
            }
        } else if (strcmp(arg, "--compare-renderers") == 0) {
            port_options.compare_renderers = 1;
        } else if (strcmp(arg, "--dump-frames") == 0 && i + 1 < argc) {
            port_options.dump_frames = argv[++i];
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
        } else if (strcmp(arg, "--dev-menu-shot") == 0 && i + 1 < argc) {
            if (!dev_menu_add_shots(argv[++i])) {
                fprintf(stderr, "--dev-menu-shot %s: not TAB@VBLANK[,...] (run, game, input, audio, kernel, picture, "
                                "log; a window is needed)\n", argv[i]);
                exit(2);
            }
        } else if (strcmp(arg, "--ps2-scanout") == 0) {
            port_options.ps2_scanout = 1;
        } else if (strcmp(arg, "--trace-kernel") == 0) {
            port_options.trace_kernel = 1;
        } else if (strcmp(arg, "--trace-player") == 0 && i + 1 < argc) {
            port_options.trace_player_every = strtoll(argv[++i], NULL, 10);
        } else {
            usage();
            exit(arg[0] == '-' && arg[1] == 'h' ? 0 : 2);
        }
    }
}

int main(int argc, char **argv) {
    parse_options(argc, argv);
    port_memory_init();
    port_address_init();
    ee_heap_reset();
    port_int_divide_init();
    port_disc_open(port_options.disc);
    port_sound_driver_init();
    port_gs_init();
    if (!port_options.headless && port_options.renderer != PORT_RENDERER_NONE) {
        if (port_window_open()) {
            port_audio_out_open(); /* sound with the window only: a headless run is silent */
        } else {
            port_log("no window: running headless");
        }
    }
    port_kernel_init();
    return port_kernel_run(sta_game_main);
}
