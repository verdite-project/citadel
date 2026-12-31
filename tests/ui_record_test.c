#include <stdio.h>
#include <string.h>

#include "port/ui_record.h"

static int failures;
static int drawn;
static PortGsUiQuad quad;
static PortDrawMaterial surface;
static const PortModelTexture *image;

#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);      \
            ++failures;                                                    \
        }                                                                  \
    } while (0)

static int draw(const PortGsUi *ui) {
    CHECK(ui->count == 1 && ui->prim == 0x15c && ui->texture == image);
    quad = ui->quads[0];
    surface = ui->surface;
    ++drawn;
    return 1;
}

/* The name a sprite drawn now is given */
static uint64_t quad_name(const float xy[4][2], const float uv[4], uint32_t rgba) {
    static const uint8_t tag[16], data[144];
    uint8_t vu[16384] = {0};

    quad.identity = 0;
    port_ui_quad(0, xy, uv, rgba, 0);
    const uint32_t mark = port_ui_flush(1, 0x15c, image, tag, data);
    port_ui_frame_sent();
    port_ui_mark(mark & 0xffffu);
    CHECK(port_ui_skip_run(0x786, vu, 0));
    return quad.identity;
}

static int draw_clear(const PortGsUi *ui) {
    CHECK(ui->count == 1 && ui->prim == 0x43 && !ui->texture);
    return PORT_UI_RECORDED;
}

static void copy_to_vu(uint8_t vu[16384], uint32_t top, const uint8_t tag[16], const uint8_t *data, size_t bytes) {
    size_t i;

    for (i = 0; i < 16; ++i) {
        vu[(top * 16 + i) % 16384] = tag[i];
    }
    for (i = 0; i < bytes; ++i) {
        vu[(top * 16 + 16 + i) % 16384] = data[i];
    }
}

int main(void) {
    const float xy[4][2] = {{16, 8}, {16, 24}, {32, 8}, {32, 24}};
    const float uv[4] = {9, 10, 16, 16};
    uint8_t tag[16] = {1, 2, 3}, data[144] = {4, 5, 6}, vu[16384] = {0};
    const uint32_t top = 1021, rgba = 0x80403020;
    uint32_t mark;

    CHECK(!port_ui_on());
    port_ui_set_renderer(draw);
    CHECK(port_ui_on());
    CHECK(port_ui_flush(1, 0x15c, NULL, tag, data) == 0);
    port_ui_quad(0, xy, uv, rgba, 0);
    mark = port_ui_flush(1, 0x15c, NULL, tag, data);
    CHECK(mark >> 16 == (0x0700u | PORT_UI_MARK_NUM));
    copy_to_vu(vu, top, tag, data, sizeof(data));

    port_ui_mark(mark & 0xffffu);
    CHECK(!port_ui_skip_run(0x786, vu, top)); /* not sent yet */
    CHECK(port_ui_outcome() == PORT_UI_EXPIRED);
    port_ui_frame_sent();
    port_ui_mark(mark & 0xffffu);
    vu[0] ^= 1;
    CHECK(!port_ui_skip_run(0x786, vu, top)); /* unpack differed */
    CHECK(port_ui_outcome() == PORT_UI_UNPACK);
    vu[0] ^= 1;
    port_ui_mark(mark & 0xffffu);
    CHECK(!port_ui_skip_run(0x678, vu, top));
    CHECK(!port_ui_skip_run(0x786, vu, top)); /* mark consumed by the other program */
    port_ui_mark(mark & 0xffffu);
    CHECK(port_ui_skip_run(0x786, vu, top));
    CHECK(drawn == 1 && quad.triangles == 3 && quad.v[0].rgba == rgba);
    CHECK(!surface.valid && quad.identity == 0);
    CHECK(quad.v[0].x == 1744.0f && quad.v[0].y == 1832.0f && quad.v[0].z == 1.0f);
    CHECK(quad.v[0].u == 9.5f && quad.v[3].u == 24.5f && quad.v[3].v == 25.5f);

    PortGsUiQuad centered = quad, sided = quad;
    PortShape wide = {16, 9};
    port_ui_widescreen(&centered, 1, 0x15c, wide, PORT_WIDESCREEN_2D, 0);
    port_ui_widescreen(&sided, 1, 0x15c, wide, PORT_WIDESCREEN_HUD_SIDES, 4);
    CHECK(centered.v[0].x == 1820.0f && sided.v[0].x == 1744.0f);
    PortGsUiQuad part = quad;
    port_ui_widescreen(&part, 1, 0x15c, wide, PORT_WIDESCREEN_MENU_CENTRE, 4);
    CHECK(part.v[0].x == 1820.0f);
    part = quad;
    port_ui_widescreen(&part, 1, 0x15c, wide, PORT_WIDESCREEN_MENU_LEFT, 4);
    CHECK(part.v[0].x == 1740.0f); /* against the edge: the HUD's inset is not the menus' */
    part = quad;
    port_ui_widescreen(&part, 1, 0x15c, wide, PORT_WIDESCREEN_MENU_RIGHT, 4);
    CHECK(part.v[0].x == 1900.0f);
    part = quad;
    part.v[0].x = part.v[1].x = 1628.0f; /* across the 4:3 frame's edge: not cut there */
    port_ui_widescreen(&part, 1, 0x15c, wide, PORT_WIDESCREEN_MENU_CENTRE, 0);
    CHECK(part.v[0].x == 1733.0f && part.v[0].u == quad.v[0].u);
    CHECK(centered.v[0].y == quad.v[0].y && sided.v[0].u == quad.v[0].u);
    port_ui_forget();
    port_ui_mark(mark & 0xffffu);
    CHECK(!port_ui_skip_run(0x786, vu, top));

    uint8_t packet[160];
    memcpy(packet, tag, sizeof(tag));
    memcpy(packet + sizeof(tag), data, sizeof(data));
    quad.triangles = 1;
    mark = port_ui_batch(&quad, 1, 0x15c, NULL, packet, sizeof(packet) / 16);
    CHECK(mark != 0);
    port_ui_frame_sent();
    port_ui_mark(mark & 0xffffu);
    CHECK(port_ui_skip_run(0x786, vu, top));
    CHECK(drawn == 2 && quad.triangles == 1);
    port_ui_frame_sent();
    port_ui_mark(mark & 0xffffu);
    CHECK(!port_ui_skip_run(0x786, vu, top));

    PortModelTexture texture = {.tex0 = (1ULL << 34) | (1ULL << 35)};
    image = &texture;
    port_ui_set_blend(PORT_UI_BLEND_ALPHA);
    port_ui_select_blend(PORT_UI_BLEND_ADDITIVE);
    port_ui_sprite_identity(11223344);
    port_ui_quad(0, xy, uv, rgba, 0);
    port_ui_sprite_identity(0);
    mark = port_ui_flush_material(1, 0x15c, image, 0x20, tag, data);
    port_ui_frame_sent();
    port_ui_mark(mark & 0xffffu);
    CHECK(port_ui_skip_run(0x786, vu, top));
    CHECK(quad.identity == 11223344 && surface.valid && surface.textured && surface.gouraud);
    CHECK(surface.alpha_a == 0 && surface.alpha_b == 2 && surface.alpha_c == 0 && surface.alpha_d == 1);
    CHECK(surface.linear && surface.texture_alpha && surface.texture_function == 1);
    CHECK(surface.clamp_u && surface.clamp_v);
    CHECK(surface.depth_test == 1 && surface.depth_write == 1 && !surface.alpha_test);

    /* Direct HUD triangles use the same sampler as the queued sprites
       but the screen overlay never writes depth. State is snapshotted. */
    CHECK(port_ui_set_depth_write(0) == 1);
    mark = port_ui_batch_material(&quad, 1, 0x15c, image, 0x20, packet, sizeof(packet) / 16);
    CHECK(mark != 0 && port_ui_set_depth_write(1) == 0);
    port_ui_select_blend(PORT_UI_BLEND_ALPHA);
    port_ui_frame_sent();
    port_ui_mark(mark & 0xffffu);
    CHECK(port_ui_skip_run(0x786, vu, top));
    CHECK(surface.valid && surface.textured && surface.linear && surface.alpha_b == 2);
    CHECK(!surface.depth_write && surface.depth_test == 1);

    /* The startup logo repeats on both axes. A later batch and a new session clamp again. */
    CHECK(port_ui_set_clamp(0) == 1);
    port_ui_quad(0, xy, uv, rgba, 0);
    mark = port_ui_flush_material(1, 0x15c, image, 0x20, tag, data);
    CHECK(port_ui_set_clamp(1) == 0);
    port_ui_frame_sent();
    port_ui_mark(mark & 0xffffu);
    CHECK(port_ui_skip_run(0x786, vu, top));
    CHECK(surface.valid && !surface.clamp_u && !surface.clamp_v);
    port_ui_set_clamp(0);
    port_ui_forget();
    CHECK(port_ui_set_clamp(1) == 1);
    port_ui_set_blend(PORT_UI_BLEND_ALPHA);

    const float empty_bar[4][2] = {{16, 8}, {16, 24}, {16, 8}, {16, 24}};
    const float empty_uv[4] = {0, 0.125f, 0, 16};
    const uint32_t packed_end = 0xFFFFFFF8u;
    memcpy(data + 5 * 16, &packed_end, sizeof(packed_end));
    memcpy(data + 7 * 16, &packed_end, sizeof(packed_end));
    port_ui_quad(0, empty_bar, empty_uv, rgba, 0);
    mark = port_ui_flush_material(1, 0x15c, image, 0x20, tag, data);
    CHECK(mark != 0);
    copy_to_vu(vu, top, tag, data, sizeof(data));
    port_ui_frame_sent();
    port_ui_mark(mark & 0xffffu);
    CHECK(port_ui_skip_run(0x786, vu, top));
    CHECK(surface.clamp_u && surface.clamp_v);
    CHECK(quad.v[0].u == 0.5f && quad.v[2].u == 1023.5f && quad.v[3].u == 1023.5f);
    CHECK(quad.v[0].v == 0.625f && quad.v[2].x == quad.v[0].x);
    /* A list's row keeps its pieces' names wherever it is drawn; another row, element or list has others. */
    uint64_t names[6];
    port_ui_row(PORT_UI_LIST_SAVE_SLOTS, 3);
    port_ui_element(7, 40, 1);
    names[0] = quad_name(xy, uv, rgba);
    names[1] = quad_name(xy, uv, rgba);
    port_ui_glyph_queued(0);
    port_ui_element(8, 41, 1); /* (the row at another of the layout's places) */
    names[2] = quad_name(xy, uv, rgba);
    port_ui_row(PORT_UI_LIST_SAVE_SLOTS, 4);
    port_ui_element(7, 40, 1);
    names[3] = quad_name(xy, uv, rgba);
    port_ui_element_end();
    port_ui_row_end();
    port_ui_glyph_drawn(0, 0);
    names[4] = quad_name(xy, uv, rgba);
    port_ui_glyph_drawn(0, 1);
    names[5] = quad_name(xy, uv, rgba);
    port_ui_sprite_identity(0);
    CHECK(names[0] == names[2]);
    CHECK(port_ui_list_of(names[0]) == PORT_UI_LIST_SAVE_SLOTS && port_ui_list_of(names[5]) == PORT_UI_LIST_SAVE_SLOTS);
    CHECK(port_ui_list_of(0) == PORT_UI_LIST_NONE && port_ui_list_of(0xff00000000000001ull) == PORT_UI_LIST_NONE);
    for (int i = 0; i < 6; ++i) {
        CHECK(names[i] != 0);
        for (int k = 0; k < i; ++k) {
            CHECK(names[i] != names[k] || (i == 2 && k == 0));
        }
    }
    CHECK(quad_name(xy, uv, rgba) == 0);
    /* A movie transition may replay a complete, untextured clear after
       a later send. Neither changed packets nor a state load can reuse it. */
    port_ui_set_renderer(draw_clear);
    quad.triangles = 1;
    quad.identity = 0;
    memcpy(packet + sizeof(tag), data, sizeof(data));
    mark = port_ui_batch(&quad, 1, 0x43, NULL, packet, sizeof(packet) / 16);
    port_ui_frame_sent();
    port_ui_frame_sent();
    port_ui_mark(mark & 0xffffu);
    CHECK(port_ui_skip_run(0x786, vu, top));
    vu[0] ^= 1;
    port_ui_mark(mark & 0xffffu);
    CHECK(!port_ui_skip_run(0x786, vu, top) && port_ui_outcome() == PORT_UI_UNPACK);
    vu[0] ^= 1;
    port_ui_forget();
    port_ui_mark(mark & 0xffffu);
    CHECK(!port_ui_skip_run(0x786, vu, top));
    return failures != 0;
}
