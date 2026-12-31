/* A quick save's PC block packed and unpacked (port/include/port/quick_info.h): byte by byte, never as a C struct */
#include <string.h>

#include "port/quick_info.h"

static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static void put64(uint8_t *p, uint64_t v) {
    put32(p, (uint32_t)v);
    put32(p + 4, (uint32_t)(v >> 32));
}

static void putf(uint8_t *p, float f) {
    uint32_t bits;

    memcpy(&bits, &f, sizeof(bits));
    put32(p, bits);
}

static uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint64_t get64(const uint8_t *p) {
    return (uint64_t)get32(p) | (uint64_t)get32(p + 4) << 32;
}

static float getf(const uint8_t *p) {
    uint32_t bits = get32(p);
    float f;

    memcpy(&f, &bits, sizeof(f));
    return f;
}

void port_quick_info_pack(uint8_t *p, const PortQuickInfo *info) {
    memset(p, 0, PORT_QUICK_INFO_SIZE);
    put64(p, (uint64_t)info->time);
    put32(p + 8, (uint32_t)info->area);
    putf(p + 12, info->position[0]);
    putf(p + 16, info->position[1]);
    putf(p + 20, info->position[2]);
    putf(p + 24, info->rotation[0]);
    putf(p + 28, info->rotation[1]);
    put32(p + 32, (uint32_t)info->hp);
    put32(p + 36, (uint32_t)info->hp_max);
    put32(p + 40, (uint32_t)info->mp);
    put32(p + 44, (uint32_t)info->mp_max);
    put32(p + 48, (uint32_t)info->cunes);
    put32(p + 52, info->play_seconds);
    put32(p + 56, info->order);
    put32(p + 60, (uint32_t)info->new_game_plus);
    put32(p + 64, (uint32_t)info->has_options);
    memcpy(p + 68, info->options, PORT_QUICK_OPTIONS_SIZE);
}

void port_quick_info_unpack(const uint8_t *p, uint32_t size, PortQuickInfo *info) {
    memset(info, 0, sizeof(*info));
    if (size < PORT_QUICK_INFO_SIZE_MIN) {
        return;
    }
    info->time = (int64_t)get64(p);
    info->area = (int32_t)get32(p + 8);
    info->position[0] = getf(p + 12);
    info->position[1] = getf(p + 16);
    info->position[2] = getf(p + 20);
    info->rotation[0] = getf(p + 24);
    info->rotation[1] = getf(p + 28);
    info->hp = (int32_t)get32(p + 32);
    info->hp_max = (int32_t)get32(p + 36);
    info->mp = (int32_t)get32(p + 40);
    info->mp_max = (int32_t)get32(p + 44);
    info->cunes = (int32_t)get32(p + 48);
    info->play_seconds = get32(p + 52);
    if (size >= PORT_QUICK_INFO_SIZE) {
        info->order = get32(p + 56);
        info->new_game_plus = (int32_t)get32(p + 60);
        info->has_options = (int32_t)get32(p + 64) != 0;
        memcpy(info->options, p + 68, PORT_QUICK_OPTIONS_SIZE);
    }
}
