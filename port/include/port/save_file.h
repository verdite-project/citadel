/* A save's file (port/platform/save_file.c): the game's save image with a small PC header, the same for a quick save
   (.staquick) and for a save point's save (.stasave), and what stands beside it. Any build reads either. The image is
   the bytes a memory card save holds, so nothing of the game's is left out.

   The file, every number little-endian whatever the build (written and read byte by byte, never as a C struct):
     0   "STAQUICK"
     8   u32 format version (1)
     12  u32 header size (40): what follows it is the PC block
     16  u32 the save image's first word ("PCSa", its first chunk's tag)
     20  u32 the save image's size in bytes (SaveData's: 0x7C20)
     24  u32 the PC block's size
     28  u32 0
     32  u64 FNV-1a hash of the PC block and the image
     40  the PC block (port/platform/quick_info.c)
     then the save image, exactly as Save_StoreGame made it */
#ifndef PORT_SAVE_FILE_H
#define PORT_SAVE_FILE_H

#include <stddef.h>
#include <stdint.h>

#include "port/quicksave.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SAVE_FILE_IMAGE_TAG 0x61534350u /* "PCSa" */
#define SAVE_FILE_IMAGE_MAX 0x40000u
#define SAVE_FILE_CARD_IMAGE 0x7C20u /* SaveData's size: a card save's */

/* Written whole beside its place, then put in place (the old one is kept if anything fails): 1 when written */
int save_file_write(const char *path, const uint8_t *image, size_t size, const PortQuickInfo *info);
/* The whole file checked, its image into `image` (NULL: only checked; else `size` must be the image's) and its info:
   NULL, or why not */
const char *save_file_read(const char *path, uint8_t *image, size_t size, PortQuickInfo *info);
/* The image size its header gives: NULL, or why it is no save */
const char *save_file_image_size(const char *path, size_t *size);

/* What a save image says of itself, as a quick save's info does, without the time */
int save_file_image_info(const uint8_t *image, size_t size, PortQuickInfo *info);

/* The file beside a save's: "q0.staquick" and ".stastate" give "q0.stastate". 1, or 0 when it does not fit */
int save_file_beside(char *out, size_t size, const char *save_path, const char *extension);
/* A whole file copied to `to` (written beside it, then put in place): 1 when done */
int save_file_copy(const char *from, const char *to);

/* A memory card file as the game writes them (Mc_StepWriteChecked): its size, then the data in blocks of 1 KB with a
   checksum each. `size` bytes into `data`: 1, or 0 when it is not whole */
int save_file_card_read(const char *path, uint8_t *data, size_t size);

#ifdef __cplusplus
}
#endif

#endif
