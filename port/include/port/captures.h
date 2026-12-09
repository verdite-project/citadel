/* Where the developers' captures go: the flash recorder's folders (F8, port/include/port/flash_recorder.h), the
   profile runs (Shift+P's Shift+B, port/include/port/profile_run.h) and the overlay's pictures (--debug-at shot@V).
   --captures DIR, or captures/ in the data folder (port_data_dir). port/platform/captures.c.

   Any thread may call these; the folder is set once, before the game starts. */
#ifndef PORT_CAPTURES_H
#define PORT_CAPTURES_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The folder (--captures; the data folder's captures/ until set). folder is kept, not copied: the command line's. */
void port_captures_set_folder(const char *folder);
const char *port_captures_folder(void);

/* path made as a folder if it is not one: 1 when it is one now (made, or there already) */
int port_make_folder(const char *path);

/* "<folder>/<stem>_<vblank, 6 digits>_<YYYYmmdd-HHMMSS>" and ".<extension>" unless extension is NULL (a folder's
   name) into out (size bytes), the captures folder made. 0 when it did not fit in out, or the folder could not be
   made (out then holds what it could). */
int port_capture_path(const char *stem, uint64_t vblank, const char *extension, char *out, size_t size);

#ifdef __cplusplus
}
#endif

#endif
