/* port/include/port/even_diagonals.h: a diagonal push follows the input, as strong as the game's own. */
#include <stdio.h>

#include "port/even_diagonals.h"

static int failures;
#define CHECK(ok) ((ok) ? (void)0 : (void)(failures++, printf("%s:%d: %s\n", __FILE__, __LINE__, #ok)))
#define NEAR(a, b) (fabsf((a) - (b)) < 0.01f)

/* the game's push for the amounts, by a body turned by `yaw` and tilted (its back axis shorter on the ground), evened:
   in *back and *left along the body */
static void push(float yaw, float back_amount, float left_amount, float *back, float *left) {
    const float tilt = 0.8f;
    const float bx = sinf(yaw), bz = cosf(yaw), lx = cosf(yaw), lz = -sinf(yaw);
    const float b = back_amount * (back_amount < 0.0f ? 250.0f : 100.0f), l = left_amount * 100.0f;
    float x = b * bx + l * lx, z = b * bz + l * lz;

    port_even_push(&x, &z, back_amount, left_amount, tilt * bx, tilt * bz, lx, lz);
    *back = x * bx + z * bz;
    *left = x * lx + z * lz;
}

int main(void) {
    const float strength = sqrtf(250.0f * 250.0f + 100.0f * 100.0f);

    for (float yaw = 0.0f; yaw < 6.0f; yaw += 0.7f) {
        float back, left;

        push(yaw, -1.0f, 0.0f, &back, &left); /* one axis: the game's own */
        CHECK(NEAR(back, -250.0f) && NEAR(left, 0.0f));
        push(yaw, 0.0f, 1.0f, &back, &left);
        CHECK(NEAR(back, 0.0f) && NEAR(left, 100.0f));
        push(yaw, -1.0f, 0.1f, &back, &left); /* within the dead zone */
        CHECK(NEAR(back, -250.0f) && NEAR(left, 10.0f));

        push(yaw, -1.0f, -1.0f, &back, &left); /* forward and right: 45 degrees */
        CHECK(NEAR(back, left) && back < 0.0f && NEAR(sqrtf(back * back + left * left), strength));
        push(yaw, -1.0f, 1.0f, &back, &left);
        CHECK(NEAR(back, -left) && back < 0.0f);
        push(yaw, 1.0f, 1.0f, &back, &left); /* back and sideways was even already */
        CHECK(NEAR(back, 100.0f) && NEAR(left, 100.0f));
        push(yaw, -0.8f, 0.4f, &back, &left); /* a stick: its own angle */
        CHECK(NEAR(back, -2.0f * left) && left > 0.0f);
    }
    printf("%s\n", failures == 0 ? "ok" : "FAILED");
    return failures != 0;
}
