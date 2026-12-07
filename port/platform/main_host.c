/* The program's entry: reads the command line, sets up the PS2's stand-ins, and runs the game's main as
   the EE's main thread (port/platform/kernel.c). */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/ee_heap.h"
#include "port/host.h"
#include "port/platform.h"
#include "port/sound_driver.h"

PortOptions port_options;

void port_log(const char *fmt, ...) {
    uint32_t mode = port_host_float_begin();
    va_list args;

    fputs("[port] ", stderr);
    va_start(args, fmt);
    vfprintf(stderr, fmt, args);
    va_end(args);
    fputc('\n', stderr);
    port_host_float_end(mode);
}

static void usage(void) {
    fputs("usage: citadel --disc PATH [--frames N] [--fast] [--headless] [--trace-kernel]\n"
          "  --disc PATH    your Shadow Tower Abyss disc (SLPS-25217) as an .iso or .chd\n"
          "  --frames N     stop after N vblanks\n"
          "  --fast         do not hold the game to 59.94 vblanks a second\n"
          "  --headless     no window\n",
            stderr);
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
        } else if (strcmp(arg, "--trace-kernel") == 0) {
            port_options.trace_kernel = 1;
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
    port_kernel_init();
    return port_kernel_run(sta_game_main);
}
