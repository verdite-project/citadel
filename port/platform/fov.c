/* The 3D view's field (port/include/port/fov.h), Holyland's port_fov_scale. */
#include "port/fov.h"

#include <math.h>

#include "port/platform.h"

#define DEGREES_TO_RADIANS 0.017453292519943295

float port_fov_scale_of(int degrees) {
    double game_half = PORT_FOV_GAME * 0.5 * DEGREES_TO_RADIANS;
    double half = degrees * 0.5 * DEGREES_TO_RADIANS;

    if (degrees == PORT_FOV_GAME || degrees < PORT_FOV_LEAST || degrees > PORT_FOV_MOST) {
        return 1.0f;
    }
    return (float)(tan(game_half) / tan(half));
}

float port_fov_scale(void) {
    return port_fov_scale_of(port_options.fov);
}
