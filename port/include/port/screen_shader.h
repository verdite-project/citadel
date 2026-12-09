/* The screen shaders, as Holyland's (port/include/port/screen_shader.h there): the picture drawn like a CRT or a taped
   copy shows it. A shader is one entry of port_screen_shader's table (by number and by name: --screen-shader,
   settings.json's "screen_shader") and one compute pass in the scene renderer (port/gs/scene/scn_vulkan.cpp's
   record_screen; the shaders in port/gs/scene/shaders/scn_screen_*.comp). Its settings are port_look_setting's table:
   settings.json's keys, their ranges and defaults, and the order the shaders take them in (PortScreenConstants). */
#ifndef PORT_SCREEN_SHADER_H
#define PORT_SCREEN_SHADER_H

#include <stddef.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    PORT_SCREEN_OFF,         /* the picture as drawn */
    PORT_SCREEN_SCANLINES,   /* dark gaps between the lines, the picture otherwise as drawn */
    PORT_SCREEN_CRT,         /* Timothy Lottes' CRT (public domain): a flat tube, an aperture grille */
    PORT_SCREEN_CRT_CURVED,  /* the same on a curved tube, a shadow mask */
    PORT_SCREEN_CRT_HYLLIAN, /* Hyllian's CRT (MIT): beams that widen with brightness, a phosphor mask (PORT_CRT_MASK_) */
    PORT_SCREEN_RETRO,       /* the retro look, every part its own setting (PORT_LOOK_RETRO_*) */
    PORT_SCREEN_COUNT
};

/* The retro shader's dithering patterns (PORT_LOOK_RETRO_DITHER) */
enum {
    PORT_RETRO_DITHER_NONE,   /* each colour rounded to the nearest level */
    PORT_RETRO_DITHER_BAYER2, /* a 2 x 2 ordered pattern */
    PORT_RETRO_DITHER_BAYER4, /* a 4 x 4 ordered pattern (the usual one) */
    PORT_RETRO_DITHER_BAYER8, /* an 8 x 8 ordered pattern: finer, for smooth skies */
    PORT_RETRO_DITHER_NOISE,  /* a hash, not a pattern: a grain */
    PORT_RETRO_DITHER_COUNT
};

/* The retro shader's tints (PORT_LOOK_RETRO_TINT) */
enum {
    PORT_RETRO_TINT_NONE,
    PORT_RETRO_TINT_SEPIA,
    PORT_RETRO_TINT_GREEN, /* a green phosphor screen */
    PORT_RETRO_TINT_AMBER, /* an amber monochrome monitor's */
    PORT_RETRO_TINT_COLD,  /* a little blue */
    PORT_RETRO_TINT_PURPLE,
    PORT_RETRO_TINT_BLUE,
    PORT_RETRO_TINT_RED,
    PORT_RETRO_TINT_PINK,
    PORT_RETRO_TINT_COUNT
};

/* Hyllian's phosphors (PORT_LOOK_CRT_MASK), in the picture's pixels: the 4K ones drawn larger */
enum {
    PORT_CRT_MASK_NONE,
    PORT_CRT_MASK_APERTURE, /* vertical stripes (Trinitron) */
    PORT_CRT_MASK_APERTURE_4K,
    PORT_CRT_MASK_SLOT, /* stripes in staggered slots */
    PORT_CRT_MASK_SLOT_4K,
    PORT_CRT_MASK_DOT, /* a delta of dots */
    PORT_CRT_MASK_DOT_4K,
    PORT_CRT_MASK_TV, /* a television's shadow mask, compressed */
    PORT_CRT_MASK_COUNT
};

typedef struct {
    const char *name;  /* settings.json's and the command line's */
    const char *label; /* a menu's */
} PortScreenShader;

/* The shader numbered shader, or NULL */
const PortScreenShader *port_screen_shader(int shader);
/* The shader named name, or -1 for none */
int port_screen_shader_from_name(const char *name);

/* The shaders' settings, in the order the shaders take them (PortScreenConstants' look) */
enum {
    PORT_LOOK_CRT_MASK,       /* Hyllian's phosphors: PORT_CRT_MASK_ */
    PORT_LOOK_CRT_CURVATURE,  /* Hyllian's on a curved tube: 0 or 1 */
    PORT_LOOK_CRT_SCANLINES,  /* Hyllian's scanline strength, percent */
    PORT_LOOK_CRT_BRIGHTNESS, /* Hyllian's brightness boost, percent */
    PORT_LOOK_RETRO_PIXELS,   /* game pixels a block is wide and tall */
    PORT_LOOK_RETRO_BITS,     /* bits a colour channel */
    PORT_LOOK_RETRO_DITHER,   /* PORT_RETRO_DITHER_ */
    PORT_LOOK_RETRO_DITHER_AMOUNT,
    PORT_LOOK_RETRO_GRAY, /* black and white: 0 or 1 */
    PORT_LOOK_RETRO_TINT, /* PORT_RETRO_TINT_ */
    PORT_LOOK_RETRO_GAMMA,
    PORT_LOOK_RETRO_CONTRAST,
    PORT_LOOK_RETRO_SATURATION,
    PORT_LOOK_RETRO_SCANLINES,
    PORT_LOOK_RETRO_CURVATURE, /* 0 or 1 */
    PORT_LOOK_RETRO_VIGNETTE,
    PORT_LOOK_RETRO_BRIGHTNESS,
    PORT_LOOK_RETRO_VHS_CHROMA, /* game pixels the colour comes apart at the edges */
    PORT_LOOK_RETRO_VHS_WOBBLE, /* the tape's faults (Retro Look Pro's VHS_RetroLook), percent */
    PORT_LOOK_RETRO_VHS_NOISE,
    PORT_LOOK_RETRO_VHS_CUT,
    PORT_LOOK_RETRO_VHS_SLIP,
    PORT_LOOK_RETRO_VHS_BARS,
    PORT_LOOK_COUNT
};

typedef struct {
    const char *name;   /* settings.json's key */
    int least, most;    /* its range */
    int initial;        /* Holyland's default */
    int per_unit;       /* the setting's steps in the shader's one: 100 for a percent, else 1 */
} PortLookSetting;

/* The setting numbered look (PORT_LOOK_*), or NULL */
const PortLookSetting *port_look_setting(int look);

/* Every shader setting, PORT_LOOK_* */
typedef struct PortScreenLook {
    int value[PORT_LOOK_COUNT];
} PortScreenLook;

/* Each setting its initial value */
PortScreenLook port_screen_look_defaults(void);

/* The grid the shaders draw on: the game's columns, and its lines as beams. Every game line is a beam where the
   picture has 3 pixels a line or more; below that a beam is two game lines, averaged, so the gaps between beams
   still show. */
typedef struct {
    float columns;       /* the game's pixels across */
    float lines;         /* beams down */
    float rows_per_beam; /* the game's lines in a beam: 1 or 2 */
} PortScreenGrid;

/* picture_w x picture_h drawn at scale_x x scale_y (the renderer's), shown letterbox_h pixels high. Scales under 1
   are taken as 1. */
PortScreenGrid port_screen_grid(int picture_w, int picture_h, int scale_x, int scale_y, int letterbox_h);

/* What a screen shader pass is given (screen.glsl's ScreenConstants, 128 bytes, as push constants) */
typedef struct {
    float rect[4];         /* x, y, width, height of the pass's target, in its pixels */
    float grid[2];         /* the game's columns and beams */
    float rows_per_beam;   /* 1, or 2 averaged */
    float look[PORT_LOOK_COUNT]; /* each setting in the shader's units: its value / per_unit */
    float time_s;          /* the clock the tape's faults move with, seconds */
    float picture_texels[2]; /* the picture the pass reads: its size */
} PortScreenConstants;

/* A pass's constants: into a width x height target from a picture_w x picture_h picture, the grid as given */
PortScreenConstants port_screen_constants(const PortScreenLook *look, PortScreenGrid grid, int width, int height,
                                          int picture_w, int picture_h, float time_s);

#ifdef __cplusplus
}
#endif

#endif
