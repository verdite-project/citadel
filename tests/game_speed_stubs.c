/* game_speed_test's stand-ins for the program's options and the kernel's vblank count */
#include "port/platform.h"

PortOptions port_options;

uint64_t port_vblank_count(void) { return 0; }
