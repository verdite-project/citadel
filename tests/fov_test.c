/* The 3D view's field (port/include/port/fov.h): the game's own field is exactly 1, a wider one less, a narrower
   one more, by the tangents of the half fields; outside the range, 1.

     fov_test */
#include <math.h>
#include <stdio.h>

#include "port/fov.h"
#include "port/platform.h"

PortOptions port_options; /* (the one global port_fov_scale reads) */

static int failures = 0;

static void check(int ok, const char *what) {
    if (!ok) {
        fprintf(stderr, "fov_test: %s\n", what);
        failures++;
    }
}

static int near(float a, double b) {
    return fabs((double)a - b) < 1e-5;
}

int main(void) {
    check(port_fov_scale_of(PORT_FOV_GAME) == 1.0f, "the game's own field is not exactly 1");
    check(port_fov_scale_of(PORT_FOV_LEAST - 1) == 1.0f && port_fov_scale_of(PORT_FOV_MOST + 1) == 1.0f &&
              port_fov_scale_of(0) == 1.0f,
          "a field outside the range is not 1");
    check(near(port_fov_scale_of(90), tan(37.5 * M_PI / 180.0)), "90 degrees is not tan(37.5) over tan(45)");
    check(port_fov_scale_of(PORT_FOV_MOST) < port_fov_scale_of(90) && port_fov_scale_of(90) < 1.0f,
          "wider fields do not scale less");
    check(port_fov_scale_of(PORT_FOV_LEAST) > port_fov_scale_of(60) && port_fov_scale_of(60) > 1.0f,
          "narrower fields do not scale more");
    for (int d = PORT_FOV_LEAST; d <= PORT_FOV_MOST; d++) {
        /* the field seen again from the scale: the game's half tangent over it */
        double seen = 2.0 * atan(tan(PORT_FOV_GAME * M_PI / 360.0) / port_fov_scale_of(d)) * 180.0 / M_PI;
        check(fabs(seen - d) < 1e-3, "a field not seen again from its scale");
    }
    port_options.fov = 100;
    check(port_fov_scale() == port_fov_scale_of(100), "port_fov_scale is not the option's");
    if (failures != 0) {
        return 1;
    }
    printf("fov_test: ok\n");
    return 0;
}
