/* The screen shaders' tables, grid and constants (port/include/port/screen_shader.h) */
#include "port/screen_shader.h"

/* The least picture pixels a beam for its gap to show: under it the gaps only beat against the pixels */
#define LEAST_PIXELS_A_BEAM 3

static const PortScreenShader shaders[PORT_SCREEN_COUNT] = {
    {"off", "Off"},                 /* PORT_SCREEN_OFF (in the enum's order) */
    {"scanlines", "Scanlines"},     /* PORT_SCREEN_SCANLINES */
    {"crt", "CRT"},                 /* PORT_SCREEN_CRT */
    {"crt_curved", "Curved CRT"},   /* PORT_SCREEN_CRT_CURVED */
    {"crt_hyllian", "Hyllian CRT"}, /* PORT_SCREEN_CRT_HYLLIAN */
    {"retro", "Retro"},             /* PORT_SCREEN_RETRO */
};

/* (in PORT_LOOK_*'s order; Holyland's names, ranges and defaults) */
static const PortLookSetting looks[PORT_LOOK_COUNT] = {
    {"crt_mask", 0, PORT_CRT_MASK_COUNT - 1, PORT_CRT_MASK_APERTURE, 1},
    {"crt_curvature", 0, 1, 0, 1},
    {"crt_scanlines", 0, 100, 72, 100},
    {"crt_brightness", 100, 200, 100, 100},
    {"retro_pixels", 1, 8, 1, 1},
    {"retro_bits", 1, 8, 5, 1},
    {"retro_dither", 0, PORT_RETRO_DITHER_COUNT - 1, PORT_RETRO_DITHER_BAYER4, 1},
    {"retro_dither_amount", 0, 100, 100, 100},
    {"retro_gray", 0, 1, 0, 1},
    {"retro_tint", 0, PORT_RETRO_TINT_COUNT - 1, PORT_RETRO_TINT_NONE, 1},
    {"retro_gamma", 50, 200, 100, 100},
    {"retro_contrast", 50, 200, 100, 100},
    {"retro_saturation", 0, 200, 100, 100},
    {"retro_scanlines", 0, 100, 0, 100},
    {"retro_curvature", 0, 1, 0, 1},
    {"retro_vignette", 0, 100, 0, 100},
    {"retro_brightness", 100, 200, 100, 100},
    {"retro_vhs_chroma", 0, 8, 0, 1},
    {"retro_vhs_wobble", 0, 100, 0, 100},
    {"retro_vhs_noise", 0, 100, 0, 100},
    {"retro_vhs_cut", 0, 100, 0, 100},
    {"retro_vhs_slip", 0, 100, 0, 100},
    {"retro_vhs_bars", 0, 100, 0, 100},
};

const PortScreenShader *port_screen_shader(int shader) {
    return shader >= 0 && shader < PORT_SCREEN_COUNT ? &shaders[shader] : NULL;
}

int port_screen_shader_from_name(const char *name) {
    for (int s = 0; name != NULL && s < PORT_SCREEN_COUNT; s++) {
        if (strcmp(shaders[s].name, name) == 0) {
            return s;
        }
    }
    return -1;
}

const PortLookSetting *port_look_setting(int look) {
    return look >= 0 && look < PORT_LOOK_COUNT ? &looks[look] : NULL;
}

PortScreenLook port_screen_look_defaults(void) {
    PortScreenLook look;
    for (int i = 0; i < PORT_LOOK_COUNT; i++) {
        look.value[i] = looks[i].initial;
    }
    return look;
}

PortScreenGrid port_screen_grid(int picture_w, int picture_h, int scale_x, int scale_y, int letterbox_h) {
    PortScreenGrid grid = {0, 0, 1};
    if (picture_w <= 0 || picture_h <= 0) {
        return grid;
    }
    scale_x = scale_x < 1 ? 1 : scale_x;
    scale_y = scale_y < 1 ? 1 : scale_y;
    const int columns = picture_w / scale_x > 0 ? picture_w / scale_x : 1;
    const int lines = picture_h / scale_y > 0 ? picture_h / scale_y : 1;
    grid.columns = (float)columns;
    if (letterbox_h >= LEAST_PIXELS_A_BEAM * lines || lines < 2) {
        grid.lines = (float)lines;
        grid.rows_per_beam = 1;
    } else {
        const int beams = (lines + 1) / 2; /* (two lines a beam, the last alone when odd) */
        grid.lines = (float)beams;
        grid.rows_per_beam = 2;
    }
    return grid;
}

PortScreenConstants port_screen_constants(const PortScreenLook *look, PortScreenGrid grid, int width, int height,
                                          int picture_w, int picture_h, float time_s) {
    PortScreenConstants c = {{0.0f, 0.0f, (float)width, (float)height}, {grid.columns, grid.lines},
                             grid.rows_per_beam, {0}, time_s, {(float)picture_w, (float)picture_h}};
    for (int i = 0; i < PORT_LOOK_COUNT; i++) {
        int v = look->value[i];
        v = v < looks[i].least ? looks[i].least : v > looks[i].most ? looks[i].most : v;
        c.look[i] = (float)v / (float)looks[i].per_unit;
    }
    return c;
}
