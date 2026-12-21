#ifndef PORT_SHADOW_PASS_H
#define PORT_SHADOW_PASS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PORT_SHADOW_MARK 0x07080000u
#define PORT_SHADOW_BEGIN (PORT_SHADOW_MARK | 1u)
#define PORT_SHADOW_MASK (PORT_SHADOW_MARK | 2u)
#define PORT_SHADOW_END (PORT_SHADOW_MARK | 3u)

/* Enclose a game's offscreen shadow pass. The original packets can still draw it. */
uint32_t port_shadow_pass_begin(uint32_t width, uint32_t height, uint32_t depth_base, uint32_t depth_width_64,
                                uint32_t depth_psm);
uint32_t port_shadow_pass_end(const float colour[4]);
int port_shadow_pass_skip(uint32_t mark, uint32_t qwords);

#ifdef __cplusplus
}
#endif

#endif
