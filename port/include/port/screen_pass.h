/* UI-sized screen passes in the original layer order. VIF MARK with NUM 4
   carries a pass and its parameter. The DIRECT packet remains the fallback
   when replaying pending DMA without the native renderer. */
#ifndef PORT_SCREEN_PASS_H
#define PORT_SCREEN_PASS_H

#include <stdint.h>

#define PORT_SCREEN_MARK 0x07040000u
#define PORT_PASS_HISTORY (PORT_SCREEN_MARK | 0x0400u)
#define PORT_PASS_FLASH (PORT_SCREEN_MARK | 0x0100u)
#define PORT_PASS_LETTERBOX (PORT_SCREEN_MARK | 0x0200u)
#define PORT_PASS_FADE (PORT_SCREEN_MARK | 0x0300u)

int port_screen_passes_on(void);
int port_gs_screen_pass(uint32_t mark, uint32_t qwords);

#endif
