/* A quick save's PC block (port/platform/quick_info.c), as Holyland's: what the file says about itself, packed into
   bytes and back, every number little-endian whatever the build. The layout is described with the file's in
   port/platform/quicksave.c. */
#ifndef PORT_QUICK_INFO_H
#define PORT_QUICK_INFO_H

#include <stdint.h>

#include "port/quicksave.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PORT_QUICK_INFO_SIZE 56u     /* the block written now */
#define PORT_QUICK_INFO_SIZE_MIN 56u /* the shortest a reader takes (the first files') */

/* Packs info into PORT_QUICK_INFO_SIZE bytes at p */
void port_quick_info_pack(uint8_t *p, const PortQuickInfo *info);
/* Unpacks a block of `size` bytes (at least PORT_QUICK_INFO_SIZE_MIN): a longer one's rest, a later format's
   additions, is skipped */
void port_quick_info_unpack(const uint8_t *p, uint32_t size, PortQuickInfo *info);

#ifdef __cplusplus
}
#endif

#endif
