/* The draw census (port/platform/draw_census.c): counts close at each frame, totals and most in one frame */
#include <stdio.h>
#include <string.h>

#include "port/draw_census.h"

static int failures;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

int main(void) {
    PortCensusTally t;

    /* off (no STA_DRAW_CENSUS): nothing counted */
    CHECK(!port_census_on());
    port_census_add(PORT_CENSUS_MODEL_MESHES, 5);
    port_census_frame(0);
    CHECK(port_census_frames() == 0);
    CHECK(port_census_tally(PORT_CENSUS_MODEL_MESHES).total == 0);

    port_census_start();
    CHECK(port_census_on());
    port_census_add(PORT_CENSUS_MODEL_MESHES, 3);
    port_census_add(PORT_CENSUS_MODEL_MESHES, 4);
    port_census_add(PORT_CENSUS_GIF_PATH3, 10);
    port_census_frame(0);
    port_census_add(PORT_CENSUS_MODEL_MESHES, 2);
    port_census_frame(0);
    port_census_add(PORT_CENSUS_MODEL_MESHES, 100); /* (an open frame: not in the tallies yet) */

    CHECK(port_census_frames() == 2);
    t = port_census_tally(PORT_CENSUS_MODEL_MESHES);
    CHECK(t.total == 9);
    CHECK(t.most == 7);
    t = port_census_tally(PORT_CENSUS_GIF_PATH3);
    CHECK(t.total == 10 && t.most == 10);
    CHECK(port_census_tally(PORT_CENSUS_BILLBOARDS).total == 0);

    /* out of range: ignored, named "?" */
    port_census_add(PORT_CENSUS_COUNT, 1);
    port_census_add((PortCensusCount)-1, 1);
    CHECK(port_census_tally(PORT_CENSUS_COUNT).total == 0);
    CHECK(strcmp(port_census_name(PORT_CENSUS_COUNT), "?") == 0);

    port_census_rendered(PORT_CENSUS_GS_READ_BYTES, (PortCensusTally){256, 256});
    port_census_rendered(PORT_CENSUS_GS_READ_BYTES, (PortCensusTally){768, 512});
    t = port_census_tally(PORT_CENSUS_GS_READ_BYTES);
    CHECK(t.total == 1024 && t.most == 512);
    port_census_rendered(PORT_CENSUS_MODEL_MESHES, (PortCensusTally){999, 999});
    CHECK(port_census_tally(PORT_CENSUS_MODEL_MESHES).total == 9);

    /* every count has a name */
    for (int n = 0; n < PORT_CENSUS_COUNT; n++) {
        CHECK(port_census_name((PortCensusCount)n) != NULL && port_census_name((PortCensusCount)n)[0] != '\0');
    }

    /* start clears */
    port_census_start();
    CHECK(port_census_frames() == 0 && port_census_tally(PORT_CENSUS_MODEL_MESHES).total == 0);

    if (failures == 0) {
        printf("draw_census: ok\n");
    }
    return failures != 0;
}
