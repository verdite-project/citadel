/* A static model texture decoded from the game's TTIX table on the game thread. The queued draws own
   their copies. The key includes dimensions and colour bytes, so reuse of a Texture slot cannot alias a
   previous image in the renderer. Resident images and the light-map pass still use GS material state. */
#ifndef PORT_MODEL_TEXTURE_H
#define PORT_MODEL_TEXTURE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct PortModelTexture {
    uint64_t key;
    uint64_t tex0; /* game format and dimensions, before queued uploads assign the VRAM address */
    uint32_t width, height;
    const uint32_t *rgba; /* R in the low byte, alpha in game units */
} PortModelTexture;

/* Only TEX_KIND_FILE. The slot is the index into tex_slots and table is the TTIX at Texture.offset,
   with bytes remaining in that file. NULL when the transfer layout is unsupported. */
const PortModelTexture *port_model_texture(uint32_t slot, const void *table, size_t bytes, uint32_t index, uint64_t tex0);
/* Tex_SetTex0 installs a game file in a slot. Invalidate even if the same table address is reused. */
void port_model_texture_replace(uint32_t slot);
/* Once per frame sent. Replaced textures live through the draws already in flight. */
void port_model_texture_frame(void);
void port_model_texture_clear(void);

#ifdef __cplusplus
}
#endif

#endif
