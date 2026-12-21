/* The draw census (port/include/port/draw_census.h). */
#include "port/draw_census.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const names[PORT_CENSUS_COUNT] = {
    [PORT_CENSUS_MATERIAL_NATIVE] = "native model and particle materials",
    [PORT_CENSUS_MATERIAL_FALLBACK] = "model and particle materials needing GS state",
    [PORT_CENSUS_LIGHT_TEXTURE] = "native light map draws",
    [PORT_CENSUS_ANIMATED_TEXTURE] = "native animated texture draws",
    [PORT_CENSUS_PALETTE_TEXTURE] = "native 16-bit palette draws",
    [PORT_CENSUS_QUEUED_UPLOADS] = "texture uploads queued",
    [PORT_CENSUS_QUEUED_BYTES] = "texture bytes queued",
    [PORT_CENSUS_SKIPPED_BINDS] = "redundant texture binds skipped",
    [PORT_CENSUS_SKIPPED_UPLOADS] = "redundant texture uploads skipped",
    [PORT_CENSUS_SKIPPED_BYTES] = "texture bytes skipped",
    [PORT_CENSUS_SKIPPED_ANIMATIONS] = "redundant animation passes skipped",
    [PORT_CENSUS_MODEL_MESHES] = "model meshes drawn (draw records)",
    [PORT_CENSUS_BILLBOARDS] = "billboard draws",
    [PORT_CENSUS_TEXTURE_UPLOADS] = "texture uploads",
    [PORT_CENSUS_TEXTURE_BYTES] = "texture bytes uploaded",
    [PORT_CENSUS_SCREEN_PASSES] = "screen passes drawn from records",
    [PORT_CENSUS_UI_BATCHES] = "2D batches drawn from records",
    [PORT_CENSUS_UI_QUADS] = "2D quads or triangles drawn from records",
    [PORT_CENSUS_UI_PACKETS] = "2D packet fallback batches",
    [PORT_CENSUS_EMPTY_SETUPS] = "empty model setups skipped",
    [PORT_CENSUS_VU1_SETUP] = "VU1 0x000 runs (set-up)",
    [PORT_CENSUS_VU1_LIGHT_MAP] = "VU1 0x094 runs (light map)",
    [PORT_CENSUS_VU1_CLIP] = "VU1 0x096 runs (clip test)",
    [PORT_CENSUS_VU1_NOCLIP] = "VU1 0x372 runs (no clip test)",
    [PORT_CENSUS_VU1_BILLBOARD] = "VU1 0x4E2/0x4EE runs (billboards)",
    [PORT_CENSUS_VU1_OVERLAY] = "VU1 0x678 runs (shadow volumes)",
    [PORT_CENSUS_VU1_PRIM] = "VU1 0x786 runs (2D)",
    [PORT_CENSUS_VU1_OTHER] = "VU1 runs at another start",
    [PORT_CENSUS_VU1_INTERPRETED] = "VU1 runs interpreted",
    [PORT_CENSUS_SHADOW_RECORDS] = "shadow volumes drawn from records",
    [PORT_CENSUS_SHADOW_SKIPPED] = "VU1 shadow runs skipped",
    [PORT_CENSUS_SHADOW_FALLBACK] = "shadow volumes falling back to VU1",
    [PORT_CENSUS_PARTICLES] = "active billboards drawn from records",
    [PORT_CENSUS_PARTICLES_SKIPPED] = "VU1 billboard runs skipped",
    [PORT_CENSUS_PARTICLES_FALLBACK] = "billboards falling back to VU1",
    [PORT_CENSUS_MODEL_TEXTURE] = "model batches with decoded file texture",
    [PORT_CENSUS_MODEL_TEXTURE_FALLBACK] = "model batches needing GS texture",
    [PORT_CENSUS_RECORD_BATCHES] = "model batches drawn from records",
    [PORT_CENSUS_RECORD_FALLBACK] = "model batches falling back to VU1",
    [PORT_CENSUS_RECORD_SKIPPED] = "VU1 runs skipped for records",
    [PORT_CENSUS_RECORD_LIGHT_MAP] = "light map passes drawn from records",
    [PORT_CENSUS_MESHES_NATIVE] = "mesh batches handed over as meshes",
    [PORT_CENSUS_MESHES_PACKETS] = "mesh batches kicked as packets",
    [PORT_CENSUS_GIF_WORLD] = "GIF qwords PATH1 world",
    [PORT_CENSUS_GIF_VIEW] = "GIF qwords PATH1 view layer",
    [PORT_CENSUS_GIF_2D] = "GIF qwords PATH1 2D",
    [PORT_CENSUS_GIF_OTHER] = "GIF qwords PATH1 other",
    [PORT_CENSUS_GIF_PATH2] = "GIF qwords PATH2",
    [PORT_CENSUS_GIF_PATH3] = "GIF qwords PATH3",
    [PORT_CENSUS_GIF_PRIMITIVES] = "GIF primitives received by scene",
    [PORT_CENSUS_GS_TEXTURE_BYTES] = "GS bytes for texture decode and cache checks",
    [PORT_CENSUS_GS_CLUT_BYTES] = "GS bytes for palette loads",
    [PORT_CENSUS_GS_FILL_BYTES] = "GS bytes for target fills",
    [PORT_CENSUS_GS_TRANSFER_BYTES] = "GS bytes copied from CPU to GPU",
    [PORT_CENSUS_GS_LOCAL_BYTES] = "GS bytes for local copies",
    [PORT_CENSUS_GS_REPLAY_BYTES] = "GS bytes copied for interpolated pictures",
    [PORT_CENSUS_GS_READ_BYTES] = "total GS bytes read by scene",
    [PORT_CENSUS_SCENE_SCREEN_COPIES] = "native frame snapshots",
    [PORT_CENSUS_SCENE_UI_COMPAT] = "UI triangles using compatibility materials",
    [PORT_CENSUS_SCENE_UI_MISMATCH] = "UI material mismatches",
    [PORT_CENSUS_SCENE_WORLD_COMPAT] = "world draws using compatibility materials",
    [PORT_CENSUS_UI_NO_MARK] = "UI fallback without a draw record",
    [PORT_CENSUS_UI_EXPIRED] = "UI fallback from unmatched MARK",
    [PORT_CENSUS_UI_UNPACK] = "UI fallback from different unpacked data",
    [PORT_CENSUS_UI_TARGET] = "UI fallback to a non-presentation target",
    [PORT_CENSUS_UI_FEEDBACK] = "UI fallback sampling a GS surface",
    [PORT_CENSUS_UI_OFFSCREEN] = "recorded triangles for texture animation surfaces",
    [PORT_CENSUS_UI_DIRECT_MATERIAL] = "2D batches supplying material records",
    [PORT_CENSUS_SHADOW_PASSES] = "explicit shadow passes",
    [PORT_CENSUS_SHADOW_MASK_SKIPPED] = "shadow depth copy and mask packets bypassed",
};

static int state; /* 0: not read yet, 1: off, 2: on */
static const char *out_path;
static uint64_t now[PORT_CENSUS_COUNT];
static PortCensusTally tallies[PORT_CENSUS_COUNT];
static uint64_t frames;
static uint64_t from_vblank; /* nothing counted before (STA_DRAW_CENSUS_FROM) */

static void write_report(void) {
    FILE *out;
    int written;

    if (out_path == NULL || frames == 0) {
        return;
    }
    out = fopen(out_path, "w");
    if (out == NULL) {
        fprintf(stderr, "draw census: cannot open %s\n", out_path);
        return;
    }
    fprintf(out, "# draw census: %llu game frames\n# count\ttotal\ta frame\tmost\n", (unsigned long long)frames);
    for (int n = 0; n < PORT_CENSUS_COUNT; n++) {
        fprintf(out, "%s\t%llu\t%.1f\t%llu\n", names[n], (unsigned long long)tallies[n].total,
                (double)tallies[n].total / (double)frames, (unsigned long long)tallies[n].most);
    }
    written = !ferror(out);
    if (fclose(out) != 0 || !written) {
        fprintf(stderr, "draw census: cannot write %s\n", out_path);
        return;
    }
    fprintf(stderr, "draw census: %llu game frames, %.1f model meshes a frame, written to %s\n",
            (unsigned long long)frames, (double)tallies[PORT_CENSUS_MODEL_MESHES].total / (double)frames, out_path);
}

void port_census_start(void) {
    state = 2;
    frames = 0;
    from_vblank = 0;
    for (int n = 0; n < PORT_CENSUS_COUNT; n++) {
        now[n] = 0;
        tallies[n] = (PortCensusTally){0, 0};
    }
}

int port_census_on(void) {
    if (state == 0) {
        out_path = getenv("STA_DRAW_CENSUS");
        state = out_path != NULL && out_path[0] != '\0' ? 2 : 1;
        if (state == 2 && getenv("STA_DRAW_CENSUS_FROM") != NULL) {
            from_vblank = strtoull(getenv("STA_DRAW_CENSUS_FROM"), NULL, 10);
        }
        if (state == 2 && atexit(write_report) != 0) {
            fprintf(stderr, "draw census: atexit failed, no report\n");
        }
    }
    return state == 2;
}

void port_census_add(PortCensusCount what, uint64_t n) {
    if (what < 0 || what >= PORT_CENSUS_COUNT || !port_census_on()) {
        return;
    }
    now[what] += n;
}

void port_census_frame(uint64_t vblank) {
    if (!port_census_on()) {
        return;
    }
    if (vblank < from_vblank) {
        memset(now, 0, sizeof(now));
        return;
    }
    for (int n = 0; n < PORT_CENSUS_COUNT; n++) {
        tallies[n].total += now[n];
        if (now[n] > tallies[n].most) {
            tallies[n].most = now[n];
        }
        now[n] = 0;
    }
    frames++;
}

const char *port_census_name(PortCensusCount what) {
    return what >= 0 && what < PORT_CENSUS_COUNT ? names[what] : "?";
}

PortCensusTally port_census_tally(PortCensusCount what) {
    return what >= 0 && what < PORT_CENSUS_COUNT ? tallies[what] : (PortCensusTally){0, 0};
}

void port_census_rendered(PortCensusCount what, PortCensusTally tally) {
    if (what >= PORT_CENSUS_GIF_PRIMITIVES && what < PORT_CENSUS_COUNT) {
        tallies[what].total += tally.total;
        if (tally.most > tallies[what].most) tallies[what].most = tally.most;
    }
}

uint64_t port_census_frames(void) {
    return frames;
}
