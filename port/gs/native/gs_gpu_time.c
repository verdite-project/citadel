/* The native renderer's GPU time (gs_gpu_time.h).

   Each slot has a query pool of QUERIES timestamps. A timed command buffer writes one where the kind of work changes
   (at every dispatch with the detail on) and one at its end; kinds[i] is the kind of the interval from timestamp i to
   i + 1. Out of queries, a command buffer's later changes go to the interval open (the last query is the end's). */
#ifdef _WIN32
#include <windows.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gs_gpu_time.h"
#include "port/profile.h"
#include "port/zones.h"

#define QUERIES 4096
#define CALIBRATE_EVERY 240 /* collects: the clocks drift apart slowly */

static const char *const work_names[GPU_WORK_KINDS] = {"gpu draws", "gpu uploads", "gpu copies",
                                                        "gpu CLUT loads", "gpu scanout", "gpu clears",
                                                        "gpu spills", "gpu fills", "gpu feedback copies",
                                                        "gpu texture decodes"};

typedef struct {
    VkQueryPool pool;
    int timed;     /* this command buffer writes timestamps */
    uint32_t used; /* timestamps written */
    GpuWork kinds[QUERIES];
} SlotTimes;

struct GsGpuTime {
    const struct VolkDeviceTable *vt;
    VkDevice device;
    int slots;
    SlotTimes *slot;
    double period_ns;     /* a tick's ns */
    uint64_t valid_mask;  /* the timestamps' valid bits */
    /* the GPU lane (the frame profiler's): made at the first timed collect while the zones record */
    int calibrated_extension; /* 0: none, 1: KHR, 2: EXT */
    const char *lane_name; /* "GPU native", "GPU scene" */
    ZoneLane *lane;
    int lane_refused;
    int since_calibrated;
    uint64_t host_ns, device_ticks; /* a pair read together */
    ZoneId kind_ids[GPU_WORK_KINDS];
    uint64_t ticks[QUERIES]; /* (collect's: a slot's timestamps read back) */
};

/* ---- the calibrated-timestamps extension ---- */

#ifdef _WIN32
#define HOST_DOMAIN VK_TIME_DOMAIN_QUERY_PERFORMANCE_COUNTER_KHR
#else
#define HOST_DOMAIN VK_TIME_DOMAIN_CLOCK_MONOTONIC_KHR
#endif

static int has_extension(VkPhysicalDevice physical, const char *name) {
    VkExtensionProperties *list;
    uint32_t count = 0;
    int found = 0;

    if (vkEnumerateDeviceExtensionProperties(physical, NULL, &count, NULL) != VK_SUCCESS || count == 0) {
        return 0;
    }
    list = calloc(count, sizeof(*list));
    if (list == NULL) {
        return 0;
    }
    if (vkEnumerateDeviceExtensionProperties(physical, NULL, &count, list) == VK_SUCCESS) {
        for (uint32_t i = 0; i < count && !found; i++) {
            found = strcmp(list[i].extensionName, name) == 0;
        }
    }
    free(list);
    return found;
}

/* Whether the domains physical calibrates (by the extension's own query) include the host's clock and the device's */
static int calibrates_host(VkPhysicalDevice physical, PFN_vkGetPhysicalDeviceCalibrateableTimeDomainsKHR domains_of) {
    VkTimeDomainKHR domains[8];
    uint32_t count = 8;
    int host = 0, device = 0;

    if (domains_of == NULL) {
        return 0;
    }
    VkResult result = domains_of(physical, &count, domains);
    if (result != VK_SUCCESS && result != VK_INCOMPLETE) {
        return 0;
    }
    for (uint32_t i = 0; i < count; i++) {
        host |= domains[i] == HOST_DOMAIN;
        device |= domains[i] == VK_TIME_DOMAIN_DEVICE_KHR;
    }
    return host && device;
}

const char *gs_gpu_time_extension(VkPhysicalDevice physical) {
    if (has_extension(physical, VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME) &&
        calibrates_host(physical, vkGetPhysicalDeviceCalibrateableTimeDomainsKHR)) {
        return VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME;
    }
    if (has_extension(physical, VK_EXT_CALIBRATED_TIMESTAMPS_EXTENSION_NAME) &&
        calibrates_host(physical,
                        (PFN_vkGetPhysicalDeviceCalibrateableTimeDomainsKHR)vkGetPhysicalDeviceCalibrateableTimeDomainsEXT)) {
        return VK_EXT_CALIBRATED_TIMESTAMPS_EXTENSION_NAME;
    }
    return NULL;
}

/* A pair of the host's clock (port_profile_now_ns') and the GPU's read together: 1 when read */
static int calibrate(GsGpuTime *t) {
    VkCalibratedTimestampInfoKHR infos[2];
    uint64_t stamps[2] = {0, 0}, deviation = 0;
    PFN_vkGetCalibratedTimestampsKHR get = t->calibrated_extension == 1 ? t->vt->vkGetCalibratedTimestampsKHR
                                           : t->calibrated_extension == 2
                                               ? (PFN_vkGetCalibratedTimestampsKHR)t->vt->vkGetCalibratedTimestampsEXT
                                               : NULL;

    t->since_calibrated = 0;
    if (get == NULL) {
        return 0;
    }
    memset(infos, 0, sizeof(infos));
    infos[0].sType = infos[1].sType = VK_STRUCTURE_TYPE_CALIBRATED_TIMESTAMP_INFO_KHR;
    infos[0].timeDomain = HOST_DOMAIN;
    infos[1].timeDomain = VK_TIME_DOMAIN_DEVICE_KHR;
    if (get(t->device, 2, infos, stamps, &deviation) != VK_SUCCESS) {
        return 0;
    }
#ifdef _WIN32
    {
        LARGE_INTEGER frequency;

        QueryPerformanceFrequency(&frequency);
        t->host_ns = (uint64_t)((double)stamps[0] * 1e9 / (double)frequency.QuadPart);
    }
#else
    t->host_ns = stamps[0];
#endif
    t->device_ticks = stamps[1] & t->valid_mask;
    return 1;
}

static uint64_t to_host_ns(const GsGpuTime *t, uint64_t ticks) {
    /* (the difference within the valid bits: a counter that wrapped since the calibration still comes out right) */
    uint64_t delta = (ticks - t->device_ticks) & t->valid_mask;
    int64_t signed_delta = delta > (t->valid_mask >> 1) ? -(int64_t)((t->valid_mask - delta) + 1) : (int64_t)delta;
    double ns = (double)t->host_ns + (double)signed_delta * t->period_ns;

    return ns > 0 ? (uint64_t)ns : 0;
}

/* The GPU lane, made at its first use while the zones record; NULL while it cannot be */
static ZoneLane *lane_of(GsGpuTime *t) {
    if (!port_zones_recording() || t->lane_refused) {
        return NULL;
    }
    if (t->lane == NULL) {
        if (!calibrate(t)) {
            t->lane_refused = 1;
            fprintf(stderr, "[port] %s: no calibrated timestamps: the frame profiler has no GPU lane\n", t->lane_name);
            return NULL;
        }
        t->lane = port_zone_lane_make(t->lane_name, 1);
        t->lane_refused = t->lane == NULL;
        return t->lane;
    }
    if (++t->since_calibrated >= CALIBRATE_EVERY) {
        calibrate(t);
    }
    return t->lane;
}

static ZoneId kind_id(GsGpuTime *t, GpuWork work) {
    if (t->kind_ids[work] == ZONE_NONE) {
        t->kind_ids[work] = port_zone_id(work_names[work], ZONE_GPU);
    }
    return t->kind_ids[work];
}

/* ---- the slots ---- */

GsGpuTime *gs_gpu_time_create(const struct VolkDeviceTable *vt, VkPhysicalDevice physical, VkDevice device,
                              uint32_t family, int slots, const char *extension, const char *lane_name) {
    VkQueueFamilyProperties families[16];
    uint32_t family_count = 16;
    VkPhysicalDeviceProperties props;
    VkQueryPoolCreateInfo info = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    GsGpuTime *t;
    uint32_t valid_bits;

    vkGetPhysicalDeviceQueueFamilyProperties(physical, &family_count, families);
    vkGetPhysicalDeviceProperties(physical, &props);
    valid_bits = family < family_count ? families[family].timestampValidBits : 0;
    if (valid_bits == 0 || props.limits.timestampPeriod <= 0.0f) {
        fprintf(stderr, "[port] %s: its queue has no timestamps: no GPU times for the profiler\n", lane_name);
        return NULL;
    }
    t = calloc(1, sizeof(*t));
    if (t == NULL) {
        return NULL;
    }
    t->lane_name = lane_name;
    t->slot = calloc((size_t)slots, sizeof(SlotTimes));
    if (t->slot == NULL) {
        free(t);
        return NULL;
    }
    t->vt = vt;
    t->device = device;
    t->slots = slots;
    t->period_ns = (double)props.limits.timestampPeriod;
    t->valid_mask = valid_bits >= 64 ? ~(uint64_t)0 : ((uint64_t)1 << valid_bits) - 1;
    t->calibrated_extension = extension == NULL                                                ? 0
                              : strcmp(extension, VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME) == 0 ? 1
                                                                                                  : 2;
    info.queryType = VK_QUERY_TYPE_TIMESTAMP;
    info.queryCount = QUERIES;
    for (int i = 0; i < slots; i++) {
        if (vt->vkCreateQueryPool(device, &info, NULL, &t->slot[i].pool) != VK_SUCCESS) {
            fprintf(stderr, "[port] %s: no query pool: no GPU times for the profiler\n", lane_name);
            gs_gpu_time_destroy(t);
            return NULL;
        }
    }
    return t;
}

void gs_gpu_time_destroy(GsGpuTime *t) {
    if (t == NULL) {
        return;
    }
    for (int i = 0; i < t->slots; i++) {
        if (t->slot[i].pool != VK_NULL_HANDLE) {
            t->vt->vkDestroyQueryPool(t->device, t->slot[i].pool, NULL);
        }
    }
    free(t->slot);
    free(t);
}

void gs_gpu_time_begin(GsGpuTime *t, int slot, VkCommandBuffer cmd) {
    SlotTimes *s;

    if (t == NULL) {
        return;
    }
    s = &t->slot[slot];
    s->used = 0;
    s->timed = port_zones_recording() || port_profile_gpu_recording();
    if (s->timed) {
        t->vt->vkCmdResetQueryPool(cmd, s->pool, 0, QUERIES);
    }
}

static void stamp(GsGpuTime *t, SlotTimes *s, VkCommandBuffer cmd, GpuWork work) {
    t->vt->vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, s->pool, s->used);
    s->kinds[s->used] = work;
    s->used++;
}

void gs_gpu_time_work(GsGpuTime *t, int slot, VkCommandBuffer cmd, GpuWork work) {
    SlotTimes *s;

    if (t == NULL || !t->slot[slot].timed) {
        return;
    }
    s = &t->slot[slot];
    if (s->used + 1 >= QUERIES) {
        return; /* (the last kept for the end) */
    }
    if (s->used > 0 && s->kinds[s->used - 1] == work && port_profile_gpu_detail() == 0) {
        return;
    }
    stamp(t, s, cmd, work);
}

void gs_gpu_time_end(GsGpuTime *t, int slot, VkCommandBuffer cmd) {
    SlotTimes *s;

    if (t == NULL || !t->slot[slot].timed || t->slot[slot].used == 0) {
        return;
    }
    s = &t->slot[slot];
    stamp(t, s, cmd, s->kinds[s->used - 1]); /* (its kind is not an interval's: the end's) */
}

void gs_gpu_time_collect(GsGpuTime *t, int slot) {
    uint64_t *ticks;
    SlotTimes *s;
    ZoneLane *lane;
    int profiling, merge;
    uint32_t open = 0; /* the zone open on the lane: its first interval */

    if (t == NULL || !t->slot[slot].timed || t->slot[slot].used < 2) {
        return;
    }
    s = &t->slot[slot];
    s->timed = 0;
    ticks = t->ticks;
    if (t->vt->vkGetQueryPoolResults(t->device, s->pool, 0, s->used, sizeof(uint64_t) * s->used, ticks,
                                     sizeof(uint64_t), VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT) !=
        VK_SUCCESS) {
        return;
    }
    profiling = port_profile_gpu_recording();
    lane = lane_of(t);
    merge = port_profile_gpu_detail() == 0; /* a kind's run one zone; with the detail on, each dispatch its own */
    for (uint32_t i = 0; i + 1 < s->used; i++) {
        uint64_t from = ticks[i] & t->valid_mask, to = ticks[i + 1] & t->valid_mask;
        uint64_t ns = (uint64_t)((double)((to - from) & t->valid_mask) * t->period_ns);
        int run_ends = !merge || i + 2 >= s->used || s->kinds[i + 1] != s->kinds[i];

        if (profiling) {
            port_profile_gpu_add((uint64_t)s->kinds[i] + 1, work_names[s->kinds[i]], PROFILE_GPU_KIND, ns, 1);
        }
        if (lane != NULL && run_ends) {
            ZoneId id = kind_id(t, s->kinds[i]);

            port_zone_lane_begin_at(lane, id, to_host_ns(t, ticks[open] & t->valid_mask));
            port_zone_lane_end_at(lane, id, to_host_ns(t, to));
            open = i + 1;
        }
    }
}
