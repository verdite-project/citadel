/* The widescreen shape in use (port/include/port/widescreen.h): the window's size kept for Fill, as Holyland's
   port/platform/gs.c keeps it. */
#include "port/widescreen.h"

#include <stdint.h>

#include "port/platform.h"

static uint32_t window_seen; /* width << 16 | height, 0: none yet (the window's thread writes, any reads) */

void port_widescreen_window_size(int width, int height) {
    uint32_t seen = width > 0 && width < 0x10000 && height > 0 && height < 0x10000
                        ? (uint32_t)width << 16 | (uint32_t)height
                        : 0;

    __atomic_store_n(&window_seen, seen, __ATOMIC_RELAXED);
}

PortShape port_picture_shape(void) {
    uint32_t seen = __atomic_load_n(&window_seen, __ATOMIC_RELAXED);

    return port_shape_of(port_options.widescreen, (int)(seen >> 16), (int)(seen & 0xFFFF));
}

int port_widescreen(void) {
    PortShape shape = port_picture_shape();

    return (long long)shape.across * 3 > (long long)shape.down * 4;
}

int port_widescreen_hud_inset(void) {
    double fraction = port_shape_hud_fraction(port_picture_shape(), port_options.widescreen_hud);

    return (int)(0x1400 * (1.0 - fraction) + 0.5); /* (half the 640-wide frame, 12.4) */
}

int port_widescreen_menus_spread(void) {
    return port_widescreen() && port_options.widescreen_menus == PORT_MENUS_SPREAD;
}

float port_widescreen_squeeze(void) {
    PortShape shape = port_picture_shape();

    return (float)port_shape_squeeze_num(shape) / (float)port_shape_squeeze_den(shape);
}
