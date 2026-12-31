/* The parts of the PS2's C and compiler runtime whose results the game depends on, where the host's
   differ or are missing (port/include/port/game_names.h points the game's calls here):
   - rand and srand: newlib's, as the SDK built it (RAND_MAX 0x7FFFFFFF, seed 1);
   - mktime: newlib's, on the game's 9-int struct tm (the host's struct tm is larger);
   - _ctype_: newlib's character classes, which the SDK's ctype.h macros index;
   - dpadd: libgcc's soft-float double add, which the game calls by name;
   - abs_call: libc's abs, under the name CodeWarrior's calls use (config/linker_syms.txt).
   - sprintf: the host's, its numbers rounded as newlib's were.
   From Holyland's port/sdk/libc_ps2.c for rand and mktime. */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "port/host.h"
#include "port/libc_ps2.h"
#include "port/platform.h"
#include "port/savestate.h"

static int32_t rand_next = 1;

void ps2_srand(unsigned int seed) {
    rand_next = (int32_t)seed;
}

/* newlib's rand as the SDK built it: next = next * 1103515245 + 12345, the low 31 bits */
int ps2_rand(void) {
    rand_next = (int32_t)((uint32_t)rand_next * 0x41C64E6Du + 0x3039u);
    return rand_next & 0x7FFFFFFF;
}

/* newlib's mktime as the SDK built it, with no time zone set: normalises the fields, fills in the
   day of the week and of the year, clears tm_isdst, and returns seconds since 1970 as the EE's
   32-bit time_t. fields is the game's 9-int struct tm (CalendarTime): the host's struct tm can be
   larger (glibc adds tm_gmtoff and tm_zone), so the host's mktime would write past it. */
static int days_in_month(int year, int month) {
    static const int days[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    int y = year + 1900;
    int leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    return days[month] + (month == 1 && leap);
}

static int days_in_year(int year) {
    return 365 + (days_in_month(year, 1) == 29);
}

/* a / b and a % b rounded towards minus infinity, as newlib's normalisation does */
static void carry(int *low, int *high, int range) {
    int q = *low / range;
    int r = *low % range;
    if (r < 0) {
        r += range;
        q--;
    }
    *low = r;
    *high += q;
}

int ps2_mktime(int *fields) {
    enum { SEC, MIN, HOUR, MDAY, MON, YEAR, WDAY, YDAY, ISDST };
    int64_t days;
    int64_t seconds;
    int year;
    int month;

    carry(&fields[SEC], &fields[MIN], 60);
    carry(&fields[MIN], &fields[HOUR], 60);
    carry(&fields[HOUR], &fields[MDAY], 24);
    carry(&fields[MON], &fields[YEAR], 12);
    while (fields[MDAY] <= 0) {
        if (--fields[MON] < 0) {
            fields[MON] = 11;
            fields[YEAR]--;
        }
        fields[MDAY] += days_in_month(fields[YEAR], fields[MON]);
    }
    while (fields[MDAY] > days_in_month(fields[YEAR], fields[MON])) {
        fields[MDAY] -= days_in_month(fields[YEAR], fields[MON]);
        if (++fields[MON] > 11) {
            fields[MON] = 0;
            fields[YEAR]++;
        }
    }

    fields[YDAY] = fields[MDAY] - 1;
    for (month = 0; month < fields[MON]; month++) {
        fields[YDAY] += days_in_month(fields[YEAR], month);
    }
    if (fields[YEAR] > 10000 || fields[YEAR] < -10000) {
        return -1;
    }
    days = fields[YDAY];
    for (year = 70; year < fields[YEAR]; year++) {
        days += days_in_year(year);
    }
    for (year = fields[YEAR]; year < 70; year++) {
        days -= days_in_year(year);
    }
    fields[WDAY] = (int)(((days + 4) % 7 + 7) % 7); /* 1 January 1970 was a Thursday */
    fields[ISDST] = 0;
    seconds = days * 86400 + fields[HOUR] * 3600 + fields[MIN] * 60 + fields[SEC];
    return (int)(uint32_t)seconds;
}

/* newlib's ctype table: [0] is EOF's, then one entry for each character 0 to 127 (the classes of
   sdk/ctype.h: _U 01, _L 02, _N 04, _S 010, _P 020, _C 040, _X 0100, _B 0200); 128 to 255 have none. */
const char _ctype_[257] = {
    0, 0o40, 0o40, 0o40, 0o40, 0o40, 0o40, 0o40, 0o40, 0o40, 0o50, 0o50, 0o50, 0o50, 0o50, 0o40,
    0o40, 0o40, 0o40, 0o40, 0o40, 0o40, 0o40, 0o40, 0o40, 0o40, 0o40, 0o40, 0o40, 0o40, 0o40, 0o40,
    0o40, 0o210, 0o20, 0o20, 0o20, 0o20, 0o20, 0o20, 0o20, 0o20, 0o20, 0o20, 0o20, 0o20, 0o20, 0o20,
    0o20, 0o04, 0o04, 0o04, 0o04, 0o04, 0o04, 0o04, 0o04, 0o04, 0o04, 0o20, 0o20, 0o20, 0o20, 0o20,
    0o20, 0o20, 0o101, 0o101, 0o101, 0o101, 0o101, 0o101, 0o01, 0o01, 0o01, 0o01, 0o01, 0o01, 0o01, 0o01,
    0o01, 0o01, 0o01, 0o01, 0o01, 0o01, 0o01, 0o01, 0o01, 0o01, 0o01, 0o01, 0o20, 0o20, 0o20, 0o20,
    0o20, 0o20, 0o102, 0o102, 0o102, 0o102, 0o102, 0o102, 0o02, 0o02, 0o02, 0o02, 0o02, 0o02, 0o02, 0o02,
    0o02, 0o02, 0o02, 0o02, 0o02, 0o02, 0o02, 0o02, 0o02, 0o02, 0o02, 0o02, 0o20, 0o20, 0o20, 0o20,
    0o40, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0,
};

/* libgcc's dp-bit double add: IEEE, rounding to nearest, which the host's double add is when it runs
   in the host's float mode (the game's fibers round toward zero: switch around it) */
double dpadd(double a, double b) {
    uint32_t mode = port_host_float_begin();
    volatile double sum = a + b;

    port_host_float_end(mode);
    return sum;
}

int abs_call(int value) {
    return value < 0 ? -value : value;
}

/* Linker symbols the game takes the address of: the small-data base a thread's gpReg gets (unused on
   the PC) and the program's start, which the ending's stream record keeps (never called) */
int32_t _gp;

void text_start(void) {
    PORT_FATAL("text_start called");
}

/* (a save state) rand's seed */
void port_libc_state(PortStateIo *io) {
    PORT_STATE(io, rand_next);
    PORT_STATE(io, _gp);
}

/* The game's sprintf. The EE's float unit rounds toward zero, but the PS2's library made text of a
   number without it: 1.3 is "1.3", which the C library here gives as "1.2" in the EE's mode. */
int ps2_sprintf(char *str, const char *fmt, ...) {
    uint32_t saved = port_host_float_begin();
    va_list ap;
    int length;

    va_start(ap, fmt);
    length = vsprintf(str, fmt, ap);
    va_end(ap);
    port_host_float_end(saved);
    return length;
}
