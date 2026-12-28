#ifndef PORT_UI_RECORD_H
#define PORT_UI_RECORD_H

#include "port/gs_backend.h"
#include "port/widescreen.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PORT_UI_MAX_QUADS 32
#define PORT_UI_MARK_NUM 2u

/* The game's sprite queue, filled with the float positions alongside the original VIF packets. */
int port_ui_on(void);
void port_ui_quad(uint32_t index, const float xy[4][2], const float uv[4], uint32_t rgba, int rotated);
void port_ui_sprite_identity(uint64_t id);
typedef enum PortUiBlend {
    PORT_UI_BLEND_COMPAT,
    PORT_UI_BLEND_ALPHA,
    PORT_UI_BLEND_ADDITIVE,
    PORT_UI_BLEND_SHADE,
    PORT_UI_BLEND_REPLACE /* times its alpha, nothing of what was there: the black between loads (ALPHA 0x88) */
} PortUiBlend;
PortUiBlend port_ui_set_blend(PortUiBlend blend);
void port_ui_select_blend(PortUiBlend blend);
int port_ui_set_depth_write(int write);
int port_ui_set_clamp(int clamp);
uint32_t port_ui_flush(uint32_t count, uint32_t prim, const PortModelTexture *texture, const void *tag,
                       const void *packed_quads);
uint32_t port_ui_flush_material(uint32_t count, uint32_t prim, const PortModelTexture *texture, uint64_t tex1,
                                const void *tag, const void *packed_quads);
uint32_t port_ui_batch(const PortGsUiQuad *quads, uint32_t count, uint32_t prim, const PortModelTexture *texture,
                       const void *packet, uint32_t qwords);
uint32_t port_ui_batch_material(const PortGsUiQuad *quads, uint32_t count, uint32_t prim,
                                const PortModelTexture *texture, uint64_t tex1, const void *packet, uint32_t qwords);
void port_ui_frame_sent(void);

/* The game thread's VIF1 dispatch. The packet sends normally if the mark or unpacked data did not match. */
void port_ui_mark(uint32_t mark);
void port_ui_cancel(void);
typedef enum PortUiOutcome {
    PORT_UI_UNRECORDED = 0,
    PORT_UI_RECORDED = 1,
    PORT_UI_EXPIRED,
    PORT_UI_UNPACK,
    PORT_UI_TARGET,
    PORT_UI_FEEDBACK
} PortUiOutcome;
int port_ui_skip_run(uint32_t pc, const uint8_t *data, uint32_t top);
PortUiOutcome port_ui_outcome(void);
void port_ui_trace_packet(const void *data, size_t bytes, uint32_t layer);
void port_ui_set_renderer(int (*draw)(const PortGsUi *));
void port_ui_forget(void);

/* Apply the current display's 2D anchors to a batch known to target the presentation framebuffer. */
void port_ui_widescreen(PortGsUiQuad *quads, uint32_t count, uint32_t prim, PortShape shape, int mark,
                        float inset);

#ifdef __cplusplus
}
#endif

#endif
