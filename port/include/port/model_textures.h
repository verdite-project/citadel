/* A model's texture decoded once from the game's file, not read back from GS memory (docs/plans/native-renderer.md,
   slice 3).

   Each textured batch the game draws names its texture (PortDrawBatch.texture): one entry of a TTIX table in a
   loaded file. Each of the texture's levels and its palette is a DMA chain in the file that Tex_Upload sends the GS
   every frame: a RET tag, VIF DIRECT, a GIF A+D packet (TRXPOS, TRXREG, TRXDIR) and the image, the texels in the
   order a transfer sends them (row by row, in the format the transfer names, which for every texture the game
   draws is the texture's own). So the texels are read straight from the file, without the GS's memory or its
   layout, into RGBA8: R in the low byte, the alpha as the GS keeps it (0x80 is 1), as the scene renderer's decode of
   GS memory makes them. A palette's colours are the ones the GS's CLUT load would take (CSM1: in an 8-bit
   palette, entries 8-15 and 16-23 of each 32 swapped).

   Kept by their bytes: a 64-bit hash of the levels' and the palette's bytes and the format names the decode, so a
   file freed and its pool block used again can never be drawn with another file's texture. A texture is hashed the
   first time it is met in a frame (the bytes Tex_Upload sends the GS each frame anyway, about 750 KB in the walk);
   after that the frame finds it by where it is. Unused for PORT_MODEL_TEXTURES_KEPT_FRAMES frames, a decode is
   dropped. The texels are not kept here: the renderer takes a copy when one is decoded (decoded_now).

   Decoded: PSMCT32, PSMT8 and PSMT4 sent as themselves, with PSMCT32 palettes (CSM1), as the game's models are (the
   walk and the 28 areas' starts, 2026-12-13). Others are counted (not_decoded) and drawn with the GS's.

   One thread: the game's. */
#ifndef PORT_MODEL_TEXTURES_H
#define PORT_MODEL_TEXTURES_H

#include <stdint.h>

#include "port/draw_record.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The largest texture: 1024 x 1024 (TEX0's TW and TH at most 10), its levels after it */
#define PORT_MODEL_TEXTURE_MOST_TEXELS (1024u * 1024u * 4u / 3u + 16u)

/* A texture decoded. texels (with decoded_now) holds its levels one after another, level 0 first, level i
   max(width >> i, 1) by max(height >> i, 1) texels, row by row. */
typedef struct PortModelTexture {
    uint64_t serial;        /* the decode's number, never given to another; 0: not decoded (none, or not one this
                               decodes: the batch takes the GS's) */
    int decoded_now;        /* 1 the first time it is handed out: texels hold it, for the renderer to copy now */
    const uint32_t *texels; /* (decoded_now) valid until the next call */
    uint32_t width, height; /* level 0's: 1 << TW, 1 << TH */
    uint32_t levels;        /* the file's: 1 to 7 */
} PortModelTexture;

/* The batch's texture: decoded now, or as it was the first time its bytes were met */
PortModelTexture port_model_texture(const PortDrawTexture *texture);

/* A light map (PortDrawBatch.light_map, 3e): as port_model_texture, the same decode and keeping, but dropped after
   PORT_LIGHT_MAPS_KEPT_FRAMES unused: LightTex_Build lights it in the view's space, so the game makes one anew
   whenever the camera turns, and most are never met again */
#define PORT_LIGHT_MAPS_KEPT_FRAMES 30
PortModelTexture port_light_map_texture(const PortDrawTexture *light_map);

/* The decode itself, kept nowhere: the texture's levels into texels (at most max_texels), its sizes into width,
   height and levels. Returns the texels written, or 0 when it is not one this decodes. No state; any thread. */
uint32_t port_model_texture_read(const PortDrawTexture *texture, uint32_t *texels, uint32_t max_texels,
                                 uint32_t *width, uint32_t *height, uint32_t *levels);

/* A frame is done: decodes unused for PORT_MODEL_TEXTURES_KEPT_FRAMES frames (a light map's
   PORT_LIGHT_MAPS_KEPT_FRAMES) are dropped, dropped(serial, ctx)
   called for each (NULL: none told); the textures met this frame are hashed again when next met */
#define PORT_MODEL_TEXTURES_KEPT_FRAMES 600
typedef void (*PortModelTextureDropped)(uint64_t serial, void *ctx);
void port_model_textures_frame(PortModelTextureDropped dropped, void *ctx);

typedef struct PortModelTexturesTally {
    uint64_t decoded;      /* textures decoded */
    uint64_t found;        /* lookups that found the texture decoded */
    uint64_t hashed;       /* lookups that hashed its bytes (the first in a frame) */
    uint64_t hashed_bytes;
    uint64_t not_decoded;  /* textures in a format or a chain this does not decode */
    uint64_t kept;         /* decodes kept now */
} PortModelTexturesTally;
PortModelTexturesTally port_model_textures_tally(void);

/* Every decode dropped (the tests, and at exit) */
void port_model_textures_clear(void);

#ifdef __cplusplus
}
#endif

#endif
