/* File, animated and light-map images decoded on the game thread. Queued draws
   own their copies. Dimensions and colour bytes identify the renderer's image
   even if the game reuses a Texture slot. */
#ifndef PORT_MODEL_TEXTURE_H
#define PORT_MODEL_TEXTURE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum PortModelTextureKind {
    PORT_TEXTURE_FILE, PORT_TEXTURE_LIGHT_MAP, PORT_TEXTURE_ANIMATED, PORT_TEXTURE_PALETTE16, PORT_TEXTURE_EMPTY
} PortModelTextureKind;

typedef struct PortModelTexture {
    uint64_t key;
    uint64_t tex0; /* game format and dimensions, before queued uploads assign the VRAM address */
    uint32_t width, height;
    const uint32_t *rgba; /* R in the low byte, alpha in game units */
    PortModelTextureKind kind;
} PortModelTexture;

/* Only TEX_KIND_FILE. The slot is the index into tex_slots and table is the TTIX at Texture.offset,
   with bytes remaining in that file. NULL when the transfer layout is unsupported. */
const PortModelTexture *port_model_texture(uint32_t slot, const void *table, size_t bytes, uint32_t index, uint64_t tex0);
/* Game bridge in texture.c. Never retain pointers into a compacting file. */
struct Texture;
const PortModelTexture *port_game_texture(const struct Texture *tex);
const PortModelTexture *port_model_texture_resident(uint32_t slot);
const PortModelTexture *port_model_light_map(const uint32_t *rgba);

/* The game emits each layer of a texture animation as one or sixteen scroll/wave rectangles.
   Destination coordinates are integer pixels, source coordinates are in sixteenths. */
typedef struct PortTextureLayer {
    const PortModelTexture *source;
    uint32_t colour;
    uint8_t blend, a, b, c, d, fix, linear, pabe;
} PortTextureLayer;

void port_texture_animation_begin(uint32_t slot, uint64_t tex0, uint32_t width, uint32_t height);
void port_texture_animation_rect(const PortTextureLayer *layer, int x0, int y0, int x1, int y1,
                                 int u0, int v0, int u1, int v1);
int port_texture_animation_end(void);
/* Tex_SetTex0 installs a game file in a slot. Invalidate even if the same table address is reused. */
void port_model_texture_replace(uint32_t slot);
/* Once per frame sent. Replaced textures live through the draws already in flight. */
void port_model_texture_frame(void);
void port_model_texture_clear(void);

#ifdef __cplusplus
}
#endif

#endif
