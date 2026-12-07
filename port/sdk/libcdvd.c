/* libcdvd for the PC port (the game's sdk/libcdvd.h): the disc drive, reading the user's disc through
   port/platform/disc.c. A read is done by the time it returns, so the drive is never busy and never
   reports an error. From Holyland's port/sdk/libcdvd.c. */
#include <string.h>
#include <time.h>

#include "port/host.h"
#include "port/platform.h"
#include "sdk/libcdvd.h"

#define SCECD_COMPLETE 2

static uint32_t stream_lsn; /* the movie stream's next sector (sceCdStStart, sceCdStSeek) */

int sceCdInit(int init_mode) {
    (void)init_mode;
    return 1;
}

int sceCdMmode(int media) {
    (void)media;
    return 1;
}

int sceCdDiskReady(int mode) {
    (void)mode;
    return SCECD_COMPLETE;
}

int sceCdSync(int mode) {
    (void)mode;
    return 0;
}

int sceCdGetError(void) {
    return 0;
}

int sceCdSearchFile(sceCdlFILE *fp, const char *name) {
    uint32_t lsn, size;
    const char *base;
    size_t i;

    if (!port_disc_find(name, &lsn, &size)) {
        port_log("sceCdSearchFile: no %s on the disc", name);
        return 0;
    }
    fp->lsn = lsn;
    fp->size = size;
    /* the name as the directory has it: the last part of the path, with its version */
    base = strrchr(name, '\\');
    base = base ? base + 1 : name;
    memset(fp->name, 0, sizeof(fp->name));
    for (i = 0; base[i] != 0 && i < sizeof(fp->name) - 1; i++) {
        fp->name[i] = base[i];
    }
    memset(fp->date, 0, sizeof(fp->date));
    return 1;
}

int sceCdRead(int lsn, int sectors, void *buf, sceCdRMode *mode) {
    (void)mode;
    if (lsn < 0 || sectors < 0 || !port_disc_read((uint32_t)lsn, (uint32_t)sectors, buf)) {
        PORT_FATAL("sceCdRead: sectors %d..%d are not on the disc", lsn, lsn + sectors - 1);
    }
    return 1;
}

static unsigned char bcd(int value) {
    return (unsigned char)(((value / 10) << 4) | (value % 10));
}

/* The drive's clock, in BCD: the host's time in Japan's (UTC+9), which a PS2 keeps whatever its region. */
int sceCdReadClock(sceCdCLOCK *rtc) {
    time_t now = time(NULL) + 9 * 60 * 60;
    struct tm utc;

#ifdef _WIN32
    gmtime_s(&utc, &now);
#else
    gmtime_r(&now, &utc);
#endif
    rtc->stat = 0;
    rtc->second = bcd(utc.tm_sec);
    rtc->minute = bcd(utc.tm_min);
    rtc->hour = bcd(utc.tm_hour);
    rtc->pad = 0;
    rtc->day = bcd(utc.tm_mday);
    rtc->month = bcd(utc.tm_mon + 1);
    rtc->year = bcd(utc.tm_year % 100);
    return 1;
}

/* ---- Streaming (the movie player): reads go straight from the disc, a whole request at once ---- */
int sceCdStInit(int bufmax, int bankmax, void *buf) {
    (void)bufmax;
    (void)bankmax;
    (void)buf;
    return 1;
}

int sceCdStStart(int lsn, sceCdRMode *mode) {
    (void)mode;
    stream_lsn = (uint32_t)lsn;
    return 1;
}

int sceCdStSeek(int lsn) {
    stream_lsn = (uint32_t)lsn;
    return 1;
}

int sceCdStStop(void) {
    return 1;
}

int sceCdStRead(int sectors, void *buf, int mode, int *err) {
    (void)mode;
    *err = 0;
    if (sectors < 0 || !port_disc_read(stream_lsn, (uint32_t)sectors, buf)) {
        /* past the disc's end: what a drive gives is no sectors */
        return 0;
    }
    stream_lsn += (uint32_t)sectors;
    return sectors;
}
