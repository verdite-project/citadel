/* A note's envelope (port/include/port/envelope.h). A speed of 0 to 127 is a step and how often it is taken: each four
   speeds halve it. Speed 127 stands still. */
#include "port/envelope.h"

#define SPEED_NEVER 0x7F
#define CURVE_KNEE 0x6000 /* a curved rise is four times slower above this */
#define RELEASE_FASTEST 6 /* of 0 to 31: 128 frames from full */

void envelope_start(Envelope *envelope, EnvelopeShape shape) {
    envelope->shape = shape;
    envelope->part = ENVELOPE_ATTACK;
    envelope->level = 0;
    envelope->waited = 0;
}

void envelope_release(Envelope *envelope) {
    if (envelope->part != ENVELOPE_OVER) {
        envelope->part = ENVELOPE_RELEASE;
        envelope->waited = 0;
    }
}

int envelope_is_over(const Envelope *envelope) {
    return envelope->part == ENVELOPE_OVER;
}

/* How many frames apart a speed's steps are */
static uint32_t frames_apart(int speed) {
    return speed >= 48 ? 1u << (speed / 4 - 11) : 1u;
}

/* How many of the speed's base steps are taken at once */
static int32_t steps_at_once(int speed) {
    return speed < 44 ? 1 << (11 - speed / 4) : 1;
}

/* A frame more at the level it has: 1 when it is time to move */
static int due(Envelope *envelope, uint32_t apart) {
    if (++envelope->waited < apart) {
        return 0;
    }
    envelope->waited = 0;
    return 1;
}

static void rise(Envelope *envelope, int speed, int curved) {
    const uint32_t apart = frames_apart(speed) * (curved && envelope->level > CURVE_KNEE ? 4 : 1);

    if (speed == SPEED_NEVER || !due(envelope, apart)) {
        return;
    }
    envelope->level += (7 - speed % 4) * steps_at_once(speed);
    if (envelope->level > ENVELOPE_FULL) {
        envelope->level = ENVELOPE_FULL;
    }
}

/* (a curved fall slows as it nears silence, by 1 at the least) */
static void fall(Envelope *envelope, int speed, int curved) {
    int32_t step = (8 - speed % 4) * steps_at_once(speed);

    if (speed == SPEED_NEVER || !due(envelope, frames_apart(speed))) {
        return;
    }
    if (curved) {
        step = (step * envelope->level + ENVELOPE_FULL) / (ENVELOPE_FULL + 1);
    }
    envelope->level = envelope->level > step ? envelope->level - step : 0;
}

static void attack(Envelope *envelope) {
    rise(envelope, envelope->shape.attack_decay >> 8 & 0x7F, envelope->shape.attack_decay >> 15);
    if (envelope->level == ENVELOPE_FULL) {
        envelope->part = ENVELOPE_DECAY;
        envelope->waited = 0;
    }
}

static void decay(Envelope *envelope) {
    const int32_t held = ((envelope->shape.attack_decay & 0xF) + 1) * 0x800;

    if (envelope->level > held) {
        fall(envelope, (envelope->shape.attack_decay >> 4 & 0xF) * 4, 1);
    }
    if (envelope->level <= held) {
        envelope->part = ENVELOPE_SUSTAIN;
        envelope->waited = 0;
    }
}

static void sustain(Envelope *envelope) {
    const int speed = envelope->shape.sustain_release >> 6 & 0x7F;
    const int curved = envelope->shape.sustain_release >> 15;

    if (envelope->shape.sustain_release >> 14 & 1) {
        fall(envelope, speed, curved);
    } else {
        rise(envelope, speed, curved);
    }
}

static void release(Envelope *envelope) {
    int speed = envelope->shape.sustain_release & 0x1F;

    if (speed == 0x1F) {
        return; /* (never) */
    }
    speed = speed < RELEASE_FASTEST ? RELEASE_FASTEST : speed;
    fall(envelope, speed * 4, envelope->shape.sustain_release >> 5 & 1);
    if (envelope->level == 0) {
        envelope->part = ENVELOPE_OVER;
    }
}

int32_t envelope_next(Envelope *envelope) {
    switch (envelope->part) {
    case ENVELOPE_ATTACK:
        attack(envelope);
        break;
    case ENVELOPE_DECAY:
        decay(envelope);
        break;
    case ENVELOPE_SUSTAIN:
        sustain(envelope);
        break;
    case ENVELOPE_RELEASE:
        release(envelope);
        break;
    case ENVELOPE_OVER:
        break;
    }
    return envelope->level;
}
