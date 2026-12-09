/* Instant mouse look (port/include/port/mouse_lead.h), Holyland's bookkeeping; the view and clip turn are
   Citadel's (its scene renderer has no camera of its own). */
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

#ifdef _WIN32
static SRWLOCK hand_lock = SRWLOCK_INIT;
#define LOCK() AcquireSRWLockExclusive(&hand_lock)
#define UNLOCK() ReleaseSRWLockExclusive(&hand_lock)
#else
static pthread_mutex_t hand_lock = PTHREAD_MUTEX_INITIALIZER;
#define LOCK() pthread_mutex_lock(&hand_lock)
#define UNLOCK() pthread_mutex_unlock(&hand_lock)
#endif

typedef struct {
    double vblank;  /* when it was read, in vblanks */
    MouseTurn hand; /* spent_total and what waited then */
} Reading;

/* the game's thread writes it, the window's reads it for its readings: under hand_lock */
static MouseTurn spent_total;
/* under hand_lock: the readings, oldest first; none until the first */
static Reading readings[MOUSE_LEAD_READINGS];
static int reading_count;

/* An angle in [-pi, pi) */
static double wrap(double a) { return a - TWO_PI * floor((a + PI) / TWO_PI); }

static MouseTurn turn_sum(MouseTurn a, MouseTurn b) {
    MouseTurn sum = {wrap(a.yaw_rad + b.yaw_rad), wrap(a.pitch_rad + b.pitch_rad)};

    return sum;
}

void port_mouse_lead_spent(MouseTurn spent) {
    LOCK();
    spent_total = turn_sum(spent_total, spent);
    UNLOCK();
}

void port_mouse_lead_reset(void) {
    LOCK();
    spent_total.yaw_rad = 0;
    spent_total.pitch_rad = 0;
    reading_count = 0;
    UNLOCK();
}

void port_mouse_lead_waiting(MouseTurn waiting, double at_vblanks) {
    Reading reading;

    LOCK();
    reading.vblank = at_vblanks;
    reading.hand = turn_sum(spent_total, waiting);
    if (reading_count > 0 && readings[reading_count - 1].vblank > at_vblanks + 1.0) {
        reading_count = 0; /* (a save state loaded: an earlier time, the readings after it gone) */
    }
    if (reading_count > 0 && readings[reading_count - 1].vblank >= at_vblanks) {
        readings[reading_count - 1].hand = reading.hand;
    } else {
        if (reading_count == MOUSE_LEAD_READINGS) {
            memmove(readings, readings + 1, sizeof(readings[0]) * (MOUSE_LEAD_READINGS - 1));
            reading_count--;
        }
        readings[reading_count++] = reading;
    }
    UNLOCK();
}

MouseTurn port_mouse_lead_spent_total(void) {
    MouseTurn total;

    LOCK();
    total = spent_total;
    UNLOCK();
    return total;
}

static double mixed(double a, double b, double f) { return wrap(a + f * wrap(b - a)); }

/* The hand at `at` (in vblanks), mixed between the readings about it; the oldest before them, the newest after.
   Under hand_lock, with a reading. */
static MouseTurn hand_at(double at) {
    MouseTurn hand;
    int lo = 0, hi = reading_count - 1;

    if (at <= readings[0].vblank) {
        return readings[0].hand;
    }
    if (at >= readings[hi].vblank) {
        return readings[hi].hand;
    }
    while (hi - lo > 1) { /* readings[lo].vblank < at <= readings[hi].vblank */
        int mid = (lo + hi) / 2;

        if (readings[mid].vblank < at) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    {
        const Reading *a = &readings[lo], *b = &readings[hi];
        double f = (at - a->vblank) / (b->vblank - a->vblank);

        hand.yaw_rad = mixed(a->hand.yaw_rad, b->hand.yaw_rad, f);
        hand.pitch_rad = mixed(a->hand.pitch_rad, b->hand.pitch_rad, f);
    }
    return hand;
}

MouseTurn port_mouse_lead_hand(double picture_vblank) {
    MouseTurn hand = {0, 0};

    LOCK();
    if (reading_count > 0) {
        hand = hand_at(picture_vblank - MOUSE_LEAD_DELAY_VBLANKS);
    }
    UNLOCK();
    return hand;
}

double port_mouse_lead_newest_vblanks(void) {
    double at;

    LOCK();
    at = reading_count > 0 ? readings[reading_count - 1].vblank : -1;
    UNLOCK();
    return at;
}

MouseTurn port_mouse_lead_since(MouseTurn hand, double at_vblanks) {
    MouseTurn since = {0, 0};

    LOCK();
    if (reading_count > 0) {
        MouseTurn there = hand_at(at_vblanks);

        since.yaw_rad = wrap(there.yaw_rad - hand.yaw_rad);
        since.pitch_rad = wrap(there.pitch_rad - hand.pitch_rad);
    }
    UNLOCK();
    return since;
}

static double ahead_of(double hand, double shown, double drawn, double t) {
    return wrap(hand - mixed(shown, drawn, t));
}

MouseTurn port_mouse_lead_ahead(MouseTurn spent_shown, MouseTurn spent_drawn, double t, double picture_vblank) {
    MouseTurn hand = {0, 0}, ahead = {0, 0};
    int read;

    LOCK();
    read = reading_count > 0;
    if (read) {
        hand = hand_at(picture_vblank - MOUSE_LEAD_DELAY_VBLANKS);
    }
    UNLOCK();
    if (!read) {
        return ahead; /* (before the first reading: nothing waits) */
    }
    ahead.yaw_rad = ahead_of(hand.yaw_rad, spent_shown.yaw_rad, spent_drawn.yaw_rad, t);
    ahead.pitch_rad = ahead_of(hand.pitch_rad, spent_shown.pitch_rad, spent_drawn.pitch_rad, t);
    return ahead;
}

/* ---- The view --------------------------------------------------------------------------------- */

MouseLeadView mouse_lead_turned(MouseLeadView view, MouseTurn turn) {
    double low = view.pitch_rad < -MOUSE_LEAD_PITCH_LIMIT_RAD ? view.pitch_rad : -MOUSE_LEAD_PITCH_LIMIT_RAD;
    double high = view.pitch_rad > MOUSE_LEAD_PITCH_LIMIT_RAD ? view.pitch_rad : MOUSE_LEAD_PITCH_LIMIT_RAD;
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

int mouse_lead_clip_turn(const float view_clip[4][4], MouseLeadView view, MouseTurn turn, float c[4][4]) {
    double axes[3][3], turned_axes[3][3], q[4][4] = {{0}}, vc[4][4], vc_inverse[4][4], half[4][4], out[4][4];
    int row, col;

    for (row = 0; row < 4; row++) {
        for (col = 0; col < 4; col++) {
            vc[row][col] = view_clip[row][col];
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
