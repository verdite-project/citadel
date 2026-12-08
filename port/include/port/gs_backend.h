/* The GS renderers behind port/platform/gs.c: the native one (port/gs/native/, --renderer native), the scene renderer
   (port/gs/scene/, --renderer scene) and paraLLEl-GS (port/gs/gs_parallel.cpp, --renderer gs). Each is a table of the
   calls below. All calls on the game's thread. */
#ifndef PORT_GS_BACKEND_H
#define PORT_GS_BACKEND_H


#include <stddef.h>
#include <stdint.h>

#define PORT_GS_FRAME_PIXELS (2048u * 2048u)

/* What a vsync is asked for of its picture, and what it gave (bits) */
enum {
    PORT_GS_PIXELS = 1, /* rgba at the picture's own size (--dump-frames, comparing, a window that takes pixels) */
    PORT_GS_SMALL = 2,  /* rgba at the GS's own size or more: a renderer drawing bigger may give them smaller (the
                           flash recorder). PORT_GS_PIXELS, when given, does for it too. */
    PORT_GS_IMAGE = 4,  /* the picture left on the renderer's device (PortGsDevice): image */
};

/* A picture on the renderer's device: a VkImage, VK_FORMAT_R8G8B8A8_UNORM, in VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
   between vsyncs, the picture at its top left. It is the renderer's, made at open and kept until close; it holds this
   picture until the next vsync. A user on the renderer's queue samples it in the fragment shader, submitted before
   the next vsync: the renderer's next write waits for that. */
typedef struct {
    uint64_t handle;              /* VkImage */
    uint32_t width, height;       /* the picture's */
    uint32_t image_width, image_height; /* the image's: the picture's right column and bottom row are repeated past
                                           it, so a filter that reads one texel beyond sees the picture's edge */
} PortGsImage;

/* A picture as scanned out. */
typedef struct {
    uint32_t width, height; /* rgba's */
    uint32_t *rgba;         /* PORT_GS_FRAME_PIXELS, the caller's: R in the low byte */
    unsigned want;          /* PORT_GS_* asked for: a renderer without PORT_GS_IMAGE gives pixels whatever it asks */
    PortGsImage image;      /* with PORT_GS_IMAGE given */
} PortGsFrame;

/* A renderer's Vulkan device, for a window that draws on it (port/include/port/window.h). The instance has the
   surface extensions the loader offers, the device VK_KHR_swapchain. Its queue (the family's first) is used on the
   game's thread only, by the renderer and the window. */
typedef struct PortGsDevice {
    void *instance;        /* VkInstance */
    void *physical_device; /* VkPhysicalDevice */
    void *device;          /* VkDevice */
    uint32_t queue_family; /* graphics and compute */
} PortGsDevice;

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
    /* Takes it down (before exit). Nothing may call it after, and nothing may still use its device. */
    void (*close)(void);
    /* A GIF packet on PATH1, 2 or 3: whole qwords. */
    void (*gif)(int path, const void *data, size_t bytes);
    /* A vblank: the privileged registers PMODE..BGCOLOR (0xF0 bytes, a register every 16 bytes) and the field (0
       even, 1 odd). With frame, the picture is given as frame->want asks; returns the PORT_GS_* bits given (0: no
       picture). A renderer asked for PORT_GS_PIXELS or PORT_GS_SMALL at each vblank gives them without waiting
       for the GPU; asked only now and then, it may wait. */
    int (*vsync)(const uint64_t *privileged, int field, PortGsFrame *frame);
    /* Its device, for the window; NULL (the member or what it returns) when it has none to share. Valid from open
       to close. */
    const PortGsDevice *(*device)(void);
} PortGsRenderer;

extern const PortGsRenderer port_gs_native;   /* port/gs/native/gs_vulkan.c */
extern const PortGsRenderer port_gs_scene;    /* port/gs/scene/scn_vulkan.cpp */
extern const PortGsRenderer port_gs_parallel; /* port/gs/gs_parallel.cpp */

#endif
