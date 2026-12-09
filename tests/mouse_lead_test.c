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
    MouseTurn none = {0, 0}, a = {0.1, -0.05}, spent = {0.1, -0.05}, ahead, since, hand;

    port_mouse_lead_reset();
    CHECK(port_mouse_lead_newest_vblanks() == -1);
    ahead = port_mouse_lead_ahead(none, none, 0.5, 100);
    CHECK(ahead.yaw_rad == 0 && ahead.pitch_rad == 0); /* (none read yet) */

    /* the hand still at vblank 10, then turned by a over the next vblank */
    port_mouse_lead_waiting(none, 10);
    port_mouse_lead_waiting(a, 11);
    CHECK(port_mouse_lead_newest_vblanks() == 11);
    hand = port_mouse_lead_hand(10.5 + MOUSE_LEAD_DELAY_VBLANKS); /* (half way between the readings) */
    CHECK(near(hand.yaw_rad, 0.05, 1e-9) && near(hand.pitch_rad, -0.025, 1e-9));
    hand = port_mouse_lead_hand(30); /* (past the newest: the newest) */
    CHECK(near(hand.yaw_rad, 0.1, 1e-9));

    /* the frames shown and drawn spent nothing yet: the picture is the whole hand ahead */
    ahead = port_mouse_lead_ahead(none, none, 0.5, 11 + MOUSE_LEAD_DELAY_VBLANKS);
    CHECK(near(ahead.yaw_rad, 0.1, 1e-9) && near(ahead.pitch_rad, -0.05, 1e-9));
    /* the game spends it: the hand stays where it was; a frame drawn with it spent, half way to it, half ahead */
    port_mouse_lead_spent(spent);
    port_mouse_lead_waiting(none, 12);
    ahead = port_mouse_lead_ahead(none, spent, 0.5, 12 + MOUSE_LEAD_DELAY_VBLANKS);
    CHECK(near(ahead.yaw_rad, 0.05, 1e-9) && near(ahead.pitch_rad, -0.025, 1e-9));
    ahead = port_mouse_lead_ahead(spent, spent, 0, 12 + MOUSE_LEAD_DELAY_VBLANKS);
    CHECK(near(ahead.yaw_rad, 0, 1e-9)); /* (both frames have it: nothing ahead) */
    since = port_mouse_lead_since(port_mouse_lead_hand(10 + MOUSE_LEAD_DELAY_VBLANKS), 12);
    CHECK(near(since.yaw_rad, 0.1, 1e-9));

    /* wrapped across pi */
    port_mouse_lead_reset();
    {
        MouseTurn big = {3.1, 0}, more = {0.1, 0};

        port_mouse_lead_spent(big);
        port_mouse_lead_waiting(more, 1);
        hand = port_mouse_lead_hand(1 + MOUSE_LEAD_DELAY_VBLANKS);
        CHECK(near(hand.yaw_rad, 3.2 - 2 * 3.14159265358979323846, 1e-9));
        ahead = port_mouse_lead_ahead(big, big, 0, 1 + MOUSE_LEAD_DELAY_VBLANKS);
        CHECK(near(ahead.yaw_rad, 0.1, 1e-9));
    }

    /* a save state loaded: an earlier time starts the readings again */
    port_mouse_lead_reset();
    port_mouse_lead_waiting(a, 100);
    port_mouse_lead_waiting(none, 50);
    hand = port_mouse_lead_hand(200);
    CHECK(near(hand.yaw_rad, 0, 1e-9));

    /* more readings than kept: the oldest go */
    port_mouse_lead_reset();
    for (int i = 0; i < MOUSE_LEAD_READINGS + 10; i++) {
        MouseTurn w = {0.001 * i, 0};

        port_mouse_lead_waiting(w, i);
    }
    hand = port_mouse_lead_hand(0); /* (before the oldest kept: the oldest) */
    CHECK(near(hand.yaw_rad, 0.010, 1e-9));
}

static void turned(void) {
    MouseLeadView view = {0.9f, 0.2f, 0.0f, 3.0f};
    MouseTurn up = {0.5, 0.5}, back = {0, -3};
    MouseLeadView t = mouse_lead_turned(view, up);

    CHECK(near(t.pitch_rad, MOUSE_LEAD_PITCH_LIMIT_RAD, 1e-6)); /* (held at the limit) */
    CHECK(near(t.yaw_rad, 3.5 - 2 * 3.14159265358979323846, 1e-6));
    t = mouse_lead_turned(view, back);
    CHECK(near(t.pitch_rad, -MOUSE_LEAD_PITCH_LIMIT_RAD, 1e-6));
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

int main(void) {
    readings();
    turned();
    clip_turn();
    if (failures != 0) {
        printf("mouse_lead: %d failed\n", failures);
        return 1;
    }
    printf("mouse_lead: all passed\n");
    return 0;
}
