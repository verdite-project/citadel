/* Which of the game's VU1 programs run in C, and the registers they run on.

   Shadow Tower Abyss uploads one microprogram (decomp/src/game/gfx/vu1_program.s; tools/vu1_disasm.py prints it),
   0x000-0x78D, and starts it at eight places (gs_packet.c's vu1_*_addr). Each is a table entry here, its C in a
   file of its own:
   - 0x000: a model's set-up (its matrices by bone, its lights), vu1_mesh.c
   - 0x094, 0x096, 0x372: a batch of a model's triangle strip (0x094 drawn a second time, light-mapped; 0x096 with
     the clip test, 0x372 without), vu1_mesh.c
   - 0x4E2 (not called by the game), 0x4EE: the effects' billboards, vu1_billboard.c
   - 0x678: a model's overlay, drawn over the screen (ScreenFx_DrawModelOverlay), vu1_screen_model.c
   - 0x786: a GIF packet kicked as it is (the 2D, the HUD, the font), vu1_prim.c
   Each entry says what its kicks are (PortGsKicks): the meshes' and the billboards' the world on the screen,
   0x786's the 2D, 0x678's neither (the sides of the shadows' volumes, which the scene renderer finds and turns
   itself: port/gs/scene/scn_shadow.h).
   The C runs on a copy of the registers (vu1_insn.h's Vu) and leaves VU1's memory, packets, registers and flags as
   the interpreter would. Anything else is interpreted: another start address (an MSCNT), anything in flight, a run
   a program's accepts turns down, or micro memory holding something else.

   Only the DMA controller's thread calls in here, through vu1.c's run. */
#include <stdint.h>
#include <string.h>

#include "port/draw_census.h"
#include "port/platform.h"
#include "vu1_insn.h"

/* FNV-1a 64 of micro memory's pairs 0x000-0x78D as Gfx_UploadVu1Program uploads them */
#define PROGRAM_PAIRS 0x78E
#define PROGRAM_HASH 0xB24F689996AF0370ull

typedef struct {
    uint32_t entry; /* MSCAL's address */
    int (*accepts)(uint32_t pc, const uint8_t *data, uint32_t top);
    uint32_t (*run)(Vu *v, uint32_t pc, uint32_t top);
    PortGsKicks kicks;
    PortCensusCount census; /* (port/include/port/draw_census.h) */
} ProgramInC;

static const ProgramInC programs[] = {
    {0x000, vu1_mesh_accepts, vu1_mesh_run, PORT_GS_KICKS_OTHER, PORT_CENSUS_VU1_SETUP}, /* (kicks nothing) */
    {0x094, vu1_mesh_accepts, vu1_mesh_run, PORT_GS_KICKS_WORLD, PORT_CENSUS_VU1_LIGHT_MAP},
    {0x096, vu1_mesh_accepts, vu1_mesh_run, PORT_GS_KICKS_WORLD, PORT_CENSUS_VU1_CLIP},
    {0x372, vu1_mesh_accepts, vu1_mesh_run, PORT_GS_KICKS_WORLD, PORT_CENSUS_VU1_NOCLIP},
    {0x4E2, NULL, vu1_billboard_run, PORT_GS_KICKS_WORLD, PORT_CENSUS_VU1_BILLBOARD},
    {0x4EE, NULL, vu1_billboard_run, PORT_GS_KICKS_WORLD, PORT_CENSUS_VU1_BILLBOARD},
    {0x678, NULL, vu1_screen_model_run, PORT_GS_KICKS_OTHER, PORT_CENSUS_VU1_OVERLAY},
    {0x786, NULL, vu1_prim_run, PORT_GS_KICKS_2D, PORT_CENSUS_VU1_PRIM},
};

static uint64_t micro_hash(const uint8_t *micro, unsigned pairs) {
    uint64_t hash = 0xCBF29CE484222325ull;
    unsigned n;

    for (n = 0; n < pairs * 8; n++) {
        hash = (hash ^ micro[n]) * 0x100000001B3ull;
    }
    return hash;
}

int vu1_programs_recognise(const uint8_t *micro) {
    return micro_hash(micro, PROGRAM_PAIRS) == PROGRAM_HASH;
}

static const ProgramInC *program_at(uint32_t pc) {
    for (size_t n = 0; n < sizeof(programs) / sizeof(programs[0]); n++) {
        if (programs[n].entry == pc) {
            return &programs[n];
        }
    }
    return NULL;
}

static void registers_in(Vu *v, const Vu1State *vu, uint8_t *data) {
    memset(v, 0, sizeof(*v));
    for (int n = 0; n < 33; n++) {
        v->vf[n] = v4_load(vu->vf[n]);
    }
    memcpy(v->vi, vu->vi, sizeof(v->vi));
    v->q = vu->q;
    v->p = vu->p;
    v->i = vu->i;
    v->r = vu->r;
    v->clip = vu->clip;
    v->data = data;
}

/* The registers back, and the flags as the interpreter's queued writes leave them once landed (vu1.c's settle):
   the last divide's I and D and the last FMAC result's Z S U O, with the sticky bits of all of them. */
static void registers_out(const Vu *v, Vu1State *vu) {
    for (int n = 1; n < 33; n++) {
        v4_store(vu->vf[n], v->vf[n]);
    }
    memcpy(vu->vi, v->vi, sizeof(v->vi));
    vu->vi[0] = 0;
    vu->q = vu->q_next = v->q;
    vu->p = vu->p_next = v->p;
    vu->i = v->i;
    vu->r = v->r;
    vu->clip = vu->clip_visible = v->clip;
    if (v->divided) {
        vu->q_status_next = v->q_status;
        vu->status = (vu->status & ~0x30u) | v->q_status | (v->q_status_seen << 6);
    }
    if (v->fmac_seen) {
        unsigned mac = mac_flag(v);
        unsigned seen = mac_zsuo(v->zuo_seen) | (v4_any(v->signs_seen & SIGN) ? 2u : 0);

        vu->mac = mac;
        vu->mac_queued = (int32_t)mac;
        vu->status = (vu->status & ~0xFu) | mac_zsuo(mac) | (seen << 6);
    }
    vu->cycle += 4096; /* past anything due; nothing is in flight */
    vu->next_due = UINT64_MAX;
}

PortCensusCount vu1_programs_census(uint32_t pc) {
    const ProgramInC *program = program_at(pc);

    return program != NULL ? program->census : PORT_CENSUS_VU1_OTHER;
}

PortGsKicks vu1_programs_kicks(uint32_t pc) {
    const ProgramInC *program = program_at(pc);

    return program != NULL ? program->kicks : PORT_GS_KICKS_OTHER;
}

int vu1_programs_run(Vu1State *vu, uint8_t *data, uint32_t pc, uint32_t top) {
    const ProgramInC *program = program_at(pc);
    Vu v;

    if (!program || vu->q_pending || vu->p_pending || vu->flag_count ||
        (program->accepts && !program->accepts(pc, data, top))) {
        return 0;
    }
    registers_in(&v, vu, data);
    vu->pc = program->run(&v, pc, top);
    registers_out(&v, vu);
    return 1;
}
