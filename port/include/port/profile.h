/* The profiler's counters (Shift+P, port/ui/profiler_overlay.hpp; docs/PROFILING.md): its clock, the pictures
   drawn, and the GPU's time by kind of work over a profile run. Where each picture's time went is the frame
   profiler's (port/include/port/zones.h). Ported from Holyland's.

   port/platform/profile.c, in the profile library (sta_profile). Any thread may call any of these. */
#ifndef PORT_PROFILE_H
#define PORT_PROFILE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* A monotonic clock in nanoseconds (the frame profiler's too: port/include/port/zones.h) */
uint64_t port_profile_now_ns(void);
/* A picture drawn by the renderer (vblanks' own and pictures between): what the GPU table's time is divided by */
void port_profile_picture(void);

/* The GPU's time by what it was doing, while a profile run records (port/include/port/profile_run.h): rows by
   kind of work (the native renderer's timestamp kinds: port/gs/native/gs_gpu_time.h). It adds an interval to a row
   as its timestamps come in. PROFILE_GPU_SHADER rows are Holyland's (a shader state within a kind): Citadel's
   renderer has one pipeline a kind, so it writes none, and the overlay shows the table only when there are some. */
#define PROFILE_GPU_ROWS 512
#define PROFILE_GPU_NAME 112
typedef enum {
    PROFILE_GPU_KIND,   /* a kind of work: these rows add up to the GPU's time */
    PROFILE_GPU_SHADER, /* a shader state, within its kind: these too, of the renderers that time them */
    PROFILE_GPU_LEVELS
} ProfileGpuLevel;
typedef struct {
    char name[PROFILE_GPU_NAME];
    ProfileGpuLevel level;
    uint64_t ns;
    uint64_t intervals;
} ProfileGpuRow;
/* Recording: the renderers time their GPU work and add it here */
int port_profile_gpu_recording(void);
void port_profile_gpu_set_recording(int on);
/* Detail: 0, a timestamp where the kind of work changes; 1 or more, one at every dispatch too (each batch of
   primitives its own zone on the GPU's lane: enough timestamps to slow the GPU a little) */
int port_profile_gpu_detail(void);
void port_profile_gpu_set_detail(int on);
/* Every row let go, the pictures counted from now */
void port_profile_gpu_reset(void);
/* ns of the GPU's time in `intervals` timed intervals to the row of key (the caller's, one for each name: the first
   add names the row). A table full keeps the time in a row "(others)". */
void port_profile_gpu_add(uint64_t key, const char *name, ProfileGpuLevel level, uint64_t ns, uint64_t intervals);
/* The rows, most time first, into rows (at most most); their count */
int port_profile_gpu_rows(ProfileGpuRow *rows, int most);
/* The pictures drawn since the reset (port_profile_picture's) */
uint64_t port_profile_gpu_pictures(void);

#ifdef __cplusplus
}
#endif

#endif
