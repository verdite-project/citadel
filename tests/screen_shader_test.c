/* The screen shaders' tables, grid and constants (port/include/port/screen_shader.h): names both ways; every
   setting's default in its range; the grid's beams of one game line where the picture has 3 pixels a line, of two
   below; the constants in the table's units, clamped to its ranges, and sized as screen.glsl's.

     screen_shader_test */
#include <stdio.h>

#include "port/screen_shader.h"

static int failures = 0;

static void check(int ok, const char *what) {
    if (!ok) {
        fprintf(stderr, "screen_shader_test: %s\n", what);
        failures++;
    }
}

int main(void) {
    for (int s = 0; s < PORT_SCREEN_COUNT; s++) {
        check(port_screen_shader_from_name(port_screen_shader(s)->name) == s, "a shader's name not its own");
    }
    check(port_screen_shader(PORT_SCREEN_COUNT) == NULL && port_screen_shader(-1) == NULL, "a shader past the table");
    check(port_screen_shader_from_name("CRT") == -1 && port_screen_shader_from_name(NULL) == -1, "a wrong name taken");

    PortScreenLook look = port_screen_look_defaults();
    for (int i = 0; i < PORT_LOOK_COUNT; i++) {
        const PortLookSetting *l = port_look_setting(i);
        check(l != NULL && l->least <= l->initial && l->initial <= l->most && l->per_unit >= 1,
              "a setting's default outside its range");
        check(look.value[i] == l->initial, "a default not the table's");
    }
    check(port_look_setting(PORT_LOOK_COUNT) == NULL, "a setting past the table");

    /* 640 x 448 at 3x: 1344 high, 3 a line: a beam a line */
    PortScreenGrid grid = port_screen_grid(1920, 1344, 3, 3, 1344);
    check(grid.columns == 640.0f && grid.lines == 448.0f && grid.rows_per_beam == 1.0f, "3x not a beam a line");
    /* at 2x, 2 a line: beams of two lines */
    grid = port_screen_grid(1280, 896, 2, 2, 896);
    check(grid.columns == 640.0f && grid.lines == 224.0f && grid.rows_per_beam == 2.0f, "2x not two lines a beam");
    /* a wide picture: its columns by its own scale across */
    grid = port_screen_grid(2560, 1344, 3, 3, 1344);
    check(grid.columns == 853.0f, "a wide picture's columns");
    grid = port_screen_grid(0, 448, 1, 1, 448);
    check(grid.columns == 0.0f && grid.lines == 0.0f, "no picture, a grid");
    grid = port_screen_grid(640, 448, 0, -1, 448);
    check(grid.columns == 640.0f, "a scale under 1 not taken as 1");

    look.value[PORT_LOOK_CRT_SCANLINES] = 50;
    look.value[PORT_LOOK_RETRO_BITS] = 99;      /* (past its range) */
    look.value[PORT_LOOK_CRT_BRIGHTNESS] = 0;   /* (under it) */
    grid = port_screen_grid(1920, 1344, 3, 3, 1344);
    PortScreenConstants c = port_screen_constants(&look, grid, 1920, 1344, 640, 224, 2.5f);
    check(c.rect[2] == 1920.0f && c.rect[3] == 1344.0f && c.rect[0] == 0.0f, "the target's rect");
    check(c.look[PORT_LOOK_CRT_SCANLINES] == 0.5f, "a percent not a fraction");
    check(c.look[PORT_LOOK_RETRO_BITS] == 8.0f && c.look[PORT_LOOK_CRT_BRIGHTNESS] == 1.0f, "not clamped");
    check(c.look[PORT_LOOK_CRT_MASK] == (float)PORT_CRT_MASK_APERTURE, "a choice not as it is");
    check(c.picture_texels[0] == 640.0f && c.picture_texels[1] == 224.0f && c.time_s == 2.5f, "the picture, the time");
    check(sizeof(PortScreenConstants) == 132, "not screen.glsl's 132 bytes");

    if (failures == 0) {
        printf("screen_shader_test: ok\n");
    }
    return failures != 0;
}
