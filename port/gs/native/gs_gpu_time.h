/* The native renderer's GPU time (docs/PROFILING.md), as Holyland's PC renderer times its own (pcr_gpu_time.h): a
   timestamp in a slot's command buffer wherever the kind of work recorded changes (STA_GPU_DETAIL=1: at every
   dispatch too), read back when the slot is taken back after its fence. Each interval between two timestamps is the
   kind's; the time between command buffers (the GPU idle) is no one's.

   Where the intervals go:
   - while the frame profiler records (port/include/port/zones.h): zones on a GPU lane, "GPU native", put on the CPU's
     clock by calibrated timestamps (VK_KHR_calibrated_timestamps or VK_EXT_: CLOCK_MONOTONIC, the profile clock);
     without them there is no GPU lane (said once);
   - while a profile run records (port/include/port/profile_run.h): the GPU table by kind (port_profile_gpu_add).
   With neither, nothing is written into the command buffers, and a picture is counted (port_profile_picture) only.

   One instance, on the game's thread, with the renderer (gs_vulkan.c). */
#ifndef GS_GPU_TIME_H
#define GS_GPU_TIME_H

#include <stdint.h>

#include "volk.h"

typedef enum {
    GPU_WORK_DRAW,    /* raster.comp: a batch of primitives */
    GPU_WORK_UPLOAD,  /* upload.comp: a transfer into local memory */
    GPU_WORK_COPY,    /* copy.comp: a local copy */
    GPU_WORK_CLUT,    /* clut.comp: a CLUT load */
    GPU_WORK_SCANOUT, /* scanout.comp: the picture read out */
    GPU_WORK_CLEAR,   /* buffers filled (local memory and the CLUT, at the start) */
    /* the scene renderer's own (port/gs/scene) */
    GPU_WORK_SPILL,    /* a surface's blocks written into the GPU's copy of GS memory */
    GPU_WORK_FILL,     /* blocks of the GPU's copy read into a surface */
    GPU_WORK_FEEDBACK, /* a surface copied for the draws that read it as they draw into it */
    GPU_WORK_DECODE,   /* a texture decoded from the GPU's copy */
    GPU_WORK_KINDS
} GpuWork;

typedef struct GsGpuTime GsGpuTime;

/* The calibrated-timestamps extension physical has with CLOCK_MONOTONIC (VK_KHR_ or VK_EXT_), to enable on the
   device; NULL when it has neither (then no GPU lane) */
const char *gs_gpu_time_extension(VkPhysicalDevice physical);

/* After the device is made: a query pool for each of slots command buffers. NULL when the queue family has no
   timestamps (said on stderr): every call below then does nothing. extension: what gs_gpu_time_extension gave, as
   enabled, or NULL. lane_name: the frame profiler's GPU lane's ("GPU native"), kept. */
GsGpuTime *gs_gpu_time_create(const struct VolkDeviceTable *vt, VkPhysicalDevice physical, VkDevice device,
                              uint32_t family, int slots, const char *extension, const char *lane_name);
/* Before the device goes, its work done */
void gs_gpu_time_destroy(GsGpuTime *t);

/* A slot's command buffer begun (after vkBeginCommandBuffer): whether it is timed is decided here, and its queries
   reset in it */
void gs_gpu_time_begin(GsGpuTime *t, int slot, VkCommandBuffer cmd);
/* Work of kind about to be recorded into the slot's command buffer */
void gs_gpu_time_work(GsGpuTime *t, int slot, VkCommandBuffer cmd, GpuWork work);
/* The slot's command buffer about to end (before vkEndCommandBuffer): its last interval closed */
void gs_gpu_time_end(GsGpuTime *t, int slot, VkCommandBuffer cmd);
/* The slot taken back, its fence signalled: its intervals read and handed on */
void gs_gpu_time_collect(GsGpuTime *t, int slot);

#endif
