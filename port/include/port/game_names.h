/* Included first in every game source (CMakeLists.txt, -include): points the game's calls to the PS2's
   C runtime at the port's versions, where the host's would differ (port/sdk/libc_ps2.c) or would put
   memory outside game RAM (port/platform/ee_heap.c). One table, so no game file needs a patch for it. */
#ifndef PORT_GAME_NAMES_H
#define PORT_GAME_NAMES_H

#include "port/libc_ps2.h"

#define malloc ee_malloc
#define memalign ee_memalign
#define free ee_free
#define rand ps2_rand
#define srand ps2_srand
#define sprintf ps2_sprintf
/* the SDK's struct tm is 9 ints (sdk/time.h), the host's larger */
#define mktime(tm) ps2_mktime((int *)(tm))

#endif
