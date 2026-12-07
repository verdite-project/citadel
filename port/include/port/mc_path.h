/* Memory card paths (port/sdk/mc_path.c): a name the game gives libmc, made into a path under the card's
   folder on the host. Pure: no file is touched. */
#ifndef PORT_MC_PATH_H
#define PORT_MC_PATH_H

#include <stddef.h>

#define MC_PATH_MAX 1024 /* a host path, and a card path (the card's own limit is far below) */

/* The card path a name means: absolute when it starts with '/', else under current_dir (absolute, "/" at the
   root). Writes it, starting with '/' and without '.', '..' or empty parts, to out. Returns 1, or 0 when the name
   cannot be a card path: '..', a backslash or a character below 0x20 in it, or too long. */
int mc_card_path(const char *current_dir, const char *name, char *out, size_t size);

/* The host path of a card path (from mc_card_path): card_folder followed by it. Returns 1, or 0 if too long. */
int mc_host_path(const char *card_folder, const char *card_path, char *out, size_t size);

#endif
