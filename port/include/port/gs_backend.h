/* The GS renderers behind port/platform/gs.c: the native one (port/gs/native/, --renderer native), the scene renderer
   (port/gs/scene/, --renderer scene) and paraLLEl-GS (port/gs/gs_parallel.cpp, --renderer gs). Each is a table of the
   calls below. All calls on the game's thread. */
#ifndef PORT_GS_BACKEND_H
#define PORT_GS_BACKEND_H


#include <stddef.h>
#include <stdint.h>

#define PORT_GS_FRAME_PIXELS (2048u * 2048u)

/* A picture as scanned out: width * height pixels, R in the low byte. */
typedef struct {
    uint32_t width, height;
    uint32_t *rgba; /* PORT_GS_FRAME_PIXELS, the caller's */
} PortGsFrame;

/* When a vblank's picture comes out of vsync. */
typedef enum {
    PORT_GS_PICTURE_SAME_VBLANK, /* vsync waits for the vblank's work: the picture is that vblank's */
    PORT_GS_PICTURE_LATER,       /* vsync waits only for older work, so the GPU draws while the game makes the next
                                    frame: the picture is an earlier vblank's (the native renderer's is two before) */
} PortGsPacing;

typedef struct {
    const char *name;
    /* Starts the renderer on a Vulkan device; 0 when there is none it can use (it says why on stderr). A renderer
       may give its pictures at the same vblank whatever the pacing asks. */
    int (*open)(PortGsPacing pacing);
    /* Takes it down (before exit). Nothing may call it after. */
    void (*close)(void);
    /* A GIF packet on PATH1, 2 or 3: whole qwords. */
    void (*gif)(int path, const void *data, size_t bytes);
    /* A vblank: the privileged registers PMODE..BGCOLOR (0xF0 bytes, a register every 16 bytes) and the field (0
       even, 1 odd). With frame, the picture is read back into it; returns 1 when it was. */
    int (*vsync)(const uint64_t *privileged, int field, PortGsFrame *frame);
} PortGsRenderer;

extern const PortGsRenderer port_gs_native;   /* port/gs/native/gs_vulkan.c */
extern const PortGsRenderer port_gs_scene;    /* port/gs/scene/scn_vulkan.cpp */
extern const PortGsRenderer port_gs_parallel; /* port/gs/gs_parallel.cpp */

#endif
