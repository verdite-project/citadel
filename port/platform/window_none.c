/* No window: the host's devices give nothing (port/include/port/input.h). */
#include "port/input.h"

PortPadState port_input_host_state(void) {
    PortPadState none = {0, 0x80, 0x80, 0x80, 0x80};
    return none;
}
