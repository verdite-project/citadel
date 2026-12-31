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

/* Whose the sprites and letters drawn next are, so that the pictures between the game's frames find each again. A list
   whose rows pass through the layout's places names the row itself (port_ui_row): the rows are drawn with the same
   plates, in an order that shifts as the list turns, and cannot be told apart by what they show. Elsewhere the layout's
   element is the name (port_ui_element). Within one, sprites and letters are counted as they are drawn. */
typedef enum PortUiList {
    PORT_UI_LIST_NONE,
    PORT_UI_LIST_SAVE_SLOTS,
    PORT_UI_LIST_LOAD_SLOTS,
    PORT_UI_LIST_ANIM /* + the game's ui_anims index, under 24 */
} PortUiList;
#define PORT_UI_LISTS 32u
/* A name's top byte: PORT_UI_LIST_NAMES + the list for a row's pieces, PORT_UI_ELEMENT_NAMES for an element's. The names
   given by port_ui_sprite_identity have 0 there, or 0xff. */
#define PORT_UI_NAME_BITS 56
#define PORT_UI_ELEMENT_NAMES 0xDFu
#define PORT_UI_LIST_NAMES 0xE0u
/* The list a piece's name is of, or PORT_UI_LIST_NONE */
static inline uint32_t port_ui_list_of(uint64_t name) {
    const uint32_t kind = (uint32_t)(name >> PORT_UI_NAME_BITS);
    return kind > PORT_UI_LIST_NAMES && kind < 0xFFu ? kind - PORT_UI_LIST_NAMES : (uint32_t)PORT_UI_LIST_NONE;
}
void port_ui_row(uint32_t list, uint32_t row);
void port_ui_row_end(void);
void port_ui_element(uint32_t group, int32_t id, uint32_t sprite);
void port_ui_element_end(void);
/* A letter waits in the game's text_glyphs, drawn later and more than once: its name kept as it is queued, and given to
   the sprite drawn next. */
void port_ui_glyph_queued(uint32_t index);
void port_ui_glyph_drawn(uint32_t index, uint32_t copy);
typedef enum PortUiBlend {
    PORT_UI_BLEND_COMPAT,
    PORT_UI_BLEND_ALPHA,
    PORT_UI_BLEND_ADDITIVE,
    PORT_UI_BLEND_SHADE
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

/* Apply the current display's 2D anchors to a batch known to target the presentation framebuffer. inset: the HUD
   area's (PORT_WIDESCREEN_HUD_SIDES). */
void port_ui_widescreen(PortGsUiQuad *quads, uint32_t count, uint32_t prim, PortShape shape, int mark,
                        float inset);

#ifdef __cplusplus
}
#endif

#endif
