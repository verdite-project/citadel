#include <stdio.h>
#include <string.h>

#include "port/ui_record.h"

static int failures;
static int drawn;
static PortGsUiQuad quad;

#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);      \
            ++failures;                                                    \
        }                                                                  \
    } while (0)

static int draw(const PortGsUi *ui) {
    CHECK(ui->count == 1 && ui->prim == 0x15c && ui->texture == NULL);
    quad = ui->quads[0];
    ++drawn;
    return 1;
}

static void copy_to_vu(uint8_t vu[16384], uint32_t top, const uint8_t tag[16], const uint8_t data[144]) {
    uint32_t i;

    for (i = 0; i < 16; ++i) {
        vu[(top * 16 + i) % 16384] = tag[i];
    }
    for (i = 0; i < 144; ++i) {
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
    copy_to_vu(vu, top, tag, data);

    port_ui_mark(mark & 0xffffu);
    CHECK(!port_ui_skip_run(0x786, vu, top)); /* not sent yet */
    port_ui_frame_sent();
    port_ui_mark(mark & 0xffffu);
    vu[0] ^= 1;
    CHECK(!port_ui_skip_run(0x786, vu, top)); /* unpack differed */
    vu[0] ^= 1;
    port_ui_mark(mark & 0xffffu);
    CHECK(!port_ui_skip_run(0x678, vu, top));
    CHECK(!port_ui_skip_run(0x786, vu, top)); /* mark consumed by the other program */
    port_ui_mark(mark & 0xffffu);
    CHECK(port_ui_skip_run(0x786, vu, top));
    CHECK(drawn == 1 && quad.triangles == 3 && quad.v[0].rgba == rgba);
    CHECK(quad.v[0].x == 1744.0f && quad.v[0].y == 1832.0f && quad.v[0].z == 1.0f);
    CHECK(quad.v[0].u == 9.5f && quad.v[3].u == 24.5f && quad.v[3].v == 25.5f);

    PortGsUiQuad centered = quad, sided = quad;
    PortShape wide = {16, 9};
    port_ui_widescreen(&centered, 1, 0x15c, wide, PORT_WIDESCREEN_2D, 0);
    port_ui_widescreen(&sided, 1, 0x15c, wide, PORT_WIDESCREEN_HUD_SIDES, 4);
    CHECK(centered.v[0].x == 1820.0f && sided.v[0].x == 1744.0f);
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
    return failures != 0;
}
