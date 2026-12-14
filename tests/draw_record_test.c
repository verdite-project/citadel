/* The draw records (port/platform/draw_record.c) and their check against VU1 (draw_record_check.c): a VU1 memory
   image filled as the game's packets fill it passes; each field changed is found; the camera and point lights are
   read when the frame is sent, not when they were handed over; runs without a record and record batches not run are
   counted; a MARK finds its record after the serial wraps past 15 bits. The billboards (4a), the shadows (4c) and the
   2D packets (5a) likewise. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "draw_record_internal.h"
#include "port/billboard_maths.h"
#include "port/draw_record.h"
#include "port/shadow_maths.h"

/* (draw_native.c's, not tested here) */
void draw_native_frame(void) {
}

static int failures;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

#define TOP 0x100u

static uint8_t vu[1024 * 16];
static uint8_t vertex_block[48 * 16]; /* stands in for a batch's bytes in the model file */

static void put(uint32_t q, const void *bytes, size_t size) {
    memcpy(vu + q * 16, bytes, size);
}

static void put_word(uint32_t q, int field, uint32_t w) {
    memcpy(vu + q * 16 + field * 4, &w, 4);
}

static PortDrawRecord make_record(void) {
    PortDrawRecord r;

    memset(&r, 0, sizeof(r));
    r.identity = &r;
    r.mesh = 2;
    r.flags = PORT_DRAW_CLIP_TEST;
    r.vertex_format = PORT_VERTICES_INT_SIXTEENTHS;
    r.bone_count = 2;
    for (int b = 0; b < 2; b++) {
        for (int i = 0; i < 16; i++) {
            r.bones[b][i / 4][i % 4] = (float)(b * 16 + i) + 0.5f;
        }
    }
    r.morph_count = 1;
    r.morph_weights[0] = 0.25f;
    r.morph_weights[1] = 0.75f;
    r.ripple = 2;
    r.position_wave = 1;
    r.default_light[0] = 1.0f;
    r.lights.ambient[1] = 0.5f;
    r.lights.direction[3][2] = -1.0f;
    r.lights.extra_colour[0] = 2.0f;
    r.point_light_count = 1;
    return r;
}

static PortDrawBatch make_batch(void) {
    PortDrawBatch b;

    memset(&b, 0, sizeof(b));
    b.file = vertex_block;
    b.vertices_sent = vertex_block;
    b.vertex_qwords = 48;
    b.vertex_count = 12;
    b.pass = PORT_PASS_CLIPPED;
    b.prim = PORT_PRIM_GOURAUD | PORT_PRIM_TEXTURED | PORT_PRIM_FOG;
    b.material[0][0] = 0x800;
    b.material[3][3] = -4;
    b.material_rows = 4;
    return b;
}

/* VU1's memory as the game's packets leave it for r and b */
static void fill_vu(const PortDrawRecord *r, const PortDrawBatch *b, const PortDrawMatrix camera[4],
                    const PortDrawPointLight *point, const PortDrawFog *fog, const PortDrawWaves *waves) {
    uint64_t tag;
    uint32_t prim = 0x3;

    memset(vu, 0xEE, sizeof(vu));
    put(0x00, camera, 4 * sizeof(PortDrawMatrix));
    put(0x10, camera[1], sizeof(PortDrawMatrix)); /* (the view: the same numbers as the second, for the test) */
    put(0x18, r->bones, r->bone_count * 64);
    put_word(0x28, 0, r->ripple | r->position_wave << 4);
    put_word(0x28, 1, r->morph_count);
    put_word(0x28, 2, r->morph_mode);
    put_word(0x28, 3, (r->bone_count - 1) | 4);
    put(0x29, r->default_light, 16);
    put_word(0x2A, 0, (uint32_t)r->vertex_format);
    put_word(0x2A, 1, r->point_light_count);
    put_word(0x2A, 2, 0);
    put(0x2B, &r->lights, sizeof(r->lights));
    put(0x38, r->morph_weights, 16);
    put(0x3C, point, sizeof(*point));
    put(0x54, b->material, sizeof(b->material));
    put(0x59, fog, sizeof(*fog));
    put(0x5B, waves->ripple, 16);
    put(0x5E, waves->position, 16);
    prim |= 1u << 3 | 1u << 4 | 1u << 5;
    tag = b->vertex_count | (1ull << 46) | ((uint64_t)prim << 47);
    put(TOP, &tag, 8);
}

static PortDrawMatrix camera[4];
static PortDrawPointLight point = {{1, 2, 3, 4}, {5, 6, 7, 8}};
static PortDrawFog fog = {{0, 0, 100.0f, -2.0f}};
static PortDrawWaves waves = {{0.1f, 3.14f, 2, 0.01f}, {0.2f, 3.14f, 4, 0.02f}};
static uint32_t fog_mark; /* the last build_frame's */

/* One frame as the game builds it (a camera, point lights, a record of batch_count batches), sent; returns the
   record's MARK, *camera_mark the camera's */
static uint32_t build_frame(const PortDrawRecord *r, const PortDrawBatch *b, uint32_t batch_count,
                            uint32_t *camera_mark) {
    const PortDrawPointLight *points[1] = {&point};
    uint32_t mark;

    *camera_mark = port_draw_camera(camera, (const PortDrawMatrix *)&camera[1]);
    fog_mark = port_draw_fog(&fog);
    port_draw_waves(&waves);
    port_draw_point_lights(points, 1);
    mark = port_draw_model(r);
    for (uint32_t n = 0; n < batch_count; n++) {
        port_draw_batch(b);
    }
    port_draw_frame_sent();
    return mark;
}

/* The chain run: the MARKs, the set-up, the vertices sent (qwords of them), the batch at pc */
static void run_chain(uint32_t camera_mark, uint32_t mark, uint32_t qwords, uint32_t pc) {
    port_draw_check_mark(camera_mark & 0xFFFF);
    port_draw_check_mark(fog_mark & 0xFFFF);
    port_draw_check_mark(mark & 0xFFFF);
    port_draw_check_run(0x000, vu, 0);
    port_draw_check_sent(vertex_block, qwords);
    port_draw_check_run(pc, vu, TOP);
}

/* ---- (4a) the billboards ---------------------------------------------------------------------------------- */
/* VU1's memory as Sfx_DrawBillboard's packets fill it for one particle (the camera as the chain set it) */
static void fill_particle(const PortDrawParticle *p, float raise) {
    float offset[4] = {0, 0, raise, 0};
    uint32_t tag[4] = {0x8001u, 0xA0000000u, 0x434343E0u, 0x43u};

    put(0x00, camera, sizeof(camera));
    put(TOP, offset, sizeof(offset));
    put(TOP + 1, tag, sizeof(tag));
    put(TOP + 2, p, sizeof(*p));
}

/* the packet VU1 would kick for the maths' corners, at qword `at`, the first corner's x moved by `off` sixteenths */
static void fill_packet(uint32_t at, const PortBillboardPlaced *m, int32_t off) {
    put_word(at + 1, 0, m->prim | 0x1800u); /* (VU1 sends the flags' high bits too; the GS takes 11) */
    put_word(at + 2, 0, m->colour);
    put_word(at + 2, 2, 1);
    for (uint32_t k = 0; k < 4; k++) {
        const PortBillboardCorner *c = &m->corners[k];

        put_word(at + 3 + 2 * k, 0, (uint32_t)(int32_t)(c->u * 16.0f));
        put_word(at + 3 + 2 * k, 1, (uint32_t)(int32_t)(c->v * 16.0f));
        put_word(at + 4 + 2 * k, 0, (uint32_t)((int32_t)(c->x * 16.0f) + (k == 0 ? off : 0)));
        put_word(at + 4 + 2 * k, 1, (uint32_t)(int32_t)(c->y * 16.0f));
        put_word(at + 4 + 2 * k, 2, (uint32_t)(int32_t)(c->z * 16.0f));
    }
}

/* a billboard draw of one particle made, the frame sent, the chain run to the particle's run */
static uint32_t run_particle(PortDrawParticle *p, const PortDrawBillboards *draw) {
    uint32_t camera_mark = port_draw_camera(camera, NULL);
    uint32_t mark = port_draw_billboards(draw);

    port_draw_particle(p);
    port_draw_frame_sent();
    fill_particle(p, draw->raise);
    port_draw_check_mark(camera_mark & 0xFFFF);
    port_draw_check_mark(mark & 0xFFFF);
    port_draw_check_run(0x4EE, vu, TOP);
    return mark;
}

static void check_billboards(void) {
    PortDrawBillboards draw;
    PortDrawParticle p;
    PortDrawCheckTally before, t;
    PortBillboardPlaced m;
    uint32_t mark, camera_mark;

    /* a camera that sees the particle: the screen's at its x y, depth 1000 a unit of w */
    memset(camera, 0, sizeof(camera));
    for (int i = 0; i < 4; i++) {
        camera[0][i][i] = camera[1][i][i] = camera[3][i][i] = 1.0f;
    }
    camera[0][2][3] = camera[1][2][3] = 1.0f; /* (w = z) */
    camera[0][3][3] = camera[1][3][3] = 0.0f;
    camera[0][2][2] = 1000.0f;
    memset(&draw, 0, sizeof(draw));
    draw.raise = 200.0f;
    memset(&p, 0, sizeof(p));
    p.place[0] = 1.0f;
    p.place[2] = 4.0f;
    p.cosine = 0.6f;
    p.st[2] = p.st[3] = 32.0f;
    p.size[0] = p.size[1] = 2.0f;
    p.colour = 0x80402010u;
    p.flags = 0x58u | PORT_DRAW_PARTICLE_SHOWN;

    /* made and run as the game does: alike, and its packet the maths' */
    before = port_draw_check_tally();
    camera_mark = port_draw_camera(camera, NULL);
    mark = port_draw_billboards(&draw);
    CHECK((mark & 0xFF00C000u) == 0x07008000u); /* (a kind of chain state) */
    port_draw_particle(&p);
    p.place[1] = 0.5f; /* (the game's write before the send: the record has it) */
    port_draw_frame_sent();
    fill_particle(&p, draw.raise);
    port_draw_check_mark(camera_mark & 0xFFFF);
    port_draw_check_mark(mark & 0xFFFF);
    port_draw_check_run(0x4EE, vu, TOP);
    m = port_billboard_place(camera, draw.raise, &p);
    CHECK(m.drawn);
    fill_packet(0x200, &m, 0);
    port_draw_check_billboard(vu, 0x200);
    port_draw_frame_sent();
    t = port_draw_check_tally();
    CHECK(t.particles == before.particles + 1 && t.particle_mismatches == before.particle_mismatches);
    CHECK(t.particles_placed == before.particles_placed + 1 && t.particles_misplaced == before.particles_misplaced);

    /* a corner 3 sixteenths off is found; one off is VU1's float */
    run_particle(&p, &draw);
    fill_packet(0x200, &m, 3);
    port_draw_check_billboard(vu, 0x200);
    run_particle(&p, &draw);
    fill_packet(0x200, &m, 1);
    port_draw_check_billboard(vu, 0x200);
    port_draw_frame_sent();
    CHECK(port_draw_check_tally().particles_misplaced == before.particles_misplaced + 1);

    /* drawn by the maths, not kicked; and kicked, not drawn (no longer shown) */
    run_particle(&p, &draw);
    port_draw_frame_sent();
    CHECK(port_draw_check_tally().particles_misplaced == before.particles_misplaced + 2);
    p.flags &= ~PORT_DRAW_PARTICLE_SHOWN;
    run_particle(&p, &draw);
    port_draw_frame_sent(); /* (not kicked: alike) */
    CHECK(port_draw_check_tally().particles_misplaced == before.particles_misplaced + 2);
    run_particle(&p, &draw);
    port_draw_check_billboard(vu, 0x200);
    CHECK(port_draw_check_tally().particles_misplaced == before.particles_misplaced + 3);
    p.flags |= PORT_DRAW_PARTICLE_SHOWN;

    /* the raise and the particle unlike VU1's are found; the game's write after the send is not the record's */
    before = port_draw_check_tally();
    mark = port_draw_billboards(&draw);
    port_draw_particle(&p);
    port_draw_frame_sent();
    fill_particle(&p, 0.0f);
    port_draw_check_mark(mark & 0xFFFF);
    port_draw_check_run(0x4EE, vu, TOP);
    CHECK(port_draw_check_tally().particle_mismatches == before.particle_mismatches + 1);
    mark = port_draw_billboards(&draw);
    port_draw_particle(&p);
    port_draw_frame_sent();
    fill_particle(&p, draw.raise);
    put_word(TOP + 4, 1, 0x12345u);
    port_draw_check_mark(mark & 0xFFFF);
    port_draw_check_run(0x4EE, vu, TOP);
    CHECK(port_draw_check_tally().particle_mismatches == before.particle_mismatches + 2);
    mark = port_draw_billboards(&draw);
    port_draw_particle(&p);
    port_draw_frame_sent();
    p.colour = 0x11223344u; /* (after the send) */
    fill_particle(&p, draw.raise);
    port_draw_check_mark(mark & 0xFFFF);
    port_draw_check_run(0x4EE, vu, TOP);
    CHECK(port_draw_check_tally().particle_mismatches == before.particle_mismatches + 2);

    /* a run past the draw's particles, and a particle never run */
    port_draw_check_run(0x4EE, vu, TOP);
    CHECK(port_draw_check_tally().particles_unrecorded == before.particles_unrecorded + 1);
    mark = port_draw_billboards(&draw);
    port_draw_particle(&p);
    port_draw_particle(&p);
    port_draw_frame_sent();
    fill_particle(&p, draw.raise);
    port_draw_check_mark(mark & 0xFFFF);
    port_draw_check_run(0x4EE, vu, TOP);
    port_draw_frame_sent();
    CHECK(port_draw_check_tally().particles_unrun == before.particles_unrun + 1);
}

/* ---- (4c) the shadows' volumes ---------------------------------------------------------------------------- */
#define SHADOW_PACKET (TOP + 0x121u)

static const uint32_t shadow_point_at[PORT_SHADOW_STRIP] = {1, 2, 4, 6, 8, 9, 11, 12, 14, 16};
static const uint32_t shadow_prmode_at[6] = {3, 5, 7, 10, 13, 15};
static const int shadow_prmode_triangle[6] = {0, 1, 2, 4, 6, 7};

/* the file's corners (V4-16): one triangle A C B facing away from a light along +z, its corners at z 4, bone 0 */
static int16_t shadow_corners[12] = {16, 8, 64, 0, 16, 32, 64, 0, 32, 8, 64, 0};
static PortDrawRecord shadow_bones;
static PortDrawShadow shadow_record;

/* VU1's memory as Mdl_UploadMeshBones's and ScreenFx_DrawSprite's packets fill it (the camera as the chain set it) */
static void fill_shadow(void) {
    uint32_t count[4] = {shadow_record.triangle_count - 1, 0x11, 0, 0};
    float centre[4] = {1728.0f, 1824.0f, 0, 0};
    float scale[4] = {shadow_record.scale[0], shadow_record.scale[1], 1.0f, 1.0f};

    put(0x00, camera, sizeof(camera));
    put(0x18, shadow_bones.bones, sizeof(shadow_bones.bones[0]));
    for (int i = 0; i < 12; i++) {
        put_word(TOP + (uint32_t)i / 4, i % 4, (uint32_t)(int32_t)shadow_corners[i]);
    }
    put(SHADOW_PACKET + 1, count, sizeof(count));
    put(SHADOW_PACKET + 2, centre, sizeof(centre));
    put(SHADOW_PACKET + 4, scale, sizeof(scale));
    put(SHADOW_PACKET + 16, shadow_record.light, sizeof(shadow_record.light));
}

/* the packet VU1 would kick for the maths' volume at qword `at` */
static void fill_shadow_packet(uint32_t at, const PortShadowPlaced *m) {
    for (int k = 0; k < PORT_SHADOW_STRIP; k++) {
        put_word(at + shadow_point_at[k], 0, (uint32_t)(int32_t)(m->strip[k].x * 16.0f));
        put_word(at + shadow_point_at[k], 1, (uint32_t)(int32_t)(m->strip[k].y * 16.0f));
        put_word(at + shadow_point_at[k], 2, (uint32_t)(int32_t)(m->strip[k].z * 16.0f));
    }
    for (int i = 0; i < 6; i++) {
        put_word(at + shadow_prmode_at[i], 0, (m->subtracts >> shadow_prmode_triangle[i]) & 1u ? 0x240u : 0x40u);
    }
}

/* ... its first point's x moved by `sixteenths` */
static void move_first_point(uint32_t at, int32_t sixteenths) {
    uint32_t x;

    memcpy(&x, vu + (size_t)(at + shadow_point_at[0]) * 16, 4);
    put_word(at + shadow_point_at[0], 0, (uint32_t)((int32_t)x + sixteenths));
}

/* ... the sign PRMODE number `n` (0-5) writes turned over */
static void turn_sign_over(uint32_t at, int n) {
    uint32_t prmode;

    memcpy(&prmode, vu + (size_t)(at + shadow_prmode_at[n]) * 16, 4);
    put_word(at + shadow_prmode_at[n], 0, prmode == 0x240u ? 0x40u : 0x240u);
}

static void kick_shadow(uint32_t at) {
    PortDrawShadowKick kick = {0, at};

    port_draw_check_shadow(vu, kick);
}

/* the bones' record and the kagg record made, the frame sent, the chain run to the shadow's run */
static void run_shadow(void) {
    uint32_t camera_mark = port_draw_camera(camera, NULL);
    uint32_t bones_mark = port_draw_model(&shadow_bones);
    uint32_t mark = port_draw_shadow(&shadow_record);

    CHECK((mark & 0xFF00C000u) == 0x07008000u); /* (a kind of chain state) */
    port_draw_frame_sent();
    fill_shadow();
    port_draw_check_mark(camera_mark & 0xFFFF);
    port_draw_check_mark(bones_mark & 0xFFFF);
    port_draw_check_mark(mark & 0xFFFF);
    port_draw_check_run(0x678, vu, TOP);
}

static void check_shadows(void) {
    PortShadowSetting setting = {camera, shadow_bones.bones, &shadow_record};
    PortShadowPlaced m;
    PortDrawCheckTally before, t;

    /* a camera that sees it: clip space x, y, z / 2, w = z; the screen 100 units to clip space's one */
    memset(camera, 0, sizeof(camera));
    camera[1][0][0] = camera[1][1][1] = camera[1][2][3] = 1.0f;
    camera[1][2][2] = 0.5f;
    camera[2][0][0] = camera[2][1][1] = 100.0f;
    camera[2][2][2] = 1.0f;
    camera[2][3][0] = 2048.0f;
    camera[2][3][1] = 1792.0f;
    camera[2][3][3] = 1.0f;
    memset(&shadow_bones, 0, sizeof(shadow_bones));
    shadow_bones.identity = &shadow_bones;
    shadow_bones.bone_count = 1;
    for (int i = 0; i < 4; i++) {
        shadow_bones.bones[0][i][i] = 1.0f;
    }
    memset(&shadow_record, 0, sizeof(shadow_record));
    shadow_record.corners_sent = shadow_corners;
    shadow_record.triangle_count = 1;
    shadow_record.light[2] = 100.0f;
    shadow_record.light[3] = 100.0f;
    shadow_record.centre[0] = 1728.0f;
    shadow_record.centre[1] = 1824.0f;
    shadow_record.scale[0] = 0.4f;
    shadow_record.scale[1] = 256.0f / 448.0f;

    /* the triangle copied from the file's 16-bit corners, its sign kept; placed, the maths' packet alike */
    m = port_shadow_place(&setting, &(PortDrawShadowTriangle){{{16, 8, 64, 0}, {16, 32, 64, 0}, {32, 8, 64, 0}}});
    CHECK(m.drawn && m.facing < 0.0f && m.subtracts != 0 && m.subtracts != 0xFFu);
    {
        uint32_t mark = port_draw_shadow(&shadow_record);
        const DrawShadowKept *kept;
        const PortDrawShadowTriangle *copied;

        shadow_corners[1] = -8;
        port_draw_frame_sent();
        shadow_corners[1] = 8; /* (after the send: the record keeps the frame's) */
        kept = draw_record_shadow(draw_record_state(mark & 0xFFFF));
        copied = kept != NULL ? draw_record_shadow_triangle(kept, 0) : NULL;
        CHECK(copied != NULL && copied->corners[0][1] == -8 && copied->corners[1][1] == 32 &&
              copied->corners[2][0] == 32);
        CHECK(kept != NULL && draw_record_shadow_triangle(kept, 1) == NULL);
        port_draw_frame_sent(); /* (not run: counted, and forgotten for what follows) */
    }
    before = port_draw_check_tally();
    run_shadow();
    fill_shadow_packet(0x200, &m);
    kick_shadow(0x200);
    port_draw_frame_sent();
    t = port_draw_check_tally();
    CHECK(t.shadows == before.shadows + 1 && t.shadow_mismatches == before.shadow_mismatches);
    CHECK(t.shadow_triangles == before.shadow_triangles + 1 && t.shadow_misplaced == before.shadow_misplaced);

    /* a point 3 sixteenths off and a side's sign turned over are found; one sixteenth off is VU1's float */
    run_shadow();
    fill_shadow_packet(0x200, &m);
    move_first_point(0x200, 3);
    kick_shadow(0x200);
    run_shadow();
    fill_shadow_packet(0x200, &m);
    turn_sign_over(0x200, 2);
    kick_shadow(0x200);
    run_shadow();
    fill_shadow_packet(0x200, &m);
    move_first_point(0x200, 1);
    kick_shadow(0x200);
    port_draw_frame_sent();
    CHECK(port_draw_check_tally().shadow_misplaced == before.shadow_misplaced + 2);

    /* drawn by the maths, not kicked; the bones unlike the record before's */
    run_shadow();
    port_draw_frame_sent();
    CHECK(port_draw_check_tally().shadow_misplaced == before.shadow_misplaced + 3);
    {
        uint32_t camera_mark = port_draw_camera(camera, NULL), bones_mark, mark;

        shadow_bones.bones[0][3][0] = 5.0f;
        bones_mark = port_draw_model(&shadow_bones);
        shadow_bones.bones[0][3][0] = 0.0f;
        mark = port_draw_shadow(&shadow_record);
        port_draw_frame_sent();
        fill_shadow();
        port_draw_check_mark(camera_mark & 0xFFFF);
        port_draw_check_mark(bones_mark & 0xFFFF);
        port_draw_check_mark(mark & 0xFFFF);
        port_draw_check_run(0x678, vu, TOP);
    }
    CHECK(port_draw_check_tally().shadow_mismatches == before.shadow_mismatches + 1);

    /* a run with no kagg record, and a kagg record never run */
    port_draw_check_run(0x678, vu, TOP);
    CHECK(port_draw_check_tally().shadows_unrecorded == before.shadows_unrecorded + 1);
    {
        uint32_t mark = port_draw_shadow(&shadow_record);

        port_draw_frame_sent();
        port_draw_check_mark(mark & 0xFFFF);
        port_draw_frame_sent();
    }
    CHECK(port_draw_check_tally().shadows_unrun == before.shadows_unrun + 1);
}

/* (5a) A 2D packet at TOP as Ui_FlushSprites builds it: one quad, its colour by A+D, then UV and XYZF2 for each
   corner (the first two not drawing); and its record */
static void fill_ui_quad(PortDrawFlat *flat) {
    static const float corner[4][2] = {{1728, 1824}, {1728, 1840}, {1760, 1824}, {1760, 1840}};
    uint64_t tag[2] = {1u | 0x8000u | 1ull << 46 | 0x15Cull << 47 | 9ull << 60, 0x3434343E | 4ull << 32};

    memset(flat, 0, sizeof(*flat));
    flat->prim = 0x15C;
    flat->vertex_count = 4;
    put(TOP, tag, sizeof(tag));
    put_word(TOP + 1, 0, 0x80406020u);
    put_word(TOP + 1, 1, 0);
    put_word(TOP + 1, 2, 1); /* (RGBAQ) */
    put_word(TOP + 1, 3, 0);
    for (uint32_t k = 0; k < 4; k++) {
        PortDrawFlatVertex *v = &flat->vertices[k];

        v->x = corner[k][0] + 0.5f;
        v->y = corner[k][1] + 0.25f;
        v->z = 1;
        v->colour = 0x80406020u;
        v->u = (float)(k * 16 + 8) / 16.0f;
        v->v = (float)(k * 8 + 8) / 16.0f;
        v->draws = k >= 2;
        put_word(TOP + 2 + 2 * k, 0, k * 16 + 8);
        put_word(TOP + 2 + 2 * k, 1, k * 8 + 8);
        put_word(TOP + 2 + 2 * k, 2, 0);
        put_word(TOP + 2 + 2 * k, 3, 0);
        put_word(TOP + 3 + 2 * k, 0, (uint32_t)(v->x * 16.0f));
        put_word(TOP + 3 + 2 * k, 1, (uint32_t)(v->y * 16.0f));
        put_word(TOP + 3 + 2 * k, 2, 0x10);
        put_word(TOP + 3 + 2 * k, 3, k < 2 ? 0xFFFFFFFFu : 0);
    }
}

/* ... as Draw_Prim builds an untextured triangle: RGBAQ (packed) and XYZ2 for each corner */
static void fill_prim_triangle(PortDrawFlat *flat) {
    uint64_t tag[2] = {1u | 0x8000u | 1ull << 46 | 0x43ull << 47 | 6ull << 60, 0x515151};

    memset(flat, 0, sizeof(*flat));
    flat->prim = 0x43;
    flat->vertex_count = 3;
    put(TOP, tag, sizeof(tag));
    for (uint32_t k = 0; k < 3; k++) {
        PortDrawFlatVertex *v = &flat->vertices[k];

        v->x = 1728.0f + 640.0f * (float)(k & 1);
        v->y = 1824.0f + 448.0f * (float)(k >> 1);
        v->colour = 0x40000000u | k;
        v->draws = k == 2;
        put_word(TOP + 1 + 2 * k, 0, k);
        put_word(TOP + 1 + 2 * k, 1, 0);
        put_word(TOP + 1 + 2 * k, 2, 0);
        put_word(TOP + 1 + 2 * k, 3, 0x40);
        put_word(TOP + 2 + 2 * k, 0, (uint32_t)(v->x * 16.0f));
        put_word(TOP + 2 + 2 * k, 1, (uint32_t)(v->y * 16.0f));
        put_word(TOP + 2 + 2 * k, 2, 0);
        put_word(TOP + 2 + 2 * k, 3, k < 2 ? 0x8000u : 0);
    }
}

/* the record made, the frame sent, the chain run to its 0x786 run */
static void run_flat(const PortDrawFlat *flat) {
    uint32_t mark = port_draw_flat(flat);

    CHECK((mark & 0xFF00C000u) == 0x07008000u); /* (a kind of chain state) */
    port_draw_frame_sent();
    port_draw_check_mark(mark & 0xFFFF);
    port_draw_check_run(0x786, vu, TOP);
}

static void check_flats(void) {
    static PortDrawFlat flat;
    PortDrawCheckTally before = port_draw_check_tally(), t;

    /* alike: the quad and the triangle */
    fill_ui_quad(&flat);
    run_flat(&flat);
    fill_prim_triangle(&flat);
    run_flat(&flat);
    t = port_draw_check_tally();
    CHECK(t.flats == before.flats + 2 && t.flat_mismatches == before.flat_mismatches);
    CHECK(t.flats_unrecorded == before.flats_unrecorded && t.flats_unrun == before.flats_unrun);

    /* a corner a sixteenth off, its depth, a colour, a texel, whether it draws, the PRIM and the count: each found */
    fill_ui_quad(&flat);
    flat.vertices[1].x += 1.0f / 16.0f;
    run_flat(&flat);
    fill_ui_quad(&flat);
    flat.vertices[3].z = 2;
    run_flat(&flat);
    fill_ui_quad(&flat);
    flat.vertices[0].colour ^= 1;
    run_flat(&flat);
    fill_ui_quad(&flat);
    flat.vertices[2].v += 1.0f / 16.0f;
    run_flat(&flat);
    fill_ui_quad(&flat);
    flat.vertices[0].draws = 1;
    run_flat(&flat);
    fill_ui_quad(&flat);
    flat.prim = 0x14C;
    run_flat(&flat);
    fill_ui_quad(&flat);
    flat.vertex_count = 3;
    run_flat(&flat);
    CHECK(port_draw_check_tally().flat_mismatches == before.flat_mismatches + 7);

    /* an untextured packet's texture places are not compared */
    fill_prim_triangle(&flat);
    flat.vertices[0].u = 5.0f;
    run_flat(&flat);
    CHECK(port_draw_check_tally().flat_mismatches == before.flat_mismatches + 7);

    /* a packet not PACKED is not one of the 2D's */
    fill_prim_triangle(&flat);
    put_word(TOP, 1, (uint32_t)((1ull << 14 | 0x43ull << 15 | 6ull << 28) | 1u << 26)); /* (FLG REGLIST) */
    run_flat(&flat);
    CHECK(port_draw_check_tally().flat_mismatches == before.flat_mismatches + 8);

    /* a run with no record, and a record never run */
    port_draw_check_run(0x786, vu, TOP);
    CHECK(port_draw_check_tally().flats_unrecorded == before.flats_unrecorded + 1);
    {
        uint32_t mark = port_draw_flat(&flat);

        port_draw_frame_sent();
        port_draw_check_mark(mark & 0xFFFF);
        port_draw_frame_sent();
    }
    CHECK(port_draw_check_tally().flats_unrun == before.flats_unrun + 1);

    /* a record's vertices past the most are not kept */
    flat.vertex_count = PORT_DRAW_FLAT_VERTICES + 5;
    {
        uint32_t mark = port_draw_flat(&flat);
        const PortDrawFlat *kept = draw_record_flat(draw_record_state(mark & 0xFFFF));

        CHECK(kept != NULL && kept->vertex_count == PORT_DRAW_FLAT_VERTICES);
    }
}

int main(void) {
    PortDrawRecord r = make_record();
    PortDrawBatch b = make_batch();
    PortDrawCheckTally t;
    uint32_t mark, camera_mark;

    /* off: no records */
    unsetenv("STA_SCENE_RECORD_CHECK");
    CHECK(!port_draw_records_on());
    CHECK(port_draw_model(&r) == 0);
    CHECK(draw_record_count() == 0);

    draw_record_check_start();
    CHECK(port_draw_records_on());
    for (int i = 0; i < 64; i++) {
        camera[i / 16][(i / 4) % 4][i % 4] = (float)i * 0.25f;
    }

    /* a record and its batch as the game makes them, then as the chain runs: all alike */
    mark = build_frame(&r, &b, 1, &camera_mark);
    CHECK((mark & 0xFF008000u) == 0x07000000u);
    CHECK((camera_mark & 0xFF008000u) == 0x07008000u);
    fill_vu(&r, &b, camera, &point, &fog, &waves);
    run_chain(camera_mark, mark, 48, 0x096);
    port_draw_frame_sent();
    t = port_draw_check_tally();
    CHECK(t.records == 1);
    CHECK(t.batches == 1);
    CHECK(t.mismatches == 0);
    CHECK(t.unrecorded == 0);
    CHECK(t.unrun == 0);

    /* each field changed in VU1's memory is found, once */
    {
        static const struct {
            uint32_t q;
            int field;
        } changes[] = {
            {0x03, 0}, {0x11, 2}, {0x1F, 1}, {0x28, 0}, {0x28, 1}, {0x28, 2}, {0x28, 3}, {0x29, 0}, {0x2A, 0},
            {0x2A, 1}, {0x2A, 2}, {0x30, 3}, {0x38, 1}, {0x3D, 2}, {0x57, 3}, {0x59, 2}, {0x5E, 0}, {TOP, 0},
        };
        uint64_t before = port_draw_check_tally().mismatches;

        for (size_t c = 0; c < sizeof(changes) / sizeof(changes[0]); c++) {
            mark = build_frame(&r, &b, 1, &camera_mark);
            fill_vu(&r, &b, camera, &point, &fog, &waves);
            put_word(changes[c].q, changes[c].field, 0x12345 + (uint32_t)c);
            run_chain(camera_mark, mark, 48, 0x096);
            t = port_draw_check_tally();
            if (t.mismatches != before + c + 1) {
                fprintf(stderr, "change %zu (qword 0x%X.%d) not found\n", c, changes[c].q, changes[c].field);
                failures++;
                before = t.mismatches - c - 1;
            }
        }
    }

    /* the wrong program, and vertices not sent */
    {
        uint64_t before = port_draw_check_tally().mismatches;

        mark = build_frame(&r, &b, 1, &camera_mark);
        fill_vu(&r, &b, camera, &point, &fog, &waves);
        run_chain(camera_mark, mark, 48, 0x372);
        CHECK(port_draw_check_tally().mismatches == before + 1);

        mark = build_frame(&r, &b, 1, &camera_mark);
        run_chain(camera_mark, mark, 47, 0x096);
        CHECK(port_draw_check_tally().mismatches == before + 2);
    }

    /* the camera and point lights as they are when the frame is sent, not when they were handed over */
    {
        const PortDrawPointLight *points[1] = {&point};
        uint64_t before = port_draw_check_tally().mismatches;

        camera_mark = port_draw_camera(camera, (const PortDrawMatrix *)&camera[1]);
        fog_mark = port_draw_fog_at(&fog);
        port_draw_point_lights(points, 1);
        mark = port_draw_model(&r);
        port_draw_batch(&b);
        camera[0][3][1] += 1.0f; /* (Camera_UpdateView, after the build) */
        point.colour[0] = 174.72f; /* (the glows, likewise) */
        fog.params[2] = 50.0f;     /* (and the default fog) */
        port_draw_frame_sent();
        fill_vu(&r, &b, camera, &point, &fog, &waves);
        run_chain(camera_mark, mark, 48, 0x096);
        CHECK(port_draw_check_tally().mismatches == before);

        /* and the chain's camera, not the last one handed over: a record after camera A in the chain but made after
           camera B (another layer's) */
        {
            PortDrawMatrix other[4];
            uint32_t other_mark;

            memcpy(other, camera, sizeof(other));
            other[0][0][0] = -7.0f;
            camera_mark = port_draw_camera(camera, NULL);
            other_mark = port_draw_camera(other, NULL);
            mark = port_draw_model(&r);
            port_draw_batch(&b);
            port_draw_frame_sent();
            fill_vu(&r, &b, camera, &point, &fog, &waves);
            run_chain(camera_mark, mark, 48, 0x096); /* (the view stays the one met before) */
            CHECK(port_draw_check_tally().mismatches == before);
            port_draw_check_mark(other_mark & 0xFFFF); /* (now other's: VU1 still has camera) */
            mark = port_draw_model(&r);
            port_draw_batch(&b);
            port_draw_frame_sent();
            port_draw_check_mark(mark & 0xFFFF);
            port_draw_check_run(0x000, vu, 0);
            port_draw_check_sent(vertex_block, 48);
            port_draw_check_run(0x096, vu, TOP);
            CHECK(port_draw_check_tally().mismatches == before + 1);
        }
    }

    /* a batch run with no record batch left, and a record's batch never run */
    {
        PortDrawCheckTally before = port_draw_check_tally();

        port_draw_check_run(0x096, vu, TOP); /* (the last record's one batch already ran) */
        CHECK(port_draw_check_tally().unrecorded == before.unrecorded + 1);
        mark = build_frame(&r, &b, 2, &camera_mark);
        fill_vu(&r, &b, camera, &point, &fog, &waves);
        run_chain(camera_mark, mark, 48, 0x096);
        port_draw_frame_sent();
        CHECK(port_draw_check_tally().unrun == before.unrun + 1);
    }

    check_billboards();
    check_shadows();
    check_flats();

    /* past 32768 records, a MARK still finds its own (and not one 4096 before, whose slot it took) */
    draw_record_reset();
    for (uint32_t n = 0; n < 70000; n++) {
        mark = port_draw_model(&r);
    }
    CHECK(draw_record_find(mark & 0xFFFF) != NULL);
    CHECK(draw_record_find(mark & 0xFFFF)->serial == 69999);
    CHECK(draw_record_find((mark - 4096) & 0x7FFF) == NULL);
    CHECK(draw_record_find((mark & 0x7FFF) | 0x8000) == NULL); /* (a camera's or fog's MARK) */

    /* the pool compacts between the build and the send: a record's identity inside a block that moved moves with
       it (to where the next frame's records will find the instance); one outside, or made before the frame was
       last sent, does not */
    {
        static uint8_t pool[256];
        uint32_t marks[3];

        draw_record_reset();
        r.identity = pool + 64;
        marks[0] = port_draw_model(&r);
        port_draw_frame_sent();
        r.identity = pool + 100;
        marks[1] = port_draw_model(&r);
        r.identity = pool + 200;
        marks[2] = port_draw_model(&r);
        port_draw_moved(pool + 96, pool + 16, 64);
        CHECK(draw_record_find(marks[0] & 0xFFFF)->record.identity == pool + 64);
        CHECK(draw_record_find(marks[1] & 0xFFFF)->record.identity == pool + 20);
        CHECK(draw_record_find(marks[2] & 0xFFFF)->record.identity == pool + 200);
    }

    if (failures == 0) {
        printf("draw_record_test: ok\n");
    }
    return failures != 0;
}
