/* TEMPORARY stand-ins for the SDK calls the game makes whose parts are not ported yet: the MPEG movies (to be the IPU's
   decoder, as Holyland's port/sdk/libmpeg.c), the development host's files and the sound library's
   remote calls. Each logs once when the game first reaches it. */
#include "port/host.h"
#include "port/platform.h"
#include "sdk/libdev.h"
#include "sdk/libmpeg.h"
#include "sdk/libsdr.h"
#include "sdk/sifdev.h"

/* ---- MPEG movies: none plays yet (each ends at once) ---------------------------------------------- */
int sceMpegCreate(sceMpeg *mp, void *work_area, int work_area_size) {
    (void)mp, (void)work_area, (void)work_area_size;
    PORT_TODO("MPEG movies (they end at once)");
    return 0;
}
int sceMpegDelete(sceMpeg *mp) {
    (void)mp;
    return 0;
}
void sceMpegReset(sceMpeg *mp) {
    (void)mp;
}
sceMpegCallback sceMpegAddCallback(sceMpeg *mp, int type, sceMpegCallback callback, void *anyData) {
    (void)mp, (void)type, (void)anyData;
    return callback;
}
int sceMpegAddStrCallback(sceMpeg *mp, int type, int ch, sceMpegCallback callback, void *anyData) {
    (void)mp, (void)type, (void)ch, (void)callback, (void)anyData;
    return 0;
}
int sceMpegDemuxPssRing(sceMpeg *mp, void *pss, int pss_size, void *ring, int ring_size) {
    (void)mp, (void)pss, (void)ring, (void)ring_size;
    return pss_size;
}
int sceMpegGetPicture(sceMpeg *mp, void *rgb32, int mbcount) {
    (void)mp, (void)rgb32, (void)mbcount;
    return -1;
}
int sceMpegIsEnd(sceMpeg *mp) {
    (void)mp;
    return 1;
}
int sceMpegIsRefBuffEmpty(sceMpeg *mp) {
    (void)mp;
    return 1;
}

/* ---- The development host's files (host0:): there is none ---------------------------------------- */
int sceOpen(unsigned char *filename, int flag, ...) {
    (void)flag;
    port_log("sceOpen(%s): no development host on the PC", (const char *)filename);
    return -1;
}
int sceClose(int fd) {
    (void)fd;
    return -1;
}
int sceRead(int fd, void *buf, int nbyte) {
    (void)fd, (void)buf, (void)nbyte;
    return -1;
}
int sceLseek(int fd, int offset, int where) {
    (void)fd, (void)offset, (void)where;
    return -1;
}
int sceIoctl(int fd, int req, void *arg) {
    (void)fd, (void)req, (void)arg;
    return -1;
}

/* ---- VIF0 and VU0's micro mode: the game only resets them; VU0's macros are C (port/vu0_macro.h) --- */
void sceDevVif0Reset(void) {
}
void sceDevVu0Pause(void) {
}

/* ---- libsdr's remote calls to the sound library on the IOP: no sound yet --------------------------- */
int sceSdRemoteInit(void) {
    return 0;
}
int sceSdRemote(int arg, ...) {
    (void)arg;
    PORT_TODO("libsdr's sound calls (no sound yet)");
    return 0;
}
