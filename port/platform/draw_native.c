/* --draw native (docs/plans/native-renderer.md, step 2c): the model batches drawn by the renderer from their draw
   records, not by VU1 (port/include/port/draw_record.h).

   With it on, the game sends no batch to VU1: where a batch's packets were, a tag carries the batch's MARK. VIF1
   hands each MARK here as it meets it in the chain, in the chain's order among the GS packets around it: a camera's
   or a fog's is taken as the chain's state (as VU1 would have it in its memory), a record's begins the model, and a
   batch's is drawn there. The record's set-up (port/include/port/model_maths.h) is made at its first batch, from the
   record and the chain's camera and fog, and handed to the renderer with each of its batches after it: the batch's
   vertices (converted once, port/include/port/model_vertices.h, and handed over the first time), its pass, material
   and PRIM. The light map's batches (VU1 0x094) are two: the lit pass, then the light-mapped one, with the PRIM of
   the game's light map GIF tags (texture_anim.c's mdl_light_tex_giftags), the light map from the game's cache and
   its pixels from the record (3e). An animated texture's MARK (3f) hands the renderer the animation to draw, its
   layers' textures decoded from their files as a batch's are; a batch that binds it names it. A billboard draw's
   MARK (4b) hands the renderer its particles (the game sent VU1 none), a run of them with one PRIM at a time, with the
   chain's camera, its pixels and its texture. A kagg record's MARK (4d) has its triangles placed as VU1's shadow
   program would (port/include/port/shadow_maths.h), by the chain's camera and the bones of the record met before it,
   at the frame's own size; the shadows' stretch's MARK hands the renderer the volumes placed since the last. A 2D
   record's MARK (5b) hands the renderer the record (the game sent VU1 no 2D packet), its texture decoded from its
   file as a batch's.

   One thread: the game's (the DMA controller and VIF1 run on it). */
#include <stdint.h>
#include <string.h>

#include "draw_record_internal.h"
#include "port/draw_layers.h"
#include "port/draw_record.h"
#include "port/gs_backend.h"
#include "port/model_maths.h"
#include "port/model_textures.h"
#include "port/model_vertices.h"
#include "port/platform.h"
#include "port/shadow_maths.h"

#define BATCH_NUMBER_BITS 0x3FFFu
#define GS_TRIANGLE_STRIP 4u
#define PRIM_ATTRIBUTES_SHIFT 3        /* PORT_PRIM_* are PRIM's IIP, TME, FGE, ABE and AA1, from its bit 3 */
#define LIGHT_MAP_PRIM 0x25Cu          /* the light map's strip: IIP, TME, ABE, context 2 (mdl_light_tex_giftags) */
#define GS_PRIM_TME 0x10u
#define GS_PRIM_FGE 0x20u
#define RUN_PARTICLES 1024u            /* a billboard run's most particles handed at once */
#define SHADOW_VERTICES 49152u         /* a stretch's most volumes' vertices (2048 volumes; the game's frames: at most a
                                          few hundred) */
#define VOLUME_VERTICES 24u /* a volume's: its eight triangles' (PORT_SHADOW_TRIANGLES) three corners */
#define SHADOW_STRETCH_PRIM 0x156u     /* the stretch's PRIM: a sprite, TME, ABE, FST, context 1 */

/* the chain's camera and fog, as VU1 would have them where the chain is */
static PortDrawMatrix camera[4];
static PortDrawMatrix view;
static PortDrawFog fog;
/* the record met last, and whether its set-up has gone to the renderer */
static const DrawRecordKept *current;
static uint32_t current_mark;
static int setup_sent;
static PortDrawNativeTally tally;
/* (4d) the volumes placed since the last stretch */
static PortGsShadowVertex shadow_vertices[SHADOW_VERTICES];
static uint32_t shadow_vertex_count;

/* a file's texture (3a) for the renderer: decoded now (handed over), or as before; its serial, 0 when not decoded */
static uint64_t file_texture(const PortDrawTexture *texture) {
    PortModelTexture t = port_model_texture(texture);

    if (t.decoded_now) {
        port_gs_model_texture(t.serial, t.texels, t.width, t.height, t.levels);
        tally.textures++;
    }
    return t.serial;
}

/* an animated texture drawn (3f): handed to the renderer with its layers' textures; a layer whose texture is not
   decoded is left out */
static void animation_met(const PortDrawAnimation *a) {
    static PortGsAnimation out; /* (the game's thread alone) */

    memset(&out, 0, sizeof(out));
    out.slot = a->slot;
    out.width = a->width;
    out.height = a->height;
    out.tex1 = a->tex1;
    out.vram_base = a->vram_base;
    for (uint32_t i = 0; i < a->layer_count && i < PORT_DRAW_ANIMATION_LAYERS; i++) {
        const PortDrawAnimationLayer *from = &a->layers[i];
        PortGsAnimationLayer *to = &out.layers[out.layer_count];

        to->texture = file_texture(&from->texture);
        if (to->texture == 0) {
            tally.layers_not_decoded++;
            continue;
        }
        to->tex1 = from->texture.tex1;
        to->colour = from->colour;
        to->prim = from->prim;
        to->pixels = from->pixels;
        to->sprite_count = from->sprite_count;
        memcpy(to->sprites, from->sprites, sizeof(to->sprites));
        out.layer_count++;
    }
    port_gs_model_animation(&out);
    tally.animations++;
}

/* a billboard draw's texture for a run whose PRIM has TME: as a batch's (a file's decoded, or an animation's); its
   serial, or 0: the GS's */
static uint64_t billboard_texture(const PortDrawTexture *texture) {
    uint64_t serial;

    if (texture->animation != 0) {
        return PORT_GS_ANIMATION_TEXTURE(texture->animation - 1);
    }
    serial = file_texture(texture);
    tally.billboards_textured_by_gs += serial == 0;
    return serial;
}

/* a run of a billboard draw's particles with one PRIM, handed to the renderer */
static void send_billboards(const DrawBillboardsKept *kept, uint64_t prim, const PortDrawParticle *particles,
                            uint32_t count) {
    static PortGsBillboards out; /* (the game's thread alone) */

    memset(&out, 0, sizeof(out));
    out.prim = prim;
    out.texture = (prim & GS_PRIM_TME) ? billboard_texture(&kept->draw.texture) : 0;
    out.pixels = kept->draw.pixels;
    out.raise = kept->draw.raise;
    memcpy(out.camera, camera, sizeof(out.camera));
    memcpy(out.view, view, sizeof(out.view));
    out.particles = particles;
    out.particle_count = count;
    port_gs_billboards(&out);
    tally.billboards++;
    tally.particles += count;
}

/* a billboard draw (4b): its particles, in runs of one PRIM (a particle not shown is left out: VU1 draws nothing for
   it), handed to the renderer */
static void billboards_met(const DrawStateKept *met) {
    static PortDrawParticle run[RUN_PARTICLES]; /* (the game's thread alone) */
    const DrawBillboardsKept *kept = draw_record_billboards(met);
    uint32_t count = 0;
    uint64_t prim = 0;

    if (kept == NULL) {
        return;
    }
    for (uint32_t i = 0; i < kept->particle_count; i++) {
        const PortDrawParticle *p = draw_record_particle(kept, i);
        uint64_t its_prim;

        if (p == NULL || !(p->flags & PORT_DRAW_PARTICLE_SHOWN)) {
            continue;
        }
        its_prim = (GS_TRIANGLE_STRIP | p->flags) & PORT_DRAW_PARTICLE_PRIM;
        tally.particles_fogged += (its_prim & GS_PRIM_FGE) != 0;
        if (count != 0 && (its_prim != prim || count == RUN_PARTICLES)) {
            send_billboards(kept, prim, run, count);
            count = 0;
        }
        prim = its_prim;
        run[count++] = *p;
    }
    if (count != 0) {
        send_billboards(kept, prim, run, count);
    }
}

/* a 2D record (5b), handed to the renderer with its texture where its PRIM has TME */
static void flat_met(const DrawStateKept *met) {
    const PortDrawFlat *flat = draw_record_flat(met);
    PortGsFlat out;

    if (flat == NULL) {
        tally.flats_lost++;
        return;
    }
    memset(&out, 0, sizeof(out));
    out.prim = flat->prim;
    if (flat->prim & GS_PRIM_TME) {
        out.texture = flat->texture.animation != 0 ? PORT_GS_ANIMATION_TEXTURE(flat->texture.animation - 1)
                                                   : file_texture(&flat->texture);
        out.tex0 = flat->texture.tex0;
        tally.flats_textured += out.texture != 0;
        tally.flats_textured_by_gs += out.texture == 0;
    }
    out.vertices = flat->vertices;
    out.vertex_count = flat->vertex_count;
    port_gs_flat(&out);
    tally.flats++;
    tally.flat_vertices += flat->vertex_count;
}

/* a point's depth as the GS takes it: VU1 kicks it in whole sixteenths (FTOI4, saturating) as XYZF2, whose Z is
   the word's bits 4 to 27 (24 bits, unsigned: a depth below 0, a point clipped behind the eye, is a large Z) */
static float gs_depth(float z) {
    double sixteenths = (double)z * 16.0;
    int32_t word;

    if (sixteenths >= 2147483647.0) {
        word = INT32_MAX;
    } else if (sixteenths <= -2147483648.0) {
        word = INT32_MIN;
    } else {
        word = (int32_t)sixteenths;
    }
    return (float)(((uint32_t)word >> 4) & 0xFFFFFFu);
}

_Static_assert(VOLUME_VERTICES == PORT_SHADOW_TRIANGLES * 3, "a volume's vertices");

/* a volume's triangles: each of the strip's eight, three corners, its sign */
static void add_volume(const PortShadowPlaced *placed) {
    if (shadow_vertex_count + VOLUME_VERTICES > SHADOW_VERTICES) {
        tally.shadow_vertices_lost += VOLUME_VERTICES;
        return;
    }
    for (int t = 0; t < PORT_SHADOW_TRIANGLES; t++) {
        float sign = (placed->subtracts >> t) & 1u ? -1.0f : 1.0f;

        for (int k = 0; k < 3; k++) {
            const PortShadowPoint *p = &placed->strip[t + k];
            PortGsShadowVertex *v = &shadow_vertices[shadow_vertex_count++];

            v->x = p->x;
            v->y = p->y;
            v->z = gs_depth(p->z);
            v->sign = sign;
        }
    }
}

/* a kagg record (4d): its triangles placed at the frame's own size (scale 1 about the centre: none) by the chain's
   camera and the bones of the record met before it */
static void shadow_met(const DrawStateKept *met) {
    const DrawShadowKept *kept = draw_record_shadow(met);
    PortDrawMatrix bones[4];
    PortDrawShadow full;
    PortShadowSetting setting;

    if (current != NULL && draw_record_find(current_mark) != current) {
        current = NULL; /* (no longer kept) */
    }
    if (kept == NULL || !kept->read || current == NULL) {
        tally.shadows_lost++;
        return;
    }
    memset(bones, 0, sizeof(bones));
    memcpy(bones, current->record.bones, current->record.bone_count * sizeof(bones[0]));
    full = kept->shadow;
    full.scale[0] = full.scale[1] = 1.0f;
    setting.camera = (const PortDrawMatrix *)camera;
    setting.bones = (const PortDrawMatrix *)bones;
    setting.shadow = &full;
    for (uint32_t n = 0; n < kept->triangle_count; n++) {
        PortShadowPlaced placed = port_shadow_place(&setting, draw_record_shadow_triangle(kept, n));

        tally.shadow_triangles++;
        if (placed.drawn) {
            tally.shadow_volumes++;
            add_volume(&placed);
        }
    }
}

/* the shadows' stretch (4d): the volumes since the last handed to the renderer */
static void shadow_stretch_met(const DrawStateKept *met) {
    PortGsShadows out;

    out.prim = SHADOW_STRETCH_PRIM;
    out.colour = met->shadow_colour;
    out.vertices = shadow_vertices;
    out.vertex_count = shadow_vertex_count;
    port_gs_shadows(&out);
    shadow_vertex_count = 0;
    tally.shadows++;
}

static void state_met(uint32_t mark) {
    const DrawStateKept *met = draw_record_state(mark);

    if (met == NULL || !met->read) {
        return; /* (no longer kept, or its references never read: the state stays as it was, as VU1's memory) */
    }
    if (met->kind == DRAW_STATE_BILLBOARDS) {
        billboards_met(met);
        return;
    }
    if (met->kind == DRAW_STATE_SHADOW) {
        shadow_met(met);
        return;
    }
    if (met->kind == DRAW_STATE_SHADOW_STRETCH) {
        shadow_stretch_met(met);
        return;
    }
    if (met->kind == DRAW_STATE_FLAT) {
        flat_met(met);
        return;
    }
    if (met->kind == DRAW_STATE_ANIMATION) {
        const PortDrawAnimation *a = draw_record_animation(met);

        if (a != NULL) {
            animation_met(a);
        }
        return;
    }
    if (met->kind == DRAW_STATE_CAMERA) {
        memcpy(camera, met->matrices, sizeof(camera));
        if (met->has_view) {
            memcpy(view, met->view, sizeof(view));
        }
        return;
    }
    fog = met->fog;
}

/* where the record's model is, for the pictures between (PortGsModelPlace; view_fixed is port_gs_model's) */
static PortGsModelPlace *place_of(const DrawRecordKept *kept) {
    static PortGsModelPlace place;

    memset(&place, 0, sizeof(place));
    place.identity = (uint64_t)(uintptr_t)kept->record.identity;
    place.mesh = kept->record.mesh;
    place.bone_count = kept->record.bone_count;
    memcpy(place.bones, kept->record.bones, sizeof(place.bones));
    memcpy(place.camera, camera, sizeof(place.camera));
    memcpy(place.view, view, sizeof(place.view));
    return &place;
}

static void send_setup(const DrawRecordKept *kept) {
    static const PortDrawPointLight none[PORT_DRAW_POINT_LIGHTS];
    const DrawPointLightsKept *points = draw_record_point_lights(kept);
    PortModelState state;
    PortModelSetup setup;

    state.record = &kept->record;
    state.camera = (const PortDrawMatrix *)camera;
    state.view = (const PortDrawMatrix *)&view;
    state.fog = &fog;
    state.waves = &kept->waves;
    state.point_lights = points != NULL && points->read ? points->lights : none;
    setup = port_model_setup(&state);
    port_gs_model(&setup, place_of(kept));
    tally.records++;
}

/* the batch's vertices, handed to the renderer the first time; 0 when they cannot be converted */
static int batch_vertices(const DrawRecordKept *kept, const PortDrawBatch *b, PortModelBatchVertices *out) {
    PortModelMorphLayout morph;

    morph.count = kept->record.morph_count;
    morph.qwords = kept->record.morph_mode;
    *out = port_model_vertices(b->vertices_sent, b->vertex_qwords, b->vertex_count, kept->record.vertex_format, morph);
    if (out->vertices == NULL) {
        return 0;
    }
    if (out->converted_now) {
        port_gs_model_vertices(out->serial, out->vertices, out->count, out->morph_targets, out->target_count);
        tally.conversions++;
    }
    return 1;
}

/* the batch's texture: decoded from its file, handed to the renderer the first time, or an animation's (3f); its
   serial, or 0: the GS's */
static uint64_t batch_texture(const PortDrawBatch *b) {
    uint64_t serial;

    if (!(b->prim & PORT_PRIM_TEXTURED)) {
        return 0;
    }
    if (b->texture.animation != 0) {
        tally.textured++;
        tally.animated++;
        return PORT_GS_ANIMATION_TEXTURE(b->texture.animation - 1);
    }
    serial = file_texture(&b->texture);
    tally.textured += serial != 0;
    tally.textured_by_gs += serial == 0;
    return serial;
}

/* the light-mapped pass's texture (3e), handed to the renderer the first time; its serial, or 0: the GS's */
static uint64_t light_map_texture(const PortDrawBatch *b) {
    PortModelTexture t = port_light_map_texture(&b->light_map);

    if (t.decoded_now) {
        port_gs_model_texture(t.serial, t.texels, t.width, t.height, t.levels);
        tally.light_maps++;
    }
    tally.light_mapped += t.serial != 0;
    tally.light_mapped_by_gs += t.serial == 0;
    return t.serial;
}

/* one of a batch's passes; pixels NULL: drawn as the GS's registers say */
static void send_pass(uint64_t serial, uint64_t prim, uint64_t texture, PortModelPass pass,
                      const PortModelMaterial *material, const PortDrawPixels *pixels) {
    PortGsModelBatch batch;

    memset(&batch, 0, sizeof(batch));
    batch.vertices = serial;
    batch.prim = prim;
    batch.texture = texture;
    if (pixels != NULL) {
        batch.has_pixels = 1;
        batch.pixels = *pixels;
    }
    batch.pass = (uint32_t)pass;
    memcpy(batch.material, material->rows, sizeof(batch.material));
    port_gs_model_batch(&batch);
}

static void batch_met(uint32_t mark) {
    const DrawBatchKept *kept;
    PortModelBatchVertices vertices;
    PortModelMaterial material;
    uint64_t prim, texture;

    if (current != NULL && draw_record_find(current_mark) != current) {
        current = NULL; /* (no longer kept) */
    }
    kept = current != NULL ? draw_record_batch(current, mark & BATCH_NUMBER_BITS) : NULL;
    if (kept == NULL) {
        tally.lost++;
        return;
    }
    if (!batch_vertices(current, &kept->batch, &vertices)) {
        tally.not_converted++;
        return;
    }
    if (!setup_sent) {
        send_setup(current);
        setup_sent = 1;
    }
    texture = batch_texture(&kept->batch);
    material = port_model_material(&kept->batch, kept->effect_colour);
    prim = GS_TRIANGLE_STRIP | (uint64_t)kept->batch.prim << PRIM_ATTRIBUTES_SHIFT;
    switch (kept->batch.pass) {
    case PORT_PASS_INSIDE:
        send_pass(vertices.serial, prim, texture, PORT_MODEL_INSIDE, &material, &kept->batch.pixels);
        break;
    case PORT_PASS_CLIPPED:
        send_pass(vertices.serial, prim, texture, PORT_MODEL_LIT, &material, &kept->batch.pixels);
        break;
    case PORT_PASS_LIGHT_MAP:
        send_pass(vertices.serial, prim, texture, PORT_MODEL_LIT, &material, &kept->batch.pixels);
        texture = light_map_texture(&kept->batch);
        send_pass(vertices.serial, LIGHT_MAP_PRIM, texture, PORT_MODEL_LIGHT_MAPPED, &material,
                  texture != 0 ? &kept->batch.light_map_pixels : NULL);
        break;
    }
    tally.batches++;
}

void port_draw_native_mark(uint32_t mark) {
    if (DRAW_MARK_IS(mark, DRAW_MARK_STATE)) {
        state_met(mark);
        return;
    }
    if (DRAW_MARK_IS(mark, DRAW_MARK_BATCH)) {
        batch_met(mark);
        return;
    }
    if (current != NULL && (mark & 0xFFFFu) == (current_mark & 0xFFFFu)) {
        return; /* (the same record's MARK again) */
    }
    current = draw_record_find(mark);
    current_mark = mark;
    setup_sent = 0;
}

static void dropped(uint64_t serial, void *ctx) {
    (void)ctx;
    port_gs_model_vertices_dropped(serial);
}

static void texture_dropped(uint64_t serial, void *ctx) {
    (void)ctx;
    port_gs_model_texture_dropped(serial);
}

void draw_native_frame(void) {
    port_model_vertices_frame(dropped, NULL);
    port_model_textures_frame(texture_dropped, NULL);
}

PortDrawNativeTally port_draw_native_tally(void) {
    return tally;
}
