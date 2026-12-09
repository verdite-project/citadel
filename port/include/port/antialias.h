/* The picture's anti-aliasing (Holyland's port/antialias.h): the methods the scene renderer has, by number and by
   name (--antialias, settings.json's "antialias"). A method is one entry here and one pass in the scene renderer
   (port/gs/scene/scn_vulkan.cpp, record_antialias), run over the picture after the PCRTC's scanout makes it, before
   anything reads it (the window, a read-back, --dump-frames). paraLLEl-GS and the native renderer draw the picture
   as it is. */
#ifndef PORT_ANTIALIAS_H
#define PORT_ANTIALIAS_H

#include <stddef.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    PORT_AA_OFF,  /* the picture as drawn */
    PORT_AA_FXAA, /* FXAA over the picture at the renderer's resolution (port/gs/scene/shaders/scn_fxaa.comp) */
    PORT_AA_SMAA, /* SMAA 1x over the picture at the renderer's resolution (port/gs/scene/shaders/scn_smaa.glsl) */
    PORT_AA_COUNT
};

typedef struct {
    const char *name;  /* settings.json's and the command line's */
    const char *label; /* a menu's */
} PortAntiAlias;

static inline const PortAntiAlias *port_antialias(int method) {
    static const PortAntiAlias methods[PORT_AA_COUNT] = {
        {"off", "Off"},   /* PORT_AA_OFF (in the enum's order: C++ includes this too) */
        {"fxaa", "FXAA"}, /* PORT_AA_FXAA */
        {"smaa", "SMAA"}, /* PORT_AA_SMAA */
    };
    return method >= 0 && method < PORT_AA_COUNT ? &methods[method] : NULL;
}

/* The method named name, or -1 for none */
static inline int port_antialias_from_name(const char *name) {
    for (int m = 0; name != NULL && m < PORT_AA_COUNT; m++) {
        if (strcmp(port_antialias(m)->name, name) == 0) {
            return m;
        }
    }
    return -1;
}

#ifdef __cplusplus
}
#endif

#endif
