/* A model batch's vertices in a plain format, converted once from the packed integers the game sends VU1
   (docs/plans/native-renderer.md, step 2b).

   Each batch the game draws (PortDrawBatch) points at a block of its model file: VIF codes that unpack the batch
   into VU1's memory from TOP + 2, four qwords a vertex (position, normal, S T, colour), then any morph targets. VU1's
   programs turn those integers into floats every time they draw the batch (0x2A6 / 0x30B); here they are turned
   once, into what VU1 has after that step, and kept. The renderer (2c) uploads them to a GPU buffer once and its
   vertex shader (scn_model.vert) starts from there; the reference maths (port/include/port/model_maths.h) start
   from the same.

   Kept by their bytes, not by file and offset: a 64-bit hash of the block's bytes names the conversion, so a file
   freed and its pool block used again (Mdl_Free, Pool_Compact, an area's pools reset) can never be drawn with
   another file's vertices, and models that share a file share it. Hashing a batch's block (about 1 KB) at each
   draw is the cost of that. A conversion not used for PORT_MODEL_VERTICES_KEPT_FRAMES frames is dropped. With
   --draw native (2c) the scene renderer keeps a copy of each in its GPU store, by the conversion's serial, taken
   when it is first handed out and let go of when it is dropped.

   One thread: the game's. */
#ifndef PORT_MODEL_VERTICES_H
#define PORT_MODEL_VERTICES_H

#include <stdint.h>

#include "port/draw_record.h"

#ifdef __cplusplus
extern "C" {
#endif

/* PortModelVertex.flags */
#define PORT_VERTEX_NO_KICK 0x1u /* the strip's kick bit (ADC; VU1: the position's w bit 15): no triangle ends here */

/* A vertex as VU1 has it after the unpack: positions in the model's units (format 2's sixteenths divided), normals
   and colours in 1/4096ths turned to floats (1.0: 4096), S T and the third (Q's numerator) in 1/4096ths times 512.
   A format 0 (floats) file's are its own floats. 64 bytes, as std430 lays it out (scn_model.vert's ModelVertex). */
typedef struct PortModelVertex {
    float position[3];
    uint32_t bone;   /* which of the record's bones places it (0-3; VU1: the position's w & 3) */
    float normal[3];
    uint32_t flags;  /* PORT_VERTEX_* */
    float st[3];
    float unused;
    float colour[4];
} PortModelVertex;

/* How the record's morphs read the targets after the batch (PortDrawRecord.morph_count, .morph_mode): the targets
   are converted as the qword they blend into is (a position's as the format says, the rest by 1/4096) */
typedef struct PortModelMorphLayout {
    uint32_t count; /* targets kept per blended qword (VU1 40.y); 0: none */
    uint32_t qwords; /* each vertex's first qwords blended (40.z: 1 the position, 2 and the normal, ...) */
} PortModelMorphLayout;

/* A batch converted. Its targets: for vertex v, its qword j (below morph.qwords) and target k (below the weights
   the morph reads: 3, or 7 when count & 4), at morph_targets[(v * morph.qwords + j) * morph.count + k], as VU1 reads
   them; target_count of them (a read past the end is a zero target). */
typedef struct PortModelBatchVertices {
    const PortModelVertex *vertices; /* NULL: the block was not one this converts (port_model_vertices_tally) */
    uint32_t count;
    const float (*morph_targets)[4];
    uint32_t target_count;
    uint64_t key; /* the block's hash */
    uint64_t serial; /* this conversion's number, never given to another (what the renderer keeps its copy by: a
                        block's bytes converted with another format or morph layout is another conversion) */
    int converted_now; /* 1 the first time it is handed out: a renderer keeping copies takes one now (2c) */
} PortModelBatchVertices;

/* The batch's vertices: converted now, or as they were the first time its bytes were met. The block is
   vertex_qwords qwords at vertices (the game's memory: PortDrawBatch.vertices_sent), its vertex_count vertices
   stored as format says. Valid until port_model_vertices_frame drops it (unused for PORT_MODEL_VERTICES_KEPT_FRAMES
   frames). */
PortModelBatchVertices port_model_vertices(const void *vertices, uint32_t vertex_qwords, uint32_t vertex_count,
                                           PortVertexFormat format, PortModelMorphLayout morph);

/* The conversion itself, kept nowhere: the block's vertex_count vertices into vertices, and its morph targets (as
   port_model_vertices lays them out) into targets, at most max_targets of them. Returns the number of targets, or
   -1 when the block is not one this converts. No state; any thread. */
int32_t port_model_vertices_read(const void *block, uint32_t vertex_qwords, uint32_t vertex_count,
                                 PortVertexFormat format, PortModelMorphLayout morph, PortModelVertex *vertices,
                                 float (*targets)[4], uint32_t max_targets);

/* A frame is done: conversions unused for PORT_MODEL_VERTICES_KEPT_FRAMES frames are dropped, dropped(serial, ctx)
   called for each (NULL: none told) */
#define PORT_MODEL_VERTICES_KEPT_FRAMES 600
typedef void (*PortModelVerticesDropped)(uint64_t serial, void *ctx);
void port_model_vertices_frame(PortModelVerticesDropped dropped, void *ctx);

typedef struct PortModelVerticesTally {
    uint64_t converted;   /* blocks converted */
    uint64_t found;       /* lookups that found the block converted */
    uint64_t not_converted; /* blocks with a VIF code or layout this does not convert */
    uint64_t kept;        /* conversions kept now */
    uint64_t kept_bytes;
} PortModelVerticesTally;
PortModelVerticesTally port_model_vertices_tally(void);

/* Every conversion dropped (the tests, and at exit) */
void port_model_vertices_clear(void);

#ifdef __cplusplus
}
#endif

#endif
