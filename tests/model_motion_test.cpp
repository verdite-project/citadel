#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "scn_between.h"
#include "scn_model_motion.h"
#include "scn_model_draw.h"

using namespace scn;

namespace {

int failures = 0;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                            \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (0)

constexpr PortDrawMatrix identity = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}};

bool near(float actual, float expected) {
    return std::abs(actual - expected) < 2e-6f * std::max(1.0f, std::abs(expected));
}

void multiply(const PortDrawMatrix &a, const PortDrawMatrix &b, PortDrawMatrix &out) {
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) {
            out[c][r] = a[0][r] * b[c][0] + a[1][r] * b[c][1] + a[2][r] * b[c][2] + a[3][r] * b[c][3];
        }
    }
}

void yaw(float rad, PortDrawMatrix &out) {
    std::memcpy(out, identity, sizeof(out));
    out[0][0] = out[2][2] = std::cos(rad);
    out[0][2] = -std::sin(rad);
    out[2][0] = std::sin(rad);
}

MouseLeadFrame projections() {
    MouseLeadFrame frame{};
    frame.valid = 1;
    for (int i = 0; i < 2; ++i) {
        auto &screen = frame.view_screen[i];
        auto &clip = frame.view_clip[i];
        screen[0][0] = 320.0f + i * 50.0f;
        screen[1][1] = 320;
        screen[2][0] = screen[2][1] = 2048;
        screen[2][2] = 2;
        screen[3][2] = 10000;
        screen[2][3] = 1;
        clip[0][0] = 1;
        clip[1][1] = 2;
        clip[2][2] = 1;
        clip[3][2] = -10;
        clip[2][3] = 1;
    }
    return frame;
}

void project(ModelMotion &motion, const MouseLeadFrame &frame, int projection) {
    PortDrawMatrix view;
    std::memcpy(view, motion.view, sizeof(view));
    if (projection == 1) {
        for (float &v : view[1]) {
            v = -v;
        }
    }
    multiply(frame.view_screen[projection], view, motion.camera[0]);
    multiply(frame.view_clip[projection], view, motion.camera[1]);
}

ModelMotion model(uint64_t instance, float x, uint32_t mesh = 1) {
    ModelMotion motion{};
    motion.key = {instance, 7, mesh, 3, false};
    motion.record.bone_count = 1;
    motion.record.flags = PORT_DRAW_CLIP_TEST;
    motion.record.lights.direction[0][0] = 1.0f;
    motion.fog.params[0] = 1000;
    motion.fog.params[2] = 300000;
    std::memcpy(motion.record.bones[0], identity, sizeof(identity));
    std::memcpy(motion.view, identity, sizeof(identity));
    std::memcpy(motion.camera[0], identity, sizeof(identity));
    std::memcpy(motion.camera[1], identity, sizeof(identity));
    motion.record.bones[0][3][0] = x;
    return motion;
}

PortModelSetup setup(const ModelMotion &motion) {
    const PortModelState state{&motion.record, motion.camera, &motion.view, &motion.fog, &motion.waves,
                               motion.point_lights};
    return port_model_setup(&state);
}

template <size_t A, size_t B>
std::vector<PortModelSetup> between(const std::array<ModelMotion, A> &a, const std::array<ModelMotion, B> &b,
                                    float t, BetweenCount &count, LeadCount &lead,
                                    const MouseLeadFrame &from = {}, const MouseLeadFrame &to = {},
                                    std::optional<MouseTurn> turn = {}) {
    std::array<PortModelSetup, B> setups;
    for (size_t i = 0; i < B; ++i) {
        setups[i] = setup(b[i]);
    }
    return model_setups_between(a, b, pair_models(a, b), setups, t, from, to, turn, count, lead);
}

// Pairs that are not the two frames': the frame's own setups, nothing read past the frame before's models
void test_wrong_pairs() {
    std::array a{model(1, 10)};
    std::array b{model(1, 20), model(2, 30)};
    std::array setups{setup(b[0]), setup(b[1])};
    BetweenCount count;
    LeadCount lead;
    const std::array<size_t, 1> few{0};
    auto out = model_setups_between(a, b, few, setups, 0.5f, {}, {}, {}, count, lead);
    CHECK(out.size() == 2 && near(out[0].screen[0][3][0], 20) && count.moved == 0);
    const std::array<size_t, 2> past{0, 7};
    out = model_setups_between(a, b, past, setups, 0.5f, {}, {}, {}, count, lead);
    CHECK(near(out[0].screen[0][3][0], 15) && near(out[1].screen[0][3][0], 30));
    CHECK(count.moved == 1 && count.unpaired == 1);
}

// Two cameras by turns in a frame: each model moved by its own, not by the last worked out
void test_two_cameras() {
    std::array a{model(1, 10), model(2, 10), model(3, 10)};
    std::array b{model(1, 10), model(2, 10), model(3, 10)};
    for (size_t i : {size_t{0}, size_t{2}}) {
        a[i].view[3][0] = 4;
        b[i].view[3][0] = 8;
    }
    BetweenCount count;
    LeadCount lead;
    auto out = between(a, b, 0.5f, count, lead);
    CHECK(near(out[0].screen[0][3][0], out[2].screen[0][3][0]));
    CHECK(near(out[1].screen[0][3][0], 10));
    CHECK(!near(out[0].screen[0][3][0], out[1].screen[0][3][0]));
}

void test_pairing() {
    std::array a{model(1, 10), model(2, 30), model(3, 20), model(4, 25), model(5, 28), model(6, 5, 6)};
    std::array b{model(2, 40), model(1, 20), model(7, 25), model(4, 30), model(5, 33), model(6, 15, 6),
                 model(6, 25, 6), model(0, 9)};
    b[3].key.geometry++;
    b[4].key.layer++;
    BetweenCount count;
    LeadCount lead;
    auto out = between(a, b, 0.25f, count, lead);
    CHECK(count.moved == 2 && count.cut == 0 && count.unpaired == 6);
    CHECK(near(out[0].screen[0][3][0], 32.5f));
    CHECK(near(out[1].screen[0][3][0], 12.5f));
    for (size_t i = 2; i < b.size(); ++i) {
        CHECK(out[i].screen[0][3][0] == b[i].record.bones[0][3][0]);
    }
}

void test_bones_and_cut() {
    std::array a{model(1, 0), model(2, 0), model(3, 0)};
    std::array b{model(1, 16), model(2, 300), model(3, 6)};
    auto &from = a[0].record;
    auto &to = b[0].record;
    from.bone_count = to.bone_count = 2;
    yaw(0.0f, from.bones[1]);
    yaw(0.6f, to.bones[1]);
    to.bones[1][3][1] = 16;
    from.morph_count = to.morph_count = 1;
    from.morph_weights[0] = 1;
    to.morph_weights[1] = 1;
    to.point_light_count = 1;
    b[0].point_lights[0].position[0] = 4;
    b[2].record.bone_count = 2;
    BetweenCount count;
    LeadCount lead;
    auto out = between(a, b, 0.5f, count, lead);
    CHECK(count.moved == 1 && count.cut == 2);
    CHECK(near(out[0].screen[0][3][0], 8));
    CHECK(near(out[0].screen[1][3][1], 8));
    CHECK(near(out[0].screen[1][0][0], std::cos(0.3f)));
    CHECK(near(out[0].screen[1][0][2], -std::sin(0.3f)));
    CHECK(near(out[0].inverse[1][0][2], std::sin(0.3f)));
    CHECK(near(out[0].light_rows[1][2][0], std::sin(0.3f)));
    CHECK(near(out[0].point_position[0][0], -4));
    CHECK(near(out[0].morph_weights[0][0], 0.5f));
    CHECK(near(out[0].morph_weights[0][1], 0.5f));
    CHECK(out[1].screen[0][3][0] == 300 && out[2].screen[0][3][0] == 6);
    auto exact = between(a, b, 1.0f, count, lead);
    PortModelSetup wanted = setup(b[0]);
    CHECK(std::memcmp(&exact[0], &wanted, sizeof(wanted)) == 0);
}

void test_lights() {
    std::array a{model(1, 0)};
    std::array b{model(1, 0)};
    a[0].record.point_light_count = b[0].record.point_light_count = 2;
    b[0].point_lights[0].position[0] = 6;
    b[0].point_lights[0].colour[0] = 1;
    b[0].point_lights[1].position[1] = 400;
    BetweenCount count{};
    LeadCount lead{};
    auto out = between(a, b, 0.5f, count, lead);
    CHECK(near(out[0].point_position[0][0], 3));
    CHECK(near(out[0].point_colour[0][0], 0.5f));
    CHECK(near(out[0].point_position[1][1], 400));
}

void test_camera() {
    MouseLeadFrame frame = projections();
    for (int i = 0; i < 2; ++i) {
        std::array a{model(1, 0)};
        std::array b{model(1, 0)};
        a[0].record.bones[0][3][2] = b[0].record.bones[0][3][2] = 20;
        b[0].view[3][1] = -16;
        project(a[0], frame, i);
        project(b[0], frame, i);
        BetweenCount count;
        LeadCount lead;
        auto out = between(a, b, 0.25f, count, lead);
        CHECK(count.moved == 1 && count.cut == 0);
        CHECK(near(out[0].screen[0][3][1], 2048 * 20 - 320 * 4));
        CHECK(near(out[0].view[3][1], -4));
        CHECK(near(out[0].screen[0][1][1], i == 0 ? 320.0f : -320.0f));
        b[0].view[3][1] = -1000;
        project(b[0], frame, i);
        count = {};
        out = between(a, b, 0.5f, count, lead);
        CHECK(count.moved == 0 && count.cut == 1);
        CHECK(out[0].view[3][1] == -1000);
    }
}

void test_lead() {
    MouseLeadFrame from = projections(), to = projections();
    to.view.yaw_rad = 1.2f;
    std::array a{model(1, 0), model(2, 0), model(3, 0)};
    std::array b = a;
    for (size_t i = 0; i < b.size(); ++i) {
        a[i].record.bones[0][3][2] = b[i].record.bones[0][3][2] = 20;
        yaw(-1.2f, b[i].view);
        project(a[i], from, i == 1 ? 1 : 0);
        project(b[i], to, i == 1 ? 1 : 0);
    }
    a[2].key.view_fixed = b[2].key.view_fixed = true;
    yaw(1.2f, b[2].record.bones[0]);
    b[2].record.bones[0][3][0] = std::sin(1.2f) * 20;
    b[2].record.bones[0][3][2] = std::cos(1.2f) * 20;
    BetweenCount count;
    LeadCount lead;
    MouseTurn turn{0.25, 0.0};
    auto out = between(a, b, 0.5f, count, lead, from, to, turn);
    CHECK(lead.turned == 2 && lead.view_fixed == 1 && lead.other == 0);
    CHECK(count.moved == 3 && count.cut == 0);
    for (size_t i = 0; i < 2; ++i) {
        PortDrawMatrix adjustment, expected;
        CHECK(mouse_lead_clip_turn(to.view_screen[i], to.view, turn, adjustment));
        multiply(adjustment, b[i].camera[0], expected);
        CHECK(near(out[i].camera[3][3], expected[3][3]));
        CHECK(near(out[i].camera[0][0], expected[0][0]));
        CHECK(near(out[i].camera[1][1], expected[1][1]));
        CHECK(out[i].clip_test == 1);
    }
    CHECK(near(out[2].screen[0][3][3], 20));
    CHECK(near(out[2].screen[0][3][0] / out[2].screen[0][3][3], 2048));
}

// Area 11 has two different textured layers on the same rock. Equality must
// survive camera motion as well as the frame where the two records are made.
void test_layered_map_faces() {
    ModelPackets packets;
    uint32_t serial = 0;
    auto capture = [&](uint32_t mesh, float x, float z, float turn, bool map) {
        ModelMotion source = model(2, x, mesh);
        if (map) {
            source.record.flags |= PORT_DRAW_MAP_PART;
        }
        source.record.bones[0][3][2] = z;
        yaw(turn, source.view);
        project(source, projections(), 0);
        PortModelState state{&source.record, source.camera, &source.view, &source.fog, &source.waves, nullptr};
        PortModelSetup initial = port_model_setup(&state);
        PortModelVertex vertices[3]{};
        PortGsModel m{};
        m.state = &state;
        m.setup = &initial;
        m.vertices = {vertices, 3, nullptr, 0, 1};
        m.serial = ++serial;
        m.mesh = mesh;
        m.identity = 2;
        auto packet = packets.capture(m);
        CHECK(source.record.bones[0][3][0] == x && source.record.bones[0][3][2] == z);
        return packet.pose;
    };
    const float origin = -2700.0f;
    const float x = std::nextafter(origin, -3000.0f);
    const float z = std::nextafter(origin, 0.0f);
    auto rock = capture(16, x, z, 0, true);
    auto rim = capture(102, origin, origin, 0, true);
    CHECK(rock->motion.key != rim->motion.key);
    CHECK(std::memcmp(rock->setup.screen, rim->setup.screen, sizeof(rock->setup.screen)) == 0);
    CHECK(std::memcmp(rock->setup.clip, rim->setup.clip, sizeof(rock->setup.clip)) == 0);
    std::array before{rock->motion, rim->motion};
    std::array after{capture(16, x, z, 0.12f, true)->motion, capture(102, origin, origin, 0.12f, true)->motion};
    for (int step = 0; step < 8; ++step) {
        BetweenCount count{};
        LeadCount lead{};
        auto out = between(before, after, step / 8.0f, count, lead);
        CHECK(count.moved == 2);
        CHECK(std::memcmp(out[0].screen, out[1].screen, sizeof(out[0].screen)) == 0);
        CHECK(std::memcmp(out[0].clip, out[1].clip, sizeof(out[0].clip)) == 0);
    }
    // Single-bone effect meshes also carry a depth-mask flag. It must
    // never opt them into the rigid map's translation correction.
    PortDrawRecord fx = rock->motion.record;
    fx.flags = PORT_DRAW_CLIP_TEST | PORT_DRAW_EFFECT;
    fx.bones[0][3][0] = x;
    CHECK(!align_map_origin(fx) && fx.bones[0][3][0] == x);
    auto actor = capture(1, x, z, 0, false);
    CHECK(actor->motion.record.bones[0][3][0] == x && actor->motion.record.bones[0][3][2] == z);
    auto raised = capture(52, origin + 1.0f / 16.0f, origin - 2, 0, true);
    CHECK(raised->motion.record.bones[0][3][0] == origin + 1.0f / 16.0f);
    CHECK(raised->motion.record.bones[0][3][2] == origin - 2);
}

void test_capture() {
    ModelMotion source = model(5, 11);
    source.record.point_light_count = 1;
    source.point_lights[0].position[0] = 23;
    const PortModelState state{&source.record, source.camera, &source.view, &source.fog, &source.waves,
                               source.point_lights};
    const ModelMotion captured = capture_model_motion(state, source.key);
    source.record.bones[0][3][0] = 77;
    source.point_lights[0].position[0] = 99;
    CHECK(captured.key == source.key);
    CHECK(captured.record.bones[0][3][0] == 11);
    CHECK(captured.point_lights[0].position[0] == 23);
}

} // namespace

int main() {
    test_pairing();
    test_wrong_pairs();
    test_two_cameras();
    test_bones_and_cut();
    test_lights();
    test_camera();
    test_lead();
    test_layered_map_faces();
    test_capture();
    return failures != 0;
}
