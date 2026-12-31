// The scene renderer (--renderer scene, docs/SCENE_RENDERER.md): the GS's work drawn the way a PC game draws, on
// Vulkan 1.3's graphics pipeline. The front end (port/gs/native/gs_front.c) reads the GIF packets; the builder
// (scn_build.cpp) makes a vblank's scn::Scene of them; this file records the scene at the vblank: surfaces as images
// drawn into by the GPU's rasteriser with its depth test and blending, textures as images, the GPU's copy of the GS's
// memory (a buffer in the GS's layout, the native renderer's) only for the blocks moved between surfaces.
//
// Pacing as the native renderer's: work recorded at each vblank into one of three slots, the picture of two vblanks
// before given at each (PORT_GS_PICTURE_LATER) or the vblank's own (PORT_GS_PICTURE_SAME_VBLANK).
//
// Each slot's picture is an image of its own, which the window draws from where it is (PORT_GS_IMAGE: the device is
// shared, port/include/port/gs_backend.h). Pixels are read back to the CPU only when asked: recorded with the
// vblank's work when its vsync asks for them (so a caller that asks every vblank never waits), else read late, with
// a wait. PORT_GS_SMALL reads the picture back at the GS's own size.
//
// Pictures at their times (docs/SCENE_RENDERER.md; Holyland's scene renderer, its kf4-pc): the renderer draws on a
// thread of its own ("sta-scene"). The game's thread posts the GIF packets, meshes and vblanks to its inbox and goes
// on; the thread builds and records each vblank's scene, and hands each picture for the window out with the time it is
// shown (the scanout ring), the vblank's own and, above 60 a second, the pictures between gs.c offers, drawn by pull
// (scn_pull.h): begun no sooner than their cost before their time, once the GPU has only the picture before them in
// flight, the game's packets queued behind them taken in meanwhile. Pixels asked for wait for the thread where they
// must be a given vblank's (dumps, comparing); the flash recorder's are the newest read back. A vblank with nothing new
// shows the last picture again with no GPU work (scn_repeat.h). The queue is shared with
// the window under a lock (PortGsDevice::lock_queue).
//
// The entry points (port_gs_scene) on the game's thread; everything else on the renderer's.
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <optional>
#include <thread>
#include <type_traits>
#include <variant>
#include <cmath>
#include <cstdio>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <unordered_map>
#include <vector>

#include "volk.h"

extern "C" {
#include "gs_front.h"
#include "gs_gpu_time.h"
#include "gs_swizzle.h"
#include "Textures/AreaTex.h" // (third_party/smaa: SMAA's lookup textures)
#include "Textures/SearchTex.h"
#include "port/anisotropy.h"
#include "port/antialias.h"
#include "port/gs_backend.h"
#include "port/draw_census.h"
#include "port/model_maths.h"
#include "port/model_samples.h"
#include "port/model_vertices.h"
#include "port/pacing.h"
#include "port/platform.h"
#include "port/play_priority.h"
#include "port/profile.h"
#include "port/savestate.h"
#include "port/screen_shader.h"
#include "port/thread_name.h"
#include "port/world_move.h"
#include "port/zones.h"
}
#include "scn_between.h"
#include "scn_motion_check.h"
#include "scn_budget.h"
#include "scn_pull.h"
#include "scn_render_size.h"
#include "scn_turn_lead.h"
#include "scn_clear.h"
#include "scn_repeat.h"
#include "scn_build.h"
#include "scn_shadow.h"

#include "copy_spv.h"
#include "scn_decode_comp_spv.h"
#include "scn_draw_frag_spv.h"
#include "scn_draw_vert_spv.h"
#include "scn_mesh_vert_spv.h"
#include "scn_fill_frag_spv.h"
#include "scn_shadow_apply_frag_spv.h"
#include "scn_shadow_count_frag_spv.h"
#include "scn_shadow_count_vert_spv.h"
#include "scn_shadow_depth_frag_spv.h"
#include "scn_fill_vert_spv.h"
#include "scn_filter_check_comp_spv.h"
#include "scn_model_check_comp_spv.h"
#include "scn_model_vert_spv.h"
#include "scn_model_geom_spv.h"
#include "scn_model_frag_spv.h"
#include "scn_fxaa_comp_spv.h"
#include "scn_levels_comp_spv.h"
#include "scn_screen_crt_comp_spv.h"
#include "scn_screen_crt_curved_comp_spv.h"
#include "scn_screen_hyllian_comp_spv.h"
#include "scn_screen_hyllian_lines_comp_spv.h"
#include "scn_screen_retro_comp_spv.h"
#include "scn_screen_scanlines_comp_spv.h"
#include "scn_smaa_blend_comp_spv.h"
#include "scn_smaa_edges_comp_spv.h"
#include "scn_smaa_weights_comp_spv.h"
#include "scn_scan_comp_spv.h"
#include "scn_spill_comp_spv.h"
#include "upload_spv.h"

namespace scn {
namespace {

constexpr int slot_count = 3;
constexpr VkDeviceSize arena_align = 256;
constexpr int between_slot_count = 8; // pictures between in flight or waiting to be shown (3 a vblank at most)
constexpr uint32_t sets_per_pool = 4096;
constexpr uint32_t table_size = 128; // scn_model.frag
constexpr VkFormat colour_format = VK_FORMAT_R8G8B8A8_UNORM;
constexpr uint32_t mask_words = block_count / 32;
// Each slot's picture image is square, picture_side_for(the scale) on a side: 2048 up to 3x (a picture is less on
// both sides), larger above it (a 640 x 512 picture at the scale and one more column and row, in steps of 512)
uint32_t picture_side_for(uint32_t scale_x, uint32_t scale_y) {
    const uint32_t need = std::max(640 * scale_x, 512 * scale_y) + 1;
    return need <= 2048 ? 2048 : (need + 511) / 512 * 512;
}
// (a picture image's usage: the window's renderer views it as a texture it may copy from and to)
constexpr VkImageUsageFlags picture_usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                                            VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;

struct VkState; // (below)
VkState *g = nullptr;

bool check(VkResult result, const char *what) {
    if (result == VK_ERROR_DEVICE_LOST) {
        // (Holyland's "a lost GPU ends the game": every call fails from here on, and the game would go on behind a
        // black window. _Exit: the exit handlers close the renderer, which waits for this thread.)
        std::fprintf(stderr, "[port] scene renderer: the GPU was lost (%s: the driver reset or the device went away); "
                             "Citadel stops\n",
                     what);
        std::fflush(stderr);
        std::_Exit(3);
    }
    if (result != VK_SUCCESS) {
        std::fprintf(stderr, "[port] scene renderer: %s failed (VkResult %d)\n", what, static_cast<int>(result));
        return false;
    }
    return true;
}

struct Buffer {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    void *mapped = nullptr;
    VkDeviceSize size = 0;
};

constexpr uint32_t most_levels = 12; // (a texture's levels at most: 1024 x 1024 has 11)

struct Image {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE; // (all its levels)
    uint32_t levels = 1;                // a texture's for anisotropic filtering (make_levels), else 1
    VkImageView level_views[most_levels] = {}; // (each level alone, where it has more than one: written by compute)
    uint32_t width = 0, height = 0;
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkImageUsageFlags usage = 0;
    bool depth = false;
};

struct SurfaceImages {
    SurfaceDesc desc;
    Image image;
    Image copy; // (the feedback copy, made at its first use)
};

// What of a slot's picture is in its readback buffer
enum class Readback { none, small, full };

// A slot's GPU timestamps, for the budget (scn_budget.h): its work begun and done
enum Stamp : uint32_t { stamp_begun, stamp_done, stamp_count };

// The descriptor sets of one slot's picture: a pool, and more made as a picture fills them, all kept for the next.
// The rendering thread's.
class SetPools {
public:
    // A set of this layout, good until reset(). Never null: a set left out is a draw with nothing bound, which the
    // GPU answers by reading memory it does not have (area 91 at 3x with 16x anisotropy lost the GPU, 2026-12-28), so
    // when the driver has no room left even for a new pool the program stops here.
    VkDescriptorSet allocate(VkDescriptorSetLayout layout);
    bool make_first() { return !pools_.empty() || add(); }
    bool reset();
    void destroy();

private:
    bool add();

    std::vector<VkDescriptorPool> pools_;
    size_t current_ = 0; // the pool allocated from: those before it are full
};

struct Slot {
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    SetPools sets;
    Buffer arena;   // vertices, texels, block bytes, masks: written by the CPU, read by the GPU
    Image picture;  // the picture (g->picture_side square): shader-read-only between vblanks, for the window
    Image drawn;    // the picture as the scanout made it, on its way to picture (anti-aliased, screen shaded; made
                    // at their first use)
    Image between;  // the picture anti-aliased, on its way to the screen shader (made where both are on)
    Image small;    // the picture at the GS's own size, on its way to the CPU (scale > 1 only)
    Buffer pixels;  // the picture read back
    bool in_flight = false, has_picture = false;
    uint32_t width = 0, height = 0; // the picture's
    uint32_t gs_width = 0, gs_height = 0;
    Readback readback = Readback::none;
    uint32_t read_width = 0, read_height = 0; // the pixels'
    std::vector<Buffer> old_models; // previous geometry buffers retired with this slot
    std::vector<Image> garbage; // let go of in its scene: destroyed when it is taken back
    std::vector<Image> textures_let_go; // ... textures: to the texture pool when it is taken back
    VkDeviceSize arena_used = 0; // the arena's bytes put by its recordings so far
    VkQueryPool stamps = VK_NULL_HANDLE; // (Stamp; none when the queue has no timestamps)
    PictureKind kind = PictureKind::frame; // what it draws, as the budget times it
    double began_s = 0, cpu_s = 0;         // its recording begun, and from then to submitted
    uint64_t serial = 0;                   // its submission's (GpuQueueTime)
};

// What a scene let go of: its images destroyed once the work that uses them is done
struct Drops {
    std::vector<uint32_t> textures, surfaces;

    void add(const Scene &s) {
        textures.insert(textures.end(), s.textures_dropped.begin(), s.textures_dropped.end());
        surfaces.insert(surfaces.end(), s.surfaces_dropped.begin(), s.surfaces_dropped.end());
    }
};

// Stand-ins: what a picture between draws into. A picture between draws the kept frame's steps again
// (scn_between.h); everything they write goes into a stand-in instead: each surface's image and feedback copy, the textures decoded on the GPU, the GPU's copy of GS memory. A
// surface's stand-in starts as the frame left the surface, so the frame's own surfaces, textures and memory are
// never drawn into. The images are pooled by size and format: kept for the next picture between, let go of when it
// does not use them.
struct StandIns {
    std::unordered_map<uint32_t, SurfaceImages> surfaces; // by the surface they stand in for
    std::unordered_map<uint32_t, Image> textures;         // by the texture
    Buffer vram;
    // vram holds the kept frame's GPU copy of GS memory (frame_serial's; 0: none) but for what the last picture
    // between's steps wrote (vram_written; all of it where they wrote what cannot be told)
    uint64_t vram_of = 0;
    std::vector<VkBufferCopy> vram_written;
    bool vram_written_all = true;
    bool vram_written_known = false; // (vram_written found for vram_of's frame)
    std::vector<Image> spare; // the last picture between's images, not yet taken by this one
    std::vector<Image> taken; // this one's
};

struct PipelineKeyHash {
    size_t operator()(const std::pair<PipelineKey, VkFormat> &k) const {
        const PipelineKey &p = k.first;
        size_t h = static_cast<size_t>(k.second);
        h = h * 31 + (p.blend.enable ? 1 : 0);
        h = h * 31 + static_cast<size_t>(p.blend.dest);
        h = h * 31 + static_cast<size_t>(p.blend.op);
        h = h * 31 + (p.depth_test ? 1 : 0) + (p.depth_write ? 2 : 0) + p.depth_compare * 4u;
        h = h * 31 + p.colour_mask;
        h = h * 31 + (p.mesh ? 1 : 0) + (p.model ? 2 : 0) + (p.clip_lighting ? 4 : 0) + (p.indexed ? 8 : 0);
        return h;
    }
};
struct PipelineKeyEq {
    bool operator()(const std::pair<PipelineKey, VkFormat> &a, const std::pair<PipelineKey, VkFormat> &b) const {
        // the blend's source scale and C are the shader's: they make no pipeline of their own
        const PipelineKey &x = a.first, &y = b.first;
        return a.second == b.second && x.blend.enable == y.blend.enable && x.blend.dest == y.blend.dest &&
               x.blend.op == y.blend.op && x.depth_test == y.depth_test && x.depth_write == y.depth_write &&
               x.depth_compare == y.depth_compare && x.colour_mask == y.colour_mask && x.mesh == y.mesh &&
               x.model == y.model && x.clip_lighting == y.clip_lighting && x.indexed == y.indexed;
    }
};

struct VkState {
    VolkDeviceTable vt{};
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    uint32_t family = 0;
    VkPhysicalDeviceMemoryProperties memory_props{};
    bool surface_extensions = false, swapchain = false; // the instance's surface extensions, the device's VK_KHR_swapchain
    PortGsDevice shared{};
    PortGsPacing pacing = PORT_GS_PICTURE_LATER;
    uint32_t scale_x = 1, scale_y = 1; // the surfaces' size against the GS's, across and down
    uint32_t render_width = 0, render_height = 0;
    uint32_t picture_side = 2048;      // the picture images' (picture_side_for the scale)
    uint32_t timestamp_bits = 0; // the queue family's timestampValidBits (0: no timestamps)
    double timestamp_ns = 0;     // a timestamp's tick

    Slot slots[slot_count];   // the vblanks' own pictures
    int current = 0;
    Slot betweens[between_slot_count]; // the pictures between (above 60 a second), made at their first use
    int between_next = 0;
    Slot *recording = nullptr; // the slot recorded into: a between's while it is, else slots[current]
    int given = -1; // the slot whose picture the next vsync gives (its work done); -1: none new
    // a picture read back late (its slot's pixels not recorded with its work)
    VkCommandPool late_pool = VK_NULL_HANDLE;
    VkCommandBuffer late_cmd = VK_NULL_HANDLE;
    VkFence late_fence = VK_NULL_HANDLE;

    Buffer vram, tables;
    bool native_materials = false, depth_float = false, native_history = false;
    Buffer model_buffer; // immutable, append-only vertex and morph streams
    VkDeviceSize model_used = 0;
    uint64_t model_generation = 0, model_uploads = 0, model_batches = 0, billboards = 0;
    VkDescriptorSetLayout set_layout = VK_NULL_HANDLE, table_layout = VK_NULL_HANDLE;
    VkShaderModule model_frag = VK_NULL_HANDLE;
    bool image_table = false;
    uint32_t peak_table = 0;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkSampler samplers[8] = {}; // linear 4, clamp U 2, clamp V 1
    VkPipeline fill_colour = VK_NULL_HANDLE, fill_d16 = VK_NULL_HANDLE, fill_d32 = VK_NULL_HANDLE;
    // The game's shadow the PC's way (Step::Kind::shadow): the frame's depth taken a little nearer, the volumes counted
    // against that, the frame darkened by the count; the two's images (D32 and R16 float, made at their first use and
    // made again bigger), written and read within one step, between barriers
    VkPipeline shadow_depth = VK_NULL_HANDLE, shadow_count = VK_NULL_HANDLE, shadow_apply = VK_NULL_HANDLE;
    Image shadow_depth_image, shadow_count_image;
    VkPipeline spill = VK_NULL_HANDLE, decode = VK_NULL_HANDLE, scan = VK_NULL_HANDLE, upload = VK_NULL_HANDLE,
               copy = VK_NULL_HANDLE, fxaa = VK_NULL_HANDLE;
    VkPipeline smaa_edges = VK_NULL_HANDLE, smaa_weights = VK_NULL_HANDLE, smaa_blend = VK_NULL_HANDLE;
    // SMAA's (made at its first use, shared by the slots: each picture's passes are done before the next's begin, in
    // the queue's order): its edges and weights at g->picture_side, its lookup textures and the buffer they came from
    Image smaa_edge_image, smaa_weight_image, smaa_area, smaa_search;
    Buffer smaa_lookup;
    bool smaa_tried = false;
    std::atomic<int> antialias{PORT_AA_OFF}; // (set_antialias's, from the game's thread; taken at each picture)
    // Anisotropic filtering (set_anisotropy's taps, from the game's thread; taken at each scene). Its samplers, made at
    // their first use, by taps: linear, levels linear, clamp U 2, clamp V 1. most_anisotropy: the GPU's (1: none).
    std::atomic<int> anisotropy{PORT_ANISO_OFF};
    float most_anisotropy = 1.0f;
    std::unordered_map<int, std::array<VkSampler, 4>> grazing_samplers;
    VkPipeline levels = VK_NULL_HANDLE;
    // The screen shader (set_screen's, from the game's thread: under screen_lock; taken at each picture), its passes
    // (none where the push constants cannot hold its settings), Hyllian's lines (made at its first use), and the
    // pictures it has shaded (the tape's clock)
    std::mutex screen_lock;
    int screen_shader = PORT_SCREEN_OFF;
    PortScreenLook screen_look{};
    VkPipeline screen_pipelines[PORT_SCREEN_COUNT] = {};
    VkPipeline screen_lines_pipeline = VK_NULL_HANDLE;
    Image screen_lines;
    uint64_t screen_pictures = 0;
    uint32_t push_bytes = 128; // (the pipelines' push constants: the GPU's most, up to 256)
    VkShaderModule model_vert = VK_NULL_HANDLE, model_geom = VK_NULL_HANDLE;
    bool clip_lighting = false;
    VkShaderModule draw_vert = VK_NULL_HANDLE, mesh_vert = VK_NULL_HANDLE, draw_frag = VK_NULL_HANDLE;
    std::unordered_map<std::pair<PipelineKey, VkFormat>, VkPipeline, PipelineKeyHash, PipelineKeyEq> draw_pipelines;
    Image dummy; // a 1x1 texture for draws that sample none

    std::unordered_map<uint32_t, SurfaceImages> surfaces;
    std::unordered_map<uint32_t, SurfaceDesc> surfaces_missing; // could not be made (GPU memory full): tried again
    std::unordered_map<uint32_t, Image> textures;
    // Texture images let go of, kept to be made into textures again (the game re-uploads its textures all the time,
    // and making images was the renderer thread's biggest cost: a quarter of it in the driver's allocations)
    struct {
        std::deque<Image> spare; // (oldest first)
        VkDeviceSize bytes = 0;
        uint64_t reused = 0, made = 0;
    } texture_pool;

    GsFront *front = nullptr;
    std::vector<uint8_t> mesh_strip; // (mesh_now's: the strip with its triangles marked)
    std::unique_ptr<Builder> builder;
    BuildStats counted{};
    bool count_traffic = false;
    uint64_t replay_bytes = 0, vblank_reads = 0;
    PortCensusTally traffic[PORT_CENSUS_COUNT]{};
    Scene scene;
    Scanout scanout;
    GsGpuTime *gpu_time = nullptr;
    uint64_t vblanks = 0;

    // Pictures between game frames (scn_between.h)
    int frame_rate = 30; // (as set_frame_rate last asked, at the vblank)
    Scene frame;                 // the last game frame's scene (one with mesh draws), kept to be drawn again
    uint64_t resume_vblank = 0; // previous game pose restored from a save, never drawn on its own
    MouseLeadFrame resume_lead{};
    bool replaying_load = false;
    uint64_t frame_vblank = 0;   // the vblank it came at; 0: none kept
    uint64_t frame_serial = 0;   // a number of its own for each frame kept
    uint64_t frame_interval = 0; // vblanks from the frame before's to it; 0: no frame before
    FrameUi before_ui;
    UiMotion ui_motion;          // (ui_motion_now) the kept frame's 2D pieces' way from before_ui
    uint64_t ui_motion_serial = 0; // the frame_serial it is of; 0: none made
    uint64_t ui_moved = 0;
    std::vector<ModelMotion> models_before;
    Skeletons skeletons_before; // models_before's
    std::vector<ModelLook> looks_before;
    std::vector<size_t> model_pairs;   // (model_pairs_now) the kept frame's models in models_before
    SkeletonMotion skeleton_motion;    // (likewise) and its skeletons' way from skeletons_before
    std::optional<MotionCheck> motion_check; // STA_MOTION_CHECK
    uint64_t model_pairs_serial = 0;   // the frame_serial they are of; 0: none made
    FrameMeshes before;          // the frame before's batches
    // the frame before's shadow volumes (each ShadowPass's vertices), moved toward the frame's in a picture between as
    // its meshes are: a shadow drawn where the frame has it while the body under it moves on jiggled at each frame
    ShadowHistory prisms_before;
    std::vector<std::vector<Vertex>> shadows_before;
    float between_t = 1.0f;      // the picture between being made's time (moved_matrices'): 1, the frame's own
    // ... and the turn instant mouse look gave its batches (lead_matrices'), seen from the frame's view: its shadow
    // volumes and the world's triangles VU1 placed on it (Scene::world_points) turned by it too (none: not turned)
    std::optional<MouseTurn> between_turn;
    // instant mouse look (port/include/port/mouse_lead.h): the frames' marks, as their vblanks posted them (valid 0:
    // off, or not the player's view)
    MouseLeadFrame scene_lead{}, frame_lead{}, before_lead{};
    PortWorldMove scene_world{}, frame_world{}; // where the world was: the scene's, the kept frame's
    LeadCount lead_count;
    uint64_t world_triangles_turned = 0; // (Scene::world_points': instant mouse look's)
    TurnLead turn_lead; // when instant mouse look takes the hand for a picture (lead_matrices)
    Drops frame_drops;           // what the frame (and the vblanks after it) let go of: dropped with it
    uint32_t shown = no_surface, shown_before = no_surface; // the buffer the PCRTC reads out, and the one before it
    StandIns stand_ins;
    uint64_t pictures_between = 0;
    bool filter_unit = false; // the GS's bilinear by the GPU's filter (found exact at the start: check_filter)
    // STA_SCENE_STEP_TIMES=V (developers): vblank V's steps timed on the GPU (record_steps, print_step_times)
    struct StepTimes {
        VkQueryPool pool = VK_NULL_HANDLE;
        bool armed = false;    // the scene being recorded is timed
        uint32_t written = 0;  // timestamps written: one before the steps, one after each
    } step_times;
    BetweenCount between_count;

    // Pictures at their times (scn_budget.h, scn_pull.h)
    PictureBudget budget;
    GpuQueueTime gpu_queue;
    std::deque<Slot *> in_flight; // submitted and not seen done, in order
    uint64_t serial = 0;
    struct {
        uint64_t offered = 0, made = 0, passed = 0, later_nearer = 0, none = 0, no_room = 0, game_first = 0;
    } pulled; // (the log at the end)
    BetweenRest between_rest;
    uint64_t own_left_out = 0; // vblanks' own pictures of no new game frame, left out as the renderer was behind

    // A vblank shown again (scn_repeat.h)
    LastPicture last_own; // the last vblank's own picture made, from its scene (not a picture between)
    int last_own_slot = -1;
    struct {
        uint64_t shown = 0, checked = 0, differ = 0;
    } repeats; // (the log at the end)
    struct {
        uint64_t count = 0;
        double total_ms = 0, most_ms = 0;
    } pipelines_made; // draw pipelines made at their first draw (the log at the end)
    struct {
        size_t count = 0;
        uint64_t bytes = 0;
    } textures_most; // the most textures held at a vblank (the log at the end)
};

RasterScale raster_scale() {
    return g->render_width != 0 ? RasterScale{g->render_width, g->render_height, 640, 448}
                                : RasterScale{g->scale_x, g->scale_y, 1, 1};
}

// The source and destination of ScreenFx_DrawDistort/DrawFlash keep their
// original logical addresses for pending DMA, feedback and saved GS memory.
RasterScale surface_scale(const SurfaceDesc &desc) {
    RasterScale raster = raster_scale();
    if (g->native_history && !desc.depth && desc.base == 0x15Eu * 32 && desc.width == 320 &&
        desc.psm == GS_PSMCT32 && desc.height <= 224) {
        raster.x *= 2;
        raster.y *= 2;
    }
    return raster;
}

VkExtent2D picture_storage_size() {
    return g->render_width != 0 ? VkExtent2D{g->render_width + 1, g->render_height + 1}
                                : VkExtent2D{g->picture_side, g->picture_side};
}

VkExtent2D picture_extent(const Scanout &scan) {
    if (scan.width == 0 || scan.height == 0) {
        return {};
    }
    RasterScale raster = raster_scale();
    return g->render_width != 0 ? VkExtent2D{g->render_width, g->render_height}
                                : VkExtent2D{raster.width(scan.width), raster.height(scan.height)};
}

VkRect2D raster_rect(PixelRect rect, const SurfaceImages &si) {
    const Image &image = si.image;
    const RasterScale raster = surface_scale(si.desc);
    uint32_t x0 = std::min(raster.width(rect.x), image.width);
    uint32_t y0 = std::min(raster.height(rect.y), image.height);
    uint32_t x1 = std::min(raster.width(rect.x + rect.width), image.width);
    uint32_t y1 = std::min(raster.height(rect.y + rect.height), image.height);
    return {{static_cast<int32_t>(x0), static_cast<int32_t>(y0)}, {x1 - x0, y1 - y0}};
}

const VolkDeviceTable &vt() {
    return g->vt;
}

// ---- Device ---------------------------------------------------------------------------------------
// The surface extensions the loader offers (for the window, which draws on this device): whichever the window system
// is, SDL finds its own among them
std::vector<const char *> offered_surface_extensions() {
    static const char *const wanted[] = {"VK_KHR_surface",         "VK_KHR_xlib_surface",  "VK_KHR_xcb_surface",
                                         "VK_KHR_wayland_surface", "VK_KHR_win32_surface", "VK_EXT_metal_surface"};
    std::vector<const char *> found;
    uint32_t count = 0;

    if (vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr) != VK_SUCCESS) {
        return found;
    }
    std::vector<VkExtensionProperties> offered(count);
    if (vkEnumerateInstanceExtensionProperties(nullptr, &count, offered.data()) != VK_SUCCESS) {
        return found;
    }
    for (const char *name : wanted) {
        for (uint32_t i = 0; i < count; i++) {
            if (std::strcmp(offered[i].extensionName, name) == 0) {
                found.push_back(name);
                break;
            }
        }
    }
    if (found.empty() || std::strcmp(found[0], "VK_KHR_surface") != 0) {
        found.clear(); // (a platform's surface without VK_KHR_surface is no use)
    }
    return found;
}

bool create_instance() {
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};

    if (!check(volkInitialize(), "loading Vulkan")) {
        return false;
    }
    std::vector<const char *> extensions = offered_surface_extensions();
    if (volkGetInstanceVersion() < VK_API_VERSION_1_3) {
        std::fprintf(stderr, "[port] scene renderer: Vulkan 1.3 is needed\n");
        return false;
    }
    app.pApplicationName = "citadel";
    app.apiVersion = VK_API_VERSION_1_3;
    info.pApplicationInfo = &app;
    info.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
    info.ppEnabledExtensionNames = extensions.data();
    if (!check(vkCreateInstance(&info, nullptr, &g->instance), "vkCreateInstance")) {
        return false;
    }
    g->surface_extensions = !extensions.empty();
    volkLoadInstanceOnly(g->instance);
    return true;
}

// A Vulkan 1.3 device with graphics and the features the draws need; a discrete GPU first
bool pick_device() {
    VkPhysicalDevice devices[16];
    uint32_t count = 16;
    int best_score = -1;

    if (vkEnumeratePhysicalDevices(g->instance, &count, devices) < 0 || count == 0) {
        std::fprintf(stderr, "[port] scene renderer: no Vulkan device\n");
        return false;
    }
    for (uint32_t i = 0; i < count; i++) {
        VkPhysicalDeviceProperties props;
        VkPhysicalDeviceFeatures features;
        VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
        VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        VkQueueFamilyProperties families[16];
        uint32_t family_count = 16;

        vkGetPhysicalDeviceProperties(devices[i], &props);
        vkGetPhysicalDeviceFeatures(devices[i], &features);
        f2.pNext = &f13;
        vkGetPhysicalDeviceFeatures2(devices[i], &f2);
        if (props.apiVersion < VK_API_VERSION_1_3 || !f13.dynamicRendering || !f13.shaderDemoteToHelperInvocation ||
            !features.dualSrcBlend || !features.depthClamp || !features.fragmentStoresAndAtomics ||
            !features.shaderClipDistance) {
            continue;
        }
        vkGetPhysicalDeviceQueueFamilyProperties(devices[i], &family_count, families);
        for (uint32_t f = 0; f < family_count; f++) {
            uint32_t need = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
            if ((families[f].queueFlags & need) != need) {
                continue;
            }
            int score = props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU     ? 3
                        : props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2
                                                                                     : 1;
            if (score > best_score) {
                best_score = score;
                g->physical = devices[i];
                const auto &limits = props.limits;
                g->image_table = g->native_materials && !std::getenv("STA_MODEL_TABLE_FALLBACK") &&
                    features.shaderSampledImageArrayDynamicIndexing &&
                    limits.maxPerStageDescriptorSamplers >= table_size + 3 &&
                    limits.maxPerStageDescriptorSampledImages >= table_size + 3 &&
                    limits.maxDescriptorSetSamplers >= table_size + 3 &&
                    limits.maxDescriptorSetSampledImages >= table_size + 3 &&
                    limits.maxPerStageResources >= table_size + 11;
                g->family = f;
                g->timestamp_bits = families[f].timestampValidBits;
                g->timestamp_ns = static_cast<double>(props.limits.timestampPeriod);
            }
            break;
        }
    }
    if (best_score < 0) {
        std::fprintf(stderr, "[port] scene renderer: no Vulkan 1.3 device with dynamic rendering, dual-source "
                             "blending, depth clamp and clip distances\n");
        return false;
    }
    vkGetPhysicalDeviceMemoryProperties(g->physical, &g->memory_props);
    return true;
}

bool device_offers(const char *name) {
    uint32_t count = 0;

    if (vkEnumerateDeviceExtensionProperties(g->physical, nullptr, &count, nullptr) != VK_SUCCESS) {
        return false;
    }
    std::vector<VkExtensionProperties> offered(count);
    if (vkEnumerateDeviceExtensionProperties(g->physical, nullptr, &count, offered.data()) != VK_SUCCESS) {
        return false;
    }
    for (const VkExtensionProperties &e : offered) {
        if (std::strcmp(e.extensionName, name) == 0) {
            return true;
        }
    }
    return false;
}

bool create_device() {
    float priority = 1.0f;
    VkDeviceQueueCreateInfo queue{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    VkDeviceCreateInfo info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    VkPhysicalDeviceProperties props;
    const char *calibrated = gs_gpu_time_extension(g->physical);
    std::vector<const char *> extensions;

    queue.queueFamilyIndex = g->family;
    queue.queueCount = 1;
    queue.pQueuePriorities = &priority;
    f13.dynamicRendering = VK_TRUE;
    f13.shaderDemoteToHelperInvocation = VK_TRUE; // (discard, as glslang makes it for Vulkan 1.3)
    f2.features.shaderSampledImageArrayDynamicIndexing = g->image_table;
    f2.features.dualSrcBlend = VK_TRUE;
    f2.features.fragmentStoresAndAtomics = VK_TRUE; // (the fill's shader sees the GS's memory as writable)
    f2.features.depthClamp = VK_TRUE;
    f2.features.shaderClipDistance = VK_TRUE; // (the meshes' clipping: scn_mesh.vert)
    {
        VkPhysicalDeviceFeatures offered;
        vkGetPhysicalDeviceFeatures(g->physical, &offered);
        f2.features.geometryShader = offered.geometryShader;
        g->clip_lighting = offered.geometryShader != 0;
        f2.features.samplerAnisotropy = offered.samplerAnisotropy; // (anisotropic filtering, where the GPU has it)
    }
    f2.pNext = &f13;
    info.pNext = &f2;
    info.queueCreateInfoCount = 1;
    info.pQueueCreateInfos = &queue;
    if (calibrated != nullptr) {
        extensions.push_back(calibrated);
    }
    g->swapchain = g->surface_extensions && device_offers(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
    if (g->swapchain) {
        extensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
    }
    info.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
    info.ppEnabledExtensionNames = extensions.data();
    if (!check(vkCreateDevice(g->physical, &info, nullptr, &g->device), "vkCreateDevice")) {
        return false;
    }
    volkLoadDeviceTable(&g->vt, g->device);
    vt().vkGetDeviceQueue(g->device, g->family, 0, &g->queue);
    vkGetPhysicalDeviceProperties(g->physical, &props);
    g->most_anisotropy = f2.features.samplerAnisotropy ? std::max(props.limits.maxSamplerAnisotropy, 1.0f) : 1.0f;
    g->push_bytes = std::clamp(props.limits.maxPushConstantsSize, 128u, 256u);
    if (g->render_width != 0) {
        std::fprintf(stderr, "[port] scene renderer on %s, at %ux%u\n", props.deviceName,
                     g->render_width, g->render_height);
    } else {
        std::fprintf(stderr, "[port] scene renderer on %s, at %ux the GS's size across, %ux down\n", props.deviceName,
                     g->scale_x, g->scale_y);
    }
    g->gpu_time = gs_gpu_time_create(&g->vt, g->physical, g->device, g->family, slot_count, calibrated, "GPU scene");
    return true;
}

bool find_memory(uint32_t type_bits, VkMemoryPropertyFlags want, uint32_t &index) {
    for (uint32_t i = 0; i < g->memory_props.memoryTypeCount; i++) {
        if ((type_bits & (1u << i)) && (g->memory_props.memoryTypes[i].propertyFlags & want) == want) {
            index = i;
            return true;
        }
    }
    return false;
}

enum class Host { none, writes, reads };

bool create_buffer(Buffer &b, VkDeviceSize size, VkBufferUsageFlags usage, Host host) {
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    VkMemoryRequirements req;
    VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    VkMemoryPropertyFlags want = host == Host::none     ? VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT
                                 : host == Host::writes ? VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                              VK_MEMORY_PROPERTY_HOST_COHERENT_BIT
                                                        : VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                              VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                                                              VK_MEMORY_PROPERTY_HOST_CACHED_BIT;

    info.size = size;
    info.usage = usage;
    if (!check(vt().vkCreateBuffer(g->device, &info, nullptr, &b.buffer), "vkCreateBuffer")) {
        return false;
    }
    vt().vkGetBufferMemoryRequirements(g->device, b.buffer, &req);
    alloc.allocationSize = req.size;
    if (!find_memory(req.memoryTypeBits, want, alloc.memoryTypeIndex) &&
        (host != Host::reads || !find_memory(req.memoryTypeBits,
                                             VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                             alloc.memoryTypeIndex))) {
        std::fprintf(stderr, "[port] scene renderer: no memory for a buffer\n");
        return false;
    }
    if (!check(vt().vkAllocateMemory(g->device, &alloc, nullptr, &b.memory), "vkAllocateMemory") ||
        !check(vt().vkBindBufferMemory(g->device, b.buffer, b.memory, 0), "vkBindBufferMemory")) {
        return false;
    }
    if (host != Host::none &&
        !check(vt().vkMapMemory(g->device, b.memory, 0, VK_WHOLE_SIZE, 0, &b.mapped), "vkMapMemory")) {
        return false;
    }
    b.size = size;
    return true;
}

void destroy_buffer(Buffer &b) {
    if (b.buffer != VK_NULL_HANDLE) {
        vt().vkDestroyBuffer(g->device, b.buffer, nullptr);
    }
    if (b.memory != VK_NULL_HANDLE) {
        vt().vkFreeMemory(g->device, b.memory, nullptr);
    }
    b = Buffer();
}

// The levels a width x height texture has down to 1 x 1, itself counted (Holyland's mip_chain_levels)
uint32_t levels_down_to_one(uint32_t width, uint32_t height) {
    uint32_t levels = 1;
    while (width > 1 || height > 1) {
        width = std::max(width / 2, 1u);
        height = std::max(height / 2, 1u);
        levels++;
    }
    return levels;
}

bool create_image(Image &im, uint32_t width, uint32_t height, VkFormat format, VkImageUsageFlags usage,
                  uint32_t levels = 1) {
    VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    VkMemoryRequirements req;
    VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    bool depth = format == VK_FORMAT_D16_UNORM || format == VK_FORMAT_D32_SFLOAT;

    info.imageType = VK_IMAGE_TYPE_2D;
    info.format = format;
    info.extent = {width, height, 1};
    levels = std::clamp(levels, 1u, std::min(most_levels, levels_down_to_one(width, height)));
    info.mipLevels = levels;
    info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT;
    info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = usage;
    info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (!check(vt().vkCreateImage(g->device, &info, nullptr, &im.image), "vkCreateImage")) {
        return false;
    }
    vt().vkGetImageMemoryRequirements(g->device, im.image, &req);
    alloc.allocationSize = req.size;
    if (!find_memory(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, alloc.memoryTypeIndex) ||
        !check(vt().vkAllocateMemory(g->device, &alloc, nullptr, &im.memory), "vkAllocateMemory") ||
        !check(vt().vkBindImageMemory(g->device, im.image, im.memory, 0), "vkBindImageMemory")) {
        return false;
    }
    im.width = width;
    im.height = height;
    im.format = format;
    im.usage = usage;
    im.depth = depth;
    im.levels = levels;
    const VkImageUsageFlags viewed = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT |
                                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    if ((usage & viewed) == 0) {
        return true; // (copied to and from only: no view)
    }
    view.image = im.image;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.format = format;
    view.subresourceRange = {static_cast<VkImageAspectFlags>(depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT),
                             0, levels, 0, 1};
    if (!check(vt().vkCreateImageView(g->device, &view, nullptr, &im.view), "vkCreateImageView")) {
        return false;
    }
    for (uint32_t i = 0; levels > 1 && i < levels; i++) {
        view.subresourceRange.baseMipLevel = i;
        view.subresourceRange.levelCount = 1;
        if (!check(vt().vkCreateImageView(g->device, &view, nullptr, &im.level_views[i]), "vkCreateImageView")) {
            return false;
        }
    }
    return true;
}

void destroy_image(Image &im) {
    if (im.view != VK_NULL_HANDLE) {
        vt().vkDestroyImageView(g->device, im.view, nullptr);
    }
    for (VkImageView v : im.level_views) {
        if (v != VK_NULL_HANDLE) {
            vt().vkDestroyImageView(g->device, v, nullptr);
        }
    }
    if (im.image != VK_NULL_HANDLE) {
        vt().vkDestroyImage(g->device, im.image, nullptr);
    }
    if (im.memory != VK_NULL_HANDLE) {
        vt().vkFreeMemory(g->device, im.memory, nullptr);
    }
    im = Image();
}

// The slot recorded into
Slot &rec() {
    return *g->recording;
}

VkCommandBuffer cmd() {
    return rec().cmd;
}

// Everything before done (and its writes seen) before anything after: the steps' own order
void barrier() {
    VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};

    b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    vt().vkCmdPipelineBarrier(cmd(), VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &b,
                              0, nullptr, 0, nullptr);
}

// One colour image's layout changed, the work before (src) done before the work after (dst)
void image_barrier(VkCommandBuffer c, VkImage image, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags src,
                   VkAccessFlags src_access, VkPipelineStageFlags dst, VkAccessFlags dst_access) {
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};

    b.srcAccessMask = src_access;
    b.dstAccessMask = dst_access;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vt().vkCmdPipelineBarrier(c, src, dst, 0, 0, nullptr, 0, nullptr, 1, &b);
}

// A buffer's transfer writes seen by the CPU once the fence is waited for
void to_host(VkCommandBuffer c) {
    VkMemoryBarrier b{VK_STRUCTURE_TYPE_MEMORY_BARRIER};

    b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vt().vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &b, 0, nullptr, 0,
                              nullptr);
}

// width x height of image (general layout, or transfer source) into a buffer, packed
void copy_to_buffer(VkCommandBuffer c, const Image &image, VkImageLayout layout, uint32_t width, uint32_t height,
                    VkBuffer buffer) {
    VkBufferImageCopy region{};

    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {width, height, 1};
    vt().vkCmdCopyImageToBuffer(c, image.image, layout, buffer, 1, &region);
}

// A new image to the general layout (cleared: a surface starts as zeros, as the GS's memory is taken to)
void to_general(const Image &im, bool clear) {
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    VkImageSubresourceRange range = {
        static_cast<VkImageAspectFlags>(im.depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT), 0,
        VK_REMAINING_MIP_LEVELS, 0, 1};

    b.srcAccessMask = 0;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = im.image;
    b.subresourceRange = range;
    vt().vkCmdPipelineBarrier(cmd(), VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0,
                              nullptr, 0, nullptr, 1, &b);
    if (!clear) {
        return;
    }
    if (im.depth) {
        VkClearDepthStencilValue v{0.0f, 0};
        vt().vkCmdClearDepthStencilImage(cmd(), im.image, VK_IMAGE_LAYOUT_GENERAL, &v, 1, &range);
    } else {
        VkClearColorValue v{};
        vt().vkCmdClearColorImage(cmd(), im.image, VK_IMAGE_LAYOUT_GENERAL, &v, 1, &range);
    }
}

// ---- Pipelines ------------------------------------------------------------------------------------
VkShaderModule module(const uint32_t *code, size_t bytes) {
    VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    VkShaderModule m = VK_NULL_HANDLE;

    info.codeSize = bytes;
    info.pCode = code;
    check(vt().vkCreateShaderModule(g->device, &info, nullptr, &m), "vkCreateShaderModule");
    return m;
}

bool create_layout() {
    VkDescriptorSetLayoutBinding b[10] = {};
    const VkDescriptorType types[10] = {
        VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,         VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,         VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,         VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,          VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER};
    VkDescriptorSetLayoutCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    VkPushConstantRange push{VK_SHADER_STAGE_ALL, 0, g->push_bytes};
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};

    for (uint32_t i = 0; i < 10; i++) {
        b[i].binding = i;
        b[i].descriptorType = types[i];
        b[i].descriptorCount = 1;
        b[i].stageFlags = VK_SHADER_STAGE_ALL;
    }
    info.bindingCount = 10;
    info.pBindings = b;
    if (!check(vt().vkCreateDescriptorSetLayout(g->device, &info, nullptr, &g->set_layout),
               "vkCreateDescriptorSetLayout")) {
        return false;
    }
    if (g->image_table) {
        VkDescriptorSetLayoutBinding images{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, table_size,
                                            VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
        info.bindingCount = 1;
        info.pBindings = &images;
        if (!check(vt().vkCreateDescriptorSetLayout(g->device, &info, nullptr, &g->table_layout),
                   "model texture layout")) {
            return false;
        }
    }
    VkDescriptorSetLayout layouts[] = {g->set_layout, g->table_layout};
    pl.setLayoutCount = g->table_layout ? 2 : 1;
    pl.pSetLayouts = layouts;
    pl.pushConstantRangeCount = 1;
    pl.pPushConstantRanges = &push;
    return check(vt().vkCreatePipelineLayout(g->device, &pl, nullptr, &g->layout), "vkCreatePipelineLayout");
}

VkPipeline compute_pipeline(const uint32_t *code, size_t bytes) {
    VkComputePipelineCreateInfo info{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    VkPipeline p = VK_NULL_HANDLE;
    VkShaderModule m = module(code, bytes);

    info.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    info.stage.module = m;
    info.stage.pName = "main";
    info.layout = g->layout;
    check(vt().vkCreateComputePipelines(g->device, VK_NULL_HANDLE, 1, &info, nullptr, &p), "vkCreateComputePipelines");
    vt().vkDestroyShaderModule(g->device, m, nullptr);
    return p;
}

// A graphics pipeline: the draws' (key) or a fill's (fill: no vertices, the colour or depth written whole)
VkPipeline graphics_pipeline(VkShaderModule vert, VkShaderModule frag, const PipelineKey &key, VkFormat depth_format,
                             bool has_colour, bool vertices) {
    VkPipelineShaderStageCreateInfo stages[3] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
                                                 {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
                                                 {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
    VkVertexInputBindingDescription binding{0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription attrs[3] = {{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},
                                                  {1, 0, VK_FORMAT_R8G8B8A8_UINT, 12},
                                                  {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 16}};
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    VkPipelineColorBlendAttachmentState att{};
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    VkFormat colour = colour_format;
    VkPipeline p = VK_NULL_HANDLE;

    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vert;
    stages[0].pName = "main";
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = frag;
    stages[1].pName = "main";
    if (vertices) {
        vi.vertexBindingDescriptionCount = 1;
        vi.pVertexBindingDescriptions = &binding;
        vi.vertexAttributeDescriptionCount = 3;
        vi.pVertexAttributeDescriptions = attrs;
    }
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    vp.viewportCount = 1;
    vp.scissorCount = 1;
    rs.depthClampEnable = VK_TRUE;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.lineWidth = 1.0f;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    ds.depthTestEnable = key.depth_test ? VK_TRUE : VK_FALSE;
    ds.depthWriteEnable = key.depth_write ? VK_TRUE : VK_FALSE;
    ds.depthCompareOp = key.depth_compare == 3   ? VK_COMPARE_OP_GREATER
                        : key.depth_compare == 2 ? VK_COMPARE_OP_GREATER_OR_EQUAL
                        : key.depth_compare == 0 ? VK_COMPARE_OP_NEVER
                                                 : VK_COMPARE_OP_ALWAYS;
    if (key.blend.enable) {
        static const VkBlendFactor dest[] = {VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_SRC1_ALPHA,
                                             VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA};
        static const VkBlendOp ops[] = {VK_BLEND_OP_ADD, VK_BLEND_OP_SUBTRACT, VK_BLEND_OP_REVERSE_SUBTRACT};
        att.blendEnable = VK_TRUE;
        att.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
        att.dstColorBlendFactor = dest[static_cast<int>(key.blend.dest)];
        att.colorBlendOp = ops[static_cast<int>(key.blend.op)];
        att.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        att.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        att.alphaBlendOp = VK_BLEND_OP_ADD;
    }
    att.colorWriteMask = key.colour_mask;
    cb.attachmentCount = has_colour ? 1 : 0;
    cb.pAttachments = &att;
    dy.dynamicStateCount = 2;
    dy.pDynamicStates = dyn;
    rendering.colorAttachmentCount = has_colour ? 1 : 0;
    rendering.pColorAttachmentFormats = &colour;
    rendering.depthAttachmentFormat = depth_format;
    info.pNext = &rendering;
    info.stageCount = 2;
    if (key.clip_lighting && g->model_geom) {
        stages[2].stage = VK_SHADER_STAGE_GEOMETRY_BIT;
        stages[2].module = g->model_geom;
        stages[2].pName = "main";
        ++info.stageCount;
    }
    info.pStages = stages;
    info.pVertexInputState = &vi;
    info.pInputAssemblyState = &ia;
    info.pViewportState = &vp;
    info.pRasterizationState = &rs;
    info.pMultisampleState = &ms;
    info.pDepthStencilState = &ds;
    info.pColorBlendState = &cb;
    info.pDynamicState = &dy;
    info.layout = g->layout;
    check(vt().vkCreateGraphicsPipelines(g->device, VK_NULL_HANDLE, 1, &info, nullptr, &p),
          "vkCreateGraphicsPipelines");
    return p;
}

VkPipeline draw_pipeline(const PipelineKey &key, VkFormat depth_format) {
    auto k = std::make_pair(key, depth_format);
    auto it = g->draw_pipelines.find(k);

    if (it != g->draw_pipelines.end()) {
        return it->second;
    }
    double begun = port_wall_seconds();
    VkShaderModule vert = key.model ? g->model_vert : key.mesh ? g->mesh_vert : g->draw_vert;
    VkPipeline p = graphics_pipeline(vert, key.indexed ? g->model_frag : g->draw_frag, key, depth_format,
                                     true, !key.model);
    double ms = (port_wall_seconds() - begun) * 1e3;
    g->pipelines_made.count++;
    g->pipelines_made.total_ms += ms;
    g->pipelines_made.most_ms = std::max(g->pipelines_made.most_ms, ms);
    g->draw_pipelines.emplace(k, p);
    return p;
}

constexpr VkFormat shadow_count_format = VK_FORMAT_R16_SFLOAT, shadow_depth_format = VK_FORMAT_D32_SFLOAT;
enum class ShadowPart { depth, count, apply };

// A shadow step's pipelines (Step::Kind::shadow): the frame's depth written a little nearer; the volumes counted against
// it into the count's image, one plus one; the frame darkened by the count, the colour moved toward the shadow's tint by
// alpha, its alpha kept (the first and the last without vertices: scn_fill.vert's rectangle)
VkPipeline shadow_pipeline(VkShaderModule vert, VkShaderModule frag, ShadowPart part) {
    const bool counting = part == ShadowPart::count, writes_depth = part == ShadowPart::depth;
    VkPipelineShaderStageCreateInfo stages[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO},
                                                 {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
    VkVertexInputBindingDescription binding{0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription attrs[2] = {{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},
                                                  {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 16}};
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    VkPipelineColorBlendAttachmentState att{};
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    VkFormat colour = counting ? shadow_count_format : colour_format;
    VkPipeline p = VK_NULL_HANDLE;

    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vert;
    stages[0].pName = "main";
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = frag;
    stages[1].pName = "main";
    if (counting) {
        vi.vertexBindingDescriptionCount = 1;
        vi.pVertexBindingDescriptions = &binding;
        vi.vertexAttributeDescriptionCount = 2;
        vi.pVertexAttributeDescriptions = attrs;
    }
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    vp.viewportCount = 1;
    vp.scissorCount = 1;
    rs.depthClampEnable = VK_TRUE;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.lineWidth = 1.0f;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    ds.depthTestEnable = part != ShadowPart::apply ? VK_TRUE : VK_FALSE;
    ds.depthWriteEnable = writes_depth ? VK_TRUE : VK_FALSE;
    ds.depthCompareOp = writes_depth ? VK_COMPARE_OP_ALWAYS
                                     : VK_COMPARE_OP_LESS; // (the faces behind the frame's depth: scn_shadow.h)
    att.blendEnable = VK_TRUE;
    if (counting) {
        att.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
        att.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
        att.colorWriteMask = VK_COLOR_COMPONENT_R_BIT;
    } else {
        att.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        att.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        att.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
    }
    att.colorBlendOp = VK_BLEND_OP_ADD;
    att.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
    att.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    att.alphaBlendOp = VK_BLEND_OP_ADD;
    cb.attachmentCount = writes_depth ? 0 : 1;
    cb.pAttachments = &att;
    dy.dynamicStateCount = 2;
    dy.pDynamicStates = dyn;
    rendering.colorAttachmentCount = cb.attachmentCount;
    rendering.pColorAttachmentFormats = &colour;
    rendering.depthAttachmentFormat = part != ShadowPart::apply ? shadow_depth_format : VK_FORMAT_UNDEFINED;
    info.pNext = &rendering;
    info.stageCount = 2;
    info.pStages = stages;
    info.pVertexInputState = &vi;
    info.pInputAssemblyState = &ia;
    info.pViewportState = &vp;
    info.pRasterizationState = &rs;
    info.pMultisampleState = &ms;
    info.pDepthStencilState = &ds;
    info.pColorBlendState = &cb;
    info.pDynamicState = &dy;
    info.layout = g->layout;
    check(vt().vkCreateGraphicsPipelines(g->device, VK_NULL_HANDLE, 1, &info, nullptr, &p),
          "vkCreateGraphicsPipelines (shadow)");
    return p;
}

bool create_shadow_pipelines() {
    VkShaderModule depth_frag = module(scn_shadow_depth_frag_spv, sizeof(scn_shadow_depth_frag_spv));
    VkShaderModule count_vert = module(scn_shadow_count_vert_spv, sizeof(scn_shadow_count_vert_spv));
    VkShaderModule count_frag = module(scn_shadow_count_frag_spv, sizeof(scn_shadow_count_frag_spv));
    VkShaderModule fill_vert = module(scn_fill_vert_spv, sizeof(scn_fill_vert_spv));
    VkShaderModule apply_frag = module(scn_shadow_apply_frag_spv, sizeof(scn_shadow_apply_frag_spv));

    g->shadow_depth = shadow_pipeline(fill_vert, depth_frag, ShadowPart::depth);
    g->shadow_count = shadow_pipeline(count_vert, count_frag, ShadowPart::count);
    g->shadow_apply = shadow_pipeline(fill_vert, apply_frag, ShadowPart::apply);
    for (VkShaderModule m : {depth_frag, count_vert, count_frag, fill_vert, apply_frag}) {
        vt().vkDestroyShaderModule(g->device, m, nullptr);
    }
    return g->shadow_depth && g->shadow_count && g->shadow_apply;
}

bool create_pipelines() {
    VkShaderModule fill_vert = module(scn_fill_vert_spv, sizeof(scn_fill_vert_spv));
    VkShaderModule fill_frag = module(scn_fill_frag_spv, sizeof(scn_fill_frag_spv));
    PipelineKey colour_fill, depth_fill;

    g->draw_vert = module(scn_draw_vert_spv, sizeof(scn_draw_vert_spv));
    if (g->table_layout) {
        g->model_frag = module(scn_model_frag_spv, sizeof(scn_model_frag_spv));
        if (!g->model_frag) return false;
    }
    if (g->clip_lighting) {
        g->model_geom = module(scn_model_geom_spv, sizeof(scn_model_geom_spv));
        if (!g->model_geom) return false;
    }
    g->model_vert = module(scn_model_vert_spv, sizeof(scn_model_vert_spv));
    g->mesh_vert = module(scn_mesh_vert_spv, sizeof(scn_mesh_vert_spv));
    g->draw_frag = module(scn_draw_frag_spv, sizeof(scn_draw_frag_spv));
    colour_fill.colour_mask = 0xF;
    depth_fill.depth_test = true;
    depth_fill.depth_write = true;
    depth_fill.depth_compare = 1;
    g->fill_colour = graphics_pipeline(fill_vert, fill_frag, colour_fill, VK_FORMAT_UNDEFINED, true, false);
    g->fill_d16 = graphics_pipeline(fill_vert, fill_frag, depth_fill, VK_FORMAT_D16_UNORM, false, false);
    g->fill_d32 = graphics_pipeline(fill_vert, fill_frag, depth_fill, VK_FORMAT_D32_SFLOAT, false, false);
    vt().vkDestroyShaderModule(g->device, fill_vert, nullptr);
    vt().vkDestroyShaderModule(g->device, fill_frag, nullptr);
    g->spill = compute_pipeline(scn_spill_comp_spv, sizeof(scn_spill_comp_spv));
    g->decode = compute_pipeline(scn_decode_comp_spv, sizeof(scn_decode_comp_spv));
    g->scan = compute_pipeline(scn_scan_comp_spv, sizeof(scn_scan_comp_spv));
    g->upload = compute_pipeline(upload_spv, sizeof(upload_spv));
    g->copy = compute_pipeline(copy_spv, sizeof(copy_spv));
    g->fxaa = compute_pipeline(scn_fxaa_comp_spv, sizeof(scn_fxaa_comp_spv));
    g->levels = compute_pipeline(scn_levels_comp_spv, sizeof(scn_levels_comp_spv));
    if (g->push_bytes >= sizeof(PortScreenConstants)) { // (else no screen shaders: said when one is chosen)
        const struct {
            int shader;
            const uint32_t *code;
            size_t bytes;
        } screens[] = {
            {PORT_SCREEN_SCANLINES, scn_screen_scanlines_comp_spv, sizeof(scn_screen_scanlines_comp_spv)},
            {PORT_SCREEN_CRT, scn_screen_crt_comp_spv, sizeof(scn_screen_crt_comp_spv)},
            {PORT_SCREEN_CRT_CURVED, scn_screen_crt_curved_comp_spv, sizeof(scn_screen_crt_curved_comp_spv)},
            {PORT_SCREEN_CRT_HYLLIAN, scn_screen_hyllian_comp_spv, sizeof(scn_screen_hyllian_comp_spv)},
            {PORT_SCREEN_RETRO, scn_screen_retro_comp_spv, sizeof(scn_screen_retro_comp_spv)},
        };
        for (const auto &sc : screens) {
            g->screen_pipelines[sc.shader] = compute_pipeline(sc.code, sc.bytes);
        }
        g->screen_lines_pipeline =
            compute_pipeline(scn_screen_hyllian_lines_comp_spv, sizeof(scn_screen_hyllian_lines_comp_spv));
    }
    g->smaa_edges = compute_pipeline(scn_smaa_edges_comp_spv, sizeof(scn_smaa_edges_comp_spv));
    g->smaa_weights = compute_pipeline(scn_smaa_weights_comp_spv, sizeof(scn_smaa_weights_comp_spv));
    g->smaa_blend = compute_pipeline(scn_smaa_blend_comp_spv, sizeof(scn_smaa_blend_comp_spv));
    if (!create_shadow_pipelines()) {
        return false;
    }
    return g->fill_colour && g->fill_d16 && g->fill_d32 && g->spill && g->decode && g->scan && g->upload && g->copy &&
           g->fxaa && g->levels && g->smaa_edges && g->smaa_weights && g->smaa_blend &&
           g->draw_vert && g->mesh_vert && g->model_vert && g->draw_frag;
}

bool create_samplers() {
    for (int i = 0; i < 8; i++) {
        VkSamplerCreateInfo info{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        VkFilter f = (i & 4) ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;

        info.magFilter = info.minFilter = f;
        info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        info.addressModeU = (i & 2) ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_REPEAT;
        info.addressModeV = (i & 1) ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_REPEAT;
        info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        info.maxLod = 0.0f;
        if (!check(vt().vkCreateSampler(g->device, &info, nullptr, &g->samplers[i]), "vkCreateSampler")) {
            return false;
        }
    }
    return true;
}

// The samplers anisotropic filtering reads the 3D's textures with (grazing reads), for taps (2 to 16): made at their
// first use, kept to close; the GPU's most where it has fewer. Indexed as the draws' (clamp U 2, clamp V 1). nullptr
// where one could not be made.
const std::array<VkSampler, 4> *grazing_samplers(int taps) {
    auto it = g->grazing_samplers.find(taps);
    if (it != g->grazing_samplers.end()) {
        return &it->second;
    }
    std::array<VkSampler, 4> made{};
    for (int i = 0; i < 4; i++) {
        VkSamplerCreateInfo info{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        info.magFilter = info.minFilter = VK_FILTER_LINEAR;
        info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
        info.addressModeU = (i & 2) ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_REPEAT;
        info.addressModeV = (i & 1) ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_REPEAT;
        info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        info.anisotropyEnable = g->most_anisotropy > 1.0f ? VK_TRUE : VK_FALSE;
        info.maxAnisotropy = std::min(static_cast<float>(taps), g->most_anisotropy);
        info.maxLod = VK_LOD_CLAMP_NONE;
        if (!check(vt().vkCreateSampler(g->device, &info, nullptr, &made[static_cast<size_t>(i)]),
                   "vkCreateSampler")) {
            for (VkSampler sm : made) {
                if (sm != VK_NULL_HANDLE) {
                    vt().vkDestroySampler(g->device, sm, nullptr);
                }
            }
            return nullptr;
        }
    }
    return &g->grazing_samplers.emplace(taps, made).first->second;
}

// The anisotropic filtering's taps now: 1 none
int grazing_taps() {
    int taps = g->anisotropy.load(std::memory_order_relaxed);
    return taps > PORT_ANISO_OFF ? taps : PORT_ANISO_OFF;
}

// ---- Descriptor sets ------------------------------------------------------------------------------
struct SetWrites {
    VkDescriptorBufferInfo buffers[6] = {};
    bool has_buffer[6] = {};
    VkDescriptorImageInfo images[4] = {}; // bindings 6 to 9: 8 the storage image, the others sampled
    bool has_image[4] = {};

    void buffer(int binding, VkBuffer b, VkDeviceSize offset, VkDeviceSize range) {
        buffers[binding] = {b, offset, range};
        has_buffer[binding] = true;
    }
    void sampled(int binding, VkImageView view, VkSampler sampler) {
        images[binding - 6] = {sampler, view, VK_IMAGE_LAYOUT_GENERAL};
        has_image[binding - 6] = true;
    }
    void storage(VkImageView view) {
        images[2] = {VK_NULL_HANDLE, view, VK_IMAGE_LAYOUT_GENERAL};
        has_image[2] = true;
    }
};

// How many sets a pool holds: STA_SCENE_SETS_PER_POOL=N (developers) makes them small, so that a check fills them
uint32_t sets_a_pool() {
    static const uint32_t sets = [] {
        const char *asked = std::getenv("STA_SCENE_SETS_PER_POOL");
        const long n = asked != nullptr ? std::strtol(asked, nullptr, 10) : 0;
        return n > 0 && n < static_cast<long>(sets_per_pool) ? static_cast<uint32_t>(n) : sets_per_pool;
    }();
    return sets;
}

bool SetPools::add() {
    const uint32_t sets = sets_a_pool();
    const VkDescriptorPoolSize sizes[3] = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, sets * 6},
                                           {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, sets * 3 + table_size * 4},
                                           {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, sets}};
    VkDescriptorPoolCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    VkDescriptorPool pool = VK_NULL_HANDLE;

    info.maxSets = sets;
    info.poolSizeCount = 3;
    info.pPoolSizes = sizes;
    if (!check(vt().vkCreateDescriptorPool(g->device, &info, nullptr, &pool), "vkCreateDescriptorPool")) {
        return false;
    }
    pools_.push_back(pool);
    if (pools_.size() == 2 && sets == sets_per_pool) {
        std::fprintf(stderr, "[port] scene renderer: a picture of more than %u draws with textures of their own\n", sets);
    }
    return true;
}

VkDescriptorSet SetPools::allocate(VkDescriptorSetLayout layout) {
    VkDescriptorSetAllocateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    VkResult result = VK_ERROR_OUT_OF_POOL_MEMORY;

    info.descriptorSetCount = 1;
    info.pSetLayouts = &layout;
    for (bool just_made = false;;) {
        if (current_ == pools_.size()) {
            if (just_made || !add()) {
                break; // (not even a new pool holds one)
            }
            just_made = true;
        }
        VkDescriptorSet set = VK_NULL_HANDLE;
        info.descriptorPool = pools_[current_];
        result = vt().vkAllocateDescriptorSets(g->device, &info, &set);
        if (result == VK_SUCCESS) {
            return set;
        }
        if (result != VK_ERROR_OUT_OF_POOL_MEMORY && result != VK_ERROR_FRAGMENTED_POOL) {
            break;
        }
        current_++;
    }
    check(result, "vkAllocateDescriptorSets");
    std::fprintf(stderr, "[port] scene renderer: no room for a draw's textures; Citadel stops\n");
    std::fflush(stderr);
    std::_Exit(3);
}

bool SetPools::reset() {
    for (size_t i = 0; i < pools_.size() && i <= current_; i++) {
        if (!check(vt().vkResetDescriptorPool(g->device, pools_[i], 0), "vkResetDescriptorPool")) {
            return false;
        }
    }
    current_ = 0;
    return true;
}

void SetPools::destroy() {
    for (VkDescriptorPool pool : pools_) {
        vt().vkDestroyDescriptorPool(g->device, pool, nullptr);
    }
    pools_.clear();
    current_ = 0;
}

VkDescriptorSet make_set(const SetWrites &w) {
    const VkDescriptorSet set = rec().sets.allocate(g->set_layout);
    VkWriteDescriptorSet writes[10];
    uint32_t n = 0;

    for (int i = 0; i < 6; i++) {
        if (w.has_buffer[i]) {
            writes[n] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            writes[n].dstSet = set;
            writes[n].dstBinding = static_cast<uint32_t>(i);
            writes[n].descriptorCount = 1;
            writes[n].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            writes[n].pBufferInfo = &w.buffers[i];
            n++;
        }
    }
    for (int i = 0; i < 4; i++) {
        if (w.has_image[i]) {
            writes[n] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            writes[n].dstSet = set;
            writes[n].dstBinding = static_cast<uint32_t>(6 + i);
            writes[n].descriptorCount = 1;
            writes[n].descriptorType =
                i == 2 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[n].pImageInfo = &w.images[i];
            n++;
        }
    }
    vt().vkUpdateDescriptorSets(g->device, n, writes, 0, nullptr);
    return set;
}

void bind_set(VkPipelineBindPoint point, VkDescriptorSet set) {
    vt().vkCmdBindDescriptorSets(cmd(), point, g->layout, 0, 1, &set, 0, nullptr);
}

// ---- Slots ----------------------------------------------------------------------------------------
// The queue, shared with the window (PortGsDevice::lock_queue): held for each submit. Recursive: the window holds it
// while it draws, and what it draws may read its picture back (the developer menu's Save PNG), which holds it again.
std::recursive_mutex queue_lock;

void lock_queue() {
    queue_lock.lock();
}

void unlock_queue() {
    queue_lock.unlock();
}

// A slot's command buffer begun, recorded into from here (kind: what it draws, as the budget times it)
bool begin_slot(Slot &slot, PictureKind kind) {
    VkCommandBufferBeginInfo info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};

    slot.has_picture = false;
    slot.readback = Readback::none;
    slot.arena_used = 0;
    slot.kind = kind;
    slot.began_s = port_wall_seconds();
    info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (!check(vt().vkResetCommandPool(g->device, slot.pool, 0), "vkResetCommandPool") ||
        !slot.sets.reset() ||
        !check(vt().vkBeginCommandBuffer(slot.cmd, &info), "vkBeginCommandBuffer")) {
        return false;
    }
    g->recording = &slot;
    if (slot.stamps != VK_NULL_HANDLE) {
        vt().vkCmdResetQueryPool(slot.cmd, slot.stamps, 0, stamp_count);
        vt().vkCmdWriteTimestamp(slot.cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, slot.stamps, stamp_begun);
    }
    return true;
}

// The current slot (a vblank's own) begun
bool begin() {
    if (g->given == g->current) {
        g->given = -1; // (not taken: its picture is about to be drawn over)
    }
    if (!begin_slot(g->slots[g->current], PictureKind::frame)) {
        return false;
    }
    gs_gpu_time_begin(g->gpu_time, g->current, cmd());
    return true;
}

// The slot's GPU time (its work done), from its timestamps: -1 when it has none
double slot_gpu_s(Slot &slot) {
    uint64_t t[stamp_count] = {};
    if (slot.stamps == VK_NULL_HANDLE ||
        vt().vkGetQueryPoolResults(g->device, slot.stamps, 0, stamp_count, sizeof(t), t, sizeof(uint64_t),
                                   VK_QUERY_RESULT_64_BIT) != VK_SUCCESS) {
        return -1;
    }
    const uint64_t mask = g->timestamp_bits >= 64 ? ~0ull : (1ull << g->timestamp_bits) - 1;
    return static_cast<double>((t[stamp_done] - t[stamp_begun]) & mask) * g->timestamp_ns * 1e-9;
}

// The submissions seen done (in order) taken off the GPU's queue's books, without waiting
void see_done() {
    while (!g->in_flight.empty()) {
        Slot *slot = g->in_flight.front();
        if (vt().vkGetFenceStatus(g->device, slot->fence) != VK_SUCCESS) {
            return;
        }
        g->gpu_queue.done(slot->serial, port_wall_seconds());
        g->in_flight.pop_front();
    }
}

constexpr VkDeviceSize texture_pool_most = VkDeviceSize(64) << 20; // (the spare texture images kept)

VkDeviceSize image_bytes(const Image &im) {
    return VkDeviceSize(im.width) * im.height * 4 * (im.levels > 1 ? 4 : 3) / 3; // (the smaller levels a third more)
}

// A texture image let go of (its work done) kept for another texture, the oldest destroyed past the pool's bytes
void pool_texture_image(Image &im) {
    g->texture_pool.bytes += image_bytes(im);
    g->texture_pool.spare.push_back(im);
    while (g->texture_pool.bytes > texture_pool_most && !g->texture_pool.spare.empty()) {
        Image &oldest = g->texture_pool.spare.front();
        g->texture_pool.bytes -= image_bytes(oldest);
        destroy_image(oldest);
        g->texture_pool.spare.pop_front();
    }
}

// An image for a texture: a spare one of its size and usage, else made. Its image is null when none could be made.
Image take_texture_image(uint32_t width, uint32_t height, VkImageUsageFlags usage, uint32_t levels) {
    auto &spare = g->texture_pool.spare;
    for (auto it = spare.end(); it != spare.begin();) {
        --it; // (the newest first)
        if (it->width == width && it->height == height && it->usage == usage && it->levels == levels) {
            Image im = *it;
            g->texture_pool.bytes -= image_bytes(im);
            spare.erase(it);
            g->texture_pool.reused++;
            return im;
        }
    }
    Image im;
    if (!create_image(im, width, height, colour_format, usage, levels)) {
        destroy_image(im);
        return Image();
    }
    g->texture_pool.made++;
    return im;
}

// The slot's work done (waited for): timed, what it let go of destroyed. 1 when it had work in flight.
bool retire_slot(Slot &slot) {
    if (!slot.in_flight) {
        return false;
    }
    check(vt().vkWaitForFences(g->device, 1, &slot.fence, VK_TRUE, UINT64_MAX), "vkWaitForFences");
    slot.in_flight = false;
    see_done();
    g->budget.made(slot.kind, slot.cpu_s, slot_gpu_s(slot));
    auto still = std::find(g->in_flight.begin(), g->in_flight.end(), &slot);
    if (still != g->in_flight.end()) {
        g->gpu_queue.done(slot.serial, port_wall_seconds()); // (done out of order: none seen before it)
        g->in_flight.erase(still);
    }
    for (Image &im : slot.garbage) {
        destroy_image(im);
    }
    slot.garbage.clear();
    for (Buffer &b : slot.old_models) {
        destroy_buffer(b);
    }
    slot.old_models.clear();
    for (Image &im : slot.textures_let_go) {
        pool_texture_image(im);
    }
    slot.textures_let_go.clear();
    return true;
}

// A vblank's slot's work done: its picture the one to give
void retire(Slot &slot, int index) {
    if (!slot.in_flight) {
        return;
    }
    retire_slot(slot);
    gs_gpu_time_collect(g->gpu_time, index);
    if (slot.has_picture) {
        g->given = index;
    }
}

// The slot recorded into submitted (under the queue's lock), on the GPU's queue's books
void submit_slot(Slot &slot) {
    VkSubmitInfo info{VK_STRUCTURE_TYPE_SUBMIT_INFO};

    if (slot.stamps != VK_NULL_HANDLE) {
        vt().vkCmdWriteTimestamp(slot.cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, slot.stamps, stamp_done);
    }
    if (!check(vt().vkEndCommandBuffer(slot.cmd), "vkEndCommandBuffer")) {
        return;
    }
    info.commandBufferCount = 1;
    info.pCommandBuffers = &slot.cmd;
    check(vt().vkResetFences(g->device, 1, &slot.fence), "vkResetFences");
    bool submitted;
    {
        std::lock_guard<std::recursive_mutex> hold(queue_lock);
        submitted = check(vt().vkQueueSubmit(g->queue, 1, &info, slot.fence), "vkQueueSubmit");
    }
    if (submitted) {
        double now = port_wall_seconds();
        slot.in_flight = true;
        slot.cpu_s = now - slot.began_s;
        slot.serial = ++g->serial;
        g->gpu_queue.submitted(slot.serial, now, g->budget.gpu_s(slot.kind));
        g->in_flight.push_back(&slot);
    }
}

// The current slot submitted; the next taken back for the next vblank
void submit() {
    gs_gpu_time_end(g->gpu_time, g->current, cmd());
    submit_slot(g->slots[g->current]);
    g->current = (g->current + 1) % slot_count;
    retire(g->slots[g->current], g->current);
    g->recording = &g->slots[g->current];
}

// ---- The arena: the slot's host-written buffer --------------------------------------------------------
struct Arena {
    Buffer *buffer;
    VkDeviceSize used = 0;

    VkDeviceSize put(const void *data, VkDeviceSize bytes) {
        VkDeviceSize at = (used + arena_align - 1) / arena_align * arena_align;
        if (bytes != 0) {
            std::memcpy(static_cast<uint8_t *>(buffer->mapped) + at, data, bytes);
        }
        used = at + bytes;
        return at;
    }
};

VkDeviceSize align_up(VkDeviceSize v) {
    return (v + arena_align - 1) / arena_align * arena_align;
}

// What the scene puts in the arena, at most
VkDeviceSize arena_bytes(const Scene &s) {
    VkDeviceSize n = align_up(s.vertices.size() * sizeof(Vertex)) + align_up(s.block_bytes.size()) +
                     align_up(s.mesh_matrices.size() * sizeof(MeshMatrices)) +
                     align_up(s.model_setups.size() * sizeof(PortModelSetup)) +
                     align_up(s.model_draws.size() * sizeof(ModelDraw));
    for (const TextureMake &t : s.textures) {
        n += align_up(t.rgba.size() * 4) + align_up(t.mips.size() * 4) + align_up(512 * 4);
    }
    for (const GpuUpload &u : s.uploads) {
        n += align_up(u.data.size() + 8);
    }
    n += (s.block_lists.size() + 1) * align_up(mask_words * 4);
    return n + arena_align * 8;
}

bool ensure_arena(Slot &slot, VkDeviceSize bytes) {
    if (slot.arena.size >= bytes) {
        return true;
    }
    destroy_buffer(slot.arena);
    VkDeviceSize size = 1u << 20;
    while (size < bytes) {
        size *= 2;
    }
    return create_buffer(slot.arena, size,
                         VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                             VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                         Host::writes);
}

// ---- Stand-ins (StandIns, above) ------------------------------------------------------------------

VkImageUsageFlags stand_in_usage(VkFormat format) {
    const VkImageUsageFlags both = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                                   VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    return format == colour_format ? both | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT
                                   : both | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
}

// An image of that size and format in the general layout, its content any: from the spares, else made. Its image is
// VK_NULL_HANDLE when none could be made.
Image take_stand_in(StandIns &s, uint32_t width, uint32_t height, VkFormat format, uint32_t levels = 1) {
    for (size_t i = 0; i < s.spare.size(); i++) {
        const Image &im = s.spare[i];
        if (im.width == width && im.height == height && im.format == format && im.levels == levels) {
            Image found = im;
            s.spare.erase(s.spare.begin() + static_cast<std::ptrdiff_t>(i));
            s.taken.push_back(found);
            return found;
        }
    }
    Image im;
    if (!create_image(im, width, height, format, stand_in_usage(format), levels)) {
        destroy_image(im);
        return Image();
    }
    to_general(im, false);
    s.taken.push_back(im);
    return im;
}

// The whole of one image into another of the same size and format (both general)
void copy_whole(const Image &from, const Image &to) {
    VkImageCopy region{};
    VkImageAspectFlags aspect = from.depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
    region.srcSubresource = {aspect, 0, 0, 1};
    region.dstSubresource = {aspect, 0, 0, 1};
    region.extent = {from.width, from.height, 1};
    vt().vkCmdCopyImage(cmd(), from.image, VK_IMAGE_LAYOUT_GENERAL, to.image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
}

// The parts of the GPU's copy of GS memory the scene's steps write (spills, the CPU's blocks copied in), as copy
// regions of whole runs of blocks; all: they write what cannot be told so (transfers into it, copies within it)
std::vector<VkBufferCopy> vram_writes(const Scene &scene, bool &all) {
    constexpr uint32_t blocks = GS_VRAM_BYTES / GS_BLOCK_BYTES;
    std::vector<bool> written(blocks, false);
    all = false;
    for (const Step &step : scene.steps) {
        if (step.kind == Step::Kind::spill || step.kind == Step::Kind::blocks_to_gpu) {
            for (uint32_t b : scene.block_lists[step.index]) {
                written[b % blocks] = true;
            }
        } else if (step.kind == Step::Kind::gpu_upload || step.kind == Step::Kind::local_copy) {
            all = true;
        }
    }
    std::vector<VkBufferCopy> regions;
    for (uint32_t b = 0; b < blocks; b++) {
        if (!written[b]) {
            continue;
        }
        VkDeviceSize at = VkDeviceSize{b} * GS_BLOCK_BYTES;
        if (!regions.empty() && regions.back().srcOffset + regions.back().size == at) {
            regions.back().size += GS_BLOCK_BYTES;
        } else {
            regions.push_back(VkBufferCopy{at, at, GS_BLOCK_BYTES});
        }
    }
    return regions;
}

// A native frame only needs colour and depth attachments. Allocate and
// prime the 4 MB scratch buffer only when a replayed step can touch it.
void note_replay_copy(uint64_t bytes) {
    if (!g->count_traffic) return;
    g->replay_bytes += bytes;
    auto &scratch = g->traffic[PORT_CENSUS_GS_REPLAY_BYTES];
    scratch.total += bytes;
    scratch.most = std::max(scratch.most, g->replay_bytes);
    auto &reads = g->traffic[PORT_CENSUS_GS_READ_BYTES];
    reads.total += bytes;
    reads.most = std::max(reads.most, g->vblank_reads + g->replay_bytes);
}

bool make_vram_stand_in(StandIns &s, const Scene &frame, bool whole_always) {
    if (s.vram.buffer == VK_NULL_HANDLE) {
        s.vram_of = 0; // (a new buffer holds nothing yet)
        if (!create_buffer(s.vram, GS_VRAM_BYTES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                           Host::none)) {
            destroy_buffer(s.vram);
            return false;
        }
    }
    // the GPU's copy of GS memory as the frame left it: whole for the frame's first picture between, after it only
    // what the one before wrote (4 MB a picture between, most of it not written)
    // (STA_SCENE_STANDIN_WHOLE=1, developers': whole every time, to compare)
    bool again = s.vram_of == g->frame_serial && !whole_always;
    if (again && !s.vram_written_known) { // (found at the frame's second picture between: the same for each after)
        s.vram_written = vram_writes(frame, s.vram_written_all);
        s.vram_written_known = true;
    }
    if (again && !s.vram_written_all) {
        if (!s.vram_written.empty()) {
            if (g->count_traffic) {
                for (const auto &region : s.vram_written) note_replay_copy(region.size);
            }
            vt().vkCmdCopyBuffer(cmd(), g->vram.buffer, s.vram.buffer, static_cast<uint32_t>(s.vram_written.size()),
                                 s.vram_written.data());
        }
    } else {
        VkBufferCopy whole{0, 0, GS_VRAM_BYTES};
        note_replay_copy(whole.size);
        vt().vkCmdCopyBuffer(cmd(), g->vram.buffer, s.vram.buffer, 1, &whole);
    }
    if (s.vram_of != g->frame_serial) {
        s.vram_of = g->frame_serial;
        s.vram_written_known = false;
    }
    return true;
}

// A stand-in for each surface the frame's steps write (draws' targets, fills), as the frame left it (any content where
// the frame clears it whole first), and for the GPU's
// copy of GS memory; false when one could not be made
bool make_stand_ins(StandIns &s, const Scene &frame) {
    static const bool whole_always = std::getenv("STA_SCENE_STANDIN_WHOLE") != nullptr;
    bool needs_vram = whole_always;
    std::vector<uint32_t> written;
    for (const Step &step : frame.steps) {
        needs_vram |= step.uses_gs_memory();
        if (step.kind == Step::Kind::draw) {
            written.push_back(frame.draws[step.index].colour);
            written.push_back(frame.draws[step.index].depth);
        } else if (step.kind == Step::Kind::fill) {
            written.push_back(step.surface);
        } else if (step.kind == Step::Kind::shadow) {
            written.push_back(frame.shadows[step.index].colour);
        }
    }
    if (needs_vram && !make_vram_stand_in(s, frame, whole_always)) return false;
    const std::vector<uint32_t> cleared = whole_always ? std::vector<uint32_t>{} : cleared_first(frame);
    for (uint32_t id : written) {
        auto live = g->surfaces.find(id);
        if (live == g->surfaces.end() || s.surfaces.count(id) != 0) {
            continue;
        }
        SurfaceImages stand_in;
        stand_in.desc = live->second.desc;
        stand_in.image = take_stand_in(s, live->second.image.width, live->second.image.height, live->second.image.format);
        if (stand_in.image.image == VK_NULL_HANDLE) {
            return false;
        }
        if (std::find(cleared.begin(), cleared.end(), id) == cleared.end()) {
            copy_whole(live->second.image, stand_in.image);
        }
        s.surfaces.emplace(id, stand_in);
    }
    return true;
}

// The picture between recorded: its images kept for the next one, the spares it did not take let go of
void put_back_stand_ins(StandIns &s) {
    Slot &slot = rec();
    slot.garbage.insert(slot.garbage.end(), s.spare.begin(), s.spare.end());
    s.spare = std::move(s.taken);
    s.taken.clear();
    s.surfaces.clear();
    s.textures.clear();
}

void destroy_stand_ins(StandIns &s) {
    for (Image &im : s.spare) {
        destroy_image(im);
    }
    for (Image &im : s.taken) {
        destroy_image(im);
    }
    destroy_buffer(s.vram);
    s = StandIns();
}

// ---- Recording a scene --------------------------------------------------------------------------
// The levels a texture's image is made with: all of them while anisotropic filtering is on (make_levels), else 1
uint32_t texture_levels(const TextureMake &t) {
    if (t.video) return 1;
    return (g->native_materials && !t.rgba.empty()) || grazing_taps() > PORT_ANISO_OFF
               ? levels_down_to_one(t.width, t.height) : 1;
}

// A texture's smaller levels made from its first (written, the writes' barrier recorded): scn_levels.comp, each from
// the one above
void make_levels(const Image &im) {
    uint32_t w = im.width, h = im.height;
    for (uint32_t level = 1; level < im.levels; level++) {
        struct {
            uint32_t size[2], above_size[2];
        } c{{std::max(w / 2, 1u), std::max(h / 2, 1u)}, {w, h}};
        SetWrites wr;
        wr.sampled(6, im.level_views[level - 1], g->samplers[3]); // (by texel)
        wr.storage(im.level_views[level]);
        vt().vkCmdBindPipeline(cmd(), VK_PIPELINE_BIND_POINT_COMPUTE, g->levels);
        bind_set(VK_PIPELINE_BIND_POINT_COMPUTE, make_set(wr));
        vt().vkCmdPushConstants(cmd(), g->layout, VK_SHADER_STAGE_ALL, 0, sizeof(c), &c);
        vt().vkCmdDispatch(cmd(), (c.size[0] + 7) / 8, (c.size[1] + 7) / 8, 1);
        barrier();
        w = c.size[0];
        h = c.size[1];
    }
}

// How a scene's meshes that VU1's clipper cut are drawn: as its pieces (the game's frame, as the PS2), or whole, cut by
// the GPU (a picture between, and a frame turned by instant mouse look: pieces in screen space cannot be turned)
enum class ClippedMeshes { pieces, whole };

struct Recorder {
    Arena arena;
    StandIns *stand_ins = nullptr; // drawing a picture between: what the steps write goes into these
    ClippedMeshes clipped = ClippedMeshes::pieces;
    bool turned = false; // a mesh's matrices turned by instant mouse look: every mesh draw clipped by the GPU
    VkDeviceSize vertices_at = 0, block_bytes_at = 0, matrices_at = 0, matrices_bytes = 0;
    VkDeviceSize setups_at = 0, setups_bytes = 0, draws_at = 0, draws_bytes = 0;
    std::span<const Vertex> vertices; // what was put at vertices_at (the scene's, or moved: its shadows' places)
    size_t block_bytes_used = 0;
    bool in_pass = false;
    uint32_t pass_colour = no_surface, pass_depth = no_surface;
    GpuWork work = GPU_WORK_KINDS;
    std::unordered_map<uint64_t, VkDescriptorSet> draw_sets, model_sets;
    VkPipeline bound = VK_NULL_HANDLE;
    VkDescriptorSet bound_set = VK_NULL_HANDLE;

    // a surface's images: its stand-in's in a picture between, else the surface's own; nullptr when there are none
    SurfaceImages *surface(uint32_t id) {
        if (stand_ins != nullptr) {
            auto it = stand_ins->surfaces.find(id);
            if (it != stand_ins->surfaces.end()) {
                return &it->second;
            }
        }
        auto it = g->surfaces.find(id);
        return it != g->surfaces.end() ? &it->second : nullptr;
    }

    const Image *texture(uint32_t id) {
        if (stand_ins != nullptr) {
            auto it = stand_ins->textures.find(id);
            if (it != stand_ins->textures.end()) {
                return &it->second;
            }
        }
        auto it = g->textures.find(id);
        return it != g->textures.end() ? &it->second : nullptr;
    }

    VkBuffer vram() const {
        return stand_ins != nullptr ? stand_ins->vram.buffer : g->vram.buffer;
    }

    void kind(GpuWork w) {
        if (w != work) {
            if (g->recording == &g->slots[g->current]) {
                gs_gpu_time_work(g->gpu_time, g->current, cmd(), w); // (the profiler's: the vblanks' own only)
            }
            work = w;
        }
    }

    void end_pass() {
        if (in_pass) {
            vt().vkCmdEndRendering(cmd());
            in_pass = false;
            barrier();
        }
    }

    void begin_pass(uint32_t colour, uint32_t depth) {
        VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
        VkRenderingAttachmentInfo c{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        VkRenderingAttachmentInfo d{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        SurfaceImages &cs = *surface(colour);

        c.imageView = cs.image.view;
        c.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        c.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        c.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        info.renderArea = {{0, 0}, {cs.image.width, cs.image.height}};
        info.layerCount = 1;
        info.colorAttachmentCount = 1;
        info.pColorAttachments = &c;
        if (depth != no_surface) {
            SurfaceImages &zs = *surface(depth);
            d.imageView = zs.image.view;
            d.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
            d.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
            d.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            info.pDepthAttachment = &d;
            info.renderArea.extent.width = std::min(info.renderArea.extent.width, zs.image.width);
            info.renderArea.extent.height = std::min(info.renderArea.extent.height, zs.image.height);
        }
        kind(GPU_WORK_DRAW);
        vt().vkCmdBeginRendering(cmd(), &info);
        VkViewport vp{0, 0, static_cast<float>(cs.image.width), static_cast<float>(cs.image.height), 0.0f, 1.0f};
        vt().vkCmdSetViewport(cmd(), 0, 1, &vp);
        VkBuffer vb = rec().arena.buffer;
        vt().vkCmdBindVertexBuffers(cmd(), 0, 1, &vb, &vertices_at);
        in_pass = true;
        pass_colour = colour;
        pass_depth = depth;
        bound = VK_NULL_HANDLE;
        bound_set = VK_NULL_HANDLE;
    }

    // One table of image/sampler pairs per recorded picture. All entries
    // are populated before binding and live until this slot's fence. The
    // index is uniform across a draw, so descriptor indexing extensions,
    // partially bound sets and update-after-bind are unnecessary.
    std::vector<uint32_t> model_slots;
    VkDescriptorSet model_set = VK_NULL_HANDLE;

    void bind_model_images(const Scene &s) {
        if (!g->table_layout || !draws_bytes || s.model_draws.empty()) return;
        const auto *linear = grazing_samplers(grazing_taps());
        std::array<VkDescriptorImageInfo, table_size> images;
        images.fill({g->samplers[0], g->dummy.view, VK_IMAGE_LAYOUT_GENERAL});
        std::unordered_map<uint64_t, uint32_t> slots;
        model_slots.assign(s.model_draws.size(), no_texture);
        for (const Draw &d : s.draws) {
            if (!d.pipeline.model) continue;
            if (d.source == TextureSource::none) {
                model_slots[d.model_index] = 0;
                continue;
            }
            if (d.source != TextureSource::texture) continue;
            uint32_t wrap = (d.clamp_u ? 2u : 0u) | (d.clamp_v ? 1u : 0u);
            uint32_t sampler = wrap | (d.filter == Filter::linear ? 4u : 0u);
            uint64_t key = (uint64_t(d.texture) << 4) | sampler | (d.grazing ? 8u : 0u);
            auto it = slots.find(key);
            if (it == slots.end()) {
                if (slots.size() >= table_size) continue; // keep the per-draw binding
                const Image *im = texture(d.texture);
                if (!im || !im->view) continue;
                uint32_t index = static_cast<uint32_t>(slots.size());
                VkSampler chosen = d.grazing && linear ? (*linear)[wrap] : g->samplers[sampler];
                images[index] = {chosen, im->view, VK_IMAGE_LAYOUT_GENERAL};
                it = slots.emplace(key, index).first;
            }
            model_slots[d.model_index] = it->second;
        }
        if (slots.empty()) {
            model_slots.clear();
            return;
        }
        const VkDescriptorSet table = rec().sets.allocate(g->table_layout);
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet = table;
        write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        write.descriptorCount = table_size;
        write.pImageInfo = images.data();
        vt().vkUpdateDescriptorSets(g->device, 1, &write, 0, nullptr);

        SetWrites buffers;
        model_buffers(buffers);
        model_set = make_set(buffers);
        vt().vkCmdBindDescriptorSets(cmd(), VK_PIPELINE_BIND_POINT_GRAPHICS, g->layout, 1, 1, &table, 0, nullptr);
        g->peak_table = std::max(g->peak_table, static_cast<uint32_t>(slots.size()));
    }

    void model_buffers(SetWrites &w) {
        w.buffer(0, arena.buffer->buffer, setups_at, setups_bytes);
        w.buffer(1, g->model_buffer.buffer, 0, g->model_buffer.size);
        w.buffer(2, g->model_buffer.buffer, 0, g->model_buffer.size);
        w.buffer(3, arena.buffer->buffer, draws_at, draws_bytes);
    }

    VkDescriptorSet texture_set(const Draw &d, const std::array<VkSampler, 4> *grazing) {
        VkImageView view = g->dummy.view;
        if (d.source == TextureSource::texture) {
            const Image *im = texture(d.texture);
            view = im != nullptr ? im->view : g->dummy.view;
        } else if (d.source == TextureSource::surface || d.source == TextureSource::copy) {
            if (const SurfaceImages *si = surface(d.texture)) {
                const Image &im = d.source == TextureSource::copy ? si->copy : si->image;
                view = im.view != VK_NULL_HANDLE && !im.depth ? im.view : g->dummy.view;
            }
        }
        int sampler = (d.filter == Filter::linear ? 4 : 0) | (d.clamp_u ? 2 : 0) | (d.clamp_v ? 1 : 0);
        VkSampler chosen = grazing != nullptr ? (*grazing)[static_cast<size_t>(sampler & 3)] : g->samplers[sampler];
        uint64_t key = reinterpret_cast<uint64_t>(view) * 16 + static_cast<uint64_t>(grazing != nullptr ? 8 : 0) +
                       static_cast<uint64_t>(sampler & (grazing != nullptr ? 3 : 7));
        auto &sets = d.pipeline.model ? model_sets : draw_sets;
        auto it = sets.find(key);
        if (it != sets.end()) {
            return it->second;
        }
        SetWrites w;
        w.sampled(6, view, chosen);
        if (d.pipeline.model) {
            model_buffers(w);
        } else if (matrices_bytes != 0) {
            w.buffer(0, arena.buffer->buffer, matrices_at, matrices_bytes); // (the meshes': scn_mesh.vert)
        }
        VkDescriptorSet set = make_set(w);
        sets.emplace(key, set);
        return set;
    }

    void draw(const Scene &s, size_t step_index) {
        const Draw &d = s.draws[s.steps[step_index].index];
        const SurfaceImages *colour = surface(d.colour);

        if ((d.pipeline.model && !draws_bytes) || colour == nullptr || d.vertex_count == 0 || (d.depth != no_surface && surface(d.depth) == nullptr)) {
            return;
        }
        if (!in_pass || pass_colour != d.colour || (d.depth != no_surface && d.depth != pass_depth)) {
            end_pass();
            // the pass's depth: the first one its run of draws into this colour surface uses
            uint32_t depth = d.depth;
            for (size_t i = step_index; depth == no_surface && i < s.steps.size(); i++) {
                if (s.steps[i].kind != Step::Kind::draw || s.draws[s.steps[i].index].colour != d.colour) {
                    break;
                }
                depth = s.draws[s.steps[i].index].depth;
            }
            begin_pass(d.colour, surface(depth) != nullptr ? depth : no_surface);
        }
        VkFormat depth_format = pass_depth != no_surface ? surface(pass_depth)->image.format : VK_FORMAT_UNDEFINED;
        PipelineKey key = d.pipeline;
        uint32_t index = key.model && !model_slots.empty() ? model_slots[d.model_index] : no_texture;
        key.indexed = index != no_texture;
        VkPipeline p = draw_pipeline(key, depth_format);
        if (!p) {
            return;
        }
        if (p != bound) {
            vt().vkCmdBindPipeline(cmd(), VK_PIPELINE_BIND_POINT_GRAPHICS, p);
            bound = p;
        }
        // (anisotropic: the 3D's bilinear textures, when it is on)
        const std::array<VkSampler, 4> *grazing =
            d.grazing && (grazing_taps() > PORT_ANISO_OFF || (g->native_materials && d.pipeline.model))
                ? grazing_samplers(grazing_taps()) : nullptr;
        VkDescriptorSet set = key.indexed ? model_set : texture_set(d, grazing);
        if (set != bound_set) {
            bind_set(VK_PIPELINE_BIND_POINT_GRAPHICS, set);
            bound_set = set;
        }
        const Image &target = colour->image;
        const int32_t x0 = std::max(d.scissor[0], 0), y0 = std::max(d.scissor[1], 0);
        const int32_t x1 = d.scissor[2] + 1, y1 = d.scissor[3] + 1;
        if (x1 <= x0 || y1 <= y0) {
            return;
        }
        const VkRect2D sc = raster_rect({static_cast<uint32_t>(x0), static_cast<uint32_t>(y0),
                                         static_cast<uint32_t>(x1 - x0), static_cast<uint32_t>(y1 - y0)}, *colour);
        if (sc.extent.width == 0 || sc.extent.height == 0) {
            return;
        }
        vt().vkCmdSetScissor(cmd(), 0, 1, &sc);
        DrawConstants constants = d.constants;
        if (key.indexed) constants.image_index = index;
        if (g->render_width != 0 || g->native_history) {
            constants.scale_x = static_cast<float>(target.width) / constants.target_size[0];
            constants.scale_y = static_cast<float>(target.height) / constants.target_size[1];
        }
        if (g->native_materials && d.pipeline.model &&
            (d.source == TextureSource::texture || d.source == TextureSource::none)) {
            constants.flags |= DRAW_MODEL_MATERIAL;
        }
        if (g->filter_unit) {
            constants.flags |= DRAW_FILTER_UNIT;
        }
        if (grazing != nullptr) {
            constants.flags |= DRAW_GRAZING;
        }
        vt().vkCmdPushConstants(cmd(), g->layout, VK_SHADER_STAGE_ALL, 0, sizeof(DrawConstants), &constants);
        // (a mesh's triangles the GPU clips: a second instance draws what VU1 keeps behind the eye, mirrored;
        // scn_mesh.vert)
        uint32_t instances = d.pipeline.mesh && (d.clipped || turned) ? 2 : d.instances;
        vt().vkCmdDraw(cmd(), d.vertex_count, instances, d.first_vertex, d.model_index);
    }

    VkDeviceSize put_mask(std::span<const uint32_t> blocks) {
        uint32_t mask[mask_words] = {};
        for (uint32_t b : blocks) {
            mask[(b % block_count) >> 5] |= 1u << (b & 31u);
        }
        return arena.put(mask, sizeof(mask));
    }

    void blocks_to_gpu(const Scene &s, const Step &step) {
        const std::vector<uint32_t> &blocks = s.block_lists[step.index];
        std::vector<VkBufferCopy> regions;

        for (size_t i = 0; i < blocks.size(); i++) {
            VkDeviceSize src = block_bytes_at + (block_bytes_used + i) * GS_BLOCK_BYTES;
            VkDeviceSize dst = static_cast<VkDeviceSize>(blocks[i]) * GS_BLOCK_BYTES;
            if (!regions.empty() && regions.back().srcOffset + regions.back().size == src &&
                regions.back().dstOffset + regions.back().size == dst) {
                regions.back().size += GS_BLOCK_BYTES;
            } else {
                regions.push_back({src, dst, GS_BLOCK_BYTES});
            }
        }
        block_bytes_used += blocks.size();
        kind(GPU_WORK_UPLOAD);
        vt().vkCmdCopyBuffer(cmd(), rec().arena.buffer, vram(),
                             static_cast<uint32_t>(regions.size()), regions.data());
        barrier();
    }

    void fill(const Scene &s, const Step &step) {
        SurfaceImages *found = surface(step.surface);
        if (found == nullptr) {
            return;
        }
        SurfaceImages &si = *found;
        // only the pages the blocks are in, scaled
        const PixelRect r = blocks_rect(si.desc, s.block_lists[step.index]);
        if (r.width == 0) {
            return;
        }
        const VkRect2D area = raster_rect(r, si);
        if (area.extent.width == 0 || area.extent.height == 0) {
            return;
        }
        VkDeviceSize mask_at = put_mask(s.block_lists[step.index]);
        SetWrites w;
        w.buffer(0, vram(), 0, VK_WHOLE_SIZE);
        w.buffer(1, g->tables.buffer, 0, VK_WHOLE_SIZE);
        w.buffer(3, rec().arena.buffer, mask_at, mask_words * 4);
        VkDescriptorSet set = make_set(w);
        VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
        VkRenderingAttachmentInfo a{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        a.imageView = si.image.view;
        a.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        a.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        info.renderArea = area;
        info.layerCount = 1;
        if (si.image.depth) {
            info.pDepthAttachment = &a;
        } else {
            info.colorAttachmentCount = 1;
            info.pColorAttachments = &a;
        }
        const RasterScale raster = surface_scale(si.desc);
        struct {
            uint32_t base, width_64, psm, scale_x;
            float depth_scale;
            uint32_t depth, scale_y, denom_x, denom_y;
        } c{si.desc.base, si.desc.width_64, si.desc.psm, raster.x,
            1.0f / static_cast<float>(si.desc.psm == GS_PSMZ32 ? 4294967295.0 : si.desc.psm == GS_PSMZ24 ? 16777215.0 : 65535.0),
            si.image.depth ? 1u : 0u, raster.y, raster.dx, raster.dy};
        kind(GPU_WORK_FILL);
        vt().vkCmdBeginRendering(cmd(), &info);
        VkViewport vp{0, 0, static_cast<float>(si.image.width), static_cast<float>(si.image.height), 0.0f, 1.0f};
        vt().vkCmdSetViewport(cmd(), 0, 1, &vp);
        vt().vkCmdSetScissor(cmd(), 0, 1, &area);
        vt().vkCmdBindPipeline(cmd(), VK_PIPELINE_BIND_POINT_GRAPHICS,
                               !si.image.depth                              ? g->fill_colour
                               : si.image.format == VK_FORMAT_D16_UNORM ? g->fill_d16
                                                                        : g->fill_d32);
        bind_set(VK_PIPELINE_BIND_POINT_GRAPHICS, set);
        vt().vkCmdPushConstants(cmd(), g->layout, VK_SHADER_STAGE_ALL, 0, sizeof(c), &c);
        vt().vkCmdDraw(cmd(), 3, 1, 0, 0);
        vt().vkCmdEndRendering(cmd());
        barrier();
    }

    void spill(const Scene &s, const Step &step) {
        SurfaceImages *found = surface(step.surface);
        if (found == nullptr) {
            return;
        }
        SurfaceImages &si = *found;
        // only the pages the blocks are in
        const PixelRect r = blocks_rect(si.desc, s.block_lists[step.index]);
        if (r.width == 0) {
            return;
        }
        VkDeviceSize mask_at = put_mask(s.block_lists[step.index]);
        SetWrites w;
        w.buffer(0, vram(), 0, VK_WHOLE_SIZE);
        w.buffer(1, g->tables.buffer, 0, VK_WHOLE_SIZE);
        w.buffer(3, rec().arena.buffer, mask_at, mask_words * 4);
        w.sampled(6, si.image.view, g->samplers[3]);
        const RasterScale raster = surface_scale(si.desc);
        struct {
            uint32_t base, width_64, psm, scale_x;
            float depth_max;
            uint32_t depth, width, height, x0, y0, scale_y, denom_x, denom_y;
        } c{si.desc.base, si.desc.width_64, si.desc.psm, raster.x,
            static_cast<float>(si.desc.psm == GS_PSMZ32 ? 4294967295.0 : si.desc.psm == GS_PSMZ24 ? 16777215.0 : 65535.0),
            si.image.depth ? 1u : 0u, si.desc.width, si.desc.height, r.x, r.y, raster.y, raster.dx, raster.dy};
        kind(GPU_WORK_SPILL);
        vt().vkCmdBindPipeline(cmd(), VK_PIPELINE_BIND_POINT_COMPUTE, g->spill);
        bind_set(VK_PIPELINE_BIND_POINT_COMPUTE, make_set(w));
        vt().vkCmdPushConstants(cmd(), g->layout, VK_SHADER_STAGE_ALL, 0, sizeof(c), &c);
        vt().vkCmdDispatch(cmd(), (r.width + 7) / 8, (r.height + 7) / 8, 1);
        barrier();
    }

    void gpu_upload(const Scene &s, const Step &step) {
        const GpuUpload &u = s.uploads[step.index];
        VkDeviceSize at = arena.put(u.data.data(), u.data.size());
        static const uint8_t past_end[8] = {};
        arena.put(past_end, sizeof(past_end)); // (the shader may read a word past the end)
        auto field = [](uint64_t v, int lo, int bits) { return static_cast<uint32_t>((v >> lo) & ((1ull << bits) - 1)); };
        uint32_t c[8] = {field(u.bitbltbuf, 32, 14), field(u.bitbltbuf, 48, 6), field(u.bitbltbuf, 56, 6),
                         field(u.trxpos, 32, 11),   field(u.trxpos, 48, 11),   field(u.trxreg, 0, 12),
                         field(u.trxreg, 0, 12) * field(u.trxreg, 32, 12), 0};
        SetWrites w;
        w.buffer(0, vram(), 0, VK_WHOLE_SIZE);
        w.buffer(1, g->tables.buffer, 0, VK_WHOLE_SIZE);
        w.buffer(4, rec().arena.buffer, at, align_up(u.data.size() + 8));
        if (c[5] == 0) {
            return;
        }
        kind(GPU_WORK_UPLOAD);
        vt().vkCmdBindPipeline(cmd(), VK_PIPELINE_BIND_POINT_COMPUTE, g->upload);
        bind_set(VK_PIPELINE_BIND_POINT_COMPUTE, make_set(w));
        vt().vkCmdPushConstants(cmd(), g->layout, VK_SHADER_STAGE_ALL, 0, sizeof(c), c);
        vt().vkCmdDispatch(cmd(), (c[6] + 63) / 64, 1, 1);
        barrier();
    }

    void local_copy(const Scene &s, const Step &step) {
        const LocalCopy &l = s.copies[step.index];
        auto field = [](uint64_t v, int lo, int bits) { return static_cast<uint32_t>((v >> lo) & ((1ull << bits) - 1)); };
        uint32_t c[12] = {field(l.bitbltbuf, 0, 14),  field(l.bitbltbuf, 16, 6), field(l.bitbltbuf, 24, 6),
                          field(l.trxpos, 0, 11),     field(l.trxpos, 16, 11),   field(l.bitbltbuf, 32, 14),
                          field(l.bitbltbuf, 48, 6),  field(l.bitbltbuf, 56, 6), field(l.trxpos, 32, 11),
                          field(l.trxpos, 48, 11),    field(l.trxreg, 0, 12),    field(l.trxreg, 32, 12)};
        SetWrites w;
        w.buffer(0, vram(), 0, VK_WHOLE_SIZE);
        w.buffer(1, g->tables.buffer, 0, VK_WHOLE_SIZE);
        kind(GPU_WORK_COPY);
        vt().vkCmdBindPipeline(cmd(), VK_PIPELINE_BIND_POINT_COMPUTE, g->copy);
        bind_set(VK_PIPELINE_BIND_POINT_COMPUTE, make_set(w));
        vt().vkCmdPushConstants(cmd(), g->layout, VK_SHADER_STAGE_ALL, 0, sizeof(c), c);
        vt().vkCmdDispatch(cmd(), (c[10] + 7) / 8, (c[11] + 7) / 8, 1);
        barrier();
    }

    // where a texture is decoded to: in a picture between a stand-in of it
    const Image *decode_target(const TextureMake &t) {
        if (stand_ins == nullptr || g->textures.count(t.texture) == 0) {
            return texture(t.texture);
        }
        auto it = stand_ins->textures.find(t.texture);
        if (it == stand_ins->textures.end()) {
            Image im = take_stand_in(*stand_ins, t.width, t.height, colour_format, texture_levels(t));
            if (im.image == VK_NULL_HANDLE) {
                return nullptr;
            }
            it = stand_ins->textures.emplace(t.texture, im).first;
        }
        return &it->second;
    }

    void texture_decode(const Scene &s, const Step &step) {
        const TextureMake &t = s.textures[step.index];
        const Image *target = decode_target(t);
        if (target == nullptr) {
            return;
        }
        uint32_t clut[512];
        for (int i = 0; i < 512; i++) {
            clut[i] = t.clut[static_cast<size_t>(i)];
        }
        VkDeviceSize at = arena.put(clut, sizeof(clut));
        SetWrites w;
        w.buffer(0, vram(), 0, VK_WHOLE_SIZE);
        w.buffer(1, g->tables.buffer, 0, VK_WHOLE_SIZE);
        w.buffer(2, rec().arena.buffer, at, sizeof(clut));
        w.storage(target->levels > 1 ? target->level_views[0] : target->view);
        const TextureFormat &f = t.format;
        // only the texels the draws read (the whole texture where none are said, or where its levels are made from
        // all of it)
        PixelRect r = t.decoded.width != 0 && target->levels == 1 ? t.decoded : PixelRect{0, 0, t.width, t.height};
        uint32_t c[10] = {f.tbp, f.tbw, f.psm, r.x + r.width, r.y + r.height, f.cpsm, f.csa,
                          f.ta0 | f.ta1 << 8 | (f.aem ? 1u << 16 : 0u), r.x, r.y};
        kind(GPU_WORK_DECODE);
        vt().vkCmdBindPipeline(cmd(), VK_PIPELINE_BIND_POINT_COMPUTE, g->decode);
        bind_set(VK_PIPELINE_BIND_POINT_COMPUTE, make_set(w));
        vt().vkCmdPushConstants(cmd(), g->layout, VK_SHADER_STAGE_ALL, 0, sizeof(c), c);
        vt().vkCmdDispatch(cmd(), (r.width + 7) / 8, (r.height + 7) / 8, 1);
        barrier();
        make_levels(*target);
    }

    // The count's image, at least width x height (made again bigger: the old one let go of with this slot's work)
    const Image *shadow_image(Image &im, uint32_t width, uint32_t height, VkFormat format, VkImageUsageFlags usage) {
        if (im.image != VK_NULL_HANDLE && im.width >= width && im.height >= height) {
            return &im;
        }
        if (im.image != VK_NULL_HANDLE) {
            width = std::max(width, im.width);
            height = std::max(height, im.height);
            rec().garbage.push_back(im);
            im = Image();
        }
        if (!create_image(im, width, height, format, usage)) {
            destroy_image(im);
            return nullptr;
        }
        to_general(im, false);
        return &im;
    }

    // The game's shadow the PC's way (scn_shadow.h): the volumes counted at the frame's size against its depth, then
    // the frame darkened where the count says shadow
    void shadow(const Scene &s, const Step &step) {
        const ShadowPass &sp = s.shadows[step.index];
        SurfaceImages *colour = surface(sp.colour), *depth = surface(sp.depth);
        if (colour == nullptr || depth == nullptr || sp.vertex_count == 0) {
            return;
        }
        const Image &frame = colour->image, &z = depth->image;
        const Image *count = shadow_image(g->shadow_count_image, frame.width, frame.height, shadow_count_format,
                                          VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
        const Image *nearer = shadow_image(g->shadow_depth_image, frame.width, frame.height, shadow_depth_format,
                                           VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
        if (count == nullptr || nearer == nullptr || !g->shadow_depth || !g->shadow_count || !g->shadow_apply) {
            return;
        }
        // the box in image pixels, inside every image: where the volumes are in this picture (moved or turned)
        const ShadowBox box = shadow_box(vertices.subspan(sp.first_vertex, sp.vertex_count), sp.scissor);
        if (box.empty()) {
            return;
        }
        const RasterScale raster = raster_scale();
        const uint32_t x0 = raster.width(static_cast<uint32_t>(box.x0));
        const uint32_t y0 = raster.height(static_cast<uint32_t>(box.y0));
        const uint32_t x1 = std::min({raster.width(static_cast<uint32_t>(box.x1) + 1), frame.width, z.width});
        const uint32_t y1 = std::min({raster.height(static_cast<uint32_t>(box.y1) + 1), frame.height, z.height});
        if (x1 <= x0 || y1 <= y0) {
            return;
        }
        const VkRect2D area{{static_cast<int32_t>(x0), static_cast<int32_t>(y0)}, {x1 - x0, y1 - y0}};
        const VkViewport vp{0, 0, static_cast<float>(frame.width), static_cast<float>(frame.height), 0.0f, 1.0f};
        kind(GPU_WORK_DRAW);
        barrier(); // (the count's image read by the last shadow before)

        // 1. the frame's depth taken nearer by the bias; 2. the count: cleared to 0, each face's sign added where it is
        // behind that
        VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
        VkRenderingAttachmentInfo c{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        VkRenderingAttachmentInfo d{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        c.imageView = count->view;
        c.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        c.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        c.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        d.imageView = nearer->view;
        d.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        d.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; // (all of the area written)
        d.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        info.renderArea = area;
        info.layerCount = 1;
        info.pDepthAttachment = &d;
        const float gs_w = static_cast<float>(colour->desc.width), gs_h = static_cast<float>(colour->desc.height);
        const float sx = static_cast<float>(frame.width) / gs_w, sy = static_cast<float>(frame.height) / gs_h;
        const struct {
            float target_size[2];
            float scale_x, scale_y;
            float depth_scale, bias_z, bias_ref;
        } counted{{gs_w, gs_h}, sx, sy, sp.depth_scale, sp.bias_z, sp.bias_ref};
        SetWrites from;
        from.sampled(6, z.view, g->samplers[3]);
        vt().vkCmdBeginRendering(cmd(), &info);
        vt().vkCmdSetViewport(cmd(), 0, 1, &vp);
        vt().vkCmdSetScissor(cmd(), 0, 1, &area);
        vt().vkCmdBindPipeline(cmd(), VK_PIPELINE_BIND_POINT_GRAPHICS, g->shadow_depth);
        bind_set(VK_PIPELINE_BIND_POINT_GRAPHICS, make_set(from));
        vt().vkCmdPushConstants(cmd(), g->layout, VK_SHADER_STAGE_ALL, 0, sizeof(counted), &counted);
        vt().vkCmdDraw(cmd(), 3, 1, 0, 0);
        vt().vkCmdEndRendering(cmd());
        barrier();

        d.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        info.colorAttachmentCount = 1;
        info.pColorAttachments = &c;
        vt().vkCmdBeginRendering(cmd(), &info);
        vt().vkCmdSetViewport(cmd(), 0, 1, &vp);
        vt().vkCmdSetScissor(cmd(), 0, 1, &area);
        vt().vkCmdBindPipeline(cmd(), VK_PIPELINE_BIND_POINT_GRAPHICS, g->shadow_count);
        VkBuffer vb = rec().arena.buffer;
        vt().vkCmdBindVertexBuffers(cmd(), 0, 1, &vb, &vertices_at);
        vt().vkCmdPushConstants(cmd(), g->layout, VK_SHADER_STAGE_ALL, 0, sizeof(counted), &counted);
        vt().vkCmdDraw(cmd(), sp.vertex_count, 1, sp.first_vertex, 0);
        vt().vkCmdEndRendering(cmd());
        barrier();

        // 3. the frame darkened by the count, its edge softened over a GS pixel or so
        VkRenderingAttachmentInfo f{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        f.imageView = frame.view;
        f.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        f.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        f.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        info.pColorAttachments = &f;
        info.pDepthAttachment = nullptr;
        SetWrites w;
        w.sampled(6, count->view, g->samplers[3]);
        const struct {
            int32_t box[4];
            int32_t reach;
            float darken;
            float pad[2]; // (the tint a vec4's place: 16 bytes in)
            float tint[4];
        } applied{{static_cast<int32_t>(x0), static_cast<int32_t>(y0), static_cast<int32_t>(x1) - 1,
                   static_cast<int32_t>(y1) - 1},
                  std::max(1, static_cast<int32_t>(std::round(std::min(sx, sy) * 1.25f))),
                  sp.darken,
                  {0, 0},
                  {sp.tint[0], sp.tint[1], sp.tint[2], 0}};
        static_assert(offsetof(decltype(applied), tint) == 32, "scn_shadow_apply.frag's push constants");
        vt().vkCmdBeginRendering(cmd(), &info);
        vt().vkCmdSetViewport(cmd(), 0, 1, &vp);
        vt().vkCmdSetScissor(cmd(), 0, 1, &area);
        vt().vkCmdBindPipeline(cmd(), VK_PIPELINE_BIND_POINT_GRAPHICS, g->shadow_apply);
        bind_set(VK_PIPELINE_BIND_POINT_GRAPHICS, make_set(w));
        vt().vkCmdPushConstants(cmd(), g->layout, VK_SHADER_STAGE_ALL, 0, sizeof(applied), &applied);
        vt().vkCmdDraw(cmd(), 3, 1, 0, 0);
        vt().vkCmdEndRendering(cmd());
        barrier();
    }

    void copy_region(const Scene &s, const Step &step) {
        SurfaceImages *found = surface(step.surface);
        if (found == nullptr) {
            return;
        }
        SurfaceImages &si = *found;
        if (si.copy.image == VK_NULL_HANDLE && stand_ins != nullptr && stand_ins->surfaces.count(step.surface) != 0) {
            si.copy = take_stand_in(*stand_ins, si.image.width, si.image.height, si.image.format);
            if (si.copy.image == VK_NULL_HANDLE) {
                return;
            }
        } else if (si.copy.image == VK_NULL_HANDLE) {
            if (!create_image(si.copy, si.image.width, si.image.height, si.image.format,
                              VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT)) {
                destroy_image(si.copy);
                return;
            }
            to_general(si.copy, false);
        }
        VkImageCopy region{};
        VkImageAspectFlags aspect = si.image.depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
        region.srcSubresource = {aspect, 0, 0, 1};
        region.dstSubresource = {aspect, 0, 0, 1};
        // the part the draws read, scaled, inside the image
        const VkRect2D area = raster_rect(s.feedback_rects[step.index], si);
        region.srcOffset = {area.offset.x, area.offset.y, 0};
        region.dstOffset = region.srcOffset;
        region.extent = {area.extent.width, area.extent.height, 1};
        if (region.extent.width == 0 || region.extent.height == 0) {
            return;
        }
        kind(GPU_WORK_FEEDBACK);
        vt().vkCmdCopyImage(cmd(), si.image.image, VK_IMAGE_LAYOUT_GENERAL, si.copy.image, VK_IMAGE_LAYOUT_GENERAL, 1,
                            &region);
        barrier();
    }
};

void make_surface(uint32_t id, const SurfaceDesc &desc) {
    SurfaceImages si;
    VkFormat format = !desc.depth                                           ? colour_format
                      : !g->depth_float && (desc.psm == GS_PSMZ16 || desc.psm == GS_PSMZ16S) ? VK_FORMAT_D16_UNORM
                                                                          : VK_FORMAT_D32_SFLOAT;
    VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                              VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                              (desc.depth ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT
                                          : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);

    si.desc = desc;
    const RasterScale raster = surface_scale(desc);
    if (!create_image(si.image, raster.width(desc.width), raster.height(desc.height), format, usage)) {
        destroy_image(si.image);
        // (its draws are left out until it is made: tried again at each scene, so a full GPU memory does not draw
        // black for good, as Holyland's 6f6a84d0)
        g->surfaces_missing[id] = desc;
        return;
    }
    to_general(si.image, true);
    g->surfaces[id] = si;
    g->surfaces_missing.erase(id);
}

// The surfaces that could not be made, tried again (the scene's own first): 1 when any was made
bool make_missing_surfaces() {
    if (g->surfaces_missing.empty()) {
        return false;
    }
    std::vector<std::pair<uint32_t, SurfaceDesc>> wanted(g->surfaces_missing.begin(), g->surfaces_missing.end());
    size_t before = g->surfaces.size();
    for (const auto &[id, desc] : wanted) {
        make_surface(id, desc);
    }
    return g->surfaces.size() != before;
}

void drop_surface(uint32_t id) {
    g->surfaces_missing.erase(id);
    auto it = g->surfaces.find(id);
    if (it == g->surfaces.end()) {
        return;
    }
    Slot &slot = g->slots[g->current];
    slot.garbage.push_back(it->second.image);
    if (it->second.copy.image != VK_NULL_HANDLE) {
        slot.garbage.push_back(it->second.copy);
    }
    g->surfaces.erase(it);
}

// The textures the scene makes: images, the CPU's texels copied in
void make_textures(Recorder &r, const Scene &s) {
    std::vector<VkImageMemoryBarrier> none;
    bool any_copy = false;

    for (const TextureMake &t : s.textures) {
        const uint32_t levels = texture_levels(t);
        // (written by compute where it is decoded, or its levels made)
        VkImageUsageFlags usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                                  (t.rgba.empty() || levels > 1 ? VK_IMAGE_USAGE_STORAGE_BIT : 0);
        Image im = take_texture_image(t.width, t.height, usage, levels);
        if (im.image == VK_NULL_HANDLE) {
            continue;
        }
        to_general(im, false);
        if (!t.rgba.empty()) {
            VkDeviceSize at = r.arena.put(t.rgba.data(), t.rgba.size() * 4);
            VkBufferImageCopy region{};
            region.bufferOffset = at;
            region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            region.imageExtent = {t.width, t.height, 1};
            r.kind(GPU_WORK_UPLOAD);
            vt().vkCmdCopyBufferToImage(cmd(), rec().arena.buffer, im.image, VK_IMAGE_LAYOUT_GENERAL, 1,
                                        &region);
            if (!t.mips.empty() && levels > 1) {
                VkDeviceSize offset = r.arena.put(t.mips.data(), t.mips.size() * 4);
                VkBufferImageCopy regions[most_levels]{};
                uint32_t w = t.width, h = t.height;
                for (uint32_t level = 1; level < levels; level++) {
                    w = std::max(w / 2, 1u);
                    h = std::max(h / 2, 1u);
                    auto &mip = regions[level - 1];
                    mip.bufferOffset = offset;
                    mip.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1};
                    mip.imageExtent = {w, h, 1};
                    offset += w * h * sizeof(uint32_t);
                }
                vt().vkCmdCopyBufferToImage(cmd(), rec().arena.buffer, im.image, VK_IMAGE_LAYOUT_GENERAL,
                                            levels - 1, regions);
            }
            any_copy = true;
        }
        g->textures[t.texture] = im;
    }
    if (any_copy) {
        barrier();
    }
    for (const TextureMake &t : s.textures) { // (the copied ones' levels; the decoded ones' as they are decoded)
        auto it = g->textures.find(t.texture);
        if (!t.rgba.empty() && t.mips.empty() && it != g->textures.end()) {
            make_levels(it->second);
        }
    }
}

// What a slot reads back with its work, for what its vsync asked
Readback planned_readback(unsigned want) {
    if (want & PORT_GS_PIXELS) {
        return Readback::full;
    }
    if (want & PORT_GS_SMALL) {
        return g->render_width != 0 || g->scale_x > 1 || g->scale_y > 1 ? Readback::small : Readback::full;
    }
    return Readback::none;
}

bool ensure_pixel_buffer(Slot &slot, uint32_t width, uint32_t height) {
    VkDeviceSize count = static_cast<VkDeviceSize>(width) * height;
    if (count == 0 || count > PORT_GS_FRAME_PIXELS) {
        return false;
    }
    VkDeviceSize bytes = count * sizeof(uint32_t);
    if (slot.pixels.size >= bytes) {
        return true;
    }
    Buffer pixels;
    if (!create_buffer(pixels, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, Host::reads)) {
        destroy_buffer(pixels);
        return false;
    }
    destroy_buffer(slot.pixels);
    slot.pixels = pixels;
    return true;
}

// The slot's pixels read back after its picture is drawn (the picture in the general layout, written by the scanout)
void record_readback(Slot &slot) {
    if (slot.readback == Readback::none) {
        return;
    }
    const bool full = slot.readback == Readback::full;
    slot.read_width = full ? slot.width : std::min(slot.gs_width, slot.small.width);
    slot.read_height = full ? slot.height : std::min(slot.gs_height, slot.small.height);
    if (!ensure_pixel_buffer(slot, slot.read_width, slot.read_height)) {
        slot.readback = Readback::none;
        return;
    }
    image_barrier(cmd(), slot.picture.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                  VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                  VK_ACCESS_TRANSFER_READ_BIT);
    if (full) {
        copy_to_buffer(cmd(), slot.picture, VK_IMAGE_LAYOUT_GENERAL, slot.width, slot.height, slot.pixels.buffer);
    } else {
        VkImageBlit blit{};
        blit.srcSubresource = blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        blit.srcOffsets[1] = {static_cast<int32_t>(slot.width), static_cast<int32_t>(slot.height), 1};
        blit.dstOffsets[1] = {static_cast<int32_t>(slot.read_width), static_cast<int32_t>(slot.read_height), 1};
        vt().vkCmdBlitImage(cmd(), slot.picture.image, VK_IMAGE_LAYOUT_GENERAL, slot.small.image,
                            VK_IMAGE_LAYOUT_GENERAL, 1, &blit, VK_FILTER_LINEAR);
        image_barrier(cmd(), slot.small.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                      VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                      VK_ACCESS_TRANSFER_READ_BIT);
        copy_to_buffer(cmd(), slot.small, VK_IMAGE_LAYOUT_GENERAL, slot.read_width, slot.read_height,
                       slot.pixels.buffer);
    }
    to_host(cmd());
}

// The picture as the PCRTC reads it out, into `into` (a picture image, left general): false when there is none to
// make (no size, or too big)
bool record_scanout(Recorder &r, const Image &into, const Scanout &scan) {
    static bool said_too_big = false;
    VkExtent2D picture = picture_extent(scan);
    uint32_t w = picture.width, h = picture.height;

    if (w == 0 || h == 0) {
        return false;
    }
    if (w >= into.width || h >= into.height) {
        if (!said_too_big) {
            std::fprintf(stderr, "[port] scene renderer: a %ux%u picture exceeds its %ux%u scanout\n", w, h,
                         into.width - 1, into.height - 1);
            said_too_big = true;
        }
        return false;
    }
    struct {
        uint32_t width, height, pmode, bgcolor, scale_x, scale_y, denom_x, denom_y, src_width, src_height, pad[2];
        uint32_t c[2][8];
    } c{};
    SetWrites wr;
    c.width = w;
    c.height = h;
    c.pmode = scan.pmode;
    c.bgcolor = scan.bgcolor;
    const RasterScale raster = raster_scale();
    c.scale_x = raster.x;
    c.scale_y = raster.y;
    c.denom_x = raster.dx;
    c.denom_y = raster.dy;
    c.src_width = raster.width(scan.width);
    c.src_height = raster.height(scan.height);
    for (int i = 0; i < 2; i++) {
        const Scanout::Circuit &sc = scan.c[i];
        VkImageView view = g->dummy.view;
        const SurfaceImages *si = r.surface(sc.surface);
        if (sc.enabled && si != nullptr) {
            view = si->image.view;
            c.c[i][0] = 1;
        }
        c.c[i][1] = sc.dbx;
        c.c[i][2] = sc.dby;
        c.c[i][3] = sc.out_x;
        c.c[i][4] = sc.out_y;
        c.c[i][5] = sc.y_shift ? 1 : 0;
        c.c[i][6] = sc.ct24 ? 1 : sc.ct16 ? 2 : 0;
        wr.sampled(6 + i, view, g->samplers[3]);
    }
    wr.storage(into.view);
    r.kind(GPU_WORK_SCANOUT);
    // (its last picture's readers, the window's draws and a late readback, done first; what it held is not kept)
    image_barrier(cmd(), into.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                  VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                  VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT);
    vt().vkCmdBindPipeline(cmd(), VK_PIPELINE_BIND_POINT_COMPUTE, g->scan);
    bind_set(VK_PIPELINE_BIND_POINT_COMPUTE, make_set(wr));
    vt().vkCmdPushConstants(cmd(), g->layout, VK_SHADER_STAGE_ALL, 0, sizeof(c), &c);
    vt().vkCmdDispatch(cmd(), (w + 1 + 7) / 8, (h + 1 + 7) / 8, 1); // (the edge repeated: a column and a row more)
    return true;
}

// The picture drawn (record_scanout's, in drawn) anti-aliased by FXAA into the picture image: w by h pixels
void record_fxaa(const Image &drawn, const Image &into, uint32_t w, uint32_t h) {
    struct {
        uint32_t width, height;
        float texel[2];
    } c{w, h, {1.0f / static_cast<float>(drawn.width), 1.0f / static_cast<float>(drawn.height)}};
    SetWrites wr;

    image_barrier(cmd(), drawn.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                  VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                  VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    // (its last picture's readers done first, as record_scanout's)
    image_barrier(cmd(), into.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                  VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                  VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT);
    wr.sampled(6, drawn.view, g->samplers[7]); // (bilinear, clamped)
    wr.storage(into.view);
    vt().vkCmdBindPipeline(cmd(), VK_PIPELINE_BIND_POINT_COMPUTE, g->fxaa);
    bind_set(VK_PIPELINE_BIND_POINT_COMPUTE, make_set(wr));
    vt().vkCmdPushConstants(cmd(), g->layout, VK_SHADER_STAGE_ALL, 0, sizeof(c), &c);
    vt().vkCmdDispatch(cmd(), (w + 1 + 7) / 8, (h + 1 + 7) / 8, 1);
}

// SMAA's images and lookup textures made (the textures' upload recorded), at its first use: false when they could not be
bool smaa_ready() {
    constexpr VkDeviceSize area_bytes = sizeof(areaTexBytes), search_bytes = sizeof(searchTexBytes);
    const VkImageUsageFlags lookup_usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;

    if (g->smaa_tried) {
        return g->smaa_search.image != VK_NULL_HANDLE;
    }
    g->smaa_tried = true;
    const VkExtent2D storage = picture_storage_size();
    if (!create_image(g->smaa_edge_image, storage.width, storage.height, colour_format,
                      VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT) ||
        !create_image(g->smaa_weight_image, storage.width, storage.height, colour_format,
                      VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT) ||
        !create_image(g->smaa_area, AREATEX_WIDTH, AREATEX_HEIGHT, VK_FORMAT_R8G8_UNORM, lookup_usage) ||
        !create_image(g->smaa_search, SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT, VK_FORMAT_R8_UNORM, lookup_usage) ||
        !create_buffer(g->smaa_lookup, area_bytes + search_bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, Host::writes)) {
        for (Image *im : {&g->smaa_edge_image, &g->smaa_weight_image, &g->smaa_area, &g->smaa_search}) {
            destroy_image(*im);
        }
        destroy_buffer(g->smaa_lookup);
        return false;
    }
    std::memcpy(g->smaa_lookup.mapped, areaTexBytes, area_bytes);
    std::memcpy(static_cast<uint8_t *>(g->smaa_lookup.mapped) + area_bytes, searchTexBytes, search_bytes);
    const struct {
        const Image &image;
        VkDeviceSize offset;
        uint32_t width, height;
    } lookups[2] = {{g->smaa_area, 0, AREATEX_WIDTH, AREATEX_HEIGHT},
                    {g->smaa_search, area_bytes, SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT}};
    for (const auto &l : lookups) {
        VkBufferImageCopy copy{};
        copy.bufferOffset = l.offset;
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {l.width, l.height, 1};
        image_barrier(cmd(), l.image.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                      VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT,
                      VK_ACCESS_TRANSFER_WRITE_BIT);
        vt().vkCmdCopyBufferToImage(cmd(), g->smaa_lookup.buffer, l.image.image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
        image_barrier(cmd(), l.image.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                      VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                      VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    }
    return true;
}

// One of SMAA's passes: pipeline over w by h pixels, its set w
void record_smaa_pass(VkPipeline pipeline, const SetWrites &wr, uint32_t w, uint32_t h) {
    const VkExtent2D storage = picture_storage_size();
    struct {
        float metrics[4];
        uint32_t size[2];
    } c{{1.0f / static_cast<float>(storage.width), 1.0f / static_cast<float>(storage.height),
         static_cast<float>(storage.width), static_cast<float>(storage.height)},
        {w, h}};

    vt().vkCmdBindPipeline(cmd(), VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
    bind_set(VK_PIPELINE_BIND_POINT_COMPUTE, make_set(wr));
    vt().vkCmdPushConstants(cmd(), g->layout, VK_SHADER_STAGE_ALL, 0, sizeof(c), &c);
    vt().vkCmdDispatch(cmd(), (w + 1 + 7) / 8, (h + 1 + 7) / 8, 1);
}

// The picture drawn (record_scanout's, in drawn) anti-aliased by SMAA 1x into the picture image: w by h pixels. Its
// edges, then each edge's weights, then the picture blended by them (scn_smaa.glsl)
void record_smaa(const Image &drawn, const Image &into, uint32_t w, uint32_t h) {
    const Image &edges = g->smaa_edge_image, &weights = g->smaa_weight_image;
    VkClearColorValue none{};
    VkImageSubresourceRange range = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};

    // (the last picture's passes, which read them, done first; the edges cleared, as the weights search past the
    // picture)
    image_barrier(cmd(), edges.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                  VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    vt().vkCmdClearColorImage(cmd(), edges.image, VK_IMAGE_LAYOUT_GENERAL, &none, 1, &range);
    image_barrier(cmd(), edges.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                  VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                  VK_ACCESS_SHADER_WRITE_BIT);
    image_barrier(cmd(), drawn.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                  VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                  VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    SetWrites edge_set;
    edge_set.sampled(6, drawn.view, g->samplers[7]);
    edge_set.storage(edges.view);
    record_smaa_pass(g->smaa_edges, edge_set, w, h);

    image_barrier(cmd(), edges.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                  VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                  VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    image_barrier(cmd(), weights.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                  VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                  VK_ACCESS_SHADER_WRITE_BIT);
    SetWrites weight_set;
    weight_set.sampled(6, edges.view, g->samplers[7]);
    weight_set.sampled(7, g->smaa_area.view, g->samplers[7]);
    weight_set.sampled(9, g->smaa_search.view, g->samplers[3]); // (nearest, clamped)
    weight_set.storage(weights.view);
    record_smaa_pass(g->smaa_weights, weight_set, w, h);

    image_barrier(cmd(), weights.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                  VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                  VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    // (its last picture's readers done first, as record_scanout's)
    image_barrier(cmd(), into.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                  VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                  VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT);
    SetWrites blend_set;
    blend_set.sampled(6, drawn.view, g->samplers[7]);
    blend_set.sampled(7, weights.view, g->samplers[7]);
    blend_set.storage(into.view);
    record_smaa_pass(g->smaa_blend, blend_set, w, h);
}

static_assert(sizeof(PortScreenConstants) == 132, "screen.glsl's ScreenConstants");

// One screen shader pass: pipeline from the picture in from (its size said in c) into into, c's rect
void record_screen_pass(VkPipeline pipeline, const Image &from, const Image &into, const PortScreenConstants &c) {
    const uint32_t w = static_cast<uint32_t>(c.rect[2]), h = static_cast<uint32_t>(c.rect[3]);
    SetWrites wr;

    image_barrier(cmd(), from.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
                  VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                  VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    // (its last readers done first: the window's draws, a read-back, the next pass)
    image_barrier(cmd(), into.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                  VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT |
                      VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                  0, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT);
    wr.sampled(6, from.view, g->samplers[3]); // (read by texel)
    wr.storage(into.view);
    vt().vkCmdBindPipeline(cmd(), VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
    bind_set(VK_PIPELINE_BIND_POINT_COMPUTE, make_set(wr));
    vt().vkCmdPushConstants(cmd(), g->layout, VK_SHADER_STAGE_ALL, 0, sizeof(c), &c);
    vt().vkCmdDispatch(cmd(), (w + 1 + 7) / 8, (h + 1 + 7) / 8, 1);
}

// The picture in from (w by h pixels) drawn by the screen shader into the picture image: one pass, or Hyllian's two
// (the game's lines filtered along into screen_lines first). The grid as Holyland's, the picture's height standing
// for the window's letterbox.
void record_screen(const Image &from, const Image &into, uint32_t w, uint32_t h, const Scanout &scan, int shader,
                   const PortScreenLook &look) {
    const int iw = static_cast<int>(w), ih = static_cast<int>(h);
    const PortScreenGrid grid = port_screen_grid(static_cast<int>(scan.width), static_cast<int>(scan.height), 1, 1, ih);
    const float time_s = static_cast<float>(g->screen_pictures++) / 60.0f; // (the tape's clock: pictures, not the wall)

    if (shader != PORT_SCREEN_CRT_HYLLIAN) {
        record_screen_pass(g->screen_pipelines[shader], from, into,
                           port_screen_constants(&look, grid, iw, ih, iw, ih, time_s));
        return;
    }
    const int beams = static_cast<int>(grid.lines);
    record_screen_pass(g->screen_lines_pipeline, from, g->screen_lines,
                       port_screen_constants(&look, grid, iw, beams, iw, ih, time_s));
    record_screen_pass(g->screen_pipelines[shader], g->screen_lines, into,
                       port_screen_constants(&look, grid, iw, ih, iw, beams, time_s));
}

// The screen shader to draw now, its settings into look; PORT_SCREEN_OFF where there is none, or it cannot be (said
// once)
int screen_now(PortScreenLook &look) {
    static bool said_none = false;
    int shader;
    {
        std::lock_guard<std::mutex> hold(g->screen_lock);
        shader = g->screen_shader;
        look = g->screen_look;
    }
    if (shader <= PORT_SCREEN_OFF || shader >= PORT_SCREEN_COUNT) {
        return PORT_SCREEN_OFF;
    }
    bool ready = g->screen_pipelines[shader] != VK_NULL_HANDLE;
    if (ready && shader == PORT_SCREEN_CRT_HYLLIAN && g->screen_lines.image == VK_NULL_HANDLE) {
        const VkExtent2D storage = picture_storage_size();
        ready = g->screen_lines_pipeline != VK_NULL_HANDLE &&
                create_image(g->screen_lines, storage.width, storage.height, VK_FORMAT_R16G16B16A16_SFLOAT,
                             VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
        if (!ready) {
            destroy_image(g->screen_lines);
        }
    }
    if (!ready && !said_none) {
        std::fprintf(stderr, "[port] scene renderer: no screen shader %s here: the picture as drawn\n",
                     port_screen_shader(shader)->name);
        said_none = true;
    }
    return ready ? shader : PORT_SCREEN_OFF;
}

// An image a slot's picture passes through on its way (made at its first use): false when it could not be
bool pass_image_ready(Image &im) {
    if (im.image != VK_NULL_HANDLE) {
        return true;
    }
    const VkExtent2D storage = picture_storage_size();
    if (create_image(im, storage.width, storage.height, colour_format,
                     VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT)) {
        return true;
    }
    destroy_image(im);
    return false;
}

// The picture as the PCRTC reads it out into the slot's picture image, on its way anti-aliased by the method set
// (set_antialias) and drawn by the screen shader set (set_screen): false when there is none
bool record_shown(Recorder &r, Slot &slot, const Scanout &scan) {
    static bool said_no_image = false;
    int method = g->antialias.load(std::memory_order_relaxed);
    PortScreenLook look;
    const int shader = screen_now(look);

    if (method == PORT_AA_SMAA && !smaa_ready()) {
        method = PORT_AA_OFF;
    }
    const bool anti = method != PORT_AA_OFF, screened = shader != PORT_SCREEN_OFF;
    if (!anti && !screened) {
        return record_scanout(r, slot.picture, scan);
    }
    if (!pass_image_ready(slot.drawn) || (anti && screened && !pass_image_ready(slot.between))) {
        if (!said_no_image) {
            std::fprintf(stderr, "[port] scene renderer: no image for the picture's passes: the picture as drawn\n");
            said_no_image = true;
        }
        return record_scanout(r, slot.picture, scan);
    }
    if (!record_scanout(r, slot.drawn, scan)) {
        return false;
    }
    const VkExtent2D picture = picture_extent(scan);
    const uint32_t w = picture.width, h = picture.height;
    const Image &smoothed = screened ? slot.between : slot.picture;
    if (method == PORT_AA_SMAA) {
        record_smaa(slot.drawn, smoothed, w, h);
    } else if (method == PORT_AA_FXAA) {
        record_fxaa(slot.drawn, smoothed, w, h);
    }
    if (screened) {
        record_screen(anti ? slot.between : slot.drawn, slot.picture, w, h, scan, shader, look);
    }
    return true;
}

// A picture image written by record_scanout (and read back from) made ready for the window
void picture_to_window(const Image &picture) {
    image_barrier(cmd(), picture.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                  VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                  VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
}

// The picture as the PCRTC reads it out, into the slot's picture image (and its pixels, when asked for)
void record_picture(Recorder &r, Slot &slot, const Scanout &scan, unsigned want) {
    if (!record_shown(r, slot, scan)) {
        return;
    }
    slot.has_picture = true;
    const VkExtent2D picture = picture_extent(scan);
    slot.width = picture.width;
    slot.height = picture.height;
    slot.gs_width = scan.width;
    slot.gs_height = scan.height;
    slot.readback = planned_readback(want);
    record_readback(slot);
    picture_to_window(slot.picture);
}

// A picture between, the PCRTC's reading out, into its slot's picture (made at its first use): false when there is
// none to make
bool record_between_picture(Recorder &r, Slot &slot, const Scanout &scan) {
    const VkExtent2D storage = picture_storage_size();
    if (slot.picture.image == VK_NULL_HANDLE &&
        !create_image(slot.picture, storage.width, storage.height, colour_format, picture_usage)) {
        destroy_image(slot.picture);
        return false;
    }
    if (!record_shown(r, slot, scan)) {
        return false;
    }
    picture_to_window(slot.picture);
    slot.has_picture = true;
    const VkExtent2D picture = picture_extent(scan);
    slot.width = picture.width;
    slot.height = picture.height;
    slot.gs_width = scan.width;
    slot.gs_height = scan.height;
    return true;
}

// Whether the draw is in the picture recorded: the between-only draws (meshes whole) where the clipped meshes are drawn
// whole, the frame-only ones (VU1's pieces) where they are drawn as pieces
bool shown_here(const Draw &d, const Recorder &r) {
    bool whole = r.clipped == ClippedMeshes::whole;
    return d.shown == Shown::always || (d.shown == Shown::between_only) == whole;
}

constexpr uint32_t step_times_most = 8192;

// (STA_SCENE_STEP_TIMES) The next scene recorded timed: its query pool made at the first use
void arm_step_times() {
    auto &times = g->step_times;
    if (times.pool == VK_NULL_HANDLE) {
        VkQueryPoolCreateInfo qp{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        qp.queryType = VK_QUERY_TYPE_TIMESTAMP;
        qp.queryCount = step_times_most;
        if (!check(vt().vkCreateQueryPool(g->device, &qp, nullptr, &times.pool), "vkCreateQueryPool")) {
            times.pool = VK_NULL_HANDLE;
            return;
        }
    }
    times.armed = true;
}

// The scene's steps (put_scene first)
void record_steps(Recorder &r, const Scene &s) {
    r.bind_model_images(s);
    // STA_SCENE_STEPS=N (developers): each scene's first N steps only, to see what a step does to the picture
    static const char *steps_env = std::getenv("STA_SCENE_STEPS");
    size_t step_count = steps_env != nullptr ? std::min<size_t>(s.steps.size(), std::strtoull(steps_env, nullptr, 10))
                                             : s.steps.size();
    auto &times = g->step_times;
    bool timed = times.armed && times.pool != VK_NULL_HANDLE;
    times.written = 0;
    if (timed) {
        step_count = std::min<size_t>(step_count, step_times_most - 1);
        vt().vkCmdResetQueryPool(cmd(), times.pool, 0, step_times_most);
        vt().vkCmdWriteTimestamp(cmd(), VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, times.pool, times.written++);
    }
    auto stamp = [&] {
        if (timed) {
            vt().vkCmdWriteTimestamp(cmd(), VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, times.pool, times.written++);
        }
    };
    for (size_t i = 0; i < step_count; i++) {
        const Step &step = s.steps[i];
        if (step.kind == Step::Kind::draw) {
            if (shown_here(s.draws[step.index], r)) {
                r.draw(s, i);
            }
            stamp();
            continue;
        }
        r.end_pass();
        switch (step.kind) {
        case Step::Kind::blocks_to_gpu: r.blocks_to_gpu(s, step); break;
        case Step::Kind::gpu_upload: r.gpu_upload(s, step); break;
        case Step::Kind::spill: r.spill(s, step); break;
        case Step::Kind::fill: r.fill(s, step); break;
        case Step::Kind::local_copy: r.local_copy(s, step); break;
        case Step::Kind::texture_decode: r.texture_decode(s, step); break;
        case Step::Kind::screen_copy:
        case Step::Kind::feedback_copy: r.copy_region(s, step); break;
        case Step::Kind::shadow: r.shadow(s, step); break;
        case Step::Kind::draw: break;
        }
        stamp();
    }
    r.end_pass();
}

// (STA_SCENE_STEP_TIMES) The timed scene's steps by GPU time, the dearest first, and the time by kind of step; once
// its slot's work is done
void print_step_times(const Scene &s, Slot &slot, bool between) {
    auto &times = g->step_times;
    if (times.written < 2) {
        return;
    }
    check(vt().vkWaitForFences(g->device, 1, &slot.fence, VK_TRUE, UINT64_MAX), "vkWaitForFences");
    std::vector<uint64_t> t(times.written);
    if (!check(vt().vkGetQueryPoolResults(g->device, times.pool, 0, times.written, t.size() * sizeof(uint64_t),
                                          t.data(), sizeof(uint64_t), VK_QUERY_RESULT_64_BIT),
               "vkGetQueryPoolResults")) {
        return;
    }
    static const char *const kinds[] = {"draw", "blocks_to_gpu", "gpu_upload", "spill", "fill", "local_copy",
                                        "texture_decode", "feedback_copy", "shadow", "screen_copy"};
    const uint64_t mask = g->timestamp_bits >= 64 ? ~0ull : (1ull << g->timestamp_bits) - 1;
    std::vector<std::pair<double, size_t>> by_cost;
    double by_kind[std::size(kinds)] = {}, all = 0;
    for (size_t i = 0; i + 1 < times.written; i++) {
        double us = static_cast<double>((t[i + 1] - t[i]) & mask) * g->timestamp_ns * 1e-3;
        by_cost.emplace_back(us, i);
        by_kind[static_cast<size_t>(s.steps[i].kind)] += us;
        all += us;
    }
    std::sort(by_cost.begin(), by_cost.end(), std::greater<>());
    // before the steps: the slot's work from its start (a picture between's stand-ins copied, textures uploaded)
    uint64_t begun = 0;
    double before = -1;
    if (slot.stamps != VK_NULL_HANDLE &&
        vt().vkGetQueryPoolResults(g->device, slot.stamps, stamp_begun, 1, sizeof(begun), &begun, sizeof(begun),
                                   VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
        before = static_cast<double>((t[0] - begun) & mask) * g->timestamp_ns * 1e-3;
    }
    std::fprintf(stderr, "step times: vblank %llu (%s), %zu steps, %.1f us in all, %.1f before them;",
                 static_cast<unsigned long long>(g->vblanks), between ? "a picture between" : "its own",
                 by_cost.size(), all, before);
    for (size_t k = 0; k < std::size(kinds); k++) {
        if (by_kind[k] > 0) {
            std::fprintf(stderr, " %s %.1f", kinds[k], by_kind[k]);
        }
    }
    std::fprintf(stderr, "\n");
    for (size_t n = 0; n < std::min<size_t>(by_cost.size(), 40); n++) {
        const auto &[us, i] = by_cost[n];
        const Step &st = s.steps[i];
        std::fprintf(stderr, "  %7.1f us  step %4zu %s", us, i, kinds[static_cast<size_t>(st.kind)]);
        if (st.kind == Step::Kind::draw) {
            const Draw &d = s.draws[st.index];
            std::fprintf(stderr, " c%d z%d verts %u flags %03x src %d blend %d sc %d,%d-%d,%d", static_cast<int>(d.colour),
                         static_cast<int>(d.depth), d.vertex_count, d.constants.flags, static_cast<int>(d.source),
                         d.pipeline.blend.enable, d.scissor[0], d.scissor[1], d.scissor[2], d.scissor[3]);
            if (!d.pipeline.mesh && !d.pipeline.model) { // (the triangles' area at 1x: the pixels shaded, overlaps counted again)
                double area = 0;
                for (uint32_t v = d.first_vertex; v + 2 < d.first_vertex + d.vertex_count; v += 3) {
                    const Vertex &a = s.vertices[v], &b = s.vertices[v + 1], &c = s.vertices[v + 2];
                    area += std::fabs((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y)) / 2;
                }
                std::fprintf(stderr, " area %.0f", area);
            }
        } else {
            std::fprintf(stderr, " surface %d", static_cast<int>(st.surface));
        }
        std::fprintf(stderr, "\n");
    }
    times.armed = false;
}

// Upload immutable geometry once per backing buffer. Append to disjoint ranges while
// it is in flight. When full, pack the live scene again, keeping the old allocation
// until this slot's fence has passed. Vertices and morph targets share the buffer.
// materials: one of the scene's model_draws each, or empty for their own.
void put_models(Recorder &r, const Scene &scene, std::span<const PortModelSetup> setups,
                std::span<const PortModelMaterial> materials) {
    if (scene.model_draws.empty()) {
        return;
    }
    auto size_of = [](const ModelGeometry &geo) -> VkDeviceSize {
        const auto bytes = geo.vertices.size() * sizeof(PortModelVertex) + geo.targets.size() * sizeof(geo.targets[0]);
        return (bytes + 63) & ~VkDeviceSize{63};
    };
    VkDeviceSize needed = 0, all = 0;
    for (auto &geo : scene.model_geometry) {
        auto bytes = size_of(*geo);
        all += bytes;
        if (!geo->generation || geo->generation != g->model_generation) {
            needed += bytes;
        }
    }
    if (!g->model_generation || g->model_used + needed > g->model_buffer.size) {
        VkDeviceSize capacity = 8u << 20;
        while (capacity < all) {
            capacity *= 2;
        }
        Buffer next;
        if (!create_buffer(next, capacity, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, Host::writes)) {
            destroy_buffer(next);
            std::fprintf(stderr, "[port] scene renderer: native geometry buffer allocation failed\n");
            return;
        }
        if (g->model_buffer.buffer) {
            rec().old_models.push_back(g->model_buffer);
        }
        g->model_buffer = next;
        g->model_used = 0;
        ++g->model_generation;
    }

    r.setups_bytes = setups.size_bytes();
    r.setups_at = r.arena.put(setups.data(), r.setups_bytes);
    r.draws_bytes = scene.model_draws.size() * sizeof(ModelDraw);
    r.draws_at = r.arena.put(scene.model_draws.data(), r.draws_bytes);
    auto *draws = reinterpret_cast<ModelDraw *>(static_cast<uint8_t *>(r.arena.buffer->mapped) + r.draws_at);
    for (size_t i = 0; i < scene.model_draws.size(); i++) {
        const ModelGeometry &geo = *scene.model_geometry[i];
        if (geo.generation != g->model_generation) {
            auto *bytes = static_cast<uint8_t *>(g->model_buffer.mapped) + g->model_used;
            size_t vertices = geo.vertices.size() * sizeof(PortModelVertex);
            std::memcpy(bytes, geo.vertices.data(), vertices);
            if (!geo.targets.empty()) {
                std::memcpy(bytes + vertices, geo.targets.data(), geo.targets.size() * sizeof(geo.targets[0]));
            }
            geo.first_vertex = static_cast<uint32_t>(g->model_used / sizeof(PortModelVertex));
            geo.first_target = static_cast<uint32_t>((g->model_used + vertices) / sizeof(geo.targets[0]));
            geo.generation = g->model_generation;
            g->model_used += size_of(geo);
            ++g->model_uploads;
        }
        draws[i].first_vertex = geo.first_vertex;
        draws[i].targets_first = geo.first_target;
        if (i < materials.size()) {
            draws[i].material = materials[i];
        }
        if (!g->depth_float) {
            // 16-bit depth ties by itself (written from the scene's copy: the arena's memory is slow to read)
            draws[i].flags = scene.model_draws[i].flags & ~model_draw_over_map;
        }
    }
}

// The arena's part every recording of the scene puts there first, its meshes placed by `matrices` (the scene's own,
// or moved for a picture between)
void put_scene(Recorder &r, const Scene &s, const std::vector<MeshMatrices> &matrices,
               const std::vector<Vertex> *vertices = nullptr, std::span<const PortModelSetup> models = {},
               std::span<const PortModelMaterial> materials = {}) {
    put_models(r, s, models.empty() ? std::span<const PortModelSetup>(s.model_setups) : models, materials);
    const std::vector<Vertex> &v = vertices != nullptr ? *vertices : s.vertices;
    r.vertices_at = r.arena.put(v.data(), v.size() * sizeof(Vertex));
    r.vertices = v;
    r.matrices_bytes = matrices.size() * sizeof(MeshMatrices);
    r.matrices_at = r.arena.put(matrices.data(), r.matrices_bytes);
    r.turned = std::any_of(matrices.begin(), matrices.end(),
                           [](const MeshMatrices &m) { return (m.flags & mesh_turned) != 0; });
    r.block_bytes_at = r.arena.put(s.block_bytes.data(), s.block_bytes.size());
}

// The scene's steps, its meshes placed by `matrices` (its surfaces made first)
void record_steps_of(Recorder &r, const Scene &s, const std::vector<MeshMatrices> &matrices) {
    bool made_again = make_missing_surfaces();
    for (const auto &[id, desc] : s.surfaces_made) {
        make_surface(id, desc);
    }
    if (!s.surfaces_made.empty() || made_again) {
        barrier();
    }
    put_scene(r, s, matrices);
    make_textures(r, s);
    record_steps(r, s);
}

void record_scene(const Scene &s, const Scanout &scan, unsigned want, const std::vector<MeshMatrices> &matrices,
                  ClippedMeshes clipped) {
    Slot &slot = rec();
    Recorder r;
    r.clipped = clipped;

    r.arena.buffer = &slot.arena;
    r.arena.used = slot.arena_used;
    record_steps_of(r, s, matrices);
    record_picture(r, slot, scan, want);
    slot.arena_used = r.arena.used;
}

// The scene's steps without its picture: a game frame's vblank, whose picture is a picture between (make_own)
void record_scene_unshown(const Scene &s, const std::vector<MeshMatrices> &matrices, ClippedMeshes clipped) {
    Slot &slot = rec();
    Recorder r;
    r.clipped = clipped;

    r.arena.buffer = &slot.arena;
    r.arena.used = slot.arena_used;
    record_steps_of(r, s, matrices);
    slot.arena_used = r.arena.used;
}

// The picture as the PCRTC reads it out of the surfaces as they are (a picture between that could not be made)
void record_live_picture(Slot &slot, const Scanout &scan, unsigned want) {
    Recorder r;
    r.arena.buffer = &slot.arena;
    r.arena.used = slot.arena_used;
    record_picture(r, slot, scan, want);
    slot.arena_used = r.arena.used;
}

// What was let go of, destroyed once the current slot's work is done
void drop(const Drops &drops) {
    Slot &slot = g->slots[g->current];
    for (uint32_t id : drops.textures) {
        auto it = g->textures.find(id);
        if (it != g->textures.end()) {
            slot.textures_let_go.push_back(it->second);
            g->textures.erase(it);
        }
    }
    for (uint32_t id : drops.surfaces) {
        drop_surface(id);
    }
}

// STA_SCENE_TRACE=V (developers): vblank V's scene's steps on stderr
void trace(const Scene &s, const Scanout &scan) {
    static const char *const kinds[] = {"draw", "blocks_to_gpu", "gpu_upload", "spill", "fill", "local_copy",
                                        "texture_decode", "feedback_copy", "shadow", "screen_copy"};
    static const char *const sources[] = {"-", "texture", "surface", "copy"};
    for (const auto &[id, si] : g->surfaces) {
        const SurfaceDesc &d = si.desc;
        std::fprintf(stderr, "surface %u: base %u fbw %u psm %02x %ux%u%s\n", id, d.base, d.width_64, d.psm, d.width,
                     d.height, d.depth ? " depth" : "");
    }
    for (const auto &[id, d] : s.surfaces_made) {
        std::fprintf(stderr, "made surface %u: base %u fbw %u psm %02x %ux%u%s\n", id, d.base, d.width_64, d.psm, d.width,
                     d.height, d.depth ? " depth" : "");
    }
    for (const Step &st : s.steps) {
        if (st.kind != Step::Kind::draw) {
            size_t n = st.kind == Step::Kind::blocks_to_gpu || st.kind == Step::Kind::spill || st.kind == Step::Kind::fill
                           ? s.block_lists[st.index].size()
                           : 0;
            std::fprintf(stderr, "%s surface %d blocks %zu (first %u)", kinds[static_cast<int>(st.kind)],
                         static_cast<int>(st.surface), n, n ? s.block_lists[st.index][0] : 0);
            if (st.kind == Step::Kind::texture_decode) {
                const TextureFormat &f = s.textures[st.index].format;
                std::fprintf(stderr, ": tbp %u tbw %u psm %02x %ux%u", f.tbp, f.tbw, f.psm, f.width, f.height);
            }
            std::fprintf(stderr, "\n");
            continue;
        }
        const Draw &d = s.draws[st.index];
        std::fprintf(stderr,
                     "draw c%d z%d verts %u flags %03x tex %08x src %s %d blend %d/%d/%d zt %d zw %d zc %d mask %x "
                     "sc %d,%d-%d,%d\n",
                     static_cast<int>(d.colour), static_cast<int>(d.depth), d.vertex_count, d.constants.flags,
                     d.constants.tex, sources[static_cast<int>(d.source)], static_cast<int>(d.texture),
                     d.pipeline.blend.enable, static_cast<int>(d.pipeline.blend.dest),
                     static_cast<int>(d.pipeline.blend.op), d.pipeline.depth_test, d.pipeline.depth_write,
                     d.pipeline.depth_compare, d.pipeline.colour_mask, d.scissor[0], d.scissor[1], d.scissor[2],
                     d.scissor[3]);
    }
    const BuildStats &b = g->builder->stats();
    std::fprintf(stderr,
                 "totals: prims %llu (meshes' %llu, %llu of them clipped, %llu off the picture) draws %llu fills %llu spills %llu to_gpu %llu gpu_uploads %llu textures cpu %llu "
                 "gpu %llu reused %llu feedback %llu uploads skipped %llu done %llu (%llu KB)\n",
                 (unsigned long long)b.prims, (unsigned long long)b.mesh_prims,
                 (unsigned long long)b.mesh_prims_clipped, (unsigned long long)b.mesh_prims_off_picture,
                 (unsigned long long)b.draws, (unsigned long long)b.fills,
                 (unsigned long long)b.spills, (unsigned long long)b.blocks_to_gpu, (unsigned long long)b.gpu_uploads,
                 (unsigned long long)b.textures_cpu, (unsigned long long)b.textures_gpu,
                 (unsigned long long)b.textures_reused, (unsigned long long)b.feedback_copies,
                 (unsigned long long)b.uploads_skipped, (unsigned long long)b.uploads_done,
                 (unsigned long long)(b.upload_bytes / 1024));
    std::fprintf(stderr, "scanout %ux%u: circuit 2 surface %d (%u,%u)\n", scan.width, scan.height,
                 static_cast<int>(scan.c[1].surface), scan.c[1].dbx, scan.c[1].dby);
}

// ---- The front end's calls -------------------------------------------------------------------------
void back_draw(void *, const GsPrim *prim) {
    g->builder->draw(*prim);
}
void back_upload(void *, const GsUpload *u) {
    g->builder->upload(*u);
}
void back_copy(void *, uint64_t bitbltbuf, uint64_t trxpos, uint64_t trxreg) {
    g->builder->copy(bitbltbuf, trxpos, trxreg);
}
void back_load_clut(void *, uint64_t tex0, uint64_t texclut) {
    g->builder->load_clut(tex0, texclut);
}

void scene_close();
bool check_filter();
bool check_model_maths();

// A slot's command buffer, fence, descriptor sets, arena and timestamps (none when the queue has no timestamps)
bool create_slot(Slot &slot) {
    VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};

    pool.queueFamilyIndex = g->family;
    alloc.commandBufferCount = 1;
    alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    if (!check(vt().vkCreateCommandPool(g->device, &pool, nullptr, &slot.pool), "vkCreateCommandPool") ||
        !check(vt().vkCreateFence(g->device, &fence, nullptr, &slot.fence), "vkCreateFence") ||
        !slot.sets.make_first()) {
        return false;
    }
    alloc.commandPool = slot.pool;
    if (!check(vt().vkAllocateCommandBuffers(g->device, &alloc, &slot.cmd), "vkAllocateCommandBuffers") ||
        !ensure_arena(slot, 4u << 20)) {
        return false;
    }
    if (g->timestamp_bits != 0) {
        VkQueryPoolCreateInfo qp{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        qp.queryType = VK_QUERY_TYPE_TIMESTAMP;
        qp.queryCount = stamp_count;
        if (!check(vt().vkCreateQueryPool(g->device, &qp, nullptr, &slot.stamps), "vkCreateQueryPool")) {
            slot.stamps = VK_NULL_HANDLE; // (the budget then keeps its first guesses for the GPU)
        }
    }
    return true;
}

// What create_slot and create_picture made, destroyed (the slot's work done)
void destroy_slot(Slot &slot) {
    for (Image &im : slot.garbage) {
        destroy_image(im);
    }
    slot.garbage.clear();
    for (Buffer &b : slot.old_models) {
        destroy_buffer(b);
    }
    slot.old_models.clear();
    for (Image &im : slot.textures_let_go) {
        destroy_image(im);
    }
    slot.textures_let_go.clear();
    destroy_buffer(slot.arena);
    destroy_image(slot.picture);
    destroy_image(slot.drawn);
    destroy_image(slot.between);
    destroy_image(slot.small);
    destroy_buffer(slot.pixels);
    if (slot.stamps != VK_NULL_HANDLE) {
        vt().vkDestroyQueryPool(g->device, slot.stamps, nullptr);
    }
    slot.sets.destroy();
    if (slot.fence != VK_NULL_HANDLE) {
        vt().vkDestroyFence(g->device, slot.fence, nullptr);
    }
    if (slot.pool != VK_NULL_HANDLE) {
        vt().vkDestroyCommandPool(g->device, slot.pool, nullptr);
    }
    slot = Slot();
}

// A slot's picture image and the smaller one for readback at the GS's size (the scale's)
bool create_picture_images(Slot &slot) {
    const uint32_t least = std::min(g->scale_x, g->scale_y);
    const uint32_t small_side = (g->picture_side + least - 1) / least;
    const VkExtent2D storage = picture_storage_size();
    const bool fixed = g->render_width != 0;

    return create_image(slot.picture, storage.width, storage.height, colour_format, picture_usage) &&
           ((!fixed && g->scale_x == 1 && g->scale_y == 1) ||
            create_image(slot.small, fixed ? 640 : small_side, fixed ? 512 : small_side, colour_format,
                         VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT));
}

// (at open) the picture black, in the layout it has between vblanks; the smaller one general
void clear_picture(Slot &slot) {
    VkClearColorValue black{};
    VkImageSubresourceRange range = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};

    image_barrier(cmd(), slot.picture.image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                  VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    black.float32[3] = 1.0f;
    vt().vkCmdClearColorImage(cmd(), slot.picture.image, VK_IMAGE_LAYOUT_GENERAL, &black, 1, &range);
    image_barrier(cmd(), slot.picture.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                  VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                  VK_ACCESS_SHADER_READ_BIT);
    if (slot.small.image != VK_NULL_HANDLE) {
        to_general(slot.small, false);
    }
}

bool create_late() {
    VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    VkCommandBufferAllocateInfo alloc{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};

    pool.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    pool.queueFamilyIndex = g->family;
    if (!check(vt().vkCreateCommandPool(g->device, &pool, nullptr, &g->late_pool), "vkCreateCommandPool") ||
        !check(vt().vkCreateFence(g->device, &fence, nullptr, &g->late_fence), "vkCreateFence")) {
        return false;
    }
    alloc.commandPool = g->late_pool;
    alloc.commandBufferCount = 1;
    alloc.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    return check(vt().vkAllocateCommandBuffers(g->device, &alloc, &g->late_cmd), "vkAllocateCommandBuffers");
}

// A zone of a thread's, as the frame profiler shows it (port/include/port/zones.h)
class ThreadZone {
public:
    ThreadZone(ZoneId *id, const char *name, ZoneKind kind)
        : zone_(port_zone_named(id, name, kind)), on_(port_zone_begin(zone_)) {}
    ~ThreadZone() {
        if (on_) {
            port_zone_end(zone_);
        }
    }
    ThreadZone(const ThreadZone &) = delete;
    ThreadZone &operator=(const ThreadZone &) = delete;

private:
    ZoneId zone_;
    int on_;
};

// A slot's whole picture read back now, its work done but its pixels not read with it: waits for the GPU (all the
// work submitted so far)
bool read_late(Slot &slot) {
    VkCommandBufferBeginInfo begin_info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    VkSubmitInfo submit_info{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    VkCommandBuffer c = g->late_cmd;

    // A repeat check can promote a just-submitted small readback to a full one.
    // Its old allocation must remain valid until that submission completes.
    if (slot.in_flight && !check(vt().vkWaitForFences(g->device, 1, &slot.fence, VK_TRUE, UINT64_MAX),
                                 "vkWaitForFences (late readback)")) {
        return false;
    }
    if (!ensure_pixel_buffer(slot, slot.width, slot.height)) {
        return false;
    }
    begin_info.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (!check(vt().vkResetCommandPool(g->device, g->late_pool, 0), "vkResetCommandPool") ||
        !check(vt().vkBeginCommandBuffer(c, &begin_info), "vkBeginCommandBuffer")) {
        return false;
    }
    image_barrier(c, slot.picture.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                  VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                  VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    copy_to_buffer(c, slot.picture, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, slot.width, slot.height, slot.pixels.buffer);
    image_barrier(c, slot.picture.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                  VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                  VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    to_host(c);
    if (!check(vt().vkEndCommandBuffer(c), "vkEndCommandBuffer") ||
        !check(vt().vkResetFences(g->device, 1, &g->late_fence), "vkResetFences")) {
        return false;
    }
    submit_info.commandBufferCount = 1;
    submit_info.pCommandBuffers = &c;
    bool submitted;
    {
        std::lock_guard<std::recursive_mutex> hold(queue_lock);
        submitted = check(vt().vkQueueSubmit(g->queue, 1, &submit_info, g->late_fence), "vkQueueSubmit");
    }
    static ZoneId zone;
    ThreadZone wait(&zone, "scene: pixels read back late", ZONE_WAIT);
    if (!submitted ||
        !check(vt().vkWaitForFences(g->device, 1, &g->late_fence, VK_TRUE, UINT64_MAX), "vkWaitForFences")) {
        return false;
    }
    slot.readback = Readback::full;
    slot.read_width = slot.width;
    slot.read_height = slot.height;
    return true;
}

// The given slot's pixels as frame->want asks: the PORT_GS_* bits given. Its image goes out by the scanout ring
// (PortGsRenderer::take_picture), so PORT_GS_IMAGE is said given where the window can take it.
int give(Slot &slot, PortGsFrame *frame) {
    int gave = (frame->want & PORT_GS_IMAGE) && g->swapchain ? PORT_GS_IMAGE : 0;
    // (a renderer that cannot leave the picture on the GPU gives pixels instead; a request without the image, the
    // flash recorder's small pixels, is not that: it read the whole picture back late, waiting for the GPU, every vblank)
    bool image_kept_back = (frame->want & PORT_GS_IMAGE) && gave == 0;
    bool pixels = (frame->want & (PORT_GS_PIXELS | PORT_GS_SMALL)) || image_kept_back;
    if (!pixels) {
        return gave;
    }
    bool need_full = (frame->want & PORT_GS_PIXELS) || image_kept_back;
    if ((slot.readback == Readback::none || (need_full && slot.readback != Readback::full)) && !read_late(slot)) {
        return gave;
    }
    frame->width = slot.read_width;
    frame->height = slot.read_height;
    std::memcpy(frame->rgba, slot.pixels.mapped, static_cast<size_t>(frame->width) * frame->height * 4);
    return gave | (slot.readback == Readback::full ? PORT_GS_PIXELS : PORT_GS_SMALL);
}

void start_thread();
void stop_thread();

int scene_open(PortGsPacing pacing, uint32_t scale_x, uint32_t scale_y) {
    static const GsBackEnd back = {nullptr, back_draw, back_upload, back_copy, back_load_clut};

    g = new VkState();
    g->pacing = pacing;
    const char *materials = std::getenv("STA_NATIVE_MATERIALS");
    g->native_materials = port_options.draw_native && (!materials || std::strcmp(materials, "0") != 0);
    g->depth_float = g->native_materials && std::getenv("STA_NATIVE_D32") != nullptr;
    if (std::getenv("STA_MOTION_CHECK") != nullptr) {
        g->motion_check.emplace();
    }
    g->native_history = port_options.draw_native && !port_options.compare_renderers && !port_options.record_gs &&
                        port_options.vu1 == PORT_VU1_C && !std::getenv("STA_SCREEN_RECORD_FALLBACK") &&
                        (!std::getenv("STA_NATIVE_UI") || std::strcmp(std::getenv("STA_NATIVE_UI"), "0") != 0);
    g->scale_x = std::clamp(scale_x, 1u, static_cast<uint32_t>(PORT_GS_SCALE_MOST));
    g->scale_y = std::clamp(scale_y, 1u, static_cast<uint32_t>(PORT_GS_SCALE_MOST));
    g->render_width = port_options.render_width;
    g->render_height = port_options.render_height;
    g->picture_side = picture_side_for(g->scale_x, g->scale_y);
    if (!create_instance() || !pick_device() || !create_device() || !create_layout() || !create_pipelines() ||
        !create_samplers()) {
        std::fprintf(stderr, "[port] scene renderer: did not start\n");
        scene_close();
        return 0;
    }
    if (!create_buffer(g->vram, GS_VRAM_BYTES,
                       VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
                           VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                       Host::none) ||
        !create_buffer(g->tables, (32 + GS_SWIZZLE_TABLE_ENTRIES) * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                       Host::writes)) {
        scene_close();
        return 0;
    }
    {
        auto *t = static_cast<uint32_t *>(g->tables.mapped);
        for (int l = 0; l < GS_LAYOUT_COUNT; l++) {
            const GsLayoutInfo *info = gs_layout_info(static_cast<GsLayout>(l));
            t[l * 4 + 0] = info->page_width;
            t[l * 4 + 1] = info->page_height;
            t[l * 4 + 2] = info->units_per_block;
            t[l * 4 + 3] = info->table_offset;
        }
        std::memcpy(t + 32, gs_swizzle_tables(), static_cast<size_t>(GS_SWIZZLE_TABLE_ENTRIES) * 4);
    }
    for (Slot &slot : g->slots) {
        if (!create_slot(slot) || !create_picture_images(slot)) {
            scene_close();
            return 0;
        }
    }
    if (!create_late()) {
        scene_close();
        return 0;
    }
    g->front = gs_front_create(&back);
    g->counted = {};
    g->builder = std::make_unique<Builder>(g->scale_x, g->scale_y, g->native_history);
    if (g->front == nullptr) {
        scene_close();
        return 0;
    }
    // the GPU's copy of the GS's memory starts zeroed, and the dummy texture made
    if (!create_image(g->dummy, 1, 1, colour_format, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT) ||
        !begin()) {
        scene_close();
        return 0;
    }
    to_general(g->dummy, true);
    for (Slot &slot : g->slots) {
        clear_picture(slot);
    }
    vt().vkCmdFillBuffer(cmd(), g->vram.buffer, 0, VK_WHOLE_SIZE, 0);
    barrier();
    submit();
    g->filter_unit = check_filter();
    if (!check_model_maths()) {
        scene_close();
        return 0;
    }
    if (g->swapchain) {
        g->shared.instance = g->instance;
        g->shared.physical_device = g->physical;
        g->shared.device = g->device;
        g->shared.queue_family = g->family;
        g->shared.lock_queue = lock_queue;
        g->shared.unlock_queue = unlock_queue;
    }
    start_thread();
    return 1;
}

// Whether the GPU's filter gives the GS's bilinear exactly (scn_filter.glsl, scn_filter_check.comp): both ways over an
// image of random texels at a million points, clamped and repeated, on the GPU, waited for. STA_SCENE_FILTER=fetch4 or
// unit (developers'): the one chosen without the check. One thread: the caller's, at the start.
bool check_filter() {
    if (const char *e = std::getenv("STA_SCENE_FILTER"); e != nullptr) {
        return std::strcmp(e, "unit") == 0;
    }
    constexpr uint32_t width = 40, height = 24; // (not powers of two: the wrap's arithmetic is checked too)
    Image image;
    Buffer texels, count;
    VkPipeline pipeline = compute_pipeline(scn_filter_check_comp_spv, sizeof(scn_filter_check_comp_spv));
    bool exact = false;
    int index = g->current;
    if (pipeline != VK_NULL_HANDLE &&
        create_image(image, width, height, colour_format, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT) &&
        create_buffer(texels, VkDeviceSize{width} * height * 4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, Host::writes) &&
        create_buffer(count, 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, Host::reads) &&
        begin()) {
        auto *bytes = static_cast<uint8_t *>(texels.mapped);
        for (uint32_t i = 0; i < width * height * 4; i++) {
            bytes[i] = static_cast<uint8_t>((i * 2654435761u) >> 24); // (texels all over the range, the same each run)
        }
        to_general(image, false);
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {width, height, 1};
        vt().vkCmdCopyBufferToImage(cmd(), texels.buffer, image.image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
        vt().vkCmdFillBuffer(cmd(), count.buffer, 0, 4, 0);
        barrier();
        vt().vkCmdBindPipeline(cmd(), VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
        for (uint32_t clamped = 0; clamped < 2; clamped++) {
            SetWrites w;
            w.buffer(0, count.buffer, 0, 4);
            w.sampled(6, image.view, g->samplers[clamped != 0 ? 7 : 4]); // (linear: clamped both ways, or repeated)
            bind_set(VK_PIPELINE_BIND_POINT_COMPUTE, make_set(w));
            vt().vkCmdPushConstants(cmd(), g->layout, VK_SHADER_STAGE_ALL, 0, sizeof(clamped), &clamped);
            vt().vkCmdDispatch(cmd(), 128, 128, 1);
        }
        barrier();
        submit();
        Slot &slot = g->slots[index];
        if (check(vt().vkWaitForFences(g->device, 1, &slot.fence, VK_TRUE, UINT64_MAX), "vkWaitForFences")) {
            uint32_t differ = *static_cast<const uint32_t *>(count.mapped);
            exact = differ == 0;
            std::fprintf(stderr, "[port] scene renderer: the GS's bilinear %s\n",
                         exact ? "by the GPU's filter (exact here)"
                               : "by four fetches (the GPU's filter is not exact here)");
        }
    }
    vt().vkDeviceWaitIdle(g->device);
    destroy_image(image);
    destroy_buffer(texels);
    destroy_buffer(count);
    if (pipeline != VK_NULL_HANDLE) {
        vt().vkDestroyPipeline(g->device, pipeline, nullptr);
    }
    return exact;
}

// ---- STA_SCENE_MODEL_CHECK=1 (developers): the draw records' maths on the GPU (scn_model.glsl, the shader's) against
// the C's (port/platform/model_maths.c, checked against VU1), on made-up draws in every mode (model_samples.h): every
// vertex of each sample's passes placed both ways, compared, and the count of those unlike printed. Once at the start;
// one thread: the caller's.

static_assert(sizeof(PortModelSetup) == 1840, "scn_model.glsl's ModelSetup");
static_assert(sizeof(PortModelVertex) == 64, "scn_model.glsl's ModelVertex");

// scn_model_check.comp's ModelCase
struct ModelCase {
    uint32_t setup, pass, vertex, index, targets_first, targets_count;
    float alpha_probe;
    uint32_t unused;
    float material[3][4];
};
static_assert(sizeof(ModelCase) == 80, "scn_model_check.comp's ModelCase");

// The regular synthetic draws use nonnegative colours. Exercise the signed
// inputs seen on the ferry as well as fractional and byte boundaries.
constexpr std::array<std::array<float, 2>, 10> alpha_probes{{
    {-4, 252}, {-7, 249}, {-10, 246}, {-7.75f, 249}, {-0.75f, 0},
    {-256, 0}, {-257, 255}, {0, 0}, {128.5f, 128.5f}, {255, 255}
}};

// The cases and what the C made of them
struct ModelCheckInput {
    std::vector<PortModelSetup> setups;
    std::vector<PortModelVertex> vertices;
    std::vector<std::array<float, 4>> targets;
    std::vector<ModelCase> cases;
    std::vector<PortModelPlaced> placed;
    std::vector<uint32_t> effects; // each case's setup's effects (the waves' steps: below)
};

// One sample's vertices, its passes' cases, and the C's placing of them
void add_model_sample(ModelCheckInput &in, uint32_t seed) {
    auto sample = std::make_unique<PortModelSample>(port_model_sample(seed));
    PortModelState state = port_model_sample_state(sample.get());
    PortModelMaterial material = port_model_material(&sample->batch, sample->effect_colour);
    PortModelMorphLayout morph{sample->record.morph_count, sample->record.morph_mode};
    PortModelVertex vertices[31];
    float targets[PORT_MODEL_SAMPLE_BLOCK_QWORDS][4];
    uint32_t count = sample->batch.vertex_count;
    int32_t target_count = port_model_vertices_read(sample->block, sample->batch.vertex_qwords, count,
                                                    sample->record.vertex_format, morph, vertices, targets,
                                                    PORT_MODEL_SAMPLE_BLOCK_QWORDS);
    if (target_count < 0 || count > 31) {
        return;
    }
    auto setup_index = static_cast<uint32_t>(in.setups.size());
    auto first_vertex = static_cast<uint32_t>(in.vertices.size());
    auto first_target = static_cast<uint32_t>(in.targets.size());
    in.setups.push_back(port_model_setup(&state));
    in.vertices.insert(in.vertices.end(), vertices, vertices + count);
    for (int32_t t = 0; t < target_count; t++) {
        in.targets.push_back({targets[t][0], targets[t][1], targets[t][2], targets[t][3]});
    }
    PortModelBatchVertices batch{vertices, count, targets, static_cast<uint32_t>(target_count), 0};
    PortModelPass passes[2] = {port_model_sample_first_pass(sample.get()), PORT_MODEL_LIGHT_MAPPED};
    int pass_count = sample->batch.pass == PORT_PASS_LIGHT_MAP ? 2 : 1;
    for (int k = 0; k < pass_count; k++) {
        PortModelPlaced placed[31];
        port_model_place(&in.setups[setup_index], &material, passes[k], &batch, placed);
        for (uint32_t i = 0; i < count; i++) {
            ModelCase c{};
            c.setup = setup_index;
            c.pass = static_cast<uint32_t>(passes[k]);
            c.vertex = first_vertex + i;
            c.index = i;
            c.targets_first = first_target;
            c.targets_count = static_cast<uint32_t>(target_count);
            c.alpha_probe = alpha_probes[in.cases.size() % alpha_probes.size()][0];
            std::memcpy(c.material, material.rows, sizeof(c.material));
            in.cases.push_back(c);
            in.placed.push_back(placed[i]);
            in.effects.push_back(in.setups[setup_index].effects);
        }
    }
}

bool near_enough(double gpu, double c, double units, double part) {
    return std::fabs(gpu - c) <= units + part * std::fabs(c);
}

// What the GPU made of a case, as scn_model_check.comp writes it
struct ModelOut {
    float screen[4], clip[4], stq_fog[4], colour[4], flags[4];
};
static_assert(sizeof(ModelOut) == 80, "scn_model_check.comp's five vec4");

struct ModelCheckCount {
    uint64_t unlike = 0, fog_edges = 0;
};

// One case compared. The GPU's sin, sqrt and division are not the host's to the last bit: the place to a part in
// 100,000 of its largest lane (a part in 10,000 with a wave, where a phase on a step's edge moves it by the step),
// colours to a hundredth, visibility exact. F and a light map's alpha may differ where
// the fixed-point fog sits on a unit's edge: counted apart (they must be few).
void compare_model_case(const ModelOut &gpu, const PortModelPlaced &c, uint32_t effects, ModelCheckCount &count,
                        uint32_t case_index) {
    uint32_t gpu_flags = 0;
    std::memcpy(&gpu_flags, &gpu.flags[0], 4);
    double part = (effects & (PORT_MODEL_EFFECT_RIPPLE | PORT_MODEL_EFFECT_SCREEN_ST_WAVED |
                              PORT_MODEL_EFFECT_POSITION_WAVE)) != 0
                      ? 1e-4
                      : 1e-5;
    const char *what = nullptr;
    double largest = 0;
    for (int lane = 0; lane < 4; lane++) {
        largest = std::max({largest, std::fabs(double{c.screen[lane]}), std::fabs(double{c.clip[lane]})});
    }
    for (int lane = 0; lane < 4 && what == nullptr; lane++) {
        if (!near_enough(gpu.screen[lane], c.screen[lane], part * largest + 1e-4, 0) ||
            !near_enough(gpu.clip[lane], c.clip[lane], part * largest + 1e-4, 0)) {
            what = "place";
        }
    }
    for (int lane = 0; lane < 3 && what == nullptr; lane++) {
        if (!near_enough(gpu.stq_fog[lane], c.stq[lane], 1e-3, part * 10)) {
            what = "S T Q";
        }
    }
    if (what == nullptr && gpu.flags[1] != alpha_probes[case_index % alpha_probes.size()][1]) {
        what = "vertex alpha conversion";
    }
    // A visibility change loses a triangle even if the two fog colours are identical.
    const FogMatch fog = compare_fog(gpu.stq_fog[3], gpu_flags, c.fog, c.flags);
    if (what == nullptr && fog == FogMatch::visibility) {
        what = "fog visibility";
    }
    bool fog_alike = fog == FogMatch::same;
    for (int lane = 0; lane < 4 && what == nullptr; lane++) {
        if (!near_enough(gpu.colour[lane], c.colour[lane], 1e-2, 1e-4) && (fog_alike || lane != 3)) {
            what = "colour";
        }
    }
    if (what == nullptr && (gpu_flags & PORT_PLACED_NO_KICK) != (c.flags & PORT_PLACED_NO_KICK)) {
        what = "kick";
    }
    if (what == nullptr && !fog_alike) {
        if (fog == FogMatch::edge) {
            count.fog_edges++;
            return;
        }
        what = "fog";
    }
    if (what == nullptr) {
        return;
    }
    if (count.unlike++ < 8) {
        std::fprintf(stderr,
                     "[port] scene renderer: model maths case %u: %s unlike the C's (GPU screen %g %g %g %g, C %g %g "
                     "%g %g; GPU colour %g %g %g %g, C %g %g %g %g; F %g, %g)\n",
                     case_index, what, gpu.screen[0], gpu.screen[1], gpu.screen[2], gpu.screen[3], c.screen[0],
                     c.screen[1], c.screen[2], c.screen[3], gpu.colour[0], gpu.colour[1], gpu.colour[2],
                     gpu.colour[3], c.colour[0], c.colour[1], c.colour[2], c.colour[3], gpu.stq_fog[3], c.fog);
    }
}

bool fill_buffer(Buffer &b, const void *bytes, size_t size) {
    if (!create_buffer(b, std::max<VkDeviceSize>(size, 16), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, Host::writes)) {
        return false;
    }
    if (size != 0) {
        std::memcpy(b.mapped, bytes, size);
    }
    return true;
}

bool check_model_maths() {
    if (const char *e = std::getenv("STA_SCENE_MODEL_CHECK"); e == nullptr || std::strcmp(e, "1") != 0) {
        return true;
    }
    constexpr uint32_t samples = 20000;
    ModelCheckInput in;
    for (uint32_t seed = 1; seed <= samples; seed++) {
        add_model_sample(in, seed);
    }
    auto cases = static_cast<uint32_t>(in.cases.size());
    Buffer setups, vertices, targets, case_buffer, out;
    VkPipeline pipeline = compute_pipeline(scn_model_check_comp_spv, sizeof(scn_model_check_comp_spv));
    int index = g->current;
    bool ran = false;
    if (pipeline != VK_NULL_HANDLE && cases != 0 &&
        fill_buffer(setups, in.setups.data(), in.setups.size() * sizeof(PortModelSetup)) &&
        fill_buffer(vertices, in.vertices.data(), in.vertices.size() * sizeof(PortModelVertex)) &&
        fill_buffer(targets, in.targets.data(), in.targets.size() * sizeof(in.targets[0])) &&
        fill_buffer(case_buffer, in.cases.data(), in.cases.size() * sizeof(ModelCase)) &&
        create_buffer(out, VkDeviceSize{cases} * sizeof(ModelOut), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, Host::reads) &&
        begin()) {
        SetWrites w;
        w.buffer(0, setups.buffer, 0, setups.size);
        w.buffer(1, vertices.buffer, 0, vertices.size);
        w.buffer(2, targets.buffer, 0, targets.size);
        w.buffer(3, case_buffer.buffer, 0, case_buffer.size);
        w.buffer(4, out.buffer, 0, out.size);
        vt().vkCmdBindPipeline(cmd(), VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
        bind_set(VK_PIPELINE_BIND_POINT_COMPUTE, make_set(w));
        vt().vkCmdPushConstants(cmd(), g->layout, VK_SHADER_STAGE_ALL, 0, sizeof(cases), &cases);
        vt().vkCmdDispatch(cmd(), (cases + 63) / 64, 1, 1);
        barrier();
        submit();
        Slot &slot = g->slots[index];
        ran = check(vt().vkWaitForFences(g->device, 1, &slot.fence, VK_TRUE, UINT64_MAX), "vkWaitForFences");
    }
    ModelCheckCount count;
    if (ran) {
        const auto *gpu = static_cast<const ModelOut *>(out.mapped);
        for (uint32_t i = 0; i < cases; i++) {
            compare_model_case(gpu[i], in.placed[i], in.effects[i], count, i);
        }
        std::fprintf(stderr,
                     "[port] scene renderer: model maths on the GPU (STA_SCENE_MODEL_CHECK): %u vertices of %zu "
                     "made-up batches, %llu unlike the C's, %llu with the fog on a unit's edge\n",
                     cases, in.setups.size(), static_cast<unsigned long long>(count.unlike),
                     static_cast<unsigned long long>(count.fog_edges));
    } else {
        std::fprintf(stderr, "[port] scene renderer: model maths on the GPU (STA_SCENE_MODEL_CHECK): not run\n");
    }
    vt().vkDeviceWaitIdle(g->device);
    for (Buffer *b : {&setups, &vertices, &targets, &case_buffer, &out}) {
        destroy_buffer(*b);
    }
    if (pipeline != VK_NULL_HANDLE) {
        vt().vkDestroyPipeline(g->device, pipeline, nullptr);
    }
    return ran && count.unlike == 0;
}

void scene_close() {
    stop_thread();
    if (g == nullptr) {
        return;
    }
    if (g->device != VK_NULL_HANDLE) {
        vt().vkDeviceWaitIdle(g->device);
        gs_gpu_time_destroy(g->gpu_time);
        if (g->pictures_between != 0) {
            std::fprintf(stderr,
                         "[port] scene renderer: %llu pictures between; batches moved %llu, cut %llu, not in the "
                         "frame before %llu\n",
                         static_cast<unsigned long long>(g->pictures_between),
                         static_cast<unsigned long long>(g->between_count.moved),
                         static_cast<unsigned long long>(g->between_count.cut),
                         static_cast<unsigned long long>(g->between_count.unpaired));
        }
        if (g->motion_check) {
            const MotionCheck::Found &found = g->motion_check->found();
            const double joints = found.joints != 0 ? static_cast<double>(found.joints) : 1.0;
            std::fprintf(stderr,
                         "[port] scene renderer: motion check: %llu moving joints, %.3f units off the game's own, "
                         "%.3f had they not been moved; %llu bones, %llu stretched\n",
                         static_cast<unsigned long long>(found.joints), found.off / joints, found.unmade / joints,
                         static_cast<unsigned long long>(found.bones),
                         static_cast<unsigned long long>(found.stretched));
        }
        if (g->lead_count.turned + g->lead_count.other != 0) {
            std::fprintf(stderr,
                         "[port] scene renderer: instant mouse look: batches turned %llu, fixed to the view %llu, "
                         "through neither of the frame's projections %llu; triangles VU1 placed on the frame "
                         "turned %llu\n",
                         static_cast<unsigned long long>(g->lead_count.turned),
                         static_cast<unsigned long long>(g->lead_count.view_fixed),
                         static_cast<unsigned long long>(g->lead_count.other),
                         static_cast<unsigned long long>(g->world_triangles_turned));
        }
        if (g->pulled.offered != 0) {
            std::fprintf(stderr,
                         "[port] scene renderer: pictures between by pull: %llu offered, %llu made; left out: %llu "
                         "passed, %llu for a nearer moment, %llu with none to make (a cut, no frame), %llu with no room "
                         "on the GPU by their time, %llu for the game's own (the renderer behind); a picture between %.2f ms to record, %.2f on the GPU (planned)\n",
                         static_cast<unsigned long long>(g->pulled.offered),
                         static_cast<unsigned long long>(g->pulled.made),
                         static_cast<unsigned long long>(g->pulled.passed),
                         static_cast<unsigned long long>(g->pulled.later_nearer),
                         static_cast<unsigned long long>(g->pulled.none),
                         static_cast<unsigned long long>(g->pulled.no_room),
                         static_cast<unsigned long long>(g->pulled.game_first),
                         g->budget.cpu_s(PictureKind::between) * 1e3, g->budget.gpu_s(PictureKind::between) * 1e3);
        }
        if (g->own_left_out != 0) {
            std::fprintf(stderr, "[port] scene renderer: %llu vblanks' pictures left out, the renderer behind the game\n",
                         static_cast<unsigned long long>(g->own_left_out));
        }
        if (g->textures_most.count != 0) {
            std::fprintf(stderr, "[port] scene renderer: at most %zu textures held, %.1f MB\n", g->textures_most.count,
                         static_cast<double>(g->textures_most.bytes) / (1 << 20));
        }
        if (g->pipelines_made.count != 0) {
            std::fprintf(stderr,
                         "[port] scene renderer: %llu draw pipelines made at their first draws, %.1f ms in all, %.1f ms "
                         "the most\n",
                         static_cast<unsigned long long>(g->pipelines_made.count), g->pipelines_made.total_ms,
                         g->pipelines_made.most_ms);
        }
        if (g->repeats.shown != 0 || g->repeats.checked != 0) {
            std::fprintf(stderr,
                         "[port] scene renderer: %llu vblanks' pictures shown again with no GPU work (the last one's: "
                         "nothing new sent)",
                         static_cast<unsigned long long>(g->repeats.shown));
            if (g->repeats.checked != 0) {
                std::fprintf(stderr, "; checked (STA_SCENE_REPEAT_CHECK): %llu made all the same, %llu of them differ",
                             static_cast<unsigned long long>(g->repeats.checked),
                             static_cast<unsigned long long>(g->repeats.differ));
            }
            std::fprintf(stderr, "\n");
        }
        destroy_stand_ins(g->stand_ins);
        for (auto &[id, si] : g->surfaces) {
            destroy_image(si.image);
            destroy_image(si.copy);
        }
        for (auto &[id, im] : g->textures) {
            destroy_image(im);
        }
        for (Image &im : g->texture_pool.spare) {
            destroy_image(im);
        }
        if (g->builder != nullptr && g->builder->stats().shadows_native != 0) {
            std::fprintf(stderr, "[port] scene renderer: the game's shadow drawn the PC's way %llu times\n",
                         static_cast<unsigned long long>(g->builder->stats().shadows_native));
        }
        if (g->texture_pool.made != 0) {
            std::fprintf(stderr, "[port] scene renderer: texture images made %llu, reused from the pool %llu\n",
                         static_cast<unsigned long long>(g->texture_pool.made),
                         static_cast<unsigned long long>(g->texture_pool.reused));
        }
        destroy_image(g->dummy);
        destroy_image(g->shadow_depth_image);
        destroy_image(g->shadow_count_image);
        for (Image *im : {&g->smaa_edge_image, &g->smaa_weight_image, &g->smaa_area, &g->smaa_search}) {
            destroy_image(*im);
        }
        destroy_buffer(g->smaa_lookup);
        for (VkPipeline p : g->screen_pipelines) {
            if (p != VK_NULL_HANDLE) {
                vt().vkDestroyPipeline(g->device, p, nullptr);
            }
        }
        destroy_image(g->screen_lines);
        for (auto &[taps, samplers] : g->grazing_samplers) {
            for (VkSampler sm : samplers) {
                vt().vkDestroySampler(g->device, sm, nullptr);
            }
        }
        if (g->step_times.pool != VK_NULL_HANDLE) {
            vt().vkDestroyQueryPool(g->device, g->step_times.pool, nullptr);
        }
        for (Slot &slot : g->slots) {
            destroy_slot(slot);
        }
        for (Slot &slot : g->betweens) {
            destroy_slot(slot);
        }
        if (g->late_fence != VK_NULL_HANDLE) {
            vt().vkDestroyFence(g->device, g->late_fence, nullptr);
        }
        if (g->late_pool != VK_NULL_HANDLE) {
            vt().vkDestroyCommandPool(g->device, g->late_pool, nullptr);
        }
        for (auto &[key, p] : g->draw_pipelines) {
            vt().vkDestroyPipeline(g->device, p, nullptr);
        }
        for (VkPipeline p :
             {g->fill_colour, g->fill_d16, g->fill_d32, g->shadow_depth, g->shadow_count, g->shadow_apply, g->spill, g->decode, g->scan, g->upload, g->copy, g->fxaa,
              g->smaa_edges, g->smaa_weights, g->smaa_blend, g->levels, g->screen_lines_pipeline}) {
            if (p != VK_NULL_HANDLE) {
                vt().vkDestroyPipeline(g->device, p, nullptr);
            }
        }
        for (VkShaderModule m : {g->draw_vert, g->mesh_vert, g->model_vert, g->model_geom, g->model_frag, g->draw_frag}) {
            if (m != VK_NULL_HANDLE) {
                vt().vkDestroyShaderModule(g->device, m, nullptr);
            }
        }
        for (VkSampler s : g->samplers) {
            if (s != VK_NULL_HANDLE) {
                vt().vkDestroySampler(g->device, s, nullptr);
            }
        }
        if (g->layout != VK_NULL_HANDLE) {
            vt().vkDestroyPipelineLayout(g->device, g->layout, nullptr);
        }
        if (g->table_layout) {
            vt().vkDestroyDescriptorSetLayout(g->device, g->table_layout, nullptr);
            std::fprintf(stderr, "[port] scene renderer: model image table peak %u/%u\n", g->peak_table, table_size);
        }
        if (g->set_layout != VK_NULL_HANDLE) {
            vt().vkDestroyDescriptorSetLayout(g->device, g->set_layout, nullptr);
        }
        destroy_buffer(g->vram);
        destroy_buffer(g->tables);
        for (int k = PORT_CENSUS_GIF_PRIMITIVES; k < PORT_CENSUS_COUNT; ++k) {
            port_census_rendered(static_cast<PortCensusCount>(k), g->traffic[k]);
        }
        if (g->ui_moved) {
            std::fprintf(stderr, "[port] scene renderer: %llu UI instances interpolated\n",
                         static_cast<unsigned long long>(g->ui_moved));
        }
        if (g->billboards) {
            std::fprintf(stderr, "[port] scene renderer: %llu native billboard records\n",
                         static_cast<unsigned long long>(g->billboards));
        }
        if (g->model_batches && g->builder) {
            const auto &b = g->builder->stats();
            constexpr const char *sources[] = {"model", "light map", "particle", "UI"};
            for (size_t k = 0; k != 4; ++k) {
                std::fprintf(stderr, "[port] %s materials: %llu native, %llu fallback, %llu mismatches\n", sources[k],
                             static_cast<unsigned long long>(b.materials[k]),
                             static_cast<unsigned long long>(b.material_fallback[k]),
                             static_cast<unsigned long long>(b.material_mismatches[k]));
            }
            std::fprintf(stderr, "[port] native textures: %llu file draws (%llu images), %llu fallback draws, "
                                 "%llu mismatches; materials %s, depth %s\n",
                         static_cast<unsigned long long>(b.model_textures),
                         static_cast<unsigned long long>(b.model_images),
                         static_cast<unsigned long long>(b.model_fallback),
                         static_cast<unsigned long long>(b.model_mismatches),
                         g->native_materials ? "float" : "ps2", g->depth_float ? "D32F" : "original");
            std::fprintf(stderr, "[port] scene renderer: %llu native model passes, %llu geometry uploads, %llu buffers\n",
                         static_cast<unsigned long long>(g->model_batches),
                         static_cast<unsigned long long>(g->model_uploads),
                         static_cast<unsigned long long>(g->model_generation));
        }
        destroy_buffer(g->model_buffer);
        vt().vkDestroyDevice(g->device, nullptr);
    }
    if (g->instance != VK_NULL_HANDLE) {
        vkDestroyInstance(g->instance, nullptr);
    }
    gs_front_destroy(g->front);
    delete g;
    g = nullptr;
}

// ---- Pictures between game frames (scn_between.h) ------------------------------------------------------------------
// In play the game draws a frame every second vblank into the buffer not shown (two buffers, swapped): the scene of
// vblank V draws frame B while A is shown, at V and V + 1; B is shown from V + 2. So at V + 1 the next picture is
// already drawn, and the picture between shows B moved half way back toward A: nothing is shown later than on the
// PS2. Holyland's frame_interp.c works out the same, for KF4.

bool has_mesh_draw(const Scene &s) {
    return std::any_of(s.draws.begin(), s.draws.end(), [](const Draw &d) { return d.pipeline.mesh || d.pipeline.model; });
}

// A scene with nothing drawn or moved (what it lets go of aside: the builder lets go of textures at a vblank too)
bool sends_nothing(const Scene &s) {
    return s.steps.empty() && s.surfaces_made.empty() && s.textures.empty();
}

// The buffer the PCRTC reads out (circuit 2's, else circuit 1's)
uint32_t shown_surface(const Scanout &scan) {
    return scan.c[1].enabled ? scan.c[1].surface : scan.c[0].enabled ? scan.c[0].surface : no_surface;
}

void note_shown(const Scanout &scan) {
    uint32_t now = shown_surface(scan);
    if (now != g->shown) {
        g->shown_before = g->shown;
        g->shown = now;
    }
}

// The kept frame let go of (a scene that is no game frame came): what it dropped, dropped now
void release_frame() {
    drop(g->frame_drops);
    g->frame_drops = Drops();
    g->frame_vblank = 0;
    g->frame_interval = 0;
    g->frame_lead.valid = 0;
    g->before_lead.valid = 0;
    g->models_before.clear();
    g->skeletons_before.clear();
    g->looks_before.clear();
    g->before_ui = {};
    g->before.instances.clear();
    g->before.matrices.clear();
    g->prisms_before.clear();
    g->shadows_before.clear();
}

// Each of a scene's shadow passes' volumes (ShadowPass: its vertices in Scene::vertices)
std::vector<std::vector<Vertex>> shadow_volumes(const Scene &s) {
    std::vector<std::vector<Vertex>> volumes;
    for (const ShadowPass &sp : s.shadows) {
        auto first = s.vertices.begin() + sp.first_vertex;
        if (sp.prisms.empty()) {
            volumes.emplace_back(first, first + sp.vertex_count);
        } else {
            volumes.emplace_back();
        }
    }
    return volumes;
}

MouseTurn view_turn(const MouseLeadFrame &from, const MouseLeadFrame &to);
bool turn_taken_out();

// The kept frame's 2D pieces' way from the frame before, found at its first picture between
const UiMotion &ui_motion_now() {
    if (g->ui_motion_serial != g->frame_serial) {
        g->ui_motion = find_ui_motion(g->before_ui, g->frame.ui_instances, g->frame.vertices);
        g->ui_motion_serial = g->frame_serial;
    }
    return g->ui_motion;
}

// The kept frame's vertices placed on the frame (not by matrices) where a picture between at t has them (false: where
// the frame has them, none to move): each shadow prism identified by its source triangle (legacy packets
// use the pass index and count), seen as the batches are (from the frame's view, turn_taken_out; then turned by the picture's turn,
// between_turn); the world's triangles VU1 placed (Scene::world_points) turned by it too, from where the frame has
// them (they are not found again in the frame before)
bool placed_between(const Scene &frame, float t, std::vector<Vertex> &out) {
    const bool moving = t > 0.0f && t < 1.0f && (!g->shadows_before.empty() || !g->prisms_before.empty());
    const bool shadows = !frame.shadows.empty() && (moving || g->between_turn);
    const bool world = !frame.world_points.empty() && g->between_turn;
    const bool ui = !frame.ui_instances.empty() && !g->before_ui.instances.empty() && t >= 0.0f && t < 1.0f;
    if (!shadows && !world && !ui) {
        return false;
    }
    out = frame.vertices;
    if (ui) {
        g->ui_moved += apply_ui_motion(g->before_ui, ui_motion_now(), frame.ui_instances, out, t);
    }
    if (world) {
        for (const ScreenPoints &w : frame.world_points) {
            std::span<Vertex> points(out.data() + w.first_vertex, w.vertex_count);
            if (turn_screen_points(points, g->frame_lead, *g->between_turn, w.offset, w.texture)) {
                g->world_triangles_turned += w.vertex_count / 3;
            }
        }
    }
    if (!shadows) {
        return true;
    }
    for (size_t i = 0; i < frame.shadows.size(); i++) {
        const ShadowPass &sp = frame.shadows[i];
        std::span<Vertex> volumes(out.data() + sp.first_vertex, sp.vertex_count);
        if (!sp.prisms.empty()) {
            for (const ShadowPrism &prism : sp.prisms) {
                if (prism.first == ShadowPrism::faces_light) {
                    continue;
                }
                ShadowPrism::Points now = prism.points;
                const ShadowPrism::Points *was = moving ? g->prisms_before.previous(prism) : nullptr;
                if (was != nullptr) {
                    ShadowPrism::Points from = *was;
                    if (turn_taken_out()) {
                        turn_points(from, g->before_lead, view_turn(g->before_lead, g->frame_lead), sp.offset);
                    }
                    for (size_t p = 0; p < now.size(); p++) {
                        for (size_t c = 0; c < 4; c++) {
                            now[p][c] = from[p][c] + (now[p][c] - from[p][c]) * t;
                        }
                    }
                }
                if (g->between_turn) {
                    turn_points(now, g->frame_lead, *g->between_turn, sp.offset);
                }
                write_prism(now, volumes.subspan(prism.first, ShadowPrism::vertices));
            }
            continue;
        }
        std::vector<Vertex> a;
        if (moving && i < g->shadows_before.size() && g->shadows_before[i].size() == sp.vertex_count) {
            a = g->shadows_before[i];
        }
        if (!a.empty()) {
            if (turn_taken_out()) {
                turn_screen_points(a, g->before_lead, view_turn(g->before_lead, g->frame_lead), sp.offset,
                                   PointTexture::unchanged);
            }
            for (uint32_t k = 0; k < sp.vertex_count; k++) {
                Vertex &v = volumes[k];
                v.x = a[k].x + (v.x - a[k].x) * t;
                v.y = a[k].y + (v.y - a[k].y) * t;
                v.z = a[k].z + (v.z - a[k].z) * t;
            }
        }
        if (g->between_turn) {
            turn_screen_points(volumes, g->frame_lead, *g->between_turn, sp.offset, PointTexture::unchanged);
        }
    }
    return true;
}

// The scene just recorded (a game frame) kept, to be drawn again before the next; the kept one's batches become the
// frame before's. What the scene drops waits until it is let go of.
void keep_frame(uint64_t vblank) {
    drop(g->frame_drops);
    g->replaying_load = false;
    const bool resume = g->resume_vblank && vblank - g->resume_vblank <= 4;
    if (resume) {
        g->frame_vblank = g->resume_vblank;
        g->frame_lead = g->resume_lead;
    }
    g->resume_vblank = 0;
    g->before_lead = g->frame_vblank != 0 ? g->frame_lead : MouseLeadFrame{};
    g->frame_lead = g->scene_lead;
    if (g->frame_vblank != 0) {
        g->models_before.swap(g->frame.model_motion);
        std::swap(g->skeletons_before, g->frame.skeletons);
        const auto &to = g->scene_world.by, &from = g->frame_world.by;
        const std::array<double, 3> moved = {to[0] - from[0], to[1] - from[1], to[2] - from[2]};
        if (!resume && moved != std::array<double, 3>{}) {
            move_world(g->models_before, g->skeletons_before, moved);
        }
        g->looks_before.swap(g->frame.model_looks);
        g->before_ui = keep_ui_motion(g->frame.ui_instances, g->frame.vertices);
        g->before.instances = g->frame.mesh_instances;
        g->before.matrices = g->frame.mesh_matrices;
        g->prisms_before.capture(g->frame);
        g->shadows_before = shadow_volumes(g->frame);
        g->frame_interval = vblank - g->frame_vblank;
    } else {
        g->models_before.clear();
        g->skeletons_before.clear();
        g->looks_before.clear();
        g->before_ui = {};
        g->before.instances.clear();
        g->before.matrices.clear();
        g->prisms_before.clear();
        g->shadows_before.clear();
        g->frame_interval = 0;
    }
    g->frame_drops = Drops();
    g->frame_drops.add(g->scene);
    std::swap(g->scene, g->frame);
    if (resume && g->shown_before == no_surface && g->shown != no_surface) {
        // The alternate buffer can be brand new after a load. It is made
        // by record_scene_unshown before the moved picture is recorded.
        for (const auto &[id, desc] : g->frame.surfaces_made) {
            if (!desc.depth && desc.width == 640 && (desc.base == 0 || desc.base == 0x1180) && id != g->shown) {
                g->shown_before = id;
            }
        }
    }
    g->frame_vblank = vblank;
    g->frame_world = g->scene_world;
    g->frame_serial++;
    if (g->motion_check) {
        g->motion_check->frame(g->frame.skeletons, vblank);
    }
}

// The time of a picture `phase` of a vblank after vblank's own, from the frame before (0) to the kept frame (1); -1
// when it has none: with pictures between on, from the kept frame's own vblank (its picture there t = 0, the frame
// before, or a tick on) to before the next is due (by the frames' own interval, 2 to 4 vblanks), with a frame before
// it to move from
float between_time(uint64_t vblank, float phase) {
    if (!port_pacing_makes_between(g->frame_rate) || g->frame_vblank == 0 || g->frame_interval < 2 || g->frame_interval > 4 ||
        (g->before.instances.empty() && g->models_before.empty() && g->before_ui.instances.empty()) || vblank < g->frame_vblank) {
        return -1.0f;
    }
    float since = static_cast<float>(vblank - g->frame_vblank) + phase;
    if (since < 0.0f || since >= static_cast<float>(g->frame_interval)) {
        return -1.0f;
    }
    return since / static_cast<float>(g->frame_interval);
}

// The surface the kept frame's world went into, to be shown next: the buffer shown before the one shown now, drawn
// into by the frame's meshes; no_surface when there is none such
uint32_t frame_target() {
    uint32_t target = g->shown_before;
    if (target == no_surface || target == g->shown) return no_surface;
    if (!g->replaying_load && !g->surfaces.count(target) &&
        std::none_of(g->frame.surfaces_made.begin(), g->frame.surfaces_made.end(),
                     [target](const auto &pair) { return pair.first == target; })) {
        return no_surface;
    }
    bool drawn = std::any_of(g->frame.draws.begin(), g->frame.draws.end(),
                             [&](const Draw &d) { return (d.pipeline.mesh || d.pipeline.model) && d.colour == target; });
    const bool ui_frame = !g->frame.ui_instances.empty() && !g->before_ui.instances.empty() &&
        std::any_of(g->frame.draws.begin(), g->frame.draws.end(), [&](const Draw &d) { return d.colour == target; });
    return drawn || ui_frame ? target : no_surface;
}

struct PictureMotion {
    std::vector<MeshMatrices> meshes;
    std::vector<PortModelSetup> models;
    std::vector<PortModelMaterial> materials; // with models: one of the frame's model_draws each
    bool ui = false;
    bool empty() const { return !ui && meshes.empty() && models.empty(); }
};

// The kept frame drawn again with its meshes placed by `matrices`, everything it writes into stand-ins, and the
// picture made from the frame's buffer (`target`'s stand-in) where the PCRTC reads out the buffer shown now: a
// vblank's own (its pixels as `want` asks), or a picture between's in its slot. False when the stand-ins could not be
// made, or there was no picture to make.
bool record_between(Slot &slot, const Scanout &scan, unsigned want, const PictureMotion &motion,
                    uint32_t target) {
    Recorder r;
    r.arena.buffer = &slot.arena;
    r.arena.used = slot.arena_used;
    r.stand_ins = &g->stand_ins;
    r.clipped = ClippedMeshes::whole;
    barrier(); // (the work before done first: the last picture between's use of the stand-ins too)
    if (!make_stand_ins(g->stand_ins, g->frame)) {
        put_back_stand_ins(g->stand_ins);
        return false;
    }
    barrier();
    std::vector<Vertex> moved_vertices;
    const bool placed_moved = placed_between(g->frame, g->between_t, moved_vertices);
    g->between_t = 1.0f;
    g->between_turn.reset();
    put_scene(r, g->frame, motion.meshes, placed_moved ? &moved_vertices : nullptr, motion.models,
              motion.materials);
    record_steps(r, g->frame);
    Scanout shows = scan;
    for (Scanout::Circuit &c : shows.c) {
        if (c.enabled && c.surface == g->shown) {
            c.surface = target;
        }
    }
    bool made = true;
    if (slot.kind == PictureKind::between) {
        made = record_between_picture(r, slot, shows);
    } else {
        record_picture(r, slot, shows, want);
    }
    put_back_stand_ins(g->stand_ins);
    slot.arena_used = r.arena.used;
    return made;
}

// STA_MOUSE_LEAD_LOG=FILE (developers): each picture between instant mouse look turns, a line of the wall clock now,
// when it is shown, the newest reading of the hand, t, the view's yaw t of the way, the turn ahead (the yaw it shows is
// these two summed: with STA_MOUSE_SWEEP, steady) and how long before it is shown the hand was taken (TurnLead)
void log_lead(const MouseLeadFrame &shown, const MouseLeadFrame &drawn, float t, double shown_s, MouseTurn ahead,
              double lead_s) {
    static FILE *file = [] {
        const char *path = std::getenv("STA_MOUSE_LEAD_LOG");
        FILE *f = path != nullptr ? std::fopen(path, "w") : nullptr;
        if (f != nullptr) {
            std::fprintf(f, "now_s shown_s newest_s t view_yaw ahead_yaw lead_s\n");
        }
        return f;
    }();
    if (file == nullptr) {
        return;
    }
    double a = shown.view.yaw_rad, b = drawn.view.yaw_rad;
    double d = std::remainder(b - a, 2.0 * 3.14159265358979323846);
    std::fprintf(file, "%.6f %.6f %.6f %.4f %.6f %.6f %.6f\n", port_wall_seconds(), shown_s, port_mouse_lead_newest_s(),
                 static_cast<double>(t), a + static_cast<double>(t) * d, ahead.yaw_rad, lead_s);
    std::fflush(file);
}

// The view's turn from one mark's to another's (yaw and pitch), wrapped
MouseTurn view_turn(const MouseLeadFrame &from, const MouseLeadFrame &to) {
    const double turn_rad = 2.0 * 3.14159265358979323846;
    return MouseTurn{std::remainder(static_cast<double>(to.view.yaw_rad) - from.view.yaw_rad, turn_rad),
                     static_cast<double>(to.view.pitch_rad) - from.view.pitch_rad};
}

// Whether the pictures between take the view's turn out of their moving (instant mouse look on, both frames the
// player's view): the frame before's batches are seen from the kept frame's view (frame_before_seen_from_frame),
// moved toward the frame's by what they moved themselves, and the picture turned as one by the view's turn t of the
// way and the mouse's (lead_matrices). Moving the matrices with the turn in them, a fast turn of the mouse (40
// degrees a game frame at 1,200 degrees a second) shrank the picture half way and cut every batch past 46 degrees: the
// world snapped to the next frame.
bool turn_taken_out() {
    return g->before_lead.valid && g->frame_lead.valid;
}

// The frame before's batches as seen from the kept frame's view (turned on by the view's turn between them)
FrameMeshes frame_before_seen_from_frame() {
    FrameMeshes before = g->before;
    if (turn_taken_out()) {
        turn_ahead(before.matrices, g->before_lead, view_turn(g->before_lead, g->frame_lead));
    }
    return before;
}

// Instant mouse look's turn of matrices drawn t of the way from the frame shown to the kept frame (their marks:
// shown, drawn), shown at shown_s (0: now, as PortGsFrame::shown_s); none when either mark is not the player's view.
// The matrices are seen from the frame's view, the view's turn taken out (turn_taken_out): turned back t of the way to
// the shown frame's view, then by the mouse's turn ahead, to the hand TurnLead's lead before shown_s. Whether they were
// turned.
bool lead_matrices(std::vector<MeshMatrices> &matrices, const MouseLeadFrame &shown, const MouseLeadFrame &drawn,
                   float t, double shown_s) {
    if (!shown.valid || !drawn.valid) {
        return false;
    }
    if (shown_s <= 0) {
        shown_s = port_wall_seconds();
    }
    double lead_s = g->turn_lead.lead_s();
    MouseTurn ahead = port_mouse_lead_ahead(shown.spent, drawn.spent, t, shown_s - lead_s);
    if (double newest_s = port_mouse_lead_newest_s(); newest_s >= 0) {
        g->turn_lead.turned(shown_s - newest_s);
    }
    MouseTurn back = view_turn(drawn, shown);
    MouseTurn turn{ahead.yaw_rad + (1.0 - t) * back.yaw_rad, ahead.pitch_rad + (1.0 - t) * back.pitch_rad};
    log_lead(shown, drawn, t, shown_s, ahead, lead_s);
    if (turn.yaw_rad == 0 && turn.pitch_rad == 0) {
        return false; // (the hand where the frames have it)
    }
    LeadCount count = turn_ahead(matrices, drawn, turn);
    g->between_turn = turn;
    g->lead_count.turned += count.turned;
    g->lead_count.other += count.other;
    g->lead_count.view_fixed += count.view_fixed;
    return count.turned != 0;
}

// The kept frame's models paired with the frame before's, made at its first picture between
std::span<const size_t> model_pairs_now() {
    if (g->model_pairs_serial != g->frame_serial) {
        g->model_pairs = pair_models(g->models_before, g->frame.model_motion);
        g->skeleton_motion = SkeletonMotion(g->skeletons_before, g->frame.skeletons);
        g->model_pairs_serial = g->frame_serial;
    }
    return g->model_pairs;
}

// The kept frame's matrices moved to time t, when its batches can be: empty when they cannot (no target to show, or
// a cut: more batches jumped than moved)
PictureMotion moved_matrices(float t, uint32_t &target, double shown_s) {
    g->between_t = t;
    g->between_turn.reset();
    target = frame_target();
    if (target == no_surface) {
        if (std::getenv("STA_SCENE_BETWEEN_LOG") != nullptr) {
            std::fprintf(stderr, "[port] between at vblank %llu: the frame's buffer not found (shown %d, before %d)\n",
                         static_cast<unsigned long long>(g->vblanks), static_cast<int>(g->shown),
                         static_cast<int>(g->shown_before));
        }
        return {};
    }
    BetweenCount count;
    PictureMotion moved;
    moved.ui = !g->frame.ui_instances.empty() && !g->before_ui.instances.empty();
    moved.meshes = matrices_between(frame_before_seen_from_frame(), g->frame, t, count);
    lead_matrices(moved.meshes, g->before_lead, g->frame_lead, t, shown_s);
    if (!g->frame.model_setups.empty()) {
        BetweenCount models{};
        LeadCount lead{};
        const auto pairs = model_pairs_now();
        moved.models = model_setups_between(g->models_before, g->frame.model_motion, pairs, g->skeleton_motion,
                                            g->frame.model_setups, t, g->before_lead, g->frame_lead, g->between_turn, models, lead);
        moved.materials = materials_between(g->looks_before, g->frame.model_looks, pairs, model_billboard, t);
        count.moved += models.moved;
        count.cut += models.cut;
        count.unpaired += models.unpaired;
        g->lead_count.turned += lead.turned;
        g->lead_count.other += lead.other;
        g->lead_count.view_fixed += lead.view_fixed;
    }
    // STA_SCENE_BETWEEN_LOG=1 (developers): each picture between's batches
    static const bool log = std::getenv("STA_SCENE_BETWEEN_LOG") != nullptr;
    if (log) {
        std::fprintf(stderr, "[port] between at vblank %llu, t %.2f: moved %u, cut %u, not in the frame before %u%s\n",
                     static_cast<unsigned long long>(g->vblanks), static_cast<double>(t), count.moved, count.cut,
                     count.unpaired, count.cut > count.moved ? ": a cut, none drawn" : "");
    }
    if (count.cut > count.moved) {
        return {};
    }
    g->between_count.moved += count.moved;
    g->between_count.cut += count.cut;
    g->between_count.unpaired += count.unpaired;
    return moved;
}

// ---- The renderer's thread ----------------------------------------------------------------------------------------
// Holyland's kf4-pc (its port/gs/pc/pcr.cpp): the game's thread posts, this thread draws.

// The sender's float mode (MXCSR: an EE fiber's rounds toward zero and flushes denormals, port/include/port/platform.h),
// for the builder's arithmetic on the renderer's thread to be what it was on the sender's
uint32_t float_mode_now() {
    uint32_t mode = port_host_float_begin();
    port_host_float_end(mode);
    return mode;
}

// What the game's thread sends
enum class PacketKind : uint8_t {
    gif,         // PortGsRenderer::gif's
    frame_piece, // ... frame_piece's: in the game's own frame only
    world        // ... world_gif's: the world's triangles VU1 placed on the frame, turned by instant mouse look
};
struct GifPacket {
    int path = 0;
    PacketKind kind = PacketKind::gif;
    uint32_t float_mode = 0;
    std::vector<uint8_t> bytes;
};
struct MeshPacket {
    uint32_t float_mode = 0;
    PortGsMesh mesh{}; // (its strip and vertices pointing at these, once taken)
    std::vector<uint8_t> strip;
    std::vector<PortGsMeshVertex> vertices;
};
// A sender's wait for its vblank (pixels that must be that vblank's): answered on the renderer's thread
struct Reply {
    int result = 0;
    bool done = false;
};
struct VblankPicture {
    std::array<uint64_t, 0xF0 / 8> privileged{};
    unsigned want = 0;
    double shown_s = 0; // (PortGsFrame::shown_s)
    float phase = 0;    // (PortGsFrame::phase)
    bool never_shown = false; // (PortGsFrame::never_shown)
    int frame_rate = 30;
    MouseLeadFrame lead{};        // instant mouse look's mark of the frame sent this vblank (valid 0: off)
    PortWorldMove world{};    // where the frame sent has the world
    PortGsFrame *frame = nullptr; // with reply: the sender's, filled before it is answered
    Reply *reply = nullptr;
};
struct BetweenPicture {
    float phase = 0;
    double shown_s = 0;
    PortGsFrame *capture = nullptr; // only for synchronous headless readback
    Reply *reply = nullptr;
};
// A save state's part (port/include/port/savestate.h): written or read through io on the renderer's thread, between
// vblanks, while the sender waits for the reply (1: done)
struct StatePart {
    PortStateIo *io = nullptr;
    Reply *reply = nullptr;
};
// A new scale (PortGsRenderer::set_scale), between vblanks, while the sender waits for the reply (1: done)
struct ScaleChange {
    uint32_t scale_x = 1, scale_y = 1;
    Reply *reply = nullptr;
};
// Keep the largest records out of the inline queue element shared by tiny GIF packets.
using ShadowPacket = std::unique_ptr<PortGsShadow>;
using Message = std::variant<GifPacket, MeshPacket, ModelPacket, ShadowPacket, UiPacket, VblankPicture, BetweenPicture, StatePart,
                             ScaleChange>;

size_t message_bytes(const Message &m) {
    if (const GifPacket *p = std::get_if<GifPacket>(&m)) {
        return p->bytes.size();
    }
    if (const auto *ui = std::get_if<UiPacket>(&m)) {
        return sizeof(UiPacket) + ui->quads.size() * sizeof(PortGsUiQuad) + ui->movie.size() * 4;
    }
    if (std::holds_alternative<ShadowPacket>(m)) {
        return sizeof(PortGsShadow);
    }
    if (std::holds_alternative<ModelPacket>(m)) {
        return sizeof(ModelPacket) + sizeof(ModelPose); // upper bound, most batches share a pose
    }
    if (const MeshPacket *p = std::get_if<MeshPacket>(&m)) {
        return p->strip.size() + p->vertices.size() * sizeof(PortGsMeshVertex);
    }
    return 0;
}

// The queue from the game's thread to the renderer's, and the waits on it (Holyland's Inbox): for room (the packets'
// bytes held), for a sender's reply, for the renderer to be at most two vblanks behind
class Inbox {
public:
    // (the game's thread) False once the renderer's thread has stopped (the message is dropped)
    bool put(Message message, bool vblank) {
        static ZoneId zone;
        size_t bytes = message_bytes(message);
        std::unique_lock<std::mutex> hold(lock_);
        auto room = [&] { return stopping_ || held_bytes_ == 0 || held_bytes_ + bytes <= max_held_bytes; };
        if (!room()) {
            ThreadZone wait(&zone, "scene inbox: the sender waits for room", ZONE_WAIT);
            room_.wait(hold, room);
        }
        if (stopping_) {
            return false;
        }
        held_bytes_ += bytes;
        vblanks_sent_ += vblank ? 1 : 0;
        puts_++;
        messages_.push_back(std::move(message));
        wake_.notify_one();
        return true;
    }

    // (the renderer's thread) The next message, or none when it is to stop
    std::optional<Message> take() {
        static ZoneId zone;
        std::unique_lock<std::mutex> hold(lock_);
        if (messages_.empty() && !stopping_) {
            ThreadZone wait(&zone, "scene inbox: the renderer waits for work", ZONE_WAIT);
            wake_.wait(hold, [&] { return stopping_ || !messages_.empty(); });
        }
        if (stopping_) {
            return std::nullopt;
        }
        Message message = std::move(messages_.front());
        messages_.pop_front();
        return message;
    }

    // (the renderer's thread) A message taken is done (the packets taken ahead too)
    void done(size_t bytes) {
        std::lock_guard<std::mutex> hold(lock_);
        held_bytes_ -= bytes;
        room_.notify_all();
    }

    // (the renderer's thread, pull: Holyland's take_packet_ahead) The first of the game's packets queued behind
    // nothing but pictures between, taken out of its turn: the scene it adds to is not recorded until its vblank, and
    // the pictures between draw the frame kept before it. None behind a vblank's picture. seen: the puts so far, for
    // wait_put_until.
    std::optional<Message> take_packet_ahead(uint64_t &seen) {
        std::lock_guard<std::mutex> hold(lock_);
        seen = puts_;
        for (auto it = messages_.begin(); it != messages_.end(); ++it) {
            if (std::holds_alternative<BetweenPicture>(*it)) {
                continue;
            }
            if (std::holds_alternative<VblankPicture>(*it) || std::holds_alternative<StatePart>(*it) ||
                std::holds_alternative<ScaleChange>(*it)) {
                return std::nullopt;
            }
            Message out = std::move(*it);
            messages_.erase(it);
            return out;
        }
        return std::nullopt;
    }

    // (the renderer's thread, pull) When the next picture between queued is shown: before any vblank's picture; 0 when
    // there is none
    double next_between_shown_s() {
        std::lock_guard<std::mutex> hold(lock_);
        for (const Message &m : messages_) {
            if (const BetweenPicture *p = std::get_if<BetweenPicture>(&m)) {
                return p->shown_s;
            }
            if (std::holds_alternative<VblankPicture>(m) || std::holds_alternative<StatePart>(m) ||
                std::holds_alternative<ScaleChange>(m)) {
                return 0;
            }
        }
        return 0;
    }

    // (the renderer's thread) Until something more is put in than seen, or until
    void wait_put_until(uint64_t seen, double until_s) {
        static ZoneId zone;
        double wait_s = until_s - port_wall_seconds();
        if (wait_s <= 0) {
            return;
        }
        std::unique_lock<std::mutex> hold(lock_);
        ThreadZone wait(&zone, "scene: a picture between waits for its time", ZONE_WAIT);
        wake_.wait_for(hold, std::chrono::duration<double>(wait_s), [&] { return stopping_ || puts_ != seen; });
    }

    // (the renderer's thread) A sender answered (the reply is the sender's: not touched after)
    void answer(Reply *reply, int result) {
        std::lock_guard<std::mutex> hold(lock_);
        reply->result = result;
        reply->done = true;
        idle_.notify_all();
    }

    // (the renderer's thread) A vblank's picture made (or none): the vblank done, for the backlog
    void vblank_done() {
        std::lock_guard<std::mutex> hold(lock_);
        vblanks_done_++;
        idle_.notify_all();
    }

    // (the renderer's thread) The vblanks sent and not done, the one being drawn too
    uint64_t vblanks_behind() {
        std::lock_guard<std::mutex> hold(lock_);
        return vblanks_sent_ - vblanks_done_;
    }

    // (the game's thread) Its vblank's answer (0 if the thread went first)
    int wait_reply(const Reply &reply) {
        static ZoneId zone;
        std::unique_lock<std::mutex> hold(lock_);
        ThreadZone wait(&zone, "scene inbox: the sender waits for its picture", ZONE_WAIT);
        idle_.wait(hold, [&] { return gone_ || reply.done; });
        return reply.done ? reply.result : 0;
    }

    // (the game's thread) At most so many vblanks ahead of the renderer: a GPU or a thread too slow holds the game
    void wait_behind_at_most(uint64_t vblanks) {
        static ZoneId zone;
        std::unique_lock<std::mutex> hold(lock_);
        auto caught_up = [&] { return gone_ || vblanks_sent_ - vblanks_done_ <= vblanks; };
        if (!caught_up()) {
            ThreadZone wait(&zone, "scene inbox: the sender waits for the renderer (2 vblanks behind)", ZONE_WAIT);
            idle_.wait(hold, caught_up);
        }
    }

    // At exit: nothing more is taken; the waits end once the thread has said it is gone
    void stop() {
        std::lock_guard<std::mutex> hold(lock_);
        stopping_ = true;
        wake_.notify_all();
        room_.notify_all();
    }

    // (the renderer's thread, last)
    void gone() {
        std::lock_guard<std::mutex> hold(lock_);
        gone_ = true;
        idle_.notify_all();
    }

private:
    static constexpr size_t max_held_bytes = size_t(32) << 20; // (the packets not yet worked on)
    std::mutex lock_;
    std::condition_variable wake_, idle_, room_;
    std::deque<Message> messages_;
    size_t held_bytes_ = 0;
    uint64_t vblanks_sent_ = 0, vblanks_done_ = 0, puts_ = 0;
    bool stopping_ = false, gone_ = false;
};

// The pictures handed out for the window, each with the time it is shown (Holyland's scanout ring): written by the
// renderer's thread, taken by the game's
class ScanoutRing {
public:
    // A picture made (its work submitted): shown at shown_s
    void hand_out(const PortGsImage &image, double shown_s) {
        std::lock_guard<std::mutex> hold(lock_);
        auto at = std::find_if(waiting_.begin(), waiting_.end(), [&](const Handed &h) { return h.shown_s > shown_s; });
        waiting_.insert(at, Handed{image, shown_s});
    }

    // An image about to be drawn into again: not to be taken
    void forget(uint64_t image) {
        std::lock_guard<std::mutex> hold(lock_);
        waiting_.erase(std::remove_if(waiting_.begin(), waiting_.end(),
                                      [&](const Handed &h) { return h.image.handle == image; }),
                       waiting_.end());
    }

    // PortGsRenderer::take_picture
    int take(double now_s, PortGsImage *image, double *next_s) {
        std::lock_guard<std::mutex> hold(lock_);
        size_t due = 0;
        while (due < waiting_.size() && waiting_[due].shown_s <= now_s) {
            due++;
        }
        int took = 0;
        if (due > 0) {
            *image = waiting_[due - 1].image;
            late_ms_.push_back(static_cast<float>((now_s - waiting_[due - 1].shown_s) * 1e3));
            passed_ += due - 1;
            waiting_.erase(waiting_.begin(), waiting_.begin() + static_cast<std::ptrdiff_t>(due));
            took = 1;
        }
        *next_s = waiting_.empty() ? 0 : waiting_.front().shown_s;
        return took;
    }

    uint64_t passed() {
        std::lock_guard<std::mutex> hold(lock_);
        return passed_;
    }

    // (the log at the end) How late the pictures were taken after their times: median, 90th percentile, the most, and
    // how many more than half a vblank late (Holyland's measure), of how many
    void lateness(float &median_ms, float &p90_ms, float &most_ms, size_t &half_vblank, size_t &taken) {
        std::lock_guard<std::mutex> hold(lock_);
        std::vector<float> late = late_ms_;
        taken = late.size();
        median_ms = p90_ms = most_ms = 0;
        half_vblank = 0;
        if (late.empty()) {
            return;
        }
        std::sort(late.begin(), late.end());
        median_ms = late[late.size() / 2];
        p90_ms = late[late.size() * 9 / 10];
        most_ms = late.back();
        half_vblank = static_cast<size_t>(std::count_if(late.begin(), late.end(), [](float ms) {
            return ms > 500.0f / 59.94f;
        }));
    }

private:
    struct Handed {
        PortGsImage image;
        double shown_s;
    };
    std::mutex lock_;
    std::deque<Handed> waiting_;
    uint64_t passed_ = 0;
    std::vector<float> late_ms_; // (each picture taken: how late)
};

// The newest pixels read back of a vblank's picture (PORT_GS_SMALL: the flash recorder's), for a sender that does
// not wait: written by the renderer's thread, taken by the game's
class PixelMailbox {
public:
    // (the renderer's thread) The frame to give the slot's pixels into, held until put
    PortGsFrame *open(unsigned want, const Slot &slot) {
        lock_.lock();
        const bool small = (want & PORT_GS_PIXELS) == 0 && slot.readback == Readback::small;
        const size_t pixels = small ? static_cast<size_t>(slot.read_width) * slot.read_height
                                    : static_cast<size_t>(slot.width) * slot.height;
        if (pixels > rgba_.size() && pixels <= PORT_GS_FRAME_PIXELS) {
            rgba_.resize(pixels);
        }
        frame_ = PortGsFrame{0, 0, rgba_.data(), want & ~static_cast<unsigned>(PORT_GS_IMAGE), {}, 0};
        return &frame_;
    }
    void put(int given) {
        given_ = held_ = given;
        lock_.unlock();
    }

    // (the renderer's thread) A vblank shown again: the newest pixels given again, as they are the same picture's
    void again() {
        std::lock_guard<std::mutex> hold(lock_);
        given_ = held_;
    }

    // (the game's thread) The newest pixels into frame (not taken before): the PORT_GS_* bits given
    int take(PortGsFrame *frame) {
        std::lock_guard<std::mutex> hold(lock_);
        int given = given_ & (PORT_GS_PIXELS | PORT_GS_SMALL);
        if (given == 0) {
            return 0;
        }
        frame->width = frame_.width;
        frame->height = frame_.height;
        std::memcpy(frame->rgba, rgba_.data(), static_cast<size_t>(frame_.width) * frame_.height * 4);
        given_ = 0;
        return given;
    }

private:
    std::mutex lock_;
    std::vector<uint32_t> rgba_;
    PortGsFrame frame_{};
    int given_ = 0; // (not taken yet)
    int held_ = 0;  // (what the pixels held are)
};

struct Threaded {
    ModelPackets models; // game thread only
    Inbox inbox;
    ScanoutRing ring;
    PixelMailbox pixels;
    std::thread thread;
    std::atomic<int> frame_rate{30}; // (set_frame_rate's, taken at each vblank)
    bool own_thread = true; // STA_SCENE_THREAD=0 (developers', for comparing): each message done as it is posted, on
                            // the game's thread
};
Threaded *th = nullptr;

void process(Message &m);

// The slot's picture handed out to be shown at shown_s (0: now)
void hand_out(const Slot &slot, double shown_s) {
    PortGsImage image{reinterpret_cast<uint64_t>(slot.picture.image), slot.width, slot.height,
                      slot.picture.width, slot.picture.height};
    th->ring.hand_out(image, shown_s);
}

// STA_SCENE_REPEAT=0: every vblank's picture made (as before; Holyland's KF4_SCN_REPEAT)
bool repeat_on() {
    static const bool on = [] {
        const char *e = std::getenv("STA_SCENE_REPEAT");
        return e == nullptr || std::strcmp(e, "0") != 0;
    }();
    return on;
}

// STA_SCENE_REPEAT_CHECK=1 (developers'): each picture that would be shown again made all the same, and the two read
// back and compared byte for byte (the count in the log at the end)
bool repeat_check() {
    static const bool on = [] {
        const char *e = std::getenv("STA_SCENE_REPEAT_CHECK");
        return e != nullptr && std::strcmp(e, "0") != 0;
    }();
    return on;
}

// Whether the vblank's own picture is the last one's again (scn_repeat.h), for a vblank that asks for no pixels of its
// own (dumps and comparing make every picture)
bool repeats_vblank(const VblankPicture &v) {
    return repeat_on() && g->pacing == PORT_GS_PICTURE_LATER && v.reply == nullptr && !(v.want & PORT_GS_PIXELS) &&
           shows_again(g->last_own, g->scene, g->scanout);
}

// (the renderer's thread) The vblank's own picture as the last one's: its slot handed out again under the vblank's
// time, with no GPU work; the flash recorder's newest pixels given again
void show_again(const VblankPicture &v) {
    if ((v.want & PORT_GS_IMAGE) && g->swapchain) {
        hand_out(g->slots[g->last_own_slot], v.shown_s);
    }
    if (v.want & PORT_GS_SMALL) {
        th->pixels.again();
    }
    g->repeats.shown++;
}

// (STA_SCENE_REPEAT_CHECK) Whether slots a and b hold the same picture, byte for byte: both read back (waits)
bool same_pictures(Slot &a, Slot &b) {
    if (!a.has_picture || !b.has_picture || a.width != b.width || a.height != b.height || !read_late(a) ||
        !read_late(b)) {
        return false;
    }
    return std::memcmp(a.pixels.mapped, b.pixels.mapped, static_cast<size_t>(a.width) * a.height * 4) == 0;
}

// (the renderer's thread) The vblank's own picture made into the current slot: the kept frame moved (a picture
// between, at 60) or the vblank's scene; handed out at the vblank's time. checked: the last picture would have been
// shown again (STA_SCENE_REPEAT_CHECK compares the two).
void make_own(const VblankPicture &v, const Scene &drawn, const PictureMotion &moved, uint32_t target,
              bool checked) {
    int index = g->current;
    Slot &slot = g->slots[index];
    th->ring.forget(reinterpret_cast<uint64_t>(slot.picture.image));
    g->last_own.valid = false; // (its slot drawn over, or none made)
    VkDeviceSize arena = arena_bytes(drawn) + (moved.empty() ? 0 : arena_bytes(g->frame));
    if (!ensure_arena(slot, arena) || !begin()) {
        return;
    }
    bool between = false;
    if (moved.empty()) {
        record_scene(drawn, g->scanout, v.want, drawn.mesh_matrices, ClippedMeshes::pieces);
    } else {
        if (!sends_nothing(drawn)) {
            record_scene_unshown(drawn, drawn.mesh_matrices, ClippedMeshes::pieces); // (the frame first: its stand-ins)
        }
        between = record_between(slot, g->scanout, v.want, moved, target);
        if (between) {
            g->pictures_between++;
        } else {
            record_live_picture(slot, g->scanout, v.want);
        }
    }
    if (g->pacing == PORT_GS_PICTURE_SAME_VBLANK) {
        g->given = -1; // (only this vblank's)
        submit();
        for (int i = 0; i < slot_count; i++) {
            retire(g->slots[i], i);
        }
    } else {
        submit();
    }
    if (g->step_times.armed) {
        print_step_times(between ? g->frame : g->scene, slot, between);
    }
    if (checked && g->last_own_slot >= 0) {
        g->repeats.checked++;
        if (!same_pictures(slot, g->slots[g->last_own_slot])) {
            g->repeats.differ++;
            std::fprintf(stderr, "[port] scene renderer: vblank %llu would have been shown again, but its picture "
                                 "differs from the last\n",
                         static_cast<unsigned long long>(g->vblanks));
        }
    }
    if (!between && slot.has_picture) {
        g->last_own = LastPicture{true, g->scanout};
        g->last_own_slot = index;
    }
    if ((v.want & PORT_GS_IMAGE) && g->swapchain && slot.has_picture) {
        hand_out(slot, v.shown_s);
    }
}

// (the log at the end) The textures held now, if the most so far
void note_textures_held() {
    uint64_t bytes = 0;
    for (const auto &[id, im] : g->textures) {
        bytes += static_cast<uint64_t>(im.width) * im.height * 4;
    }
    if (bytes > g->textures_most.bytes) {
        g->textures_most.bytes = bytes;
        g->textures_most.count = g->textures.size();
    }
}

// (the renderer's thread) A vblank's own picture turned by instant mouse look (both marks the player's view, its time
// known, no sender waiting for it): begun no sooner than its cost before its time, as a picture between is
// (between_now), so it is turned to the hand as late as they are. Made as the vblank came, it was turned 10 to 17 ms
// before it was shown and the pictures between 2: TurnLead takes one lead for every picture (a lag that changed from
// picture to picture would shake the view), the latest's, so all of them were 17 ms behind the hand. It waits
// without taking the next vblank's packets in, which would go into the scene it draws.
void wait_to_turn(const VblankPicture &v) {
    static ZoneId zone;
    if (v.shown_s <= 0 || v.reply != nullptr || !g->before_lead.valid || !g->frame_lead.valid) {
        return;
    }
    double wait_s = g->budget.begin_at_s(PictureKind::frame, v.shown_s) - port_wall_seconds();
    if (wait_s <= 0) {
        return;
    }
    ThreadZone wait(&zone, "scene: a vblank's own picture waits to be turned late", ZONE_WAIT);
    std::this_thread::sleep_for(std::chrono::duration<double>(wait_s));
}

// (the renderer's thread) How the vblank's own picture is drawn
enum class OwnPicture : uint8_t {
    moved,    // between the game's frames at its time, where it can be
    as_it_is, // the game's frame as it was sent, as at 30
    left_out, // none: the window keeps the one it has
};

// (the renderer's thread) Only a window's timed picture gives way (scn_pull.h): dumps, comparing and --fast draw all
OwnPicture own_picture(const VblankPicture &v, bool game_frame, bool nothing) {
    const bool for_window = (v.want & PORT_GS_IMAGE) != 0 || v.never_shown;
    if (v.reply != nullptr || v.shown_s <= 0 || !for_window || !port_pacing_makes_between(g->frame_rate) || !th->own_thread) {
        return OwnPicture::moved;
    }
    double now = port_wall_seconds();
    bool new_scene = game_frame || !nothing;
    bool leave_out = !new_scene && gives_way(th->inbox.vblanks_behind() - 1);
    if (!new_scene) {
        g->between_rest.vblank(now, leave_out);
    }
    if (leave_out) {
        return OwnPicture::left_out;
    }
    if (v.never_shown) { // (a new scene still goes into the game's own surfaces)
        return new_scene ? OwnPicture::as_it_is : OwnPicture::left_out;
    }
    return g->between_rest.resting(now) ? OwnPicture::as_it_is : OwnPicture::moved;
}

// (the renderer's thread) A vblank: its scene built and recorded (or its picture the last one's again), its picture
// handed out, the sender answered
void vsync_now(VblankPicture &v) {
    g->frame_rate = v.frame_rate;
    g->builder->vblank(v.privileged.data(), g->scene, g->scanout);
    // The game thread owns the census. Accumulate privately until we join.
    static const char *census = std::getenv("STA_DRAW_CENSUS");
    if (census) {
        static const char *from = std::getenv("STA_DRAW_CENSUS_FROM");
        static const uint64_t start = from ? std::strtoull(from, nullptr, 10) : 0;
        g->count_traffic = g->vblanks >= start;
        g->replay_bytes = 0;
        const auto &now = g->builder->stats();
        const auto &prev = g->counted;
        auto count = [&](PortCensusCount k, uint64_t n) {
            if (g->vblanks >= start) {
                g->traffic[k].total += n;
                g->traffic[k].most = std::max(g->traffic[k].most, n);
            }
            return n;
        };
        count(PORT_CENSUS_GIF_PRIMITIVES, now.gif_primitives - prev.gif_primitives);
        count(PORT_CENSUS_SCENE_UI_COMPAT, now.material_fallback[3] - prev.material_fallback[3]);
        count(PORT_CENSUS_SCENE_UI_MISMATCH, now.material_mismatches[3] - prev.material_mismatches[3]);
        uint64_t compatibility = 0;
        for (size_t i = 0; i < 3; ++i) compatibility += now.material_fallback[i] - prev.material_fallback[i];
        count(PORT_CENSUS_SCENE_WORLD_COMPAT, compatibility);
        count(PORT_CENSUS_SCENE_SCREEN_COPIES, now.screen_copies - prev.screen_copies);
        uint64_t reads = count(PORT_CENSUS_GS_TEXTURE_BYTES, now.texture_bytes - prev.texture_bytes);
        reads += count(PORT_CENSUS_GS_CLUT_BYTES, now.palette_bytes - prev.palette_bytes);
        reads += count(PORT_CENSUS_GS_FILL_BYTES, now.fill_bytes - prev.fill_bytes);
        reads += count(PORT_CENSUS_GS_TRANSFER_BYTES, now.transfer_bytes - prev.transfer_bytes);
        reads += count(PORT_CENSUS_GS_LOCAL_BYTES, now.local_bytes - prev.local_bytes);
        g->vblank_reads = count(PORT_CENSUS_GS_READ_BYTES, reads);
        g->counted = now;
    }
    // (the next vblank's draws: the rate as this vblank has it)
    g->builder->set_pictures_between(port_pacing_makes_between(g->frame_rate) != 0);
    if (const char *t = std::getenv("STA_SCENE_TRACE"); t != nullptr && std::strtoull(t, nullptr, 10) == g->vblanks) {
        trace(g->scene, g->scanout);
    }
    if (const char *t = std::getenv("STA_SCENE_STEP_TIMES");
        t != nullptr && std::strtoull(t, nullptr, 10) == g->vblanks && g->timestamp_bits != 0) {
        arm_step_times();
    }
    uint64_t vblank = ++g->vblanks;
    g->scene_lead = v.lead;
    g->scene_world = v.world;
    note_shown(g->scanout);
    bool game_frame = port_pacing_makes_between(g->frame_rate) && (has_mesh_draw(g->scene) || !g->scene.ui_instances.empty());
    bool nothing = sends_nothing(g->scene);
    // A newly loaded frame first has its assets uploaded. Those steps
    // are not a camera cut. Keep the restored history until the next draw.
    const bool replay = g->replaying_load && !game_frame && g->scene.draws.empty() &&
                        vblank - g->frame_vblank < g->frame_interval;
    if (!replay && !game_frame && !nothing) {
        g->replaying_load = false;
        release_frame();
    }
    if (game_frame) {
        keep_frame(vblank); // (its picture, as every other, a picture between from the frame before: make_own)
    }
    const OwnPicture own = own_picture(v, game_frame, nothing);
    const bool timed = own == OwnPicture::moved && (game_frame || nothing || replay);
    float t = timed ? between_time(vblank, v.phase) : -1.0f;
    if (std::getenv("STA_SCENE_BETWEEN_LOG") != nullptr && t < 0.0f) {
        std::fprintf(stderr, "[port] no between at vblank %llu: %s, kept frame %llu, interval %llu, batches before %zu\n",
                     static_cast<unsigned long long>(vblank), nothing ? "nothing sent" : "a scene that is no frame",
                     static_cast<unsigned long long>(g->frame_vblank), static_cast<unsigned long long>(g->frame_interval),
                     g->before.instances.size());
    }
    uint32_t target = no_surface;
    if (t >= 0.0f) {
        wait_to_turn(v);
    }
    PictureMotion moved = t >= 0.0f ? moved_matrices(t, target, v.shown_s) : PictureMotion{};
    bool again = !game_frame && moved.empty() && repeats_vblank(v);
    if (own == OwnPicture::left_out) {
        g->own_left_out += v.never_shown ? 0 : 1;
        if (v.want & PORT_GS_SMALL) {
            th->pixels.again();
        }
    } else if (again && !repeat_check()) {
        show_again(v);
    } else {
        make_own(v, game_frame ? g->frame : g->scene, moved, target, again);
    }
    if (game_frame) {
        // (kept above)
    } else if (nothing && g->frame_vblank != 0) {
        g->frame_drops.add(g->scene); // (the kept frame may still draw with them)
    } else {
        Drops drops;
        drops.add(g->scene);
        drop(drops);
    }
    if (v.reply != nullptr) {
        int gave = 0;
        if (g->given >= 0) {
            gave = give(g->slots[g->given], v.frame);
            g->given = -1;
        }
        th->inbox.answer(v.reply, gave);
    } else if ((v.want & (PORT_GS_PIXELS | PORT_GS_SMALL)) && g->given >= 0) {
        Slot &given = g->slots[g->given];
        th->pixels.put(give(given, th->pixels.open(v.want, given)));
        g->given = -1;
    }
    note_textures_held();
    th->inbox.vblank_done();
}

// (the renderer's thread) Room on the GPU for a picture between: the picture before it alone in flight, waited for
// until until_s at most
bool room_until(double until_s) {
    static ZoneId zone;
    see_done();
    while (g->in_flight.size() > pull_in_flight_most) {
        double wait_s = until_s - port_wall_seconds();
        if (wait_s <= 0) {
            return false;
        }
        ThreadZone wait(&zone, "scene: a picture between waits for room on the GPU", ZONE_WAIT);
        VkResult r = vt().vkWaitForFences(g->device, 1, &g->in_flight.front()->fence, VK_TRUE,
                                          static_cast<uint64_t>(wait_s * 1e9));
        if (r == VK_TIMEOUT) {
            return false;
        }
        check(r, "vkWaitForFences");
        see_done();
    }
    return true;
}

// Use the same pipeline and scratch attachments for timed presentation and
// deterministic phase capture. Capture skips only deadline selection.
Slot *render_between(const BetweenPicture &b) {
    float t = between_time(g->vblanks, b.phase);
    uint32_t target = no_surface;
    PictureMotion moved = t >= 0.0f ? moved_matrices(t, target, b.shown_s) : PictureMotion{};
    if (moved.empty()) {
        return nullptr;
    }
    Slot &slot = g->betweens[g->between_next];
    g->between_next = (g->between_next + 1) % between_slot_count;
    if (slot.pool == VK_NULL_HANDLE && !create_slot(slot)) {
        destroy_slot(slot);
        return nullptr;
    }
    retire_slot(slot);
    th->ring.forget(reinterpret_cast<uint64_t>(slot.picture.image));
    bool made = ensure_arena(slot, arena_bytes(g->frame)) && begin_slot(slot, PictureKind::between) &&
                record_between(slot, g->scanout, 0, moved, target);
    if (g->recording == &slot) {
        submit_slot(slot); // (whatever was recorded: its command buffer ends)
    }
    g->recording = &g->slots[g->current];
    if (!made) {
        return nullptr;
    }
    return &slot;
}

// (the renderer's thread) A picture between by pull (scn_pull.h): begun no sooner than its cost before its time, the
// game's packets taken in meanwhile; drawn once the GPU has room, unless its moment has passed or the next offered
// would be ready no later; handed out to be shown at its time
void between_now(const BetweenPicture &b) {
    g->pulled.offered++;
    if (gives_way(th->inbox.vblanks_behind()) || g->between_rest.resting(port_wall_seconds())) {
        g->pulled.game_first++;
        return;
    }
    for (;;) {
        double now = port_wall_seconds();
        if (now >= g->budget.begin_at_s(PictureKind::between, b.shown_s)) {
            break;
        }
        uint64_t seen = 0;
        if (std::optional<Message> ahead = th->inbox.take_packet_ahead(seen)) {
            size_t bytes = message_bytes(*ahead);
            process(*ahead);
            th->inbox.done(bytes);
            continue;
        }
        th->inbox.wait_put_until(seen, g->budget.begin_at_s(PictureKind::between, b.shown_s));
    }
    if (!room_until(b.shown_s)) {
        g->pulled.no_room++;
        return;
    }
    double now = port_wall_seconds();
    double ready_at = g->budget.done_s(PictureKind::between, now, g->gpu_queue.free_s());
    switch (pull_choice(now, b.shown_s, ready_at, th->inbox.next_between_shown_s())) {
    case PullChoice::passed: g->pulled.passed++; return;
    case PullChoice::later_nearer: g->pulled.later_nearer++; return;
    case PullChoice::make: break;
    }
    if (auto *slot = render_between(b)) {
        hand_out(*slot, b.shown_s);
        g->pulled.made++;
    } else {
        g->pulled.none++;
    }
}

// STA_SCENE_MESH_CHECK=1 (developers'): each mesh vertex drawn and not left to the clipper, placed as scn_mesh.vert
// places it (its screen x y, Z, fog), against the strip VU1 kicked for it, and its colour; the first differences
// logged. Native draws stand on these being the same.
void check_mesh(const PortGsMesh *mesh) {
    static int logged = 0;
    for (uint32_t i = 0; i < mesh->count && logged < 100; i++) {
        const PortGsMeshVertex &vx = mesh->vertices[i];
        if (!(vx.flags & PORT_GS_MESH_DRAWN) || (vx.flags & PORT_GS_MESH_CLIPPED)) {
            continue;
        }
        const float *sm = mesh->screen[vx.matrix], *cm = mesh->clip[vx.matrix];
        float s[4];
        for (int r = 0; r < 4; r++) {
            s[r] = sm[r] * vx.x + sm[4 + r] * vx.y + sm[8 + r] * vx.z + sm[12 + r];
        }
        float cw = cm[3] * vx.x + cm[7] * vx.y + cm[11] * vx.z + cm[15];
        float q = 1.0f / s[3], w = mesh->clip_test ? cw : s[3];
        float fog = std::min(std::max((vu_float(mesh->fog[1]) - w) * vu_float(mesh->fog[2]), vu_float(mesh->fog[3])),
                             vu_float(mesh->fog[0]));
        float f4096 = fog * 4096.0f;
        uint32_t fixed = f4096 >= 2147483648.0f   ? 0xFFFFu
                         : f4096 <= -2147483648.0f ? 0u
                                                   : static_cast<uint32_t>(static_cast<int>(f4096)) & 0xFFFFu;
        const auto *strip = static_cast<const uint8_t *>(mesh->strip);
        uint32_t rgbaq[4], xyzf[4];
        float st[4]; // (packed ST: S T and Q)
        std::memcpy(st, strip + (1 + 3 * static_cast<size_t>(i)) * 16, 16);
        std::memcpy(rgbaq, strip + (2 + 3 * static_cast<size_t>(i)) * 16, 16);
        float strip_q = st[2];
        float ms = vx.s * q, mt = vx.t * q, mq = vx.q * q;
        bool stq_off = std::fabs(ms - st[0]) > 1e-3f * (1 + std::fabs(st[0])) ||
                       std::fabs(mt - st[1]) > 1e-3f * (1 + std::fabs(st[1])) ||
                       std::fabs(mq - strip_q) > 1e-3f * (1 + std::fabs(strip_q));
        std::memcpy(xyzf, strip + (3 + 3 * static_cast<size_t>(i)) * 16, 16);
        uint32_t rgba = (rgbaq[0] & 0xFFu) | (rgbaq[1] & 0xFFu) << 8 | (rgbaq[2] & 0xFFu) << 16 | (rgbaq[3] & 0xFFu) << 24;
        float mx = s[0] * q, my = s[1] * q, mz = std::floor(s[2] * q);
        float sx = static_cast<float>(xyzf[0] & 0xFFFF) / 16.0f, sy = static_cast<float>(xyzf[1] & 0xFFFF) / 16.0f;
        float sz = static_cast<float>(xyzf[2] >> 4);
        uint32_t mf = (fixed >> 3) & 0xFFu, sf = (xyzf[3] >> 4) & 0xFFu;
        if (std::fabs(mx - sx) > 1 || std::fabs(my - sy) > 1 || std::fabs(mz - sz) > 2.0f || mf != sf ||
            rgba != vx.rgba || stq_off) {
            std::fprintf(stderr,
                         "[port] mesh check at vblank %llu (program %s, matrix %u): x y z fog %.1f %.1f %.0f %u, the "
                         "strip's %.1f %.1f %.0f %u; rgba %08x, the strip's %08x; s t q %g %g %g, the strip's %g %g %g\n",
                         static_cast<unsigned long long>(g->vblanks), mesh->clip_test ? "0x096" : "0x372", vx.matrix,
                         mx, my, mz, mf, sx, sy, sz, sf, vx.rgba, rgba, ms, mt, mq, st[0], st[1], strip_q);
            logged++;
        }
    }
}

// (the renderer's thread) A mesh batch: its strip to the front end as VU1 kicks it, except that the triangles VU1
// leaves to its clipper are drawn too (the GPU clips them), and the builder told whose vertices the strip's are
void mesh_now(const PortGsMesh *mesh) {
    std::vector<uint8_t> &strip = g->mesh_strip;

    if (mesh->strip_bytes != 16 * (1 + 3 * static_cast<size_t>(mesh->count))) {
        gs_front_gif(g->front, 1, mesh->strip, mesh->strip_bytes); // (not a strip of three registers: as it is)
        return;
    }
    strip.assign(static_cast<const uint8_t *>(mesh->strip), static_cast<const uint8_t *>(mesh->strip) + mesh->strip_bytes);
    for (uint32_t i = 0; i < mesh->count; i++) {
        uint8_t *adc_byte = strip.data() + (3 + 3 * static_cast<size_t>(i)) * 16 + 13; // XYZF2's bit 111
        if (mesh->vertices[i].flags & PORT_GS_MESH_DRAWN) {
            *adc_byte &= 0x7F;
        } else {
            *adc_byte |= 0x80;
        }
    }
    static const bool checking = std::getenv("STA_SCENE_MESH_CHECK") != nullptr;
    if (checking) {
        check_mesh(mesh);
    }
    g->builder->begin_mesh(*mesh, gs_front_vertex_serial(g->front));
    gs_front_gif(g->front, 1, strip.data(), strip.size());
    g->builder->end_mesh();
}

// ---- Save states (port/include/port/savestate.h; the renderer's thread) -----------------------------------------
// The compatibility image and the front end's registers are common to both draw modes.
// Native motion history refers back to game assets. Vulkan handles are never saved.

[[noreturn]] void state_failed(const char *what) {
    std::fprintf(stderr, "[port] scene renderer: save state: %s\n", what);
    std::abort();
}

// A load can fall between two sends. Preserve the previous game pose for
// the next interpolation, without retaining any surface, texture or GPU
// offset. Slot numbers and presentation timestamps belong to the new run.
template <typename T>
bool motion_values(PortStateIo *io, std::vector<T> &values) {
    static_assert(std::is_trivially_copyable_v<T>);
    uint32_t count = static_cast<uint32_t>(values.size());
    PORT_STATE(io, count);
    if (count > (64u << 20) / sizeof(T)) return false;
    if (io->loading) values.resize(count);
    if (count) port_state_bytes(io, values.data(), count * sizeof(T));
    return true;
}

bool skeletons_state(PortStateIo *io, Skeletons &skeletons) {
    if (!motion_values(io, skeletons.list) || !motion_values(io, skeletons.joints)) {
        return false;
    }
    return std::all_of(skeletons.list.begin(), skeletons.list.end(), [&](const Skeleton &s) {
        return s.first <= skeletons.joints.size() && s.count <= skeletons.joints.size() - s.first;
    });
}

bool motion_state(PortStateIo *io) {
    PORT_STATE(io, g->vblanks);
    Scene &frame = g->frame;
    uint64_t when = g->frame_vblank ? g->frame_vblank : g->resume_vblank;
    if (!port_options.draw_native || g->vblanks - when > 4) when = 0;
    PORT_STATE(io, when);
    if (io->loading) {
        frame.clear();
        g->resume_vblank = 0;
        g->replaying_load = false;
    }
    if (!when) return true;
    auto &lead = g->frame_vblank ? g->frame_lead : g->resume_lead;
    PORT_STATE(io, lead);
    if (!motion_values(io, frame.model_motion) || !skeletons_state(io, frame.skeletons) ||
        !motion_values(io, frame.model_looks) || !motion_values(io, frame.ui_instances) ||
        !motion_values(io, frame.vertices)) return false;
    uint32_t passes = static_cast<uint32_t>(frame.shadows.size());
    PORT_STATE(io, passes);
    if (passes > 4096) return false;
    if (io->loading) frame.shadows.resize(passes);
    for (auto &shadow : frame.shadows) {
        PORT_STATE(io, shadow.colour);
        PORT_STATE(io, shadow.depth);
        PORT_STATE(io, shadow.first_vertex);
        PORT_STATE(io, shadow.vertex_count);
        PORT_STATE(io, shadow.scissor);
        PORT_STATE(io, shadow.offset);
        PORT_STATE(io, shadow.darken);
        PORT_STATE(io, shadow.tint);
        PORT_STATE(io, shadow.bias_z);
        PORT_STATE(io, shadow.bias_ref);
        PORT_STATE(io, shadow.depth_scale);
        if (!motion_values(io, shadow.prisms) || shadow.first_vertex > frame.vertices.size() ||
            shadow.vertex_count > frame.vertices.size() - shadow.first_vertex) return false;
        for (const auto &prism : shadow.prisms) {
            if (prism.first == ShadowPrism::faces_light) continue;
            if (prism.first > shadow.vertex_count || ShadowPrism::vertices > shadow.vertex_count - prism.first)
                return false;
        }
    }
    if (io->loading && port_options.draw_native) g->resume_vblank = when;
    // If another interpolated field is due before the next packet chain,
    // the pose alone is insufficient. Keep the native command order and
    // the two interpolation endpoints. Never replay compatibility traffic.
    uint8_t replay = g->frame_vblank && g->vblanks + 1 - when < g->frame_interval &&
                     frame.mesh_instances.empty() && frame.world_points.empty() &&
                     std::none_of(frame.steps.begin(), frame.steps.end(),
                                  [](const Step &step) { return step.uses_gs_memory(); });
    PORT_STATE(io, replay);
    if (!replay) return true;
    uint64_t interval = g->frame_interval;
    uint32_t shown = g->shown, before = g->shown_before;
    PORT_STATE(io, interval);
    PORT_STATE(io, shown);
    PORT_STATE(io, before);
    PORT_STATE(io, g->before_lead);
    if (!motion_values(io, g->models_before) || !skeletons_state(io, g->skeletons_before) ||
        !motion_values(io, g->looks_before) || !motion_values(io, g->before_ui.instances) ||
        !motion_values(io, g->before_ui.vertices) || !g->prisms_before.state(io) ||
        !motion_values(io, frame.steps) || !motion_values(io, frame.draws) ||
        !motion_values(io, frame.feedback_rects) || !motion_values(io, frame.model_draws)) return false;
    bool ready = g->builder->frame_resources(io, frame);
    if (io->loading && ready) {
        g->frame_vblank = when;
        g->frame_lead = lead;
        g->frame_interval = interval;
        g->frame_serial++;
        g->shown = shown;
        g->shown_before = before;
        g->resume_vblank = 0;
        g->replaying_load = true;
    }
    return true;
}

// Saving: the vblank's work so far recorded, with what only surfaces hold spilled into the GPU's copy of the GS's
// memory after it; that read back (waited for), the state written from it
bool save_state_now(PortStateIo *io) {
    Scene spill;
    Buffer gpu_copy;
    Slot &slot = g->slots[g->current];

    g->builder->spill_for_state(spill);
    if (!create_buffer(gpu_copy, GS_VRAM_BYTES, VK_BUFFER_USAGE_TRANSFER_DST_BIT, Host::reads)) {
        return false;
    }
    bool ok = ensure_arena(slot, arena_bytes(spill)) && begin();
    if (ok) {
        Recorder r;
        r.arena.buffer = &slot.arena;
        r.arena.used = slot.arena_used;
        bool made_again = make_missing_surfaces();
        for (const auto &[id, desc] : spill.surfaces_made) {
            make_surface(id, desc);
        }
        if (!spill.surfaces_made.empty() || made_again) {
            barrier();
        }
        put_scene(r, spill, spill.mesh_matrices);
        make_textures(r, spill);
        record_steps(r, spill);
        slot.arena_used = r.arena.used;
        Drops drops;
        drops.add(spill);
        drop(drops);
        barrier();
        VkBufferCopy whole{0, 0, GS_VRAM_BYTES};
        vt().vkCmdCopyBuffer(cmd(), g->vram.buffer, gpu_copy.buffer, 1, &whole);
        to_host(cmd());
        submit();
        ok = check(vt().vkWaitForFences(g->device, 1, &slot.fence, VK_TRUE, UINT64_MAX), "vkWaitForFences");
    }
    if (ok) {
        ok = g->builder->state(io, std::span<const uint8_t>(static_cast<const uint8_t *>(gpu_copy.mapped),
                                                            GS_VRAM_BYTES));
        gs_front_state(g->front, io);
        if (ok) ok = motion_state(io);
    }
    destroy_buffer(gpu_copy);
    return ok;
}

// Loading: the GPU's work done, every surface, texture and kept frame let go of, a fresh builder given the state
bool load_state_now(PortStateIo *io) {
    {
        std::lock_guard<std::recursive_mutex> hold(queue_lock);
        if (!check(vt().vkQueueWaitIdle(g->queue), "vkQueueWaitIdle")) {
            return false;
        }
    }
    for (int i = 0; i < slot_count; i++) {
        retire(g->slots[i], i);
    }
    see_done();
    release_frame();
    Slot &slot = g->slots[g->current];
    for (auto &[id, si] : g->surfaces) {
        slot.garbage.push_back(si.image);
        if (si.copy.image != VK_NULL_HANDLE) {
            slot.garbage.push_back(si.copy);
        }
    }
    g->surfaces.clear();
    g->surfaces_missing.clear();
    for (auto &[id, im] : g->textures) {
        slot.textures_let_go.push_back(im);
    }
    g->textures.clear();
    g->stand_ins.vram_of = 0;
    g->shown = g->shown_before = no_surface;
    g->last_own.valid = false;
    g->last_own_slot = -1;
    g->given = -1;
    g->counted = {};
    g->builder = std::make_unique<Builder>(g->scale_x, g->scale_y, g->native_history);
    bool ok = g->builder->state(io, {});
    gs_front_state(g->front, io);
    return ok && motion_state(io);
}

// A save state's stream kept in memory (rescale_now's): written, then read back from the start
struct MemoryState {
    PortStateIo io{};
    std::vector<uint8_t> bytes;
    size_t read_at = 0;
    bool short_read = false;

    static void move(PortStateIo *io, void *data, size_t size) {
        auto *m = reinterpret_cast<MemoryState *>(io); // (io is the first member)
        auto *p = static_cast<uint8_t *>(data);
        if (size == 0) {
            return; // (an empty vector's: data may be null)
        }
        if (!io->loading) {
            m->bytes.insert(m->bytes.end(), p, p + size);
            return;
        }
        if (size > m->bytes.size() - m->read_at) {
            m->short_read = true;
            std::memset(data, 0, size);
            return;
        }
        std::memcpy(data, m->bytes.data() + m->read_at, size);
        m->read_at += size;
    }
};
static_assert(offsetof(MemoryState, io) == 0);

// Every image a picture's size, and every one a surface's (stand-ins, the texture pool's spares), let go of: the
// GPU's work waited for, so none is in use. The slots' pictures go too, and the pictures handed out with them.
void drop_sized_images() {
    for (Slot &slot : g->slots) {
        th->ring.forget(reinterpret_cast<uint64_t>(slot.picture.image));
    }
    for (Slot &slot : g->betweens) {
        th->ring.forget(reinterpret_cast<uint64_t>(slot.picture.image));
    }
    auto drop_slot = [](Slot &slot) {
        for (Image *im : {&slot.picture, &slot.small, &slot.drawn, &slot.between}) {
            destroy_image(*im);
        }
        slot.has_picture = false;
    };
    for (Slot &slot : g->slots) {
        drop_slot(slot);
    }
    for (Slot &slot : g->betweens) {
        drop_slot(slot);
    }
    for (Image *im : {&g->smaa_edge_image, &g->smaa_weight_image, &g->smaa_area, &g->smaa_search}) {
        destroy_image(*im);
    }
    destroy_buffer(g->smaa_lookup);
    g->smaa_tried = false;
    destroy_image(g->screen_lines);
    destroy_stand_ins(g->stand_ins);
    for (Image &im : g->texture_pool.spare) {
        destroy_image(im);
    }
    g->texture_pool.spare.clear();
    g->texture_pool.bytes = 0;
}

// The slots' pictures made at the scale and cleared black, in the layout they have between vblanks; false when they
// could not be
bool make_pictures() {
    for (Slot &slot : g->slots) {
        if (!create_picture_images(slot)) {
            return false;
        }
    }
    if (!begin()) {
        return false;
    }
    for (Slot &slot : g->slots) {
        clear_picture(slot);
    }
    submit();
    std::lock_guard<std::recursive_mutex> hold(queue_lock);
    return check(vt().vkQueueWaitIdle(g->queue), "vkQueueWaitIdle");
}

// Drawing at scale_x by scale_y from now (PortGsRenderer::set_scale): the GS saved as a save state into memory,
// every image of the old size let go of, the pictures made at the new one, the state loaded back. False when it
// could not be (the old scale kept, or taken back to).
bool rescale_now(uint32_t scale_x, uint32_t scale_y) {
    MemoryState state;
    state.io.bytes = MemoryState::move;
    state.io.loading = 0;
    if (!save_state_now(&state.io)) {
        return false;
    }
    {
        std::lock_guard<std::recursive_mutex> hold(queue_lock);
        if (!check(vt().vkQueueWaitIdle(g->queue), "vkQueueWaitIdle")) {
            return false;
        }
    }
    for (int i = 0; i < slot_count; i++) {
        retire(g->slots[i], i);
    }
    see_done();
    release_frame();
    drop_sized_images();
    const uint32_t was_x = g->scale_x, was_y = g->scale_y;
    g->scale_x = scale_x;
    g->scale_y = scale_y;
    g->picture_side = picture_side_for(scale_x, scale_y);
    bool made = make_pictures();
    if (!made) {
        std::fprintf(stderr, "[port] scene renderer: no room for %ux by %ux: back to %ux by %ux\n", scale_x, scale_y,
                     was_x, was_y);
        drop_sized_images();
        g->scale_x = was_x;
        g->scale_y = was_y;
        g->picture_side = picture_side_for(was_x, was_y);
        if (!make_pictures()) {
            std::fprintf(stderr, "[port] scene renderer: its pictures could not be made again\n");
            std::abort();
        }
    }
    state.io.loading = 1;
    if (!load_state_now(&state.io) || state.short_read || state.read_at != state.bytes.size()) {
        std::fprintf(stderr, "[port] scene renderer: the GS not read back whole after the new scale\n");
        std::abort();
    }
    return made;
}

void state_now(const StatePart &part) {
    bool ok = part.io->loading ? load_state_now(part.io) : save_state_now(part.io);
    th->inbox.answer(part.reply, ok ? 1 : 0);
}

void process(Message &m) {
    static ZoneId packets_zone, vblank_zone, between_zone, state_zone;
    if (GifPacket *gif = std::get_if<GifPacket>(&m)) {
        ThreadZone work(&packets_zone, "scene: packets taken in", ZONE_WORK);
        uint32_t mode = port_host_float_begin();
        port_host_float_end(gif->float_mode);
        switch (gif->kind) {
        case PacketKind::frame_piece: g->builder->begin_frame_piece(); break;
        case PacketKind::world: g->builder->begin_world_points(); break;
        case PacketKind::gif: break;
        }
        gs_front_gif(g->front, gif->path, gif->bytes.data(), gif->bytes.size());
        switch (gif->kind) {
        case PacketKind::frame_piece: g->builder->end_frame_piece(); break;
        case PacketKind::world: g->builder->end_world_points(); break;
        case PacketKind::gif: break;
        }
        port_host_float_end(mode);
    } else if (auto *ui = std::get_if<UiPacket>(&m)) {
        GsPrim state;
        if (ui->screen.kind != PORT_LAYER_NONE) {
            g->builder->screen_layer(*ui);
        } else {
            gs_front_model_state(g->front, ui->prim, &state);
            g->builder->ui(*ui, state);
        }
    } else if (const auto *shadow = std::get_if<ShadowPacket>(&m)) {
        GsPrim state;
        gs_front_model_state(g->front, GS_TRIANGLE_STRIP, &state);
        g->builder->shadow_volume(**shadow, state);
    } else if (const auto *model = std::get_if<ModelPacket>(&m)) {
        GsPrim state;
        gs_front_model_state(g->front, model->prim, &state);
        g->builder->draw(state, model);
        if (model->pass == model_billboard) {
            ++g->billboards;
        } else {
            ++g->model_batches;
        }
    } else if (MeshPacket *mesh = std::get_if<MeshPacket>(&m)) {
        ThreadZone work(&packets_zone, "scene: packets taken in", ZONE_WORK);
        uint32_t mode = port_host_float_begin();
        port_host_float_end(mesh->float_mode);
        mesh->mesh.strip = mesh->strip.data();
        mesh->mesh.vertices = mesh->vertices.data();
        mesh_now(&mesh->mesh);
        port_host_float_end(mode);
    } else if (VblankPicture *vblank = std::get_if<VblankPicture>(&m)) {
        ThreadZone work(&vblank_zone, "scene: a vblank built and recorded", ZONE_WORK);
        vsync_now(*vblank);
    } else if (BetweenPicture *between = std::get_if<BetweenPicture>(&m)) {
        ThreadZone work(&between_zone, "scene: a picture between (by pull)", ZONE_WORK);
        if (between->reply) {
            Slot *slot = render_between(*between);
            int given = slot ? give(*slot, between->capture) : 0;
            th->inbox.answer(between->reply, given);
        } else {
            between_now(*between);
        }
    } else if (const ScaleChange *change = std::get_if<ScaleChange>(&m)) {
        th->inbox.answer(change->reply, rescale_now(change->scale_x, change->scale_y) ? 1 : 0);
    } else if (const StatePart *part = std::get_if<StatePart>(&m)) {
        ThreadZone work(&state_zone, "scene: a save state's part", ZONE_WORK);
        state_now(*part);
    }
}

void run() {
    port_name_thread("sta-scene");
    port_play_thread(); // (the pictures wait for this thread: Windows's "Games" scheduling)
    port_host_float_end(port_host_float_begin()); // (the host's mode, as the vblanks are done in; packets set theirs)
    while (std::optional<Message> m = th->inbox.take()) {
        size_t bytes = message_bytes(*m);
        process(*m);
        th->inbox.done(bytes);
    }
    th->inbox.gone();
}

// (open, last) The renderer's thread started: everything from here on is its
void start_thread() {
    th = new Threaded();
    const char *own = std::getenv("STA_SCENE_THREAD");
    th->own_thread = own == nullptr || std::strcmp(own, "0") != 0;
    if (th->own_thread) {
        th->thread = std::thread(run);
    }
}

// A message to the renderer: posted to its thread, or (STA_SCENE_THREAD=0) done now
bool post(Message message, bool vblank) {
    if (th->own_thread) {
        return th->inbox.put(std::move(message), vblank);
    }
    process(message);
    return true;
}

// (close, first) The renderer's thread stopped, its queued work dropped
void stop_thread() {
    if (th == nullptr) {
        return;
    }
    th->inbox.stop();
    if (th->thread.joinable()) {
        th->thread.join();
    }
    float median_ms, p90_ms, most_ms;
    size_t half_vblank, taken;
    th->ring.lateness(median_ms, p90_ms, most_ms, half_vblank, taken);
    if (taken != 0) {
        std::fprintf(stderr,
                     "[port] scene renderer: %zu pictures taken for the window, late after their times by %.2f ms "
                     "(median), %.2f (90th percentile), %.2f at most; %zu more than half a vblank late; %llu passed "
                     "(a newer one's time came first)\n",
                     taken, static_cast<double>(median_ms), static_cast<double>(p90_ms), static_cast<double>(most_ms),
                     half_vblank, static_cast<unsigned long long>(th->ring.passed()));
    }
    delete th;
    th = nullptr;
}

// ---- The entry points (the game's thread) -------------------------------------------------------------------------
void scene_gif(int path, const void *data, size_t bytes) {
    GifPacket p;
    p.path = path;
    p.float_mode = float_mode_now();
    p.bytes.assign(static_cast<const uint8_t *>(data), static_cast<const uint8_t *>(data) + bytes);
    post(std::move(p), false);
}

void scene_frame_piece(const void *data, size_t bytes) {
    GifPacket p;
    p.path = 1;
    p.kind = PacketKind::frame_piece;
    p.float_mode = float_mode_now();
    p.bytes.assign(static_cast<const uint8_t *>(data), static_cast<const uint8_t *>(data) + bytes);
    post(std::move(p), false);
}

void scene_world_gif(const void *data, size_t bytes) {
    GifPacket p;
    p.path = 1;
    p.kind = PacketKind::world;
    p.float_mode = float_mode_now();
    p.bytes.assign(static_cast<const uint8_t *>(data), static_cast<const uint8_t *>(data) + bytes);
    post(std::move(p), false);
}

void scene_ui(const PortGsUi *ui) {
    if (ui->count != 0) {
        post(th->models.capture(*ui), false);
    }
}

void scene_shadow_volume(const PortGsShadow *shadow) {
    post(std::make_unique<PortGsShadow>(*shadow), false);
}

void scene_billboard(const PortGsBillboard *billboard) {
    post(th->models.capture(*billboard), false);
}

void scene_beam(const PortGsBeam *beam) {
    post(th->models.capture(*beam), false);
}

void scene_model(const PortGsModel *model) {
    post(th->models.capture(*model), false);
}

void scene_mesh(const PortGsMesh *mesh) {
    MeshPacket p;
    p.float_mode = float_mode_now();
    p.mesh = *mesh;
    p.strip.assign(static_cast<const uint8_t *>(mesh->strip),
                   static_cast<const uint8_t *>(mesh->strip) + mesh->strip_bytes);
    p.vertices.assign(mesh->vertices, mesh->vertices + mesh->count);
    post(std::move(p), false);
}

// The vblank posted; pixels that must be its own (dumps, comparing, a window that takes pixels) waited for, the flash
// recorder's the newest read back
int scene_vsync(const uint64_t *privileged, int field_parity, PortGsFrame *frame) {
    (void)field_parity;
    port_profile_picture();
    th->models.vblank();
    VblankPicture v;
    std::memcpy(v.privileged.data(), privileged, sizeof(uint64_t) * v.privileged.size());
    v.want = frame != nullptr ? frame->want : 0u;
    v.shown_s = frame != nullptr ? frame->shown_s : 0;
    v.phase = frame != nullptr ? frame->phase : 0.0f;
    v.never_shown = frame != nullptr && frame->never_shown != 0;
    if (v.never_shown) {
        v.want &= ~static_cast<unsigned>(PORT_GS_IMAGE);
    }
    v.frame_rate = th->frame_rate.load(std::memory_order_relaxed);
    v.world = port_world_move();
    if (port_pacing_makes_between(v.frame_rate)) { // (the mark is the player's view only with the setting on: port_mouse_look_lead)
        v.lead = port_mouse_lead_newest_frame();
    }
    bool waits = frame != nullptr && ((frame->want & PORT_GS_PIXELS) || g->pacing == PORT_GS_PICTURE_SAME_VBLANK);
    if (waits) {
        Reply reply;
        v.frame = frame;
        v.reply = &reply;
        if (!post(std::move(v), true)) {
            return 0;
        }
        return th->inbox.wait_reply(reply);
    }
    if (th->own_thread) {
        th->inbox.wait_behind_at_most(2);
    }
    post(std::move(v), true);
    if (frame == nullptr) {
        return 0;
    }
    int gave = (frame->want & PORT_GS_IMAGE) && g->swapchain ? PORT_GS_IMAGE : 0;
    if (frame->want & PORT_GS_SMALL) {
        gave |= th->pixels.take(frame);
    }
    return gave;
}

void scene_set_antialias(int method) {
    const PortAntiAlias *aa = port_antialias(method);

    if (g == nullptr || aa == nullptr) {
        return;
    }
    if (method != g->antialias.exchange(method, std::memory_order_relaxed)) {
        std::fprintf(stderr, "[port] scene renderer: anti-aliasing %s\n", aa->name);
    }
}

void scene_set_anisotropy(int taps) {
    if (g == nullptr || !port_anisotropy_valid(taps)) {
        return;
    }
    if (taps != g->anisotropy.exchange(taps, std::memory_order_relaxed)) {
        if (taps > PORT_ANISO_OFF && g->most_anisotropy <= 1.0f) {
            std::fprintf(stderr, "[port] scene renderer: anisotropic filtering %d: the GPU has none, so the textures' "
                                 "levels alone\n", taps);
        } else {
            std::fprintf(stderr, "[port] scene renderer: anisotropic filtering %d\n", taps);
        }
    }
}

void scene_set_screen(int shader, const PortScreenLook *look) {
    const PortScreenShader *chosen = port_screen_shader(shader);

    if (g == nullptr || chosen == nullptr || look == nullptr) {
        return;
    }
    std::lock_guard<std::mutex> hold(g->screen_lock);
    if (shader != g->screen_shader) {
        std::fprintf(stderr, "[port] scene renderer: screen shader %s\n", chosen->name);
    }
    g->screen_shader = shader;
    g->screen_look = *look;
}

void scene_set_frame_rate(int pictures_a_second) {
    int rate = port_pacing_makes_between(pictures_a_second) ? std::min<int>(pictures_a_second, PORT_PACING_MOST)
                                                            : PORT_PACING_PS2;
    if (rate != th->frame_rate.load(std::memory_order_relaxed)) {
        if (rate == 30) {
            std::fprintf(stderr, "[port] scene renderer: no pictures between the game's frames (30 a second, as the "
                                 "PS2)\n");
        } else {
            std::fprintf(stderr, "[port] scene renderer: pictures between the game's frames (%d a second)\n", rate);
        }
    }
    th->frame_rate.store(rate, std::memory_order_relaxed);
}

int scene_capture_between(PortGsFrame *frame) {
    Reply reply;
    if (!post(BetweenPicture{frame->phase, 0, frame, &reply}, false)) return 0;
    return th->inbox.wait_reply(reply);
}

void scene_between(float phase, double shown_s) {
    BetweenPicture b;
    b.phase = phase;
    b.shown_s = shown_s;
    post(b, false);
}

int scene_take_picture(double now_s, PortGsImage *image, double *next_s) {
    return th->ring.take(now_s, image, next_s);
}

// (the game's thread, every EE thread parked) The renderer's part of a save state, done on its thread in turn
void scene_state(PortStateIo *io) {
    if (io->loading) {
        // A restored serial may name another pose. Queued packets retain their own objects.
        th->models = ModelPackets{};
    }
    Reply reply;
    StatePart part;
    part.io = io;
    part.reply = &reply;
    if (!post(part, false) || th->inbox.wait_reply(reply) != 1) {
        state_failed(io->loading ? "the state's GS could not be loaded" : "the GS could not be saved");
    }
}

// (the game's thread, between vblanks) PortGsRenderer::set_scale
int scene_set_scale(uint32_t scale_x, uint32_t scale_y) {
    if (g->render_width != 0) {
        return 0;
    }
    Reply reply;
    ScaleChange change;
    change.scale_x = std::clamp(scale_x, 1u, static_cast<uint32_t>(PORT_GS_SCALE_MOST));
    change.scale_y = std::clamp(scale_y, 1u, static_cast<uint32_t>(PORT_GS_SCALE_MOST));
    change.reply = &reply;
    return post(change, false) && th->inbox.wait_reply(reply) == 1 ? 1 : 0;
}

int scene_auto_scale_most() {
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(g->physical, &props);
    switch (props.deviceType) {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
        return PORT_GS_SCALE_MOST;
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
        return 2;
    default:
        return 1;
    }
}

// (any thread) the GPU and its driver, for a problem report
void scene_describe(char *out, size_t size) {
    if (size == 0) {
        return;
    }
    out[0] = '\0';
    if (g == nullptr || g->physical == VK_NULL_HANDLE) {
        return;
    }
    // (its driver id none until the driver says)
    VkPhysicalDeviceDriverProperties driver = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES, nullptr,
                                               VK_DRIVER_ID_MAX_ENUM, {}, {}, {}};
    VkPhysicalDeviceProperties2 props{};
    props.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    props.pNext = &driver;
    vkGetPhysicalDeviceProperties2(g->physical, &props);
    const VkPhysicalDeviceProperties &p = props.properties;
    std::snprintf(out, size,
                  "GPU: %s (%04x:%04x)\nGPU driver: %s %s (Vulkan %u.%u.%u)\nScene renderer: %ux across, %ux down\n",
                  p.deviceName, p.vendorID, p.deviceID, driver.driverName, driver.driverInfo,
                  VK_API_VERSION_MAJOR(p.apiVersion), VK_API_VERSION_MINOR(p.apiVersion),
                  VK_API_VERSION_PATCH(p.apiVersion), g->scale_x, g->scale_y);
}

const PortGsDevice *scene_device() {
    return g != nullptr && g->swapchain ? &g->shared : nullptr;
}

} // namespace
} // namespace scn

extern "C" const PortGsRenderer port_gs_scene = {"scene",
                                                 scn::scene_open,
                                                 scn::scene_close,
                                                 scn::scene_gif,
                                                 scn::scene_vsync,
                                                 scn::scene_device,
                                                 scn::scene_mesh,
                                                 scn::scene_set_frame_rate,
                                                 scn::scene_between,
                                                 scn::scene_take_picture,
                                                 scn::scene_frame_piece,
                                                 scn::scene_state,
                                                 scn::scene_set_antialias,
                                                 scn::scene_set_anisotropy,
                                                 scn::scene_set_screen,
                                                 scn::scene_set_scale,
                                                 scn::scene_describe,
                                                 scn::scene_world_gif,
                                                 scn::scene_model,
                                                 scn::scene_billboard,
                                                 scn::scene_beam,
                                                 scn::scene_shadow_volume,
                                                 scn::scene_ui,
                                                 scn::scene_capture_between,
                                                 scn::scene_auto_scale_most};
