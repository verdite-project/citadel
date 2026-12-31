/* Instant mouse look (port/include/port/mouse_lead.h): Holyland's readings, the hand kept from the window's motion
   events; the view, the clip turn and the frames are Citadel's (its scene renderer has no camera of its own). */
#include <math.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#endif

#include "port/mouse_lead.h"

#define PI 3.14159265358979323846
#define TWO_PI (2.0 * PI)
#define STEP_S 1e-6 /* the hand just before a motion event, kept as it was */

#ifdef _WIN32
static SRWLOCK lead_lock = SRWLOCK_INIT;
#define LOCK() AcquireSRWLockExclusive(&lead_lock)
#define UNLOCK() ReleaseSRWLockExclusive(&lead_lock)
#else
static pthread_mutex_t lead_lock = PTHREAD_MUTEX_INITIALIZER;
#define LOCK() pthread_mutex_lock(&lead_lock)
#define UNLOCK() pthread_mutex_unlock(&lead_lock)
#endif

typedef struct {
    double at_s;    /* when, on the wall clock */
    MouseTurn hand; /* all the motion moved and not dropped by then */
} Reading;

/* under lead_lock */
static MouseTurn spent_total; /* the game's */
static MouseTurn spent_at_mark; /* spent_total as the last frame's mark was kept: what the next frame's view has */
static MouseTurn hand_total;  /* the window's */
static MouseLeadFrame newest_frame;
static Reading readings[MOUSE_LEAD_READINGS]; /* a ring: the oldest at reading_first */
static int reading_first, reading_count;

/* An angle in [-pi, pi) */
static double wrap(double a) { return a - TWO_PI * floor((a + PI) / TWO_PI); }

/* The yaw is a circle, kept wrapped; the pitch is not (the view's is held within the game's limits): its
   totals are plain sums. Until 2026-12-12 the pitch was wrapped too, so a flick up of more than pi not yet spent
   (past 1,600 degrees a second, the game's picture 110 ms behind the hand) came out as a turn down, and the view
   looking up showed the floor. */
static MouseTurn turn_sum(MouseTurn a, MouseTurn b) {
    MouseTurn sum = {wrap(a.yaw_rad + b.yaw_rad), a.pitch_rad + b.pitch_rad};

    return sum;
}

/* a mixed f of the way to b: yaws round the circle, pitches along the line */
static double yaw_mixed(double a, double b, double f) { return wrap(a + f * wrap(b - a)); }
static double pitch_mixed(double a, double b, double f) { return a + f * (b - a); }

/* ---- The game's thread ---------------------------------------------------------------------------- */

void port_mouse_lead_spent(MouseTurn spent) {
    LOCK();
    spent_total = turn_sum(spent_total, spent);
    UNLOCK();
}

double port_mouse_lead_spent_yaw(void) {
    double yaw;

    LOCK();
    yaw = spent_total.yaw_rad;
    UNLOCK();
    return yaw;
}

void port_mouse_lead_frame(const MouseLeadView *view, const float view_screen[2][4][4],
                           const float view_clip[2][4][4]) {
    LOCK();
    newest_frame.valid = view != NULL;
    if (view != NULL) {
        newest_frame.view = *view;
    }
    /* (the view is a pass behind the spending: Actors_UpdateAll copies rot into prev_rot before Player_Update adds
       the mouse's turn, so this view has what was spent by the frame before's mark, not this pass's turn too) */
    newest_frame.spent = spent_at_mark;
    spent_at_mark = spent_total;
    memcpy(newest_frame.view_screen, view_screen, sizeof(newest_frame.view_screen));
    memcpy(newest_frame.view_clip, view_clip, sizeof(newest_frame.view_clip));
    UNLOCK();
}

MouseLeadFrame port_mouse_lead_newest_frame(void) {
    MouseLeadFrame frame;

    LOCK();
    frame = newest_frame;
    UNLOCK();
    return frame;
}

/* ---- The window's thread -------------------------------------------------------------------------- */

/* The reading k from the oldest; under lead_lock */
static Reading *reading(int k) { return &readings[(reading_first + k) % MOUSE_LEAD_READINGS]; }

/* A reading of the hand now; under lead_lock. One no later than the newest replaces it; one more than a second
   before it starts the readings again (the clock is the wall's: only a fault would); one of a hand where the two
   newest are moves the newest on to it (a still mouse read every half millisecond keeps two readings, not
   thousands). The oldest goes when the ring is full. */
static void read_hand(double at_s) {
    Reading *newest = reading_count > 0 ? reading(reading_count - 1) : NULL;

    if (newest != NULL && newest->at_s > at_s + 1.0) {
        reading_count = 0;
        newest = NULL;
    }
    if (newest != NULL && newest->at_s >= at_s) {
        newest->hand = hand_total;
        return;
    }
    if (reading_count >= 2) {
        const Reading *before = reading(reading_count - 2);

        if (before->hand.yaw_rad == hand_total.yaw_rad && before->hand.pitch_rad == hand_total.pitch_rad &&
            newest->hand.yaw_rad == hand_total.yaw_rad && newest->hand.pitch_rad == hand_total.pitch_rad) {
            newest->at_s = at_s;
            return;
        }
    }
    if (reading_count == MOUSE_LEAD_READINGS) {
        reading_first = (reading_first + 1) % MOUSE_LEAD_READINGS;
        reading_count--;
    }
    reading(reading_count)->at_s = at_s;
    reading(reading_count)->hand = hand_total;
    reading_count++;
}

static void move_hand(MouseTurn by, double at_s) {
    LOCK();
    read_hand(at_s - STEP_S);
    hand_total = turn_sum(hand_total, by);
    read_hand(at_s);
    UNLOCK();
}

void port_mouse_lead_moved(MouseTurn moved, double at_s) { move_hand(moved, at_s); }

void port_mouse_lead_dropped(MouseTurn dropped, double at_s) {
    MouseTurn back = {-dropped.yaw_rad, -dropped.pitch_rad};

    move_hand(back, at_s);
}

void port_mouse_lead_read(double at_s) {
    LOCK();
    read_hand(at_s);
    UNLOCK();
}

/* ---- The renderer's thread ------------------------------------------------------------------------ */

/* The hand at `at`, mixed between the readings about it; the oldest before them, the newest after. Under
   lead_lock, with a reading. */
static MouseTurn hand_at(double at) {
    MouseTurn hand;
    int lo = 0, hi = reading_count - 1;

    if (at <= reading(0)->at_s) {
        return reading(0)->hand;
    }
    if (at >= reading(hi)->at_s) {
        return reading(hi)->hand;
    }
    while (hi - lo > 1) { /* reading(lo)->at_s < at <= reading(hi)->at_s */
        int mid = (lo + hi) / 2;

        if (reading(mid)->at_s < at) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    {
        const Reading *a = reading(lo), *b = reading(hi);
        double f = (at - a->at_s) / (b->at_s - a->at_s);

        hand.yaw_rad = yaw_mixed(a->hand.yaw_rad, b->hand.yaw_rad, f);
        hand.pitch_rad = pitch_mixed(a->hand.pitch_rad, b->hand.pitch_rad, f);
    }
    return hand;
}

MouseTurn port_mouse_lead_hand(double at_s) {
    MouseTurn hand = {0, 0};

    LOCK();
    if (reading_count > 0) {
        hand = hand_at(at_s);
    }
    UNLOCK();
    return hand;
}

double port_mouse_lead_newest_s(void) {
    double at;

    LOCK();
    at = reading_count > 0 ? reading(reading_count - 1)->at_s : -1;
    UNLOCK();
    return at;
}

void port_mouse_lead_reset(void) {
    LOCK();
    memset(&spent_total, 0, sizeof(spent_total));
    memset(&spent_at_mark, 0, sizeof(spent_at_mark));
    memset(&hand_total, 0, sizeof(hand_total));
    memset(&newest_frame, 0, sizeof(newest_frame));
    reading_first = 0;
    reading_count = 0;
    UNLOCK();
}

MouseTurn port_mouse_lead_ahead(MouseTurn spent_shown, MouseTurn spent_drawn, double t, double hand_s) {
    MouseTurn hand = {0, 0}, ahead = {0, 0};
    int read;

    LOCK();
    read = reading_count > 0;
    if (read) {
        hand = hand_at(hand_s);
    }
    UNLOCK();
    if (!read) {
        return ahead; /* (before the first reading: nothing ahead) */
    }
    ahead.yaw_rad = wrap(hand.yaw_rad - yaw_mixed(spent_shown.yaw_rad, spent_drawn.yaw_rad, t));
    ahead.pitch_rad = hand.pitch_rad - pitch_mixed(spent_shown.pitch_rad, spent_drawn.pitch_rad, t);
    return ahead;
}

/* ---- The view --------------------------------------------------------------------------------- */

MouseLeadView mouse_lead_turned(MouseLeadView view, MouseTurn turn) {
    double low = view.pitch_rad < -MOUSE_LEAD_PITCH_DOWN_LIMIT_RAD ? view.pitch_rad : -MOUSE_LEAD_PITCH_DOWN_LIMIT_RAD;
    double high = view.pitch_rad > MOUSE_LEAD_PITCH_UP_LIMIT_RAD ? view.pitch_rad : MOUSE_LEAD_PITCH_UP_LIMIT_RAD;
    double to = view.pitch_rad + turn.pitch_rad;

    view.pitch_rad = (float)(to < low ? low : to > high ? high : to);
    view.yaw_rad = (float)wrap(view.yaw_rad + turn.yaw_rad);
    return view;
}

/* libvu0's rotation about an axis (0 x, 1 y, 2 z) applied after m (sceVu0RotMatrixX/Y/Z(m, m, angle): m R), 3x3 */
static void rotate(double m[3][3], int axis, double angle) {
    double r[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}, out[3][3];
    int a = (axis + 1) % 3, b = (axis + 2) % 3;
    int i, j;

    r[a][a] = cos(angle);
    r[a][b] = sin(angle);
    r[b][a] = -sin(angle);
    r[b][b] = cos(angle);
    for (i = 0; i < 3; i++) {
        for (j = 0; j < 3; j++) {
            out[i][j] = m[i][0] * r[0][j] + m[i][1] * r[1][j] + m[i][2] * r[2][j];
        }
    }
    memcpy(m, out, sizeof(out));
}

static void cross(const double a[3], const double b[3], double out[3]) {
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}

static void normalize(double v[3]) {
    double length = sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);

    if (length > 0) {
        v[0] /= length, v[1] /= length, v[2] /= length;
    }
}

/* The camera's axes in the world, as Camera_Update builds them: rot = RotX(fall + pitch) RotZ(roll) RotY(pi + yaw)
   from the identity, then sceVu0CameraMatrix(view, eye, rot row 2, rot row 1): x = y_dir x z_dir, z = z_dir,
   y = z x x; the view is the inverse of those rows and the eye */
static void camera_axes(MouseLeadView view, double axes[3][3]) {
    double rot[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};

    rotate(rot, 0, (double)view.fall_pitch_rad + view.pitch_rad);
    rotate(rot, 2, view.roll_rad);
    rotate(rot, 1, PI + view.yaw_rad);
    cross(rot[1], rot[2], axes[0]);
    normalize(axes[0]);
    memcpy(axes[2], rot[2], sizeof(axes[2]));
    normalize(axes[2]);
    cross(axes[2], axes[0], axes[1]);
}

/* m's inverse (4x4, Gauss-Jordan with the largest pivot); 0 when it has none */
static int invert(const double m[4][4], double out[4][4]) {
    double a[4][8];
    int row, col, k;

    for (row = 0; row < 4; row++) {
        for (col = 0; col < 4; col++) {
            a[row][col] = m[row][col];
            a[row][col + 4] = row == col;
        }
    }
    for (col = 0; col < 4; col++) {
        int pivot = col;

        for (row = col + 1; row < 4; row++) {
            if (fabs(a[row][col]) > fabs(a[pivot][col])) {
                pivot = row;
            }
        }
        if (fabs(a[pivot][col]) < 1e-12) {
            return 0;
        }
        if (pivot != col) {
            double swap[8];

            memcpy(swap, a[pivot], sizeof(swap));
            memcpy(a[pivot], a[col], sizeof(swap));
            memcpy(a[col], swap, sizeof(swap));
        }
        for (k = 7; k >= 0; k--) {
            a[col][k] /= a[col][col];
        }
        for (row = 0; row < 4; row++) {
            double f = a[row][col];

            if (row == col || f == 0) {
                continue;
            }
            for (k = 0; k < 8; k++) {
                a[row][k] -= f * a[col][k];
            }
        }
    }
    for (row = 0; row < 4; row++) {
        for (col = 0; col < 4; col++) {
            out[row][col] = a[row][col + 4];
        }
    }
    return 1;
}

static void multiply(const double a[4][4], const double b[4][4], double out[4][4]) {
    int row, col;

    for (row = 0; row < 4; row++) {
        for (col = 0; col < 4; col++) {
            out[row][col] =
                a[row][0] * b[0][col] + a[row][1] * b[1][col] + a[row][2] * b[2][col] + a[row][3] * b[3][col];
        }
    }
}

int mouse_lead_clip_turn(const float projection[4][4], MouseLeadView view, MouseTurn turn, float c[4][4]) {
    double axes[3][3], turned_axes[3][3], q[4][4] = {{0}}, vc[4][4], vc_inverse[4][4], half[4][4], out[4][4];
    int row, col;

    for (row = 0; row < 4; row++) {
        for (col = 0; col < 4; col++) {
            vc[row][col] = projection[row][col];
            c[row][col] = (float)(row == col);
        }
    }
    if (!invert(vc, vc_inverse)) {
        return 0;
    }
    camera_axes(view, axes);
    camera_axes(mouse_lead_turned(view, turn), turned_axes);
    /* the view's rotation is the axes' transpose (row vectors: p V = (p - eye) axes^T), so V' = V Q with
       Q = axes axes'^T, the eye kept */
    for (row = 0; row < 3; row++) {
        for (col = 0; col < 3; col++) {
            q[row][col] = axes[row][0] * turned_axes[col][0] + axes[row][1] * turned_axes[col][1] +
                          axes[row][2] * turned_axes[col][2];
        }
    }
    q[3][3] = 1;
    multiply(vc_inverse, q, half);
    multiply(half, vc, out);
    for (row = 0; row < 4; row++) {
        for (col = 0; col < 4; col++) {
            c[row][col] = (float)out[row][col];
        }
    }
    return 1;
}

/* m (libvu0's float[16], m[row * 4 + col]) as doubles */
static void widen(const float m[16], double out[4][4]) {
    int row, col;

    for (row = 0; row < 4; row++) {
        for (col = 0; col < 4; col++) {
            out[row][col] = m[row * 4 + col];
        }
    }
}

/* The model a screen matrix s puts through the projection vs (s = model * vs): s vs^-1's three rows, the model's own
   axes as the world sees them (libvu0's row vectors), into axes; 0 where vs has no inverse or s vs^-1 is no model (not
   affine: another projection's centre) */
static int model_through(const double s[4][4], const double vs[4][4], double axes[3][3]) {
    double vs_inverse[4][4], x[4][4];
    int row, col;

    if (!invert(vs, vs_inverse)) {
        return 0;
    }
    multiply(s, vs_inverse, x);
    if (fabs(x[0][3]) > 1e-4 || fabs(x[1][3]) > 1e-4 || fabs(x[2][3]) > 1e-4 || fabs(x[3][3] - 1) > 1e-4) {
        return 0;
    }
    for (row = 0; row < 3; row++) {
        for (col = 0; col < 3; col++) {
            axes[row][col] = x[row][col];
        }
    }
    return 1;
}

static double axis_length(const double a[3]) { return sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]); }

/* How far a model's axes are from square to each other: the largest cosine between two of them (0 for a model turned
   and stretched along its own axes, as the game builds every one: a rock, grass bobbing, a body's bones). Through
   the other projection, the model comes out stretched along the view's x and y too, and its axes lean: square only
   while one of them points straight along the view. HUGE_VAL for an axis of no length. */
static double skew_of(const double axes[3][3]) {
    double worst = 0;
    int i, j;

    for (i = 0; i < 3; i++) {
        for (j = i + 1; j < 3; j++) {
            double li = axis_length(axes[i]), lj = axis_length(axes[j]), cosine;

            if (!(li > 0) || !(lj > 0)) {
                return HUGE_VAL;
            }
            cosine = fabs(axes[i][0] * axes[j][0] + axes[i][1] * axes[j][1] + axes[i][2] * axes[j][2]) / (li * lj);
            worst = cosine > worst ? cosine : worst;
        }
    }
    return worst;
}

/* How stretched a model is: its longest axis over its shortest (1 for a uniformly scaled rigid move) */
static double stretch_of(const double axes[3][3]) {
    double a = axis_length(axes[0]), b = axis_length(axes[1]), c = axis_length(axes[2]);

    return fmax(a, fmax(b, c)) / fmin(a, fmin(b, c));
}

/* A model's axes square to within this cosine (the game's matrices are floats: theirs are within 1e-5) */
#define MODEL_SKEW_MOST 1e-3

/* Which projection a screen matrix alone was built through (a draw VU1 does not clip: its clip matrix is not its
   own): the one through which it is a model, turned and stretched along its own axes (its axes square). Through both
   (one of its axes along the view, where the two cannot be told apart by its shape) the one that stretches it least.
   -1 neither. Until 2026-12-12 the test was the stretch alone, at most 1.5: the rocks of area 11, stretched twice
   along their own axes, were left unturned and dragged behind the rest of the picture. */
static int projection_of_screen(const MouseLeadFrame *frame, const double s[4][4]) {
    double stretch[2];
    int square[2];
    int which;

    for (which = 0; which < 2; which++) {
        double vs[4][4], axes[3][3];

        widen(&frame->view_screen[which][0][0], vs);
        square[which] = model_through(s, vs, axes) && skew_of(axes) <= MODEL_SKEW_MOST;
        stretch[which] = square[which] ? stretch_of(axes) : HUGE_VAL;
    }
    if (square[0] && square[1]) {
        return stretch[1] < stretch[0] ? 1 : 0;
    }
    return square[0] ? 0 : square[1] ? 1 : -1;
}

int mouse_lead_projection_of(const MouseLeadFrame *frame, const float screen[16], const float clip[16]) {
    double s[4][4], c[4][4];
    int which;

    widen(screen, s);
    if (clip == NULL) {
        return projection_of_screen(frame, s);
    }
    widen(clip, c);
    for (which = 0; which < 2; which++) {
        double vc[4][4], vc_inverse[4][4], vs[4][4], half[4][4], out[4][4], worst = 0, largest = 1e-9;
        int row, col;

        widen(&frame->view_clip[which][0][0], vc);
        widen(&frame->view_screen[which][0][0], vs);
        if (!invert(vc, vc_inverse)) {
            continue;
        }
        multiply(c, vc_inverse, half);
        multiply(half, vs, out);
        for (row = 0; row < 4; row++) {
            for (col = 0; col < 4; col++) {
                double off = fabs(out[row][col] - s[row][col]);

                largest = fabs(s[row][col]) > largest ? fabs(s[row][col]) : largest;
                if (col == 2) {
                    continue; /* (the screen's Z: found again through the clip's z less its w, nearly equal, then
                                 scaled by a million, it has lost its precision) */
                }
                worst = off > worst ? off : worst;
            }
        }
        if (worst <= 1e-5 * largest) {
            return which;
        }
    }
    return -1;
}
