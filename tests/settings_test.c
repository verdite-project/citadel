/* port/platform/settings_json.c: settings.json read and written, and which runs keep it */
#include <stdio.h>
#include <stdlib.h>

#include "port/platform.h"
#include "port/settings.h"

static int failures;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

static const PortSettings defaults = {PORT_RENDERER_SCENE, 1, 60, 1, 0, 0, 0};

static int same(PortSettings a, PortSettings b) {
    return a.renderer == b.renderer && a.scale == b.scale && a.frame_rate == b.frame_rate &&
           a.native_draw == b.native_draw && a.ps2_scanout == b.ps2_scanout && a.fullscreen == b.fullscreen &&
           a.sharp == b.sharp;
}

int main(void) {
    PortSettings chosen = {PORT_RENDERER_NATIVE, 3, 240, 0, 1, 1, 1};
    char *text = port_settings_text(&chosen);

    /* written and read back the same */
    CHECK(text != NULL);
    CHECK(same(port_settings_parse(text, defaults), chosen));
    free(text);

    /* nothing, or no object: the defaults whole */
    CHECK(same(port_settings_parse(NULL, defaults), defaults));
    CHECK(same(port_settings_parse("", defaults), defaults));
    CHECK(same(port_settings_parse("[1, 2]", defaults), defaults));
    CHECK(same(port_settings_parse("{\"scale\": 2", defaults), defaults)); /* (cut short) */

    /* each value of its kind and range taken, the others the defaults' */
    PortSettings s = port_settings_parse("{\"scale\": 2, \"frame_rate\": 120, \"sharp\": true}", defaults);
    CHECK(s.scale == 2 && s.frame_rate == 120 && s.sharp == 1 && s.renderer == PORT_RENDERER_SCENE);
    s = port_settings_parse("{\"scale\": 9, \"frame_rate\": 100, \"renderer\": \"vulkan\", \"native_draw\": 0,"
                            " \"fullscreen\": \"yes\", \"scale\": 2.5}",
                            defaults);
    CHECK(same(s, defaults));
    s = port_settings_parse("{\"renderer\": \"gs\", \"frame_rate\": 30}", defaults);
    CHECK(s.renderer == PORT_RENDERER_GS && s.frame_rate == 30);

    /* a test's options keep none */
    char *player[] = {"citadel", "--disc", "x.iso", "--frame-rate", "120"};
    char *test[] = {"citadel", "--disc", "x.iso", "--press", "600:circle"};
    char *headless[] = {"citadel", "--headless"};
    CHECK(port_settings_kept(5, player));
    CHECK(!port_settings_kept(5, test));
    CHECK(!port_settings_kept(2, headless));
    if (failures != 0) {
        fprintf(stderr, "settings_test: %d failed\n", failures);
        return 1;
    }
    printf("settings_test: all passed\n");
    return 0;
}
