/* The automatic resolution (Graphics > Resolution: Automatic, --scale auto, settings.json "scale": "auto"; Holyland's
   --native-scale auto): the scale the renderer draws at follows the size the window shows the picture at. A larger one
   is thrown away by the window's shrinking, a smaller one is blown up.

   Plain values, the caller's (port/platform/gs.c, the game's thread, once a vblank); port/platform/auto_scale.c. */
#ifndef PORT_AUTO_SCALE_H
#define PORT_AUTO_SCALE_H

#include "port/widescreen.h"

#ifdef __cplusplus
extern "C" {
#endif

/* port_options.scale's and settings.json's stand-in for "auto" where a scale is chosen */
#define PORT_SCALE_AUTO 0

/* Drawn pixels for one of the GS's, across and down */
typedef struct {
    int across;
    int down;
} PortScale;

/* The scale for a picture of `shape` the window shows shown_w x shown_h pixels large. Down: the multiple of 448 lines
   nearest shown_h (1080: 2, 1440: 3, 2160: 5), 1 to most_down. Across: the least with a pixel for each of shown_w's,
   from down to port_shape_scale_x's and at most most_across. */
PortScale port_auto_scale(PortShape shape, int shown_w, int shown_h, int most_down, int most_across);

/* How long a new size stays before the renderer makes its pictures again for it: a window dragged larger passes
   through many */
#define PORT_AUTO_SCALE_SETTLE_VBLANKS 15

typedef struct {
    PortScale wanted;   /* the last vblank's */
    int vblanks;        /* how many in a row wanted it */
    int chosen_before;  /* 0: the first choice is taken at once */
} PortAutoScale;

/* Once a vblank: 1 when the renderer should change from `drawn` to `wanted` now */
int port_auto_scale_changes(PortAutoScale *state, PortScale drawn, PortScale wanted);

#ifdef __cplusplus
}
#endif

#endif
