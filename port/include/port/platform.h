/* The host side of the PC port: what port/platform provides to the rest of port/ (not to the game).
   Modelled on Holyland's port/include/port/platform.h, cut down to what Citadel has so far. */
#ifndef PORT_PLATFORM_H
#define PORT_PLATFORM_H

#include <stddef.h>
#include <stdint.h>

#include "port/screen_shader.h" /* PortScreenLook */

/* ---- Start-up -------------------------------------------------------------------------------- */

/* The game's main (src/game/core/game_main.c's main, renamed by the build). */
int sta_game_main(void);

/* What the command line asked for (port/platform/main_host.c). */
typedef struct {
    const char *disc;     /* --disc: the disc image (.iso) or the extracted disc's folder */
    long long frames;     /* --frames: stop after this many vblanks (0: run on) */
    int fast;             /* --fast: do not hold the game to 59.94 vblanks a second */
    int headless;         /* --headless: no window */
    int trace_kernel;     /* --trace-kernel: log thread and semaphore calls */
    long long trace_player_every; /* --trace-player N: log the player's position every N vblanks (0: never) */
    int renderer;         /* --renderer: PORT_RENDERER_* */
    int compare_renderers; /* --compare-renderers: the renderer chosen and paraLLEl-GS both draw */
    const char *dump_frames; /* --dump-frames DIR: the scanned-out pictures as PNG files there */
    long long dump_every;    /* --dump-every N: every Nth vblank's picture (1) */
    long long dump_from;     /* --dump-from V: none before vblank V (0) */
    const char *saves;       /* --saves DIR: where the memory card's folder is (saves) */
    int ps2_scanout;         /* --ps2-scanout: the game's pictures for an interlaced TV (port_whole_frame() 0) */
    int flicker_filter;      /* --flicker-filter: the game's flicker filter, as on the PS2 (port_flicker_filter()) */
    int vu1;                 /* --vu1: PORT_VU1_* */
    int english_disc;        /* the user supplied an already translated disc */
    int english;             /* --language ja|en: use the built-in English translation */
    int draw_native;         /* --draw native|ps2: source model draws from the game records */
    int native_draw;         /* --native-draw on|off: VU1's mesh batches to a renderer that takes them as meshes */
    int frame_rate;          /* --frame-rate 30|60-360|screen: pictures a second in play (port/include/port/pacing.h;
                                PORT_PACING_SCREEN the screen's) */
    int vsync;               /* --vsync: the window waits for the screen's refresh */
    int adaptive_sync;       /* --adaptive-sync: VSync, the rate under the top of a VRR screen's range */
    int extended_stats;      /* --extended-stats: the panel (F6), the hit log, the creature's bar
                                (port/include/port/stats.h) */
    int pickup_card;         /* --pickup-card: an item's card while it is held up (port/include/port/pickup_card.h): 1 */
    int pickup_card_asked;   /* the command line said: under --press too */
    int hud_fade;            /* --hud-fade: the HUD's fade when idle, PORT_HUD_FADE_* (port/include/port/hud_fade.h) */
    int difficulty;          /* --difficulty: PORT_DIFFICULTY_* (port/include/port/difficulty.h); 0 the PS2's */
    int even_diagonals;      /* walking diagonally favors no axis (port/include/port/even_diagonals.h); 0 the PS2's */
    int modern_gun_view;     /* a raised gun at the right (port/include/port/gun_view.h); 0 the PS2's, in the middle */
    int crosshair;           /* --crosshair: PORT_CROSSHAIR_* (port/include/port/crosshair.h); 0 off */
    int game_speed_q;        /* --game-speed: the game's clock in play, in quarters (4 the PS2's 1x, 8 2x;
                                port/include/port/game_speed.h) */
    int pause_when_open;     /* the player menu holds the game while it is open (its Pause While Open row): 1 */
    int save_slot;           /* --save-slot: the save slot in use (port/include/port/save_slots.h), 1 on: 1 */
    int card_menus;          /* --card: the game's own memory card menus, in place of the save slots' screens */
    int setup_version;       /* the first-start setup gone through, settings.json's (port/ui/setup_model.hpp): 0 */
    int scale;               /* --scale 1 through 6: the scene renderer's pictures against the GS's size (what it
                                draws at now, with scale_auto too) */
    int scale_auto;          /* --scale auto: scale follows the window's size (port/include/port/auto_scale.h) */
    uint32_t render_width, render_height; /* --render-size WIDTHxHEIGHT: a fixed native scene raster, or 0 */
    const char *record_gs;   /* --record-gs FILE: what the GS is given, recorded (port/include/port/gs_stream.h) */
    long long record_from;   /* --record-from V: from vblank V (0) */
    int clock_fixed;         /* --clock: the drive's clock starts at clock_fields and runs with the EE's time */
    int clock_fields[6];     /* year, month (1-12), day, hour, minute, second */
    const char *dump_at;     /* --dump-at V,V,...: only these vblanks' pictures dumped (with --dump-frames) */
    int widescreen;          /* --widescreen[=SHAPE]: PORT_SHAPE_* (port/include/port/widescreen.h); 0 off */
    int widescreen_hud;      /* --widescreen-hud-centred: PORT_HUD_* (port/include/port/widescreen.h); 0 the edges */
    int widescreen_menus;    /* --widescreen-menus-centred: PORT_MENUS_* (port/include/port/widescreen.h); 0 spread */
    int fov;                 /* --fov N: the 3D view's field across at 4:3, degrees (port/include/port/fov.h; 75) */
    int antialias;           /* --antialias MODE: PORT_AA_* (port/include/port/antialias.h); 0 off */
    int anisotropy;          /* --anisotropy N: 1 (off), 2, 4, 8 or 16 (port/include/port/anisotropy.h) */
    int screen_shader;       /* --screen-shader NAME: PORT_SCREEN_* (port/include/port/screen_shader.h); 0 off */
    PortScreenLook screen_look; /* its settings (settings.json's, by port_look_setting's table) */
} PortOptions;
enum {
    PORT_VU1_C,      /* the game's programs in C (port/platform/vu1_programs.c) */
    PORT_VU1_INTERP, /* every program interpreted (port/platform/vu1.c) */
    PORT_VU1_CHECK,  /* both, compared run by run (differences logged, the interpreter's kept) */
};
enum {
    PORT_RENDERER_NONE, /* the GIF packets are dropped: nothing is drawn */
    PORT_RENDERER_GS,   /* paraLLEl-GS (port/gs/gs_parallel.cpp) */
    PORT_RENDERER_NATIVE, /* the native renderer (port/gs/native) */
    PORT_RENDERER_SCENE,  /* the scene renderer (port/gs/scene) */
};
extern PortOptions port_options;

/* port_whole_frame(): 1 (the default) while the game draws whole frames only; --ps2-scanout makes it 0.
   On, ScreenFx_DrawAll leaves out ScreenFx_DrawShift: the frame before, moved by the view's turn, drawn
   over the even lines (SCANMSK), a picture between for the field an interlaced TV shows next. On a PC
   screen, which shows both fields at once, it is a hatching of horizontal lines over the picture while
   the camera turns. The same switch as Holyland's port_whole_frame(). port/platform/main_host.c. */
int port_whole_frame(void);

/* port_flicker_filter(): 1 while the game draws its flicker filter (ScreenFx_DrawMotionBlur's echo[0], always on in
   play): the frame drawn over itself half a pixel each way and a row lower, at half and a third, which softened an
   interlaced TV's flicker. On a PC screen it blurs the picture, so it is off by default; on with --flicker-filter,
   --ps2-scanout or Graphics > PS2 Flicker Filter. Holyland's port_flicker_filter(). port/platform/main_host.c. */
int port_flicker_filter(void);

/* ---- Host time (port/platform/host_time.c) --------------------------------------------------- */

/* Seconds on a monotonic clock. */
double port_wall_seconds(void);
/* The clock port_wall_seconds reads, raw (CLOCK_MONOTONIC's ns; Windows: QueryPerformanceCounter), and its rate */
uint64_t port_ticks(void);
double port_ticks_per_second(void);
/* Sleeps about that many seconds. */
void port_sleep(double seconds);

/* ---- Fibers (port/platform/fiber.c) ---------------------------------------------------------
   Each EE thread is a fiber of the host's main thread: one runs at a time, and a switch happens
   only where the kernel makes one. */
typedef struct PortFiber PortFiber;

/* The calling host thread as a fiber (the EE's main thread). */
PortFiber *port_fiber_main(void);
/* A fiber that will run entry(arg) when first switched to. entry must not return. */
PortFiber *port_fiber_create(size_t stack_size, void (*entry)(void *), void *arg);
/* Frees a fiber that is not running. */
void port_fiber_delete(PortFiber *fiber);
/* Saves the running fiber in from and runs to. */
void port_fiber_switch(PortFiber *from, PortFiber *to);
/* Whether an address is in the EE threads' fibers' stacks (a crash there has no thread start to report it). */
int port_fiber_stack_has(const void *address);

/* ---- The EE's integer division (port/platform/int_divide.c) --------------------------------
   INT_MIN / -1 gives INT_MIN and remainder 0, as the EE's DIV does, where x86's IDIV traps; a division
   by zero says where it was before the program ends (the PS2 stops there too). */
void port_int_divide_init(void);

/* ---- The EE's float unit -------------------------------------------------------------------
   The EE's FPU rounds toward zero, reads denormals as zero and flushes results that would be one to
   zero. The EE threads' fibers run with the SSE unit set the same way (MXCSR, which each fiber keeps as
   its own), so the game's float C computes as on the PS2. Host code that formats or parses numbers on
   the game's fibers switches to the host's mode around it (port_host_float_begin/end). */
#define PORT_MXCSR_EE 0xFFC0u   /* exceptions masked, round toward zero, FTZ, DAZ */
#define PORT_MXCSR_HOST 0x1F80u /* exceptions masked, round to nearest */
#define PORT_MXCSR_FLAGS 0x003Fu /* the sticky exception flags (a save state keeps them, not the mode) */
/* While the host calls the game's code outside its own turn: its float mode, ended with port_host_float_end. */
static inline uint32_t port_ee_float_begin(void);
/* The MXCSR an EE thread's fiber starts with. */
uint32_t port_ee_mxcsr(void);
#if (defined(__x86_64__) || defined(__i386__)) && defined(__GNUC__)
/* the builtins, not <xmmintrin.h>: with gcc it includes <stdlib.h>, which in the game's files is the decomp's */
static inline uint32_t port_host_float_begin(void) {
    uint32_t saved = __builtin_ia32_stmxcsr();

    __builtin_ia32_ldmxcsr(PORT_MXCSR_HOST);
    return saved;
}
static inline uint32_t port_ee_float_begin(void) {
    uint32_t saved = __builtin_ia32_stmxcsr();

    __builtin_ia32_ldmxcsr(PORT_MXCSR_EE);
    return saved;
}
static inline void port_host_float_end(uint32_t saved) {
    __builtin_ia32_ldmxcsr(saved);
}
#elif defined(_M_X64)
#include <xmmintrin.h>
static inline uint32_t port_host_float_begin(void) {
    uint32_t saved = _mm_getcsr();

    _mm_setcsr(PORT_MXCSR_HOST);
    return saved;
}
static inline uint32_t port_ee_float_begin(void) {
    uint32_t saved = _mm_getcsr();

    _mm_setcsr(PORT_MXCSR_EE);
    return saved;
}
static inline void port_host_float_end(uint32_t saved) {
    _mm_setcsr(saved);
}
#else
static inline uint32_t port_host_float_begin(void) {
    return 0;
}
static inline uint32_t port_ee_float_begin(void) {
    return 0;
}
static inline void port_host_float_end(uint32_t saved) {
    (void)saved;
}
#endif

/* ---- The EE kernel and its clock (port/platform/kernel.c) -----------------------------------
   Time is the EE's bus clock (147.456 MHz), counted by the host: it moves only at vblank waits and
   at the calls a game polls in a loop, so the same input gives the same run. */
#define EE_BUS_HZ 147456000u
void port_kernel_init(void);
/* Runs game_main as the EE's main thread; returns its result when it returns. */
int port_kernel_run(int (*game_main)(void));
uint64_t port_ee_cycles(void);
uint64_t port_vblank_count(void);
/* The vblanks as the command line counts them (--press, --frames, --debug-at...): port_vblank_count, except that a
   load that puts the game's count back does not put this one back, so no scripted press is given twice. */
uint64_t port_script_vblank(void);
/* Moves EE time on by that many bus cycles (and runs what comes due): for calls the game polls. */
void port_kernel_spend(uint32_t cycles);
/* Runs interrupt handlers that are due, without moving time. */
void port_kernel_poll(void);
/* Waits for the next vblank (the game's sceGsSyncV and the like). */
void port_vsync(void);

/* An EE thread as the kernel has it, for the developer menu (port/ui/dev_menu_tabs.cpp). */
#define PORT_KERNEL_THREAD_IDS 64 /* thread ids are 1 .. PORT_KERNEL_THREAD_IDS - 1 */
typedef struct {
    const char *status; /* "dormant", "ready", "running", "waiting"; NULL: no thread has the id */
    const char *wait;   /* what a waiting thread waits for ("sleep", "semaphore", "vsync"), else "" */
    int wait_id;        /* the semaphore's id when it waits for one */
    int priority;       /* 0 the best */
    int wakeups;        /* WakeupThread calls not yet taken by SleepThread */
    size_t stack_bytes; /* its fiber's host stack */
} PortThreadView;
PortThreadView port_kernel_thread_view(int id);

/* ---- The DMA controller (port/platform/dmac.c) ---------------------------------------------- */
/* Runs every channel the game started, to its end (on the calling thread). */
void port_dmac_wake(void);
/* Of the channels in `wanted`, those that ended since the last call (their end interrupts are due). */
uint32_t port_dmac_ends(uint32_t wanted);

/* ---- Where the graphics channels end (port/platform/vif1.c, port/platform/gs.c) ------------- */
/* Resets VIF1 (its registers and FIFO) and VU1 (stops it), as VIF1_FBRST and VU1's FBRST bit do. */
void port_vif1_reset(void);
void port_vu1_reset(void);
/* VIF1's input: count 32-bit words of VIF codes and data. */
void port_vif1_feed(const uint32_t *words, size_t count);

/* VIF1 and VU1 (port/platform/vif1.c, vu1.c), run as DMA channel 1 feeds them */
/* Takes VIF codes and their data, in 32-bit words (any split: a command may span two calls). */
void port_vif1_feed(const uint32_t *words, size_t count);
/* XGKICK: sends the GIF packet at a VU1 data address (in qwords) by PATH1. */
void port_gif_path1_kick(uint32_t address);
/* The bytes of the GIF packet XGKICK would send from address, into out (32 KB); returns its size. */
size_t port_gif_path1_read(uint32_t address, uint8_t *out);

/* MPG wrote micro memory: decode it again. */
void port_vu1_micro_written(void);
uint8_t *port_vu1_micro(void);
uint8_t *port_vu1_data(void);
/* Runs a microprogram from an address (in instructions) to its end, with VIF1's TOP and ITOP. */
void port_vu1_start(uint32_t address, uint32_t top, uint32_t itop);
/* MSCNT: runs on from where the last one ended. */
void port_vu1_continue(uint32_t top, uint32_t itop);
/* --vu1 check: the runs compared, and those that differed; --vu1 c or check: the runs the programs in C left to
   the interpreter */
extern uint64_t port_vu1_check_runs, port_vu1_check_differ, port_vu1_interpreted;

/* A GIF packet on PATH1, 2 or 3: whole qwords. */
void port_gs_gif(int path, const void *data, size_t bytes);
/* What VU1's PATH1 kicks are, by the program kicking them (port/platform/vu1_programs.c) */
typedef enum {
    PORT_GS_KICKS_OTHER, /* nothing known of them (another program, or none of the game's) */
    PORT_GS_KICKS_2D,    /* the game's program at 0x786 kicks the packets of Draw_*, the font and the menus as they
                            are; the widescreen squeezes them (port/include/port/gs_squeeze.h) */
    PORT_GS_KICKS_WORLD, /* the world projected through the frame's view onto the screen (the mesh batches drawn as
                            packets, the clipper's pieces, the effects' billboards): outside the view's layers
                            (port/include/port/draw_layers.h) the renderer is told (PortGsRenderer::world_gif), for
                            instant mouse look turns them as it turns the meshes */
} PortGsKicks;
/* (VU1, port/platform/vu1.c) The PATH1 kicks to come are these */
void port_gs_kicks_from(PortGsKicks kicks);

/* ---- What the kernel calls once a vblank (each defined where its part lives) ----------------- */
/* --event VBLANK:ID (port/platform/dev_events.c): 1 when understood; the vblank hook asks for the events due */
int port_dev_event_add(const char *spec);
/* --start-area N (port/platform/dev_events.c): a new game begins in map file N (the game's start_area_id; 10, the
   first area, by default) at its start, as Holyland's --teleport MAP does for a map's own start. Before the game. */
void port_dev_set_start_area(int area_id);
/* --place V:X,Y,Z[,YAW] (port/platform/dev_events.c): the player put at X,Y,Z facing YAW (radians, as the F8
   recording's state.txt gives them) at vblank V or as soon after as there is a player. 1 when understood. */
int port_dev_place_init(const char *spec);
/* --kill V:ID (port/platform/dev_events.c): the creature with record id ID killed as by the player's last blow, at
   vblank V or as soon after as it is there and no scene holds the game. 1 when understood. */
int port_dev_kill_init(const char *spec);
void port_dev_events_vblank(long long vblank);
/* The developer menu's view of the game (port/platform/dev_events.c) */
typedef struct {
    int present; /* 0 while there is no player (the title, a loading screen): the rest is 0 */
    float xyz[3];
    float yaw; /* radians, the game's rot.y */
    int hp;
    uint32_t area_id; /* the area the player stands in */
} PortPlayerView;
PortPlayerView port_dev_player_view(void);
/* Asks for the game's menu ID now, as --event does at its vblank: 1 when the game took the request */
int port_dev_event_request(int id);

/* Starts the renderer --renderer names (after the disc and before the game). Returns its Vulkan device for the
   window (port/include/port/gs_backend.h), or NULL when it has none to share. */
struct PortGsDevice;
const struct PortGsDevice *port_gs_init(void);
/* The window and the renderers closed, before the program exits: the scene renderer's thread stopped before the exit
   handlers (the flash recorder's, the Vulkan layers') take down what it may be using. Again later does nothing. */
void port_gs_shutdown(void);
void port_gs_vblank(void);   /* port/platform/gs.c: the field turns over, the picture is shown */
/* VU1's mesh batches (port/platform/vu1_mesh.c, port/include/port/gs_backend.h's PortGsMesh): 1 when the renderer
   takes them as meshes (--native-draw on, a renderer with PortGsRenderer::mesh). Then a batch's strip goes through
   port_gs_mesh, and the clipper's pieces of it through port_gs_mesh_frame_piece: the renderer that takes meshes draws
   the mesh, and the pieces in the game's frame in place of the triangles they cut; the others (--compare-renderers'
   reference, --record-gs) get the strip and the pieces (port_gs_mesh_piece). */
struct PortGsMesh;
int port_gs_takes_meshes(void);
void port_gs_mesh(const struct PortGsMesh *mesh);
void port_gs_mesh_piece(const void *data, size_t bytes);
/* A piece of the clipper's with native draws: to the reference and recordings (port_gs_mesh_piece), and to the
   renderer that takes meshes, drawn in the game's own frame only (PortGsRenderer::frame_piece: its pictures between
   draw the mesh's triangle whole instead, PORT_GS_MESH_BETWEEN_ONLY) ... */
void port_gs_mesh_frame_piece(const void *data, size_t bytes);
/* A batch VU1 drew nothing of (every corner off one side of its clip volume), lit as if drawn and every vertex
   PORT_GS_MESH_BETWEEN_ONLY: to the renderer that takes meshes alone, for its pictures between, which turn past the
   game's frame (instant mouse look, a fast turn) and would show none of it (Holyland's fast-spin drawing) */
void port_gs_mesh_left_out(const struct PortGsMesh *mesh);
/* Pictures between the game's frames (PortGsRenderer::set_frame_rate): 1 when the renderer makes them (the scene
   renderer, not compared with paraLLEl-GS); they need its meshes too (--native-draw on). port_gs_set_frame_rate
   (30, 60, 120, 180 or 240) changes --frame-rate at any vblank. */
int port_gs_makes_pictures_between(void);
void port_gs_set_frame_rate(int pictures_a_second);
/* The picture's options, live (the player menu's rows, port/ui/settings_rows.cpp): each sets port_options and tells
   the renderer, from its next picture on; a renderer without it says so once asked for more than off */
void port_gs_set_antialias(int method);
/* The scale the renderer draws at (1 to PORT_GS_SCALE_MOST, or PORT_SCALE_AUTO: as the window's size asks), from the next vblank: asked now, done at its start
   (the window's pictures let go of, the renderer's made again). 1 when the renderer can change it live; 0 when it
   draws at the scale it started with (nothing changed). */
int port_gs_set_scale(int scale);
/* The scale chosen: port_options.scale, or PORT_SCALE_AUTO */
int port_gs_scale_chosen(void);
/* 1 when the renderer changes its scale live (PortGsRenderer::set_scale) */
int port_gs_scales_live(void);
void port_gs_set_anisotropy(int taps);
void port_gs_set_screen_shader(int shader);
/* The renderer's GPU and driver for a problem report, a fact a line into out (size bytes, always ended): its
   PortGsRenderer::describe, or its name only */
void port_gs_describe(char *out, size_t size);
/* The pictures a second now: port_options.frame_rate on this screen (port/include/port/pacing.h's port_pacing_rate) */
int port_gs_frame_rate(void);
/* The pacing's wait (port/platform/kernel.c): until the wall clock (port_wall_seconds) reaches due, the pictures due
   meanwhile shown at their times, and the vblank's own picture at the end (port/platform/gs.c's "Pictures at their
   times"). Those due later are shown between vblanks, as the GS is given packets. */
void port_gs_wait_until(double due);
/* port/platform/kernel.c: when the vblank being run is due on the wall clock (port_wall_seconds), as the pacing waits
   for it; now with --fast, or when the host fell behind */
double port_vblank_due_s(void);
void port_pad_poll(long long vblank); /* port/sdk/libpad.c: read the controller */

/* ---- The disc (port/platform/disc.c) ------------------------------------------------------- */
/* Opens the user's disc image (an .iso or a .chd) and lists its files; fatal if it cannot. */
void port_disc_open(const char *path);
/* A file the game names ("cdrom0:\\TARGET\\STAZ.STZ;1", any case): its first sector and size. 0: none. */
int port_disc_find(const char *name, uint32_t *lsn, uint32_t *size);
/* Reads whole sectors; 0 when any is past the disc's end or cannot be read. */
int port_disc_read(uint32_t lsn, uint32_t sectors, void *buffer);
/* The image opened once more (port/include/port/disc_image.h), for a thread of its own to read; NULL when it cannot be */
struct DiscImage *port_disc_open_again(void);

/* ---- Logging --------------------------------------------------------------------------------- */
/* One line to stderr with a "[port] " prefix, formatted in the host's float mode. */
void port_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#endif
