#include <array>
#include <cstdio>

#include "scn_scene.h"
#include "scn_ui_motion.h"

using namespace scn;

int main() {
    std::array<Vertex, 9> a{}, b{};
    std::array<UiInstance, 3> before{{{1, 9, 0, 3, 1}, {2, 9, 3, 3, 1}, {3, 9, 6, 3, 1}}};
    std::array<UiInstance, 3> current{{{2, 9, 0, 3, 1}, {1, 9, 3, 3, 1}, {3, 5, 6, 3, 1}}};
    for (size_t i = 0; i < a.size(); ++i) {
        a[i].x = 10.0f * static_cast<float>(i / 3);
        b[i].x = 20.0f + a[i].x;
        b[i].rgba = 0x80402010;
    }
    auto history = keep_ui_motion(before, a);
    auto pose = b;
    if (apply_ui_motion(history, current, pose, 0.5f) != 2 || pose[0].x != 15.0f || pose[3].x != 15.0f ||
        pose[6].x != 40.0f || pose[0].rgba != b[0].rgba) {
        std::fprintf(stderr, "UI identity, order or texture handling changed\n");
        return 1;
    }
    current[1].identity = 2;
    if (apply_ui_motion(history, current, b, 0.5f) != 0) {
        std::fprintf(stderr, "Duplicate UI identities were paired\n");
        return 1;
    }
    current[1].identity = 1;
    b[0].s = 1.0f;
    b[3].x = 350.0f;
    if (apply_ui_motion(history, current, b, 0.5f) != 0) {
        std::fprintf(stderr, "UI UV change or teleport was interpolated\n");
        return 1;
    }
    return 0;
}
