/* Instant mouse look (port/platform/mouse_lead.c): Holyland's readings (the hand mixed between them, the turn ahead
   of a picture, a save state's earlier time) and Citadel's clip turn, checked against the view built with libvu0 as
   the game's Camera_Update builds it. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "port/mouse_lead.h"

void sceVu0UnitMatrix(void *m);
void sceVu0RotMatrixX(void *dst, void *src, float angle);
void sceVu0RotMatrixY(void *dst, void *src, float angle);
void sceVu0RotMatrixZ(void *dst, void *src, float angle);
void sceVu0CameraMatrix(void *m, void *p, void *zd, void *yd);
void sceVu0MulMatrix(void *dst, void *m0, void *m1);

typedef float Mat[4][4];

static int failures;

#define CHECK(cond)                                                                                                    \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #cond);                                                 \
            failures++;                                                                                                \
        }                                                                                                              \
    } while (0)

static int near(double a, double b, double within) { return fabs(a - b) <= within; }

static void readings(void) {
    MouseTurn none = {0, 0}, a = {0.1, -0.05}, ahead, hand;
    const double d = 0.004; /* (the hand's time: the picture's less TurnLead's lead) */

    port_mouse_lead_reset();
    CHECK(port_mouse_lead_newest_s() == -1);
    ahead = port_mouse_lead_ahead(none, none, 0.5, 100);
    CHECK(ahead.yaw_rad == 0 && ahead.pitch_rad == 0); /* (none read yet) */

    /* moved by a at 10 s: a step, the hand before it kept */
    port_mouse_lead_moved(a, 10.0);
    CHECK(port_mouse_lead_newest_s() == 10.0);
    hand = port_mouse_lead_hand(9.99);
    CHECK(near(hand.yaw_rad, 0, 1e-9));
    hand = port_mouse_lead_hand(10.0);
    CHECK(near(hand.yaw_rad, 0.1, 1e-9) && near(hand.pitch_rad, -0.05, 1e-9));
    hand = port_mouse_lead_hand(30); /* (past the newest: the newest) */
    CHECK(near(hand.yaw_rad, 0.1, 1e-9));

    /* frames that spent nothing: the whole hand ahead, by the picture's time less the delay */
    ahead = port_mouse_lead_ahead(none, none, 0.5, 10.0 + d);
    CHECK(near(ahead.yaw_rad, 0.1, 1e-9) && near(ahead.pitch_rad, -0.05, 1e-9));
    ahead = port_mouse_lead_ahead(none, none, 0.5, 10.0 - 0.001); /* (the hand taken before the move) */
    CHECK(near(ahead.yaw_rad, 0, 1e-9));
    /* a frame drawn with it spent: half way to it, half ahead; both with it: none */
    ahead = port_mouse_lead_ahead(none, a, 0.5, 11);
    CHECK(near(ahead.yaw_rad, 0.05, 1e-9) && near(ahead.pitch_rad, -0.025, 1e-9));
    ahead = port_mouse_lead_ahead(a, a, 1, 11);
    CHECK(near(ahead.yaw_rad, 0, 1e-9));
    /* a fast turn's: never held (the game leaves out nothing around the eye) */
    {
        MouseTurn flick = {2.0, -0.9};

        port_mouse_lead_moved(flick, 10.5);
        ahead = port_mouse_lead_ahead(none, none, 0.5, 10.5 + d);
        CHECK(near(ahead.yaw_rad, 2.1, 1e-9) && near(ahead.pitch_rad, -0.95, 1e-9));
        port_mouse_lead_dropped(flick, 10.6);
    }
    /* motion let go of unspent: the hand back */
    port_mouse_lead_dropped(a, 12.0);
    hand = port_mouse_lead_hand(13);
    CHECK(near(hand.yaw_rad, 0, 1e-9) && near(hand.pitch_rad, 0, 1e-9));

    /* wrapped across pi */
    port_mouse_lead_reset();
    {
        MouseTurn big = {3.1, 0}, more = {0.1, 0};

        port_mouse_lead_moved(big, 1);
        port_mouse_lead_moved(more, 2);
        hand = port_mouse_lead_hand(3);
        CHECK(near(hand.yaw_rad, 3.2 - 2 * 3.14159265358979323846, 1e-9));
        ahead = port_mouse_lead_ahead(big, big, 0, 3 + d);
        CHECK(near(ahead.yaw_rad, 0.1, 1e-9));
    }

    /* the pitch is no circle: a flick up of more than pi not yet spent stays up (wrapped, it was a turn down, and the
       view looking up showed the floor), and the view's is held at the limit up */
    port_mouse_lead_reset();
    {
        MouseTurn up = {0, 2.0}, spent = {0, 0};
        MouseLeadView looking_up = {(float)MOUSE_LEAD_PITCH_UP_LIMIT_RAD, 0, 0, 0};
        MouseLeadView t;

        port_mouse_lead_moved(up, 1);
        port_mouse_lead_moved(up, 1.01);
        hand = port_mouse_lead_hand(2);
        CHECK(near(hand.pitch_rad, 4.0, 1e-9));
        ahead = port_mouse_lead_ahead(spent, spent, 0, 2 + d);
        CHECK(near(ahead.pitch_rad, 4.0, 1e-9));
        t = mouse_lead_turned(looking_up, ahead);
        CHECK(near(t.pitch_rad, MOUSE_LEAD_PITCH_UP_LIMIT_RAD, 1e-6));
    }

    /* the clock far back: the readings start again */
    port_mouse_lead_reset();
    port_mouse_lead_moved(a, 100);
    port_mouse_lead_moved(a, 50);
    hand = port_mouse_lead_hand(10);
    CHECK(near(hand.yaw_rad, 0.1, 1e-9)); /* (the oldest kept is 50's step: a before it) */

    /* more readings than kept: the oldest go */
    port_mouse_lead_reset();
    for (int i = 0; i < MOUSE_LEAD_READINGS; i++) {
        MouseTurn w = {0.001, 0};

        port_mouse_lead_moved(w, i);
    }
    hand = port_mouse_lead_hand(-5); /* (before the oldest kept: the oldest, the hand half way along) */
    CHECK(near(hand.yaw_rad, 0.001 * (MOUSE_LEAD_READINGS / 2.0), 1e-9));
    /* and round the ring again: still in order */
    for (int i = 0; i < MOUSE_LEAD_READINGS / 3; i++) {
        MouseTurn w = {0.001, 0};

        port_mouse_lead_moved(w, MOUSE_LEAD_READINGS + i);
    }
    hand = port_mouse_lead_hand(MOUSE_LEAD_READINGS - 0.5);
    CHECK(near(hand.yaw_rad, remainder(0.001 * MOUSE_LEAD_READINGS, 2 * 3.14159265358979323846), 1e-9));
    CHECK(port_mouse_lead_newest_s() == MOUSE_LEAD_READINGS + MOUSE_LEAD_READINGS / 3 - 1);

    /* the mouse read still, every half millisecond: the hand known unmoved to the newest read, the readings before
       kept (the newest moved on, not one added a read) */
    port_mouse_lead_reset();
    port_mouse_lead_moved(a, 1.0);
    for (int i = 1; i <= 4 * MOUSE_LEAD_READINGS; i++) {
        port_mouse_lead_read(1.0 + 0.0005 * i);
    }
    CHECK(port_mouse_lead_newest_s() == 1.0 + 0.0005 * 4 * MOUSE_LEAD_READINGS);
    hand = port_mouse_lead_hand(0.5); /* (the step at 1 s still kept: before it, nothing) */
    CHECK(near(hand.yaw_rad, 0, 1e-9));
    hand = port_mouse_lead_hand(2.0);
    CHECK(near(hand.yaw_rad, 0.1, 1e-9));
    /* moving on after it: mixed from the newest read, not from the step at 1 s */
    {
        double read_s = port_mouse_lead_newest_s();

        port_mouse_lead_moved(a, read_s + 0.002);
        hand = port_mouse_lead_hand(read_s + 0.001);
        CHECK(near(hand.yaw_rad, 0.1, 1e-6)); /* (the step's: the hand before it kept to just before it) */
        hand = port_mouse_lead_hand(read_s + 0.002);
        CHECK(near(hand.yaw_rad, 0.2, 1e-9));
    }
}

static void frames(void) {
    float vs[2][4][4] = {{{0}}}, vc[2][4][4] = {{{0}}};
    MouseLeadView v = {0.1f, 0, 0, 1.0f};
    MouseTurn s = {0.3, 0.2};
    MouseLeadFrame f;

    port_mouse_lead_reset();
    vs[0][0][0] = 2;
    port_mouse_lead_frame(NULL, (const float (*)[4][4])vs, (const float (*)[4][4])vc);
    f = port_mouse_lead_newest_frame();
    CHECK(f.valid == 0 && f.view_screen[0][0][0] == 2); /* (no view: not the player's) */
    /* a pass: the mark (Camera_UpdateView), then the turn spent (Player_Update): the next frame's view is a pass
       behind it, so it has what was spent by this mark (none), and the one after it this pass's turn */
    port_mouse_lead_spent(s);
    port_mouse_lead_frame(&v, (const float (*)[4][4])vs, (const float (*)[4][4])vc);
    f = port_mouse_lead_newest_frame();
    CHECK(f.valid == 1 && f.view.yaw_rad == 1.0f && near(f.spent.yaw_rad, 0.0, 1e-9));
    port_mouse_lead_spent(s);
    port_mouse_lead_frame(&v, (const float (*)[4][4])vs, (const float (*)[4][4])vc);
    f = port_mouse_lead_newest_frame();
    CHECK(near(f.spent.yaw_rad, 0.3, 1e-9) && near(f.spent.pitch_rad, 0.2, 1e-9));
    port_mouse_lead_frame(&v, (const float (*)[4][4])vs, (const float (*)[4][4])vc); /* (a pass spending nothing) */
    f = port_mouse_lead_newest_frame();
    CHECK(near(f.spent.yaw_rad, 0.6, 1e-9));
}

static void turned(void) {
    MouseLeadView view = {0.5f, 0.2f, 0.0f, 3.0f};
    MouseTurn up = {0.5, 0.5}, back = {0, -3};
    MouseLeadView t = mouse_lead_turned(view, up);

    CHECK(near(t.pitch_rad, MOUSE_LEAD_PITCH_UP_LIMIT_RAD, 1e-6)); /* (held at the limit up) */
    CHECK(near(t.yaw_rad, 3.5 - 2 * 3.14159265358979323846, 1e-6));
    t = mouse_lead_turned(view, back);
    CHECK(near(t.pitch_rad, -MOUSE_LEAD_PITCH_DOWN_LIMIT_RAD, 1e-6)); /* (and at the one down) */
    view.pitch_rad = 1.2f; /* (already past it: held where it is) */
    t = mouse_lead_turned(view, up);
    CHECK(near(t.pitch_rad, 1.2, 1e-6));
}

/* The game's WRAP: into [-pi, pi], where libvu0's sine is exact */
static float wrap_angle(float a) {
    return (float)(a - 2 * 3.14159265358979323846 * floor((a + 3.14159265358979323846) / (2 * 3.14159265358979323846)));
}

/* The view as Camera_Update builds it (its angles wrapped), the eye at e */
static void game_view(MouseLeadView v, const float e[4], Mat view) {
    Mat rot;
    float eye[4];

    memcpy(eye, e, sizeof(eye));
    sceVu0UnitMatrix(rot);
    sceVu0RotMatrixX(rot, rot, v.fall_pitch_rad + wrap_angle(v.pitch_rad));
    sceVu0RotMatrixZ(rot, rot, wrap_angle(v.roll_rad));
    sceVu0RotMatrixY(rot, rot, wrap_angle(3.14159265358979323846f + v.yaw_rad));
    sceVu0CameraMatrix(view, eye, rot[2], rot[1]);
}

static void clip_turn(void) {
    /* a projection as the game's (Mtx_BuildProjection's shape): focal lengths, a depth range, w from z */
    Mat view_clip = {{1.6f, 0, 0, 0}, {0, 2.1f, 0, 0}, {0, 0, 1.0004f, 1}, {0, 0, -20.0f, 0}};
    Mat singular = {{0}};
    float eye[4] = {-2450, -1681, 7400, 1};
    MouseLeadView views[] = {{0, 0, 0, 0}, {0.3f, 0.1f, 0.05f, 2.0f}, {-0.9f, 0, -0.02f, -2.8f}};
    MouseTurn turns[] = {{0.02, 0}, {0, -0.03}, {0.15, 0.1}, {-0.4, 0.4}};
    float c[4][4];

    for (size_t i = 0; i < sizeof(views) / sizeof(views[0]); i++) {
        for (size_t j = 0; j < sizeof(turns) / sizeof(turns[0]); j++) {
            Mat view, view_turned, clip, clip_turned, clip_c;
            double worst = 0;

            game_view(views[i], eye, view);
            game_view(mouse_lead_turned(views[i], turns[j]), eye, view_turned);
            sceVu0MulMatrix(clip, view_clip, view);
            sceVu0MulMatrix(clip_turned, view_clip, view_turned);
            CHECK(mouse_lead_clip_turn((const float (*)[4])view_clip, views[i], turns[j], c) == 1);
            sceVu0MulMatrix(clip_c, c, clip); /* (clip C) */
            for (int r = 0; r < 4; r++) {
                for (int k = 0; k < 4; k++) {
                    double scale = fabs(clip_turned[r][k]) > 1 ? fabs(clip_turned[r][k]) : 1;
                    double off = fabs(clip_c[r][k] - clip_turned[r][k]) / scale;

                    worst = off > worst ? off : worst;
                }
            }
            if (worst > 1e-4) {
                fprintf(stderr, "view %zu turn %zu: off by %g\n", i, j, worst);
            }
            CHECK(worst <= 1e-4);
        }
    }
    /* no turn: the identity */
    {
        MouseTurn none = {0, 0};

        CHECK(mouse_lead_clip_turn((const float (*)[4])view_clip, views[1], none, c) == 1);
        for (int r = 0; r < 4; r++) {
            for (int k = 0; k < 4; k++) {
                CHECK(near(c[r][k], r == k, 1e-5));
            }
        }
    }
    CHECK(mouse_lead_clip_turn((const float (*)[4])singular, views[1], turns[0], c) == 0);
    CHECK(c[0][0] == 1 && c[0][1] == 0 && c[3][3] == 1);
}

static void projection_of(void) {
    /* two projections as the game's, the VU1 one with a different focus; a view and a model */
    MouseLeadFrame f;
    Mat view, model, world, s0, c0, s1, c1, tmp;
    float eye[4] = {100, -200, 300, 1};
    MouseLeadView v = {0.2f, 0, 0, 0.7f};

    memset(&f, 0, sizeof(f));
    Mat vc0 = {{1.6f, 0, 0, 0}, {0, 2.1f, 0, 0}, {0, 0, 1.0004f, 1}, {0, 0, -20.0f, 0}};
    Mat vs0 = {{640, 0, 0, 0}, {0, 448, 0, 0}, {2048, 2048, 300, 1}, {0, 0, -9000, 0}};
    Mat vc1 = {{1.2f, 0, 0, 0}, {0, 1.4f, 0, 0}, {0, 0, 1.0004f, 1}, {0, 0, -20.0f, 0}};
    Mat vs1 = {{900, 0, 0, 0}, {0, 700, 0, 0}, {2048, 2048, 300, 1}, {0, 0, -9000, 0}};
    memcpy(f.view_clip[0], vc0, sizeof(Mat));
    memcpy(f.view_screen[0], vs0, sizeof(Mat));
    memcpy(f.view_clip[1], vc1, sizeof(Mat));
    memcpy(f.view_screen[1], vs1, sizeof(Mat));
    game_view(v, eye, view);
    sceVu0UnitMatrix(model);
    sceVu0RotMatrixY(model, model, 0.4f);
    model[3][0] = 50, model[3][1] = 10, model[3][2] = -70;
    sceVu0MulMatrix(world, view, model); /* (model then view) */
    sceVu0MulMatrix(s0, vs0, world);
    sceVu0MulMatrix(c0, vc0, world);
    sceVu0MulMatrix(s1, vs1, world);
    sceVu0MulMatrix(c1, vc1, world);
    CHECK(mouse_lead_projection_of(&f, &s0[0][0], &c0[0][0]) == 0);
    CHECK(mouse_lead_projection_of(&f, &s1[0][0], &c1[0][0]) == 1);
    CHECK(mouse_lead_projection_of(&f, &s0[0][0], &c1[0][0]) == -1);
    {
        Mat squashed;

        CHECK(mouse_lead_projection_of(&f, &s0[0][0], NULL) == 0);
        CHECK(mouse_lead_projection_of(&f, &s1[0][0], NULL) == 1);
        memcpy(squashed, model, sizeof(Mat));
        squashed[0][0] *= 2; /* (a model stretched along one axis: neither) */
        sceVu0MulMatrix(world, view, squashed);
        sceVu0MulMatrix(tmp, vs0, world);
        CHECK(mouse_lead_projection_of(&f, &tmp[0][0], NULL) == -1);
    }
    {
        /* a model stretched twice along its own axis, then turned (area 11's rocks): through its projection, either */
        Mat rock, s_rock;

        sceVu0UnitMatrix(rock);
        rock[0][0] = 2.0f;
        sceVu0RotMatrixY(rock, rock, 0.4f);
        sceVu0RotMatrixX(rock, rock, 0.3f);
        rock[3][0] = 50, rock[3][1] = 10, rock[3][2] = -70;
        sceVu0MulMatrix(world, view, rock);
        sceVu0MulMatrix(s_rock, vs0, world);
        CHECK(mouse_lead_projection_of(&f, &s_rock[0][0], NULL) == 0);
        sceVu0MulMatrix(s_rock, vs1, world);
        CHECK(mouse_lead_projection_of(&f, &s_rock[0][0], NULL) == 1);
    }
    {
        /* a model stretched 1.2 times along its own up (the game's grass bobbing): still through its projection,
           the screen alone (the game's projections, 2.5 times apart across) */
        Mat stretched, vs_far, s_far;

        memcpy(stretched, model, sizeof(Mat));
        stretched[1][0] *= 1.2f, stretched[1][1] *= 1.2f, stretched[1][2] *= 1.2f;
        memcpy(vs_far, vs0, sizeof(Mat));
        vs_far[0][0] /= 2.5f, vs_far[1][1] /= 2.0f;
        memcpy(f.view_screen[1], vs_far, sizeof(Mat));
        sceVu0MulMatrix(world, view, stretched);
        sceVu0MulMatrix(tmp, vs0, world);
        sceVu0MulMatrix(s_far, vs_far, world);
        CHECK(mouse_lead_projection_of(&f, &tmp[0][0], NULL) == 0);
        CHECK(mouse_lead_projection_of(&f, &s_far[0][0], NULL) == 1);
        /* through two projections alike (the test's own, 1.4 and 1.56 times apart): still told by its axes */
        memcpy(f.view_screen[1], vs1, sizeof(Mat));
        CHECK(mouse_lead_projection_of(&f, &tmp[0][0], NULL) == 0);
        /* the screen of a projection with another centre: no model through either */
        memcpy(f.view_screen[1], vs_far, sizeof(Mat));
        memcpy(s_far, tmp, sizeof(Mat));
        s_far[0][3] += 0.01f;
        CHECK(mouse_lead_projection_of(&f, &s_far[0][0], NULL) == -1);
        memcpy(f.view_screen[1], vs1, sizeof(Mat));
    }
    memcpy(tmp, s0, sizeof(Mat));
    tmp[3][0] += 40; /* (a screen matrix not from this clip one) */
    CHECK(mouse_lead_projection_of(&f, &tmp[0][0], &c0[0][0]) == -1);
}

/* A batch of the game's first area (a window run with STA_MOUSE_LEAD_PROBE): through the main projection, its
   screen's Z column off by a thousand once found again through the clip matrix */
static void projection_of_game(void) {
    static const float screen[16] = {-832.41f,     -1174.1f,     0.343767f,    -0.573293f, 0.0f,       417.032f,
                                     0.0f,         0.0f,         1917.11f,     1678.03f,   -0.491311f, 0.81935f,
                                     1.62255e+07f, 1.59932e+07f, 1.04408e+06f, 7466.99f};
    static const float clip[16] = {0.31377f,  0.0f, -0.573295f, -0.573293f, 0.0f,     0.419972f, 0.0f,     0.0f,
                                   0.219542f, 0.0f, 0.819353f,  0.81935f,   856.866f, 705.7f,    7465.01f, 7466.99f};
    static const float vs0[16] = {417.032f, 0.0f,    0.0f,       0.0f, 0.0f, 417.032f, 0.0f,         0.0f,
                                  2048.0f,  2048.0f, -0.599635f, 1.0f, 0.0f, 0.0f,     1.04856e+06f, 0.0f};
    static const float vc0[16] = {0.38295f, 0.0f, 0.0f, 0.0f, 0.0f, 0.419972f, 0.0f,  0.0f,
                                  0.0f,     0.0f, 1.0f, 1.0f, 0.0f, 0.0f,      -2.0f, 0.0f};
    static const float vs1[16] = {166.813f, 0.0f,    0.0f,       0.0f, 0.0f, 238.304f, 0.0f,         0.0f,
                                  2048.0f,  2048.0f, -0.599635f, 1.0f, 0.0f, 0.0f,     1.04856e+06f, 0.0f};
    static const float vc1[16] = {0.179562f, 0.0f, 0.0f, 0.0f, 0.0f, 0.2708f, 0.0f,  0.0f,
                                  0.0f,      0.0f, 1.0f, 1.0f, 0.0f, 0.0f,    -2.0f, 0.0f};
    MouseLeadFrame f;

    memset(&f, 0, sizeof(f));
    memcpy(f.view_screen[0], vs0, sizeof(vs0));
    memcpy(f.view_clip[0], vc0, sizeof(vc0));
    memcpy(f.view_screen[1], vs1, sizeof(vs1));
    memcpy(f.view_clip[1], vc1, sizeof(vc1));
    CHECK(mouse_lead_projection_of(&f, screen, clip) == 0);
    /* the same batch drawn not clipped (its clip matrix another draw's): the screen alone */
    {
        CHECK(mouse_lead_projection_of(&f, screen, NULL) == 0);
    }
}

int main(void) {
    readings();
    frames();
    projection_of();
    projection_of_game();
    turned();
    clip_turn();
    if (failures != 0) {
        printf("mouse_lead: %d failed\n", failures);
        return 1;
    }
    printf("mouse_lead: all passed\n");
    return 0;
}
