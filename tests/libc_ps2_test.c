/* The game's sprintf (port/sdk/libc_ps2.c) in the EE's float mode: numbers as the PS2's library wrote them. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/host.h"
#include "port/libc_ps2.h"
#include "port/platform.h"

static int failed;

/* (text_start, never called here, would end the program with it) */
void port_fatal(const char *file, int line, const char *fmt, ...) {
    fprintf(stderr, "%s:%d: %s\n", file, line, fmt);
    exit(1);
}

static void expect(const char *got, const char *want) {
    if (strcmp(got, want) != 0) {
        fprintf(stderr, "got \"%s\", not \"%s\"\n", got, want);
        failed = 1;
    }
}

int main(void) {
    char text[64], want[64];
    uint32_t host = port_host_float_begin();
    uint32_t mode;
    volatile float ten = 10.0f;
    int tenths;

    /* every weight an item or a load can have, divided as the game does it */
    for (tenths = 0; tenths < 3000; tenths++) {
        float weight;

#if defined(__x86_64__) || defined(__i386__)
        __builtin_ia32_ldmxcsr(PORT_MXCSR_EE);
#endif
        weight = (float)tenths / ten;
        ps2_sprintf(text, "/%3.1f", weight);
#if defined(__x86_64__) || defined(__i386__)
        mode = __builtin_ia32_stmxcsr();
        if ((mode & ~PORT_MXCSR_FLAGS) != PORT_MXCSR_EE) {
            fprintf(stderr, "the EE's mode was not put back\n");
            failed = 1;
        }
#else
        (void)mode;
#endif
        port_host_float_end(host);
        snprintf(want, sizeof(want), "/%d.%d", tenths / 10, tenths % 10);
        expect(text, want);
    }
    if (ps2_sprintf(text, "%d %s", 12, "a") != 4) {
        failed = 1;
    }
    expect(text, "12 a");
    return failed;
}
