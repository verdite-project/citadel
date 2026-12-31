/* A file of the game's archive (TARGET/STAZ.STZ) read whole off the disc image and unpacked, apart from the game: its own
   reader (src/game/core/archive.c, lz.c) goes through the drive's timing and one set of globals. Nothing here keeps
   any state, so that a thread of its own can read (port/platform/automap_disc.c). What is on the disc is checked: it is
   the player's file. */
#ifndef PORT_ARC_FILE_H
#define PORT_ARC_FILE_H

#include <stddef.h>
#include <stdint.h>

#include "port/disc_image.h"

#ifdef __cplusplus
extern "C" {
#endif

/* the archive's number for a file's name (File_HashName): of what follows its last slash, in upper case */
uint32_t arc_name_hash(const char *name);

/* how a file is packed (ArcEntry.tag[3] - '0', FileCompression) */
enum {
    ARC_STORED = 0,
    ARC_LZ_NEAR = 1, /* Lz_DecompressB: a match's distance as it is */
    ARC_LZ = 2,      /* Lz_Decompress: ... as its place in a list of those used last */
};

/* `size` bytes unpacked into out from the packed_size at packed: 1, or 0 when they are not that many or are damaged */
int arc_unpack(int packing, const uint8_t *packed, size_t packed_size, uint8_t *out, size_t size);

/* the file `name` of the archive that starts at sector `lsn` and is `bytes` long: 16-byte aligned, *size its length (the
   caller's, freed with arc_file_free), or NULL when it is not there or cannot be read */
uint8_t *arc_file_read(DiscImage *image, uint32_t lsn, uint32_t bytes, const char *name, size_t *size);
void arc_file_free(uint8_t *file);

#ifdef __cplusplus
}
#endif

#endif
