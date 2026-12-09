/* VU1's MSCAL 0x786 in C (vu1_insn.h): the GIF packet VIF1 has put at TOP kicked down PATH1 as it is. Draw_*,
   the font and the menus send their 2D this way (vu1_prim_addr). */
#include <stdint.h>

#include "vu1_insn.h"

uint32_t vu1_prim_run(Vu *v, uint32_t pc, uint32_t top) {
    (void)pc;
    v->vi[5] = (uint16_t)top;             /* 786 xtop */
    vu1_xgkick(v->vi[5]);                 /* 78A */
    return 0x78E;                         /* (78C's E bit, 78D its delay slot) */
}
