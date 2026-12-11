/* bgm_player_test's stand-ins for what port/audio/audio_dump.c (linked with the silent output) calls */
#include "port/platform.h"

double port_wall_seconds(void) { return 0.0; }

void port_log(const char *fmt, ...) { (void)fmt; }
