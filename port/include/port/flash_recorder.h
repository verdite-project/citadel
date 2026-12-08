/* F8, the flash recorder (docs/FLASH_RECORDER.md): for a picture that was wrong for a moment, which a screenshot
   misses. Ported from Holyland's (port/debug/debug.c, port_debug_flash_record).

   Every picture the renderer reads back at a vblank (the scene renderer's at the GS's own size, whatever its scale)
   is copied into a ring of the last few seconds
   (port/include/port/flash_ring.h). F8 hands the ring to a thread of its own ("sta-flash"), which writes it into a
   folder in the captures folder (port/include/port/captures.h), flash_<vblank>_<time>/:

     0000.png ...  the pictures, oldest first
     pictures.txt  each picture's file, vblank, phase (always 0: Citadel shows no pictures between vblanks) and
                   seconds before the last, as Holyland's: tools/flash_find.py reads it
     log.txt       the last lines of the port's log (port/include/port/log_ring.h)
     state.txt     the vblank, the renderer, the player (area, position, HP)

   A notice over the picture says where (port/include/port/overlay.h), and again once it is written. While it writes,
   the ring takes no pictures; F8 again then only says so. Holyland's folder also has a GS capture of the next vblanks,
   a quick save and a save state: Citadel has none of those yet.

   --flash-recorder off|on|SECONDS (2 by default with a window; off without one unless asked for). The game's thread,
   except the writer. */
#ifndef PORT_FLASH_RECORDER_H
#define PORT_FLASH_RECORDER_H

#include <stdint.h>

#include "port/gs_backend.h"

#ifdef __cplusplus
extern "C" {
#endif

#define FLASH_SECONDS_DEFAULT 2.0f
#define FLASH_SECONDS_MOST 30.0f

/* The seconds kept (0: off), before the first picture. --flash-recorder's text: 1 when it parses */
int port_flash_parse(const char *value, float *seconds);
void port_flash_set_seconds(float seconds);
float port_flash_seconds(void);

/* 1 while the recorder takes pictures (on, and not writing): port_gs_vblank reads one back for it at every vblank */
int port_flash_wants_pictures(void);
/* A vblank's picture, copied into the ring */
void port_flash_keep(const PortGsFrame *picture, uint64_t vblank);

/* F8: the ring and the rest handed to the writer, a notice shown */
void port_flash_record(void);
/* Each vblank: the writer's end noticed, its notice shown, the ring taken back */
void port_flash_vblank(void);
/* Waits for the writer and lets the ring go (at exit; registered by the first port_flash_set_seconds) */
void port_flash_shutdown(void);

#ifdef __cplusplus
}
#endif

#endif
