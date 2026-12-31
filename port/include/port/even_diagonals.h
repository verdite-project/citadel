/* Even diagonals: walking forward and sideways at once goes where the keys or the stick point.

   The game pushes the player 250 a frame forward but 100 sideways and back, then holds the speed to one limit for every
   direction. So forward and sideways together soon run along the pushes' sum, 22 degrees off straight ahead, not 45.
   King's Field IV gives both ways one speed and splits it by the angle between them. This does the same to the game's
   push: it is turned to the input's own direction, its strength kept. The speed limit is the game's, and a push along
   one axis alone is untouched, so no top speed or acceleration changes.

   The setting: port_options.even_diagonals (settings.json's "even_diagonals", the player menu's Gameplay tab; off, the
   PS2's way, is the default). The game's thread. */
#ifndef PORT_EVEN_DIAGONALS_H
#define PORT_EVEN_DIAGONALS_H

#include <math.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The setting now, 0 or 1 (main_host.c), for the game's side, which cannot include port/platform.h */
int port_even_diagonals(void);

#define PORT_DIAGONAL_LEAST 0.2f /* the game's own dead zone for a step */

/* Turns a frame's push over the ground (*x, *z) to the input's direction: `back` and `left` are the input's amounts
   (below 0: forward, right) along the body's axes back_x/z and left_x/z, whose lengths on the ground do not matter.
   Unchanged unless both amounts are past the dead zone. */
static inline void port_even_push(float *x, float *z, float back, float left, float back_x, float back_z,
                                  float left_x, float left_z) {
    const float back_length = sqrtf(back_x * back_x + back_z * back_z);
    const float left_length = sqrtf(left_x * left_x + left_z * left_z);
    float to_x, to_z, length;

    if (fabsf(back) <= PORT_DIAGONAL_LEAST || fabsf(left) <= PORT_DIAGONAL_LEAST || back_length <= 0.0f ||
        left_length <= 0.0f) {
        return;
    }
    back /= back_length;
    left /= left_length;
    to_x = back * back_x + left * left_x;
    to_z = back * back_z + left * left_z;
    length = sqrtf(to_x * to_x + to_z * to_z);
    if (length > 0.0f) {
        const float strength = sqrtf(*x * *x + *z * *z) / length;

        *x = to_x * strength;
        *z = to_z * strength;
    }
}

#ifdef __cplusplus
}
#endif

#endif
