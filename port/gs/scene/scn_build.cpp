// The scene renderer's builder (scn_build.h): the GS's work in the stream's order made into a scn::Scene.
//
// Memory: every transfer is written into the CPU's copy (scn::Memory). Surfaces are drawn into; whoever holds a
// block's newest content is in the books (scn::Blocks). When a surface must draw over blocks it is not in sync with,
// their content is brought to it through the GPU's copy (from the CPU's: blocks_to_gpu; from another surface: spill),
// then filled into it. Textures are decoded on the CPU from its copy when it holds their blocks, and kept by their
// content; a texture that is a surface's buffer is sampled from the surface's image; anything else is decoded on the
// GPU from its copy.
#include "scn_build.h"

#include <algorithm>
#include <optional>
#include <set>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <unordered_map>

#include "scn_between.h"
#include "scn_blocks.h"
#include "scn_shadow.h"

extern "C" {
#include "gs_swizzle.h"
}

namespace scn {
namespace {

constexpr uint32_t no_matrices = 0xFFFFFFFFu;
constexpr uint32_t no_model = 0xFFFFFFFFu;

uint32_t field(uint64_t v, int lo, int bits) {
    return static_cast<uint32_t>((v >> lo) & ((1ull << bits) - 1));
}

uint64_t mix64(uint64_t h) {
    h ^= h >> 33;
    h *= 0xff51afd7ed558ccdull;
    h ^= h >> 33;
    h *= 0xc4ceb9fe1a85ec53ull;
    h ^= h >> 33;
    return h;
}

uint64_t hash_bytes(std::span<const uint8_t> bytes, uint64_t h) {
    size_t i = 0;

    for (; i + 8 <= bytes.size(); i += 8) {
        uint64_t w;
        std::memcpy(&w, bytes.data() + i, 8);
        h = mix64(h ^ w) + 0x9E3779B97F4A7C15ull;
    }
    for (; i < bytes.size(); i++) {
        h = mix64(h ^ bytes[i]);
    }
    return h;
}

bool is_depth_psm(uint32_t psm) {
    return (psm & 0x30u) == 0x30u;
}

// The format a surface keeps: CT24 drawn into a CT32 surface (the same layout), Z24 into Z32's
uint32_t surface_psm(uint32_t psm) {
    switch (psm) {
    case GS_PSMCT24: return GS_PSMCT32;
    case GS_PSMZ24: return GS_PSMZ32;
    default: return psm;
    }
}

bool is_16bit(uint32_t psm) {
    return bits_per_pixel(psm) == 16;
}

uint32_t depth_max(uint32_t zpsm) {
    switch (zpsm) {
    case GS_PSMZ32: return 0xFFFFFFFFu;
    case GS_PSMZ24: return 0xFFFFFFu;
    default: return 0xFFFFu;
    }
}

struct Rect {
    int32_t x0, y0, x1, y1; // inclusive
    bool overlaps(const Rect &o) const { return x0 <= o.x1 && o.x0 <= x1 && y0 <= o.y1 && o.y0 <= y1; }
    bool contains(const Rect &o) const { return x0 <= o.x0 && o.x1 <= x1 && y0 <= o.y0 && o.y1 <= y1; }
};

struct Surface {
    uint32_t id = no_surface; // (the drawer's number; no_surface: the slot is free)
    SurfaceDesc desc;
    // the feedback copy (Step::Kind::feedback_copy): made in this vblank's scene and nothing drawn since over `written`
    bool copy_made = false;
    Rect copied{};             // (the part of it copied: the rest is not this vblank's)
    std::vector<Rect> written; // since the copy
    bool written_all = false;
    // the pages known to be its, written by it last (claim()), while the books stand at owned_at
    std::vector<bool> owned;
    uint64_t owned_at = ~0ull;
};

struct TextureKey {
    uint64_t tex0, texa, clut;
    bool operator==(const TextureKey &) const = default;
};
struct TextureKeyHash {
    size_t operator()(const TextureKey &k) const { return mix64(k.tex0 ^ mix64(k.texa ^ mix64(k.clut))); }
};

struct Texture {
    uint32_t id = no_texture;
    std::vector<uint32_t> blocks;
    uint32_t newest = 0; // the blocks' newest version when last checked
    uint64_t content = 0;
    uint64_t last_used = 0;
};

struct UploadKey {
    uint64_t bitbltbuf, trxpos, trxreg;
    bool operator==(const UploadKey &) const = default;
};
struct UploadKeyHash {
    size_t operator()(const UploadKey &k) const { return mix64(k.bitbltbuf ^ mix64(k.trxpos ^ mix64(k.trxreg))); }
};
// An upload done: its bytes, the blocks it wrote and their newest version after it
struct UploadSeen {
    std::vector<uint8_t> data;
    std::vector<uint32_t> blocks;
    uint32_t newest = 0;
};

constexpr uint64_t texture_keep_vblanks = 600;
constexpr size_t uploads_seen_most = 64u << 20;
constexpr uint32_t surfaces_most = 64;
constexpr size_t written_most = 32;

} // namespace

struct Builder::State {
    uint32_t scale_x, scale_y;
    Memory mem;
    Blocks books;
    Scene scene;
    BuildStats stats;
    std::vector<Surface> surfaces; // a surface's holder is surface_holder(its index)
    uint32_t next_surface_id = 0, next_texture_id = 0;
    std::unordered_map<TextureKey, Texture, TextureKeyHash> textures;
    std::vector<uint32_t> gpu_textures; // decoded on the GPU this vblank (dropped at its end)
    // those of them looked up again while the GPU's copy of their blocks stands as it was decoded from
    struct GpuTexture {
        uint32_t id = no_texture;
        Rect decoded{};              // the texels decoded
        std::vector<uint32_t> blocks; // theirs
        uint32_t newest = 0;         // the blocks' newest version when decoded
    };
    std::unordered_map<TextureKey, GpuTexture, TextureKeyHash> gpu_decoded;
    uint64_t clut_hash = 0;
    uint64_t vblank = 0;
    // the transfer being received, and those done (to skip one that changes nothing)
    std::vector<uint8_t> upload_data;
    std::unordered_map<UploadKey, UploadSeen, UploadKeyHash> uploads_seen;
    size_t uploads_seen_bytes = 0; // (their bytes kept: let go of all past uploads_seen_most)
    uint64_t upload_regs[3] = {};
    bool uploading = false;
    // the batch being added to: its draws (one, or two for the alpha test's two passes) end the scene's
    size_t batch_first = 0, batch_count = 0;
    bool batch_open = false;
    std::vector<uint32_t> scratch_blocks;
    // the mesh batch whose strip the front end is being given (begin_mesh), and where its matrices went
    const PortGsMesh *mesh = nullptr;
    uint32_t mesh_first_serial = 0;
    bool frame_piece = false; // (begin_frame_piece to end_frame_piece)
    bool world_points = false; // (begin_world_points to end_world_points)
    bool pictures_between = false; // (set_pictures_between)
    uint32_t mesh_matrices = no_matrices; // its four in scene.mesh_matrices; none until its first triangle
    // (--draw native) the record whose batches come (model), its set-up in scene.model_setups, its four matrices in
    // scene.mesh_matrices (none until its first batch), and the batch being drawn (model_batch: its ModelDraw)
    uint32_t model_setup = no_model;
    PortGsModelPlace model_place{};
    uint32_t model_matrices = no_matrices;
    uint32_t model_draw = no_model;
    uint32_t model_vertex_count = 0;
    // (step 4b) the draw being drawn is a billboard run's (billboards): model_draw is billboard_vertices times its
    // first BillboardParticle, model_vertex_count six a particle
    bool billboard_draw = false;
    // (--draw native) the textures decoded from their files, by serial, and the one the batch being drawn samples
    struct ModelTexture {
        uint32_t id = no_texture;
        uint32_t width = 0, height = 0;
        std::vector<uint32_t> level0; // (STA_SCENE_TEXTURE_CHECK's)
    };
    std::unordered_map<uint64_t, ModelTexture> model_textures;
    const ModelTexture *model_texture = nullptr;
    const PortDrawPixels *model_pixels = nullptr; // (its pixels as the game chose them, slice 3c; nullptr: the GS's)
    // (step 5b) a 2D record's primitives under way (begin_flat to end_flat): its texture's serial (0 none) and the TEX0
    // it was bound with
    bool flat_open = false;
    uint64_t flat_texture = 0;
    uint64_t flat_tex0 = 0;
    std::set<std::pair<uint32_t, uint64_t>> texture_checked; // (STA_SCENE_TEXTURE_CHECK's this vblank: id, TEX0)
    bool texture_check = std::getenv("STA_SCENE_TEXTURE_CHECK") != nullptr;
    bool material_check = std::getenv("STA_SCENE_MATERIAL_CHECK") != nullptr;
    bool texanim_check = std::getenv("STA_SCENE_TEXANIM_CHECK") != nullptr;
    // the last texture looked up, and the books as they were then (it stands while nothing has changed)
    struct LastSample {
        bool valid = false;
        uint64_t tex0 = 0, texa = 0, clut = 0, changes = 0;
        uint32_t colour = 0;
    } last;
    struct Sampled;
    // The game's shadows drawn the PC's way (scn_shadow.h; STA_SHADOWS=ps2: the game's own way, to compare)
    ShadowWatch shadows;
    bool native_shadows = true;
    float shadow_bias_z = 16; // (ShadowPass::bias_z: ties of a few levels left out, the shadows kept (64 began to
                              // take them, 2026-12-09); STA_SHADOW_BIAS=Z to try others)
    float shadow_bias_ref = 2000; // (ShadowPass::bias_ref: nearer than Z 2000 the bias grows with the square, 225
                                  // levels at 7500, a corpse at the player's feet: its own volume no longer
                                  // flickers over it as it breathes, its shadow on the floor kept (2026-12-09);
                                  // STA_SHADOW_BIAS_REF=Z to try others, 0: flat)

    State(uint32_t x, uint32_t y) : scale_x(x), scale_y(y) {
        const char *how = std::getenv("STA_SHADOWS");
        native_shadows = how == nullptr || std::strcmp(how, "ps2") != 0;
        if (const char *bias = std::getenv("STA_SHADOW_BIAS")) {
            shadow_bias_z = std::strtof(bias, nullptr);
        }
        if (const char *ref = std::getenv("STA_SHADOW_BIAS_REF")) {
            shadow_bias_ref = std::strtof(ref, nullptr);
        }
    }

    // ---- Surfaces ---------------------------------------------------------------------------
    Holder holder(uint32_t index) const { return surface_holder(index); }

    uint32_t find_surface(uint32_t base, uint32_t width_64, uint32_t psm, bool depth) const {
        for (uint32_t i = 0; i < surfaces.size(); i++) {
            const Surface &s = surfaces[i];
            if (s.id != no_surface && s.desc.base == base && s.desc.width_64 == width_64 && s.desc.psm == psm &&
                s.desc.depth == depth) {
                return i;
            }
        }
        return no_surface;
    }

    // The surface's blocks only it holds, written into the GPU's copy (before it goes)
    void spill_only_holder(uint32_t index) {
        std::vector<uint32_t> blocks;
        const Surface &s = surfaces[index];

        rect_blocks(s.desc.psm, s.desc.base, s.desc.width_64, 0, 0, s.desc.width - 1, s.desc.height - 1, blocks);
        std::erase_if(blocks, [&](uint32_t b) {
            return books.writer(b) != holder(index) || books.in_sync(gpu_holder, b) || books.in_sync(cpu_holder, b);
        });
        if (!blocks.empty()) {
            add_spill(index, std::move(blocks));
        }
    }

    void drop_surface(uint32_t index) {
        spill_only_holder(index);
        end_batch();
        scene.surfaces_dropped.push_back(surfaces[index].id);
        books.forget(holder(index));
        surfaces[index] = Surface();
    }

    // The surface for a buffer, made (or made taller) to hold `rows` rows
    uint32_t surface(uint32_t base, uint32_t width_64, uint32_t psm, bool depth, uint32_t rows) {
        const GsLayoutInfo *info = gs_layout_info(gs_layout_of(psm));
        uint32_t page_h = info != nullptr ? info->page_height : 32;
        uint32_t want = std::min(2048u, (rows + page_h - 1) / page_h * page_h);
        uint32_t index = find_surface(base, width_64, psm, depth);

        if (index != no_surface && surfaces[index].desc.height >= want) {
            return index;
        }
        if (index != no_surface) {
            want = std::max(want, surfaces[index].desc.height);
            drop_surface(index);
        } else {
            index = 0;
            while (index < surfaces.size() && surfaces[index].id != no_surface) {
                index++;
            }
            if (index == surfaces.size()) {
                if (surfaces.size() == surfaces_most) {
                    drop_surface(0); // (not met: the game uses a handful)
                    index = 0;
                } else {
                    surfaces.emplace_back();
                }
            }
        }
        Surface &s = surfaces[index];
        s = Surface();
        s.id = next_surface_id++;
        s.desc.base = base;
        s.desc.width_64 = std::max(width_64, 1u);
        s.desc.psm = psm;
        s.desc.width = s.desc.width_64 * 64;
        s.desc.height = std::max(want, page_h);
        s.desc.depth = depth;
        books.forget(holder(index));
        scene.surfaces_made.emplace_back(s.id, s.desc);
        stats.surfaces_made++;
        return index;
    }

    // ---- Moving blocks ----------------------------------------------------------------------
    void add_step(Step::Kind kind, uint32_t index, uint32_t surface_id = no_surface) {
        end_batch();
        scene.steps.push_back(Step{kind, index, surface_id});
    }

    void add_spill(uint32_t surface_index, std::vector<uint32_t> blocks) {
        for (uint32_t b : blocks) {
            books.copied(gpu_holder, b);
        }
        scene.block_lists.push_back(std::move(blocks));
        add_step(Step::Kind::spill, static_cast<uint32_t>(scene.block_lists.size() - 1), surfaces[surface_index].id);
        stats.spills++;
    }

    // The GPU's copy brought in sync with the blocks (from the CPU's copy, or spilled from the surfaces holding them)
    void gpu_in_sync(std::span<const uint32_t> blocks) {
        std::vector<uint32_t> from_cpu;
        std::vector<std::pair<Holder, uint32_t>> from_surface;

        for (uint32_t b : blocks) {
            if (books.in_sync(gpu_holder, b)) {
                continue;
            }
            if (books.in_sync(cpu_holder, b)) {
                from_cpu.push_back(b);
                continue;
            }
            Holder h = books.source(b);
            if (h != Blocks::none_holder && h >= 2) {
                from_surface.emplace_back(h, b);
            }
        }
        if (!from_cpu.empty()) {
            for (uint32_t b : from_cpu) {
                std::span<const uint8_t> bytes = mem.block(b);
                scene.block_bytes.insert(scene.block_bytes.end(), bytes.begin(), bytes.end());
                books.copied(gpu_holder, b);
            }
            scene.block_lists.push_back(std::move(from_cpu));
            add_step(Step::Kind::blocks_to_gpu, static_cast<uint32_t>(scene.block_lists.size() - 1));
            stats.blocks_to_gpu++;
        }
        std::sort(from_surface.begin(), from_surface.end());
        for (size_t i = 0; i < from_surface.size();) {
            Holder h = from_surface[i].first;
            std::vector<uint32_t> list;
            for (; i < from_surface.size() && from_surface[i].first == h; i++) {
                list.push_back(from_surface[i].second);
            }
            add_spill(h - 2, std::move(list));
        }
    }

    // The surface brought in sync with the blocks (through the GPU's copy)
    void surface_in_sync(uint32_t index, std::span<const uint32_t> blocks) {
        std::vector<uint32_t> missing;

        for (uint32_t b : blocks) {
            if (!books.in_sync(holder(index), b)) {
                missing.push_back(b);
            }
        }
        if (missing.empty()) {
            return;
        }
        gpu_in_sync(missing);
        for (uint32_t b : missing) {
            books.copied(holder(index), b);
        }
        scene.block_lists.push_back(std::move(missing));
        add_step(Step::Kind::fill, static_cast<uint32_t>(scene.block_lists.size() - 1), surfaces[index].id);
        stats.fills++;
    }

    // The surface made the holder of the pages under a rectangle it draws over (in sync with them, and when it writes,
    // their writer). Pages already known to be its are skipped: Surface::owned, which stands while the books do not
    // change.
    void claim(uint32_t index, const Rect &box, bool writes) {
        Surface &sf = surfaces[index];
        const GsLayoutInfo *info = gs_layout_info(gs_layout_of(sf.desc.psm));
        uint32_t across = std::max(info->page_width == 128 ? sf.desc.width_64 / 2 : sf.desc.width_64, 1u);
        uint32_t rows = sf.desc.height / info->page_height;
        uint32_t px0 = static_cast<uint32_t>(box.x0) / info->page_width, px1 = static_cast<uint32_t>(box.x1) / info->page_width;
        uint32_t py0 = static_cast<uint32_t>(box.y0) / info->page_height, py1 = static_cast<uint32_t>(box.y1) / info->page_height;
        bool known = sf.owned_at == books.changes() && px1 < across && py1 < rows;

        if (sf.owned_at != books.changes()) {
            sf.owned.assign(static_cast<size_t>(across) * rows, false);
        }
        for (uint32_t py = py0; known && py <= py1; py++) {
            for (uint32_t px = px0; known && px <= px1; px++) {
                known = sf.owned[py * across + px];
            }
        }
        if (known) {
            return;
        }
        std::vector<uint32_t> blocks;
        rect_blocks(sf.desc.psm, sf.desc.base, sf.desc.width_64, static_cast<uint32_t>(box.x0),
                    static_cast<uint32_t>(box.y0), static_cast<uint32_t>(box.x1), static_cast<uint32_t>(box.y1), blocks);
        bool owned = true;
        for (uint32_t b : blocks) {
            owned &= writes ? books.writer(b) == holder(index) : books.in_sync(holder(index), b);
        }
        if (!owned) {
            surface_in_sync(index, blocks);
            if (writes) {
                for (uint32_t b : blocks) {
                    books.wrote(holder(index), b);
                }
            }
        }
        if (!writes) {
            return; // (only in sync: not the writer, which the pages known stand for)
        }
        Surface &again = surfaces[index];
        if (again.owned_at != books.changes()) {
            again.owned.assign(static_cast<size_t>(across) * rows, false);
            again.owned_at = books.changes();
        }
        for (uint32_t py = py0; py <= std::min(py1, rows - 1); py++) {
            for (uint32_t px = px0; px <= std::min(px1, across - 1); px++) {
                again.owned[py * across + px] = true;
            }
        }
    }

    // ---- Batches ----------------------------------------------------------------------------
    void end_batch() { batch_open = false; }

    // ---- Textures ---------------------------------------------------------------------------
    struct Sampled {
        TextureSource source = TextureSource::none;
        uint32_t texture = no_texture;
        float image_w = 1, image_h = 1;
        bool feedback = false; // (surface: it is the colour surface drawn into)
        bool gpu = false;      // (texture: decoded on the GPU, for this draw alone)
    };

    void texture_blocks(const TextureFormat &f, std::vector<uint32_t> &out) const {
        out.clear();
        rect_blocks(f.psm, f.tbp, f.tbw, 0, 0, f.width - 1, f.height - 1, out);
    }

    // A surface whose image is the texture's buffer as it is (the same base, width and layout), in sync with it
    uint32_t surface_as_texture(const TextureFormat &f, std::span<const uint32_t> blocks) const {
        uint32_t psm = surface_psm(f.psm);

        if (is_palette(f.psm) || is_depth_psm(psm)) {
            return no_surface;
        }
        for (uint32_t i = 0; i < surfaces.size(); i++) {
            const Surface &s = surfaces[i];
            if (s.id == no_surface || s.desc.depth || s.desc.base != f.tbp || s.desc.width_64 != f.tbw ||
                s.desc.psm != psm) {
                continue;
            }
            // its blocks inside the surface's rows are in sync with it (beyond them: not drawn, not looked at)
            const GsLayoutInfo *info = gs_layout_info(gs_layout_of(s.desc.psm));
            uint32_t across = std::max(info->page_width == 128 ? s.desc.width_64 / 2 : s.desc.width_64, 1u);
            uint32_t range = s.desc.height / info->page_height * across * GS_PAGE_BLOCKS;
            bool any = false, all = true;
            for (uint32_t b : blocks) {
                if (((b - s.desc.base) % block_count) < range) {
                    bool sync = books.in_sync(holder(i), b);
                    any |= sync && !books.in_sync(cpu_holder, b); // (drawn: the CPU's copy is not it)
                    all &= sync;
                }
            }
            if (any && all) {
                return i;
            }
        }
        return no_surface;
    }

    // What a texture's texels are made from besides its blocks: TBP, TBW, PSM, TW and TH; the CLUT's format and
    // offset (TCC, TFX and the CLUT's load fields left out); TEXA where it is used; the CLUT's content for a palette
    TextureKey texture_key(const TextureFormat &f, uint64_t tex0, uint64_t texa) const {
        TextureKey key{(tex0 & 0x3FFFFFFFFull) | (static_cast<uint64_t>(f.cpsm) << 40) |
                           (static_cast<uint64_t>(f.csa) << 48),
                       0, 0};
        if (!is_palette(f.psm) && f.psm != GS_PSMCT32 && f.psm != GS_PSMZ32) {
            key.texa = texa & 0x000000FF000080FFull;
        }
        if (is_palette(f.psm)) {
            key.clut = clut_hash;
        }
        return key;
    }

    Sampled texture_from_cpu(const TextureFormat &f, uint64_t tex0, uint64_t texa) {
        TextureKey key = texture_key(f, tex0, texa);
        Sampled out;

        Texture &t = textures[key];
        t.last_used = vblank;
        out.source = TextureSource::texture;
        out.image_w = static_cast<float>(f.width);
        out.image_h = static_cast<float>(f.height);
        if (t.id != no_texture) {
            uint32_t newest = books.newest(t.blocks);
            if (newest == t.newest) {
                out.texture = t.id;
                stats.textures_reused++;
                return out;
            }
            uint64_t content = content_hash(t.blocks);
            t.newest = newest;
            if (content == t.content) {
                out.texture = t.id;
                stats.textures_reused++;
                return out;
            }
            scene.textures_dropped.push_back(t.id);
        }
        t.blocks = scratch_blocks;
        t.newest = books.newest(t.blocks);
        t.content = content_hash(t.blocks);
        t.id = next_texture_id++;
        TextureMake make;
        make.texture = t.id;
        make.width = f.width;
        make.height = f.height;
        make.format = f;
        mem.decode(f, make.rgba);
        scene.textures.push_back(std::move(make));
        stats.textures_cpu++;
        out.texture = t.id;
        return out;
    }

    uint64_t content_hash(std::span<const uint32_t> blocks) const {
        uint64_t h = 0x1234567;
        for (uint32_t b : blocks) {
            h = hash_bytes(mem.block(b), h ^ b);
        }
        return h;
    }

    // Decoded on the GPU from its copy of the blocks (made in sync first), only the texels `needed`; the same texture
    // decoded earlier this vblank is used again where it decoded those texels and no block of them has changed and the
    // GPU's copy still holds them all (a surface's later write bumps the version or takes the GPU's copy out of sync)
    Sampled texture_from_gpu(const TextureFormat &f, uint64_t tex0, uint64_t texa, const Rect &needed) {
        Sampled out;
        out.source = TextureSource::texture;
        out.gpu = true;
        out.image_w = static_cast<float>(f.width);
        out.image_h = static_cast<float>(f.height);

        TextureKey key = texture_key(f, tex0, texa);
        auto found = gpu_decoded.find(key);
        if (found != gpu_decoded.end() && found->second.decoded.contains(needed) &&
            found->second.newest == books.newest(found->second.blocks) &&
            books.in_sync(gpu_holder, found->second.blocks)) {
            out.texture = found->second.id;
            stats.textures_reused++;
            return out;
        }
        std::vector<uint32_t> blocks;
        rect_blocks(f.psm, f.tbp, f.tbw, static_cast<uint32_t>(needed.x0), static_cast<uint32_t>(needed.y0),
                    static_cast<uint32_t>(needed.x1), static_cast<uint32_t>(needed.y1), blocks);
        gpu_in_sync(blocks);
        TextureMake make;
        make.texture = next_texture_id++;
        make.width = f.width;
        make.height = f.height;
        make.format = f;
        make.decoded = PixelRect{static_cast<uint32_t>(needed.x0), static_cast<uint32_t>(needed.y0),
                                 static_cast<uint32_t>(needed.x1 - needed.x0 + 1),
                                 static_cast<uint32_t>(needed.y1 - needed.y0 + 1)};
        std::span<const uint16_t> clut = mem.clut();
        std::copy(clut.begin(), clut.end(), make.clut.begin());
        scene.textures.push_back(std::move(make));
        add_step(Step::Kind::texture_decode, static_cast<uint32_t>(scene.textures.size() - 1));
        gpu_textures.push_back(scene.textures.back().texture);
        uint32_t newest = books.newest(blocks);
        gpu_decoded[key] = GpuTexture{scene.textures.back().texture, needed, std::move(blocks), newest};
        stats.textures_gpu++;
        out.texture = scene.textures.back().texture;
        return out;
    }

    // The texels of a texture a draw may read, for decoding: those it reads and two more each side (the GS's bilinear
    // and its sample point), kept to the texture where it clamps; the whole texture where it may read anywhere: a
    // region clamp or repeat, or a repeat reaching an edge (it wraps to the other)
    static Rect texels_needed(const TextureFormat &f, const Rect &reads, uint64_t clamp) {
        constexpr int32_t pad = 2;
        const Rect whole{0, 0, static_cast<int32_t>(f.width) - 1, static_cast<int32_t>(f.height) - 1};
        struct Span {
            int32_t lo, hi;
        };
        // (one axis: the texels read, padded, in 0 to last; none where it may read anywhere)
        auto axis = [](uint32_t mode, Span read, int32_t last) -> std::optional<Span> {
            Span padded{read.lo - pad, read.hi + pad};
            if (mode >= 2 || (mode == 0 && (padded.lo < 0 || padded.hi > last))) {
                return std::nullopt;
            }
            return Span{std::clamp(padded.lo, 0, last), std::clamp(padded.hi, 0, last)};
        };
        std::optional<Span> u = axis(field(clamp, 0, 2), Span{reads.x0, reads.x1}, whole.x1);
        std::optional<Span> v = axis(field(clamp, 2, 2), Span{reads.y0, reads.y1}, whole.y1);
        return u && v ? Rect{u->lo, v->lo, u->hi, v->hi} : whole;
    }

    Sampled last_sampled;

    // STA_SCENE_MATERIAL_CHECK: a model batch's pixels as the game chose them against the GS's registers where it
    // draws (TEST, ALPHA, PABE, TEX0's TFX and TCC), field by field. The depth write compared as drawn: ZBUF's ZMSK
    // is the frame's, but it masks the game's choice too (the light map's pass says "not written" by context 2's)
    void check_model_pixels(const GsPrim &p, const PortDrawPixels &want) {
        uint64_t test = p.ctx.test;
        bool ate = field(test, 0, 1) != 0;
        uint32_t atst = field(test, 1, 3), aref = field(test, 4, 8), afail = field(test, 12, 2);
        uint32_t ztst = field(test, 17, 2);
        PortDrawPixels gs{};
        bool known = field(test, 16, 1) != 0 && (ztst == 1 || ztst == 2);
        gs.depth_test = ztst == 2;
        if (!ate) {
            gs.depth_write = 1;
        } else if (atst == 0 && afail == 1) {
            gs.depth_write = 0; // (never passes, the frame buffer alone written: every colour, no depth)
        } else if (atst == 6 && afail == 0) {
            gs.depth_write = 1;
            gs.alpha_test = 1;
            gs.alpha_ref = static_cast<uint8_t>(aref);
        } else {
            known = false;
        }
        bool abe = (p.flags & GS_PRIM_ABE) != 0, tme = (p.flags & GS_PRIM_TME) != 0;
        for (int i = 0; i < 4; i++) {
            gs.blend[i] = abe ? static_cast<uint8_t>(field(p.ctx.alpha, 2 * i, 2)) : 0;
        }
        gs.blend_fix = abe ? static_cast<uint8_t>(field(p.ctx.alpha, 32, 8)) : 0;
        gs.pabe = abe ? static_cast<uint8_t>(field(p.pabe, 0, 1)) : 0;
        gs.texture_function = tme ? static_cast<uint8_t>(field(p.ctx.tex0, 35, 2)) : 0;
        gs.texture_alpha = tme ? static_cast<uint8_t>(field(p.ctx.tex0, 34, 1)) : 0;
        PortDrawPixels w = want;
        if (field(p.ctx.zbuf, 32, 1) != 0) {
            gs.depth_write = w.depth_write = 0;
        }
        if (!abe) {
            std::fill(std::begin(w.blend), std::end(w.blend), 0);
            w.blend_fix = 0;
            w.pabe = 0;
        }
        if (!tme) {
            w.texture_function = w.texture_alpha = 0;
        }
        bool alike = known && std::memcmp(&gs, &w, sizeof(gs)) == 0;
        if (!alike && stats.material_checks_unlike < 8) {
            std::fprintf(stderr,
                         "[port] scene renderer: material check: TEST %llx ALPHA %llx PABE %d TEX0 TFX %u TCC %u; the "
                         "game's: depth test %u write %u, alpha test %u ref %u, blend %u %u %u %u fix %u, pabe %u, "
                         "TFX %u TCC %u\n",
                         static_cast<unsigned long long>(test), static_cast<unsigned long long>(p.ctx.alpha),
                         static_cast<int>(field(p.pabe, 0, 1)), gs.texture_function, gs.texture_alpha, w.depth_test,
                         w.depth_write, w.alpha_test, w.alpha_ref, w.blend[0], w.blend[1], w.blend[2], w.blend[3],
                         w.blend_fix, w.pabe, w.texture_function, w.texture_alpha);
        }
        (alike ? stats.material_checks_alike : stats.material_checks_unlike)++;
    }

    // STA_SCENE_TEXTURE_CHECK: a model batch's texture from its file against GS memory's at the draw, texel by texel
    void check_model_texture(const GsPrim &p, const ModelTexture &t) {
        if (!texture_checked.insert({t.id, p.ctx.tex0 ^ mix64(clut_hash)}).second) {
            return; // (once a vblank)
        }
        TextureFormat f = texture_format(p.ctx.tex0, p.texa);
        texture_blocks(f, scratch_blocks);
        if (f.width != t.width || f.height != t.height || !books.in_sync(cpu_holder, scratch_blocks)) {
            stats.texture_checks_not_compared++;
            return;
        }
        std::vector<uint32_t> gs;
        mem.decode(f, gs);
        bool alike = gs == t.level0;
        if (!alike && stats.texture_checks_unlike < 8) {
            size_t at = 0;
            while (at < gs.size() && gs[at] == t.level0[at]) {
                at++;
            }
            std::fprintf(stderr,
                         "[port] scene renderer: texture check: TEX0 %016llx unlike GS memory's at texel %zu "
                         "(%zu, %zu): %08x against %08x\n",
                         static_cast<unsigned long long>(p.ctx.tex0), at, at % t.width, at / t.width,
                         at < gs.size() ? gs[at] : 0u, at < t.level0.size() ? t.level0[at] : 0u);
        }
        (alike ? stats.texture_checks_alike : stats.texture_checks_unlike)++;
    }

    Sampled sample(const GsPrim &p, uint32_t colour_index) {
        if (last.valid && last.tex0 == p.ctx.tex0 && last.texa == p.texa && last.clut == clut_hash &&
            last.changes == books.changes() && last.colour == colour_index) {
            return last_sampled;
        }
        Sampled out = sample_anew(p, colour_index);
        if (out.source != TextureSource::none && !(out.source == TextureSource::texture && out.gpu)) {
            last = LastSample{true, p.ctx.tex0, p.texa, clut_hash, books.changes(), colour_index};
            last_sampled = out;
        }
        return out;
    }

    Sampled sample_anew(const GsPrim &p, uint32_t colour_index) {
        TextureFormat f = texture_format(p.ctx.tex0, p.texa);
        Rect reads = read_rect(p, f);
        std::vector<uint32_t> read_blocks;

        // a surface's image when the texels read are its (only those: a frame buffer's texture is bigger than it)
        rect_blocks(f.psm, f.tbp, f.tbw, static_cast<uint32_t>(std::clamp(reads.x0, 0, static_cast<int32_t>(f.width) - 1)),
                    static_cast<uint32_t>(std::clamp(reads.y0, 0, static_cast<int32_t>(f.height) - 1)),
                    static_cast<uint32_t>(std::clamp(reads.x1, 0, static_cast<int32_t>(f.width) - 1)),
                    static_cast<uint32_t>(std::clamp(reads.y1, 0, static_cast<int32_t>(f.height) - 1)), read_blocks);
        texture_blocks(f, scratch_blocks);
        uint32_t s = surface_as_texture(f, read_blocks);
        if (s != no_surface) {
            Sampled out;
            out.source = TextureSource::surface;
            out.texture = surfaces[s].id;
            out.image_w = static_cast<float>(surfaces[s].desc.width);
            out.image_h = static_cast<float>(surfaces[s].desc.height);
            out.feedback = s == colour_index;
            return out;
        }
        if (books.in_sync(cpu_holder, scratch_blocks)) {
            return texture_from_cpu(f, p.ctx.tex0, p.texa);
        }
        return texture_from_gpu(f, p.ctx.tex0, p.texa, texels_needed(f, reads, p.ctx.clamp));
    }

    // The texels a primitive reads (inclusive; whole-texture when it cannot tell)
    // TEX1's filter: magnification's, unless a fixed LOD says minification (MMIN's linear kinds)
    static bool linear_filter(const GsPrim &p) {
        uint64_t tex1 = p.ctx.tex1;
        int32_t k = static_cast<int32_t>(field(tex1, 32, 12) << 20) >> 20;
        bool minify = field(tex1, 0, 1) != 0 && k > 0;
        uint32_t mmin = field(tex1, 6, 3);
        return minify ? (mmin == 1 || mmin >= 4) : field(tex1, 5, 1) != 0;
    }

    // The pixels a primitive covers at most (inclusive), without prim_box's margin
    static Rect covered_rect(const GsPrim &p) {
        int n = p.type == GS_TRIANGLE ? 3 : p.type == GS_POINT ? 1 : 2;
        int32_t lx = p.v[0].x, hx = lx, ly = p.v[0].y, hy = ly;
        for (int i = 1; i < n; i++) {
            lx = std::min(lx, p.v[i].x);
            hx = std::max(hx, p.v[i].x);
            ly = std::min(ly, p.v[i].y);
            hy = std::max(hy, p.v[i].y);
        }
        // a pixel is covered when its top-left point is inside: from ceil(lo) to ceil(hi) - 1
        return Rect{(lx + 15) >> 4, (ly + 15) >> 4, ((hx + 15) >> 4) - 1, ((hy + 15) >> 4) - 1};
    }

    static Rect read_rect(const GsPrim &p, const TextureFormat &f) {
        int n = p.type == GS_TRIANGLE ? 3 : p.type == GS_POINT ? 1 : 2;
        float lo_u = 1e30f, hi_u = -1e30f, lo_v = 1e30f, hi_v = -1e30f;

        for (int i = 0; i < n; i++) {
            float u, v;
            if (p.flags & GS_PRIM_FST) {
                u = static_cast<float>(p.v[i].uv & 0x3FFFu) / 16.0f;
                v = static_cast<float>((p.v[i].uv >> 16) & 0x3FFFu) / 16.0f;
            } else {
                if (p.v[i].q == 0.0f) {
                    return Rect{0, 0, static_cast<int32_t>(f.width) - 1, static_cast<int32_t>(f.height) - 1};
                }
                u = p.v[i].s / p.v[i].q * static_cast<float>(f.width);
                v = p.v[i].t / p.v[i].q * static_cast<float>(f.height);
            }
            lo_u = std::min(lo_u, u);
            hi_u = std::max(hi_u, u);
            lo_v = std::min(lo_v, v);
            hi_v = std::max(hi_v, v);
        }
        // the GS samples a pixel at its top-left: the last pixel's texel is below the far edge's, and bilinear
        // filtering reaches one texel before the near edge's
        int32_t near = linear_filter(p) ? 1 : 0;
        return Rect{static_cast<int32_t>(std::floor(lo_u)) - near, static_cast<int32_t>(std::floor(lo_v)) - near,
                    static_cast<int32_t>(std::ceil(hi_u)) - 1, static_cast<int32_t>(std::ceil(hi_v)) - 1};
    }

    // The part of a surface a feedback copy takes for a draw reading `reads` of it: those texels and two more on each
    // side (the GS's bilinear and its sample point), or the whole surface where the draw may read anywhere (a region
    // clamp or repeat, texels outside the surface, wrapped)
    static Rect feedback_rect(const SurfaceDesc &d, const Rect &reads, bool anywhere) {
        constexpr int32_t pad = 2;
        const Rect whole{0, 0, static_cast<int32_t>(d.width) - 1, static_cast<int32_t>(d.height) - 1};
        if (anywhere || !whole.contains(reads)) {
            return whole;
        }
        return Rect{std::max(reads.x0 - pad, 0), std::max(reads.y0 - pad, 0), std::min(reads.x1 + pad, whole.x1),
                    std::min(reads.y1 + pad, whole.y1)};
    }

    void feedback(uint32_t index, const Rect &reads, bool anywhere) {
        Surface &s = surfaces[index];
        const Rect need = feedback_rect(s.desc, reads, anywhere);
        bool stale = !s.copy_made || s.written_all || !s.copied.contains(need);

        for (const Rect &w : s.written) {
            stale |= w.overlaps(need);
        }
        if (!stale) {
            return;
        }
        scene.feedback_rects.push_back(PixelRect{static_cast<uint32_t>(need.x0), static_cast<uint32_t>(need.y0),
                                                 static_cast<uint32_t>(need.x1 - need.x0 + 1),
                                                 static_cast<uint32_t>(need.y1 - need.y0 + 1)});
        add_step(Step::Kind::feedback_copy, static_cast<uint32_t>(scene.feedback_rects.size() - 1), s.id);
        s.copy_made = true;
        s.copied = need;
        s.written.clear();
        s.written_all = false;
        stats.feedback_copies++;
    }

    // The game's shadow at its stretch, drawn the PC's way (Step::Kind::shadow) in place of the stretch; false where
    // it cannot be (its depth buffer is no surface): the stretch is drawn as the game has it
    bool draw_shadow(const ShadowFound &f) {
        const uint32_t depth_psm = surface_psm(f.depth_psm);
        if (find_surface(f.depth_base, f.depth_width_64, depth_psm, true) == no_surface) {
            return false;
        }
        if (f.volumes.empty()) {
            return true; // nothing in shadow
        }
        // where it darkens (shadow_box)
        const uint64_t sc = f.scissor;
        const int32_t scissor[4] = {static_cast<int32_t>(field(sc, 0, 11)), static_cast<int32_t>(field(sc, 32, 11)),
                                    static_cast<int32_t>(field(sc, 16, 11)), static_cast<int32_t>(field(sc, 48, 11))};
        const ShadowBox darkened = shadow_box(f.volumes, scissor);
        if (darkened.empty()) {
            return true;
        }
        Rect box{darkened.x0, darkened.y0, darkened.x1, darkened.y1};
        const uint32_t fbp = field(f.frame, 0, 9) * 32, fbw = field(f.frame, 16, 6), fpsm = field(f.frame, 24, 6);
        const uint32_t colour = surface(fbp, fbw, surface_psm(fpsm), false, static_cast<uint32_t>(box.y1) + 1);
        const uint32_t depth = find_surface(f.depth_base, f.depth_width_64, depth_psm, true); // (again: surface() may
                                                                                            // have moved it)
        if (depth == no_surface) {
            return false;
        }
        box.x1 = std::min({box.x1, static_cast<int32_t>(surfaces[colour].desc.width) - 1,
                           static_cast<int32_t>(surfaces[depth].desc.width) - 1});
        box.y1 = std::min({box.y1, static_cast<int32_t>(surfaces[colour].desc.height) - 1,
                           static_cast<int32_t>(surfaces[depth].desc.height) - 1});
        if (box.x0 > box.x1 || box.y0 > box.y1) {
            return true;
        }
        claim(depth, box, false);
        claim(colour, box, true);
        note_written(colour, box);

        ShadowPass pass;
        pass.colour = surfaces[colour].id;
        pass.depth = surfaces[depth].id;
        pass.first_vertex = static_cast<uint32_t>(scene.vertices.size());
        pass.vertex_count = static_cast<uint32_t>(f.volumes.size());
        std::copy(std::begin(scissor), std::end(scissor), std::begin(pass.scissor));
        std::copy(std::begin(f.offset), std::end(f.offset), std::begin(pass.offset));
        pass.darken = f.darken;
        std::copy(std::begin(f.tint), std::end(f.tint), std::begin(pass.tint));
        pass.bias_z = shadow_bias_z;
        pass.bias_ref = shadow_bias_ref;
        pass.depth_scale = 1.0f / static_cast<float>(depth_max(depth_psm));
        scene.vertices.insert(scene.vertices.end(), f.volumes.begin(), f.volumes.end());
        scene.shadows.push_back(pass);
        add_step(Step::Kind::shadow, static_cast<uint32_t>(scene.shadows.size() - 1));
        stats.shadows_native++;
        return true;
    }

    void note_written(uint32_t index, const Rect &r) {
        Surface &s = surfaces[index];
        if (!s.copy_made || s.written_all) {
            return;
        }
        if (s.written.size() == written_most) {
            s.written_all = true;
            s.written.clear();
            return;
        }
        s.written.push_back(r);
    }
};

Builder::Builder(uint32_t scale_x, uint32_t scale_y) : s_(std::make_unique<State>(scale_x, scale_y)) {}
Builder::~Builder() = default;

uint32_t Builder::scale_x() const {
    return s_->scale_x;
}

uint32_t Builder::scale_y() const {
    return s_->scale_y;
}

const BuildStats &Builder::stats() const {
    return s_->stats;
}

namespace {

// The pixels the primitive may cover, inside its scissor (inclusive); false when none
bool prim_box(const GsPrim &p, Rect &out) {
    int n = p.type == GS_TRIANGLE ? 3 : p.type == GS_POINT ? 1 : 2;
    int32_t lx = p.v[0].x, hx = lx, ly = p.v[0].y, hy = ly;
    uint64_t sc = p.ctx.scissor;

    for (int i = 1; i < n; i++) {
        lx = std::min(lx, p.v[i].x);
        hx = std::max(hx, p.v[i].x);
        ly = std::min(ly, p.v[i].y);
        hy = std::max(hy, p.v[i].y);
    }
    out.x0 = std::max((lx >> 4) - 1, static_cast<int32_t>(field(sc, 0, 11)));
    out.x1 = std::min((hx >> 4) + 1, static_cast<int32_t>(field(sc, 16, 11)));
    out.y0 = std::max((ly >> 4) - 1, static_cast<int32_t>(field(sc, 32, 11)));
    out.y1 = std::min((hy >> 4) + 1, static_cast<int32_t>(field(sc, 48, 11)));
    out.x0 = std::max(out.x0, 0);
    out.y0 = std::max(out.y0, 0);
    out.x1 = std::min(out.x1, 2047);
    out.y1 = std::min(out.y1, 2047);
    return out.x0 <= out.x1 && out.y0 <= out.y1;
}

Vertex make_vertex(const GsVertex &v, bool uv) {
    Vertex o;
    o.x = static_cast<float>(v.x) / 16.0f;
    o.y = static_cast<float>(v.y) / 16.0f;
    o.z = static_cast<float>(v.z);
    o.rgba = v.rgba;
    if (uv) {
        o.s = static_cast<float>(v.uv & 0x3FFFu) / 16.0f;
        o.t = static_cast<float>((v.uv >> 16) & 0x3FFFu) / 16.0f;
        o.q = 1.0f;
    } else {
        o.s = v.s;
        o.t = v.t;
        o.q = v.q;
    }
    o.fog = static_cast<float>(v.fog);
    return o;
}

// The primitive's triangles (`count` corners from `first` in Scene::vertices) kept as the world's points on the frame,
// joined to the last kept when they follow it with the same offset and texture
void note_world_points(std::vector<ScreenPoints> &kept, const GsPrim &p, uint32_t first, uint32_t count) {
    ScreenPoints n;
    n.first_vertex = first;
    n.vertex_count = count;
    n.offset[0] = static_cast<float>(p.xyoffset[0]) / 16.0f;
    n.offset[1] = static_cast<float>(p.xyoffset[1]) / 16.0f;
    const bool stq = (p.flags & GS_PRIM_TME) && !(p.flags & GS_PRIM_FST);
    n.texture = stq ? PointTexture::perspective : PointTexture::unchanged;
    if (!kept.empty()) {
        ScreenPoints &last = kept.back();
        if (last.first_vertex + last.vertex_count == first && last.offset[0] == n.offset[0] &&
            last.offset[1] == n.offset[1] && last.texture == n.texture) {
            last.vertex_count += count;
            return;
        }
    }
    kept.push_back(n);
}

// The primitive's triangles' corners
void corners(const GsPrim &p, std::vector<Vertex> &out) {
    bool uv = (p.flags & GS_PRIM_FST) != 0;
    bool gouraud = (p.flags & GS_PRIM_IIP) != 0;

    switch (p.type) {
    case GS_TRIANGLE: {
        Vertex a = make_vertex(p.v[0], uv), b = make_vertex(p.v[1], uv), c = make_vertex(p.v[2], uv);
        if (!gouraud) {
            a.rgba = b.rgba = c.rgba; // flat: the last corner's colour
        }
        out.push_back(a);
        out.push_back(b);
        out.push_back(c);
        return;
    }
    case GS_SPRITE: {
        // colour, Z and fog from the second corner; S T Q across, as the GS interpolates a sprite's
        Vertex a = make_vertex(p.v[0], uv), b = make_vertex(p.v[1], uv);
        Vertex tl = b, tr = b, bl = b, br = b;
        tl.x = bl.x = a.x;
        tr.x = br.x = b.x;
        tl.y = tr.y = a.y;
        bl.y = br.y = b.y;
        tl.s = bl.s = a.s;
        tr.s = br.s = b.s;
        tl.t = tr.t = a.t;
        bl.t = br.t = b.t;
        tl.q = bl.q = a.q;
        tr.q = br.q = b.q;
        out.insert(out.end(), {tl, tr, bl, tr, br, bl});
        return;
    }
    case GS_LINE: {
        // a line as a quad one pixel across (the GS's line rules are not followed)
        Vertex a = make_vertex(p.v[0], uv), b = make_vertex(p.v[1], uv);
        if (!gouraud) {
            a.rgba = b.rgba;
        }
        float dx = b.x - a.x, dy = b.y - a.y;
        bool across_x = std::abs(dx) >= std::abs(dy);
        Vertex a2 = a, b2 = b;
        (across_x ? a2.y : a2.x) += 1.0f;
        (across_x ? b2.y : b2.x) += 1.0f;
        out.insert(out.end(), {a, b, a2, b, b2, a2});
        return;
    }
    default: {
        Vertex a = make_vertex(p.v[0], uv), b = a, c = a, d = a;
        b.x += 1.0f;
        c.y += 1.0f;
        d.x += 1.0f;
        d.y += 1.0f;
        out.insert(out.end(), {a, b, c, b, d, c});
        return;
    }
    }
}

} // namespace

// The mesh vertices a triangle of the mesh's strip was made from (by the front end's serials): 1 when it is one
bool mesh_triangle(const PortGsMesh *mesh, uint32_t first_serial, const GsPrim &p, const PortGsMeshVertex *out[3]) {
    if (mesh == nullptr || p.type != GS_TRIANGLE) {
        return false;
    }
    for (int i = 0; i < 3; i++) {
        uint32_t at = p.v[i].serial - first_serial;
        if (at >= mesh->count) {
            return false;
        }
        out[i] = &mesh->vertices[at];
    }
    return true;
}

// A triangle VU1 leaves to its clipper: its strip corners are no place, so what it may cover is taken to be the
// whole scissor rectangle, and what it may sample the whole texture (Q 0)
GsPrim whole_scissor(const GsPrim &p) {
    GsPrim w = p;
    int32_t x0 = static_cast<int32_t>(field(p.ctx.scissor, 0, 11)) * 16;
    int32_t x1 = (static_cast<int32_t>(field(p.ctx.scissor, 16, 11)) + 1) * 16;
    int32_t y0 = static_cast<int32_t>(field(p.ctx.scissor, 32, 11)) * 16;
    int32_t y1 = (static_cast<int32_t>(field(p.ctx.scissor, 48, 11)) + 1) * 16;
    const int32_t xs[3] = {x0, x1, x0}, ys[3] = {y0, y0, y1};

    for (int i = 0; i < 3; i++) {
        w.v[i].x = xs[i];
        w.v[i].y = ys[i];
        w.v[i].q = 0.0f;
    }
    return w;
}

// A mesh triangle's corners for scn_mesh.vert: object space, S T Q before the divide, its matrices' index in fog
// with `clipped` (mesh_clipped_bit: placed by its matrices and clipped by the GPU; or 0)
void mesh_corners(const GsPrim &p, const PortGsMeshVertex *const v[3], uint32_t matrices, uint32_t clipped,
                  std::vector<Vertex> &out) {
    bool gouraud = (p.flags & GS_PRIM_IIP) != 0;

    for (int i = 0; i < 3; i++) {
        Vertex o;
        uint32_t index = (matrices + v[i]->matrix) | clipped;
        o.x = v[i]->x;
        o.y = v[i]->y;
        o.z = v[i]->z;
        o.rgba = gouraud ? v[i]->rgba : v[2]->rgba; // (flat: the last corner's colour)
        o.s = v[i]->s;
        o.t = v[i]->t;
        o.q = v[i]->q;
        std::memcpy(&o.fog, &index, 4);
        out.push_back(o);
    }
}

void Builder::begin_mesh(const PortGsMesh &mesh, uint32_t first_serial) {
    s_->mesh = &mesh;
    s_->mesh_first_serial = first_serial;
    s_->mesh_matrices = no_matrices;
}

void Builder::begin_frame_piece() {
    s_->frame_piece = true;
}

void Builder::end_frame_piece() {
    s_->frame_piece = false;
}

void Builder::begin_world_points() {
    s_->world_points = true;
}

void Builder::end_world_points() {
    s_->world_points = false;
}

void Builder::set_pictures_between(bool on) {
    s_->pictures_between = on;
}

void Builder::end_mesh() {
    s_->mesh = nullptr;
}

float vu_float(float value) {
    uint32_t bits;
    std::memcpy(&bits, &value, 4);
    if ((bits & 0x7F800000u) != 0x7F800000u) {
        return value;
    }
    return (bits & 0x80000000u) ? -std::numeric_limits<float>::max() : std::numeric_limits<float>::max();
}

// The mesh's matrices for its triangles (XYOFFSET from the first one's context), the last mesh's when the same
uint32_t place_matrices(Scene &scene, const PortGsMesh &mesh, const GsPrim &p) {
    MeshMatrices m[4];
    for (int k = 0; k < 4; k++) {
        std::memcpy(m[k].screen, mesh.screen[k], sizeof(m[k].screen));
        std::memcpy(m[k].clip, mesh.clip[k], sizeof(m[k].clip));
        for (int f = 0; f < 4; f++) {
            m[k].fog[f] = vu_float(mesh.fog[f]); // (the shader works on them as the VU does: no NaN, no Inf)
        }
        m[k].offset[0] = static_cast<float>(p.xyoffset[0]) / 16.0f;
        m[k].offset[1] = static_cast<float>(p.xyoffset[1]) / 16.0f;
        m[k].clip_test = mesh.clip_test ? 1u : 0u;
        m[k].flags = mesh.view_fixed ? mesh_view_fixed : 0u;
    }
    size_t n = scene.mesh_matrices.size();
    if (n >= 4 && std::equal(m, m + 4, scene.mesh_matrices.end() - 4)) {
        return static_cast<uint32_t>(n - 4);
    }
    scene.mesh_matrices.insert(scene.mesh_matrices.end(), m, m + 4);
    return static_cast<uint32_t>(n);
}

// A record's four matrices for its batches (bone by bone: its set-up's screen and clip; XYOFFSET from its first
// batch's context), as a mesh's are kept: moved in pictures between, turned by instant mouse look
uint32_t model_matrices(Scene &scene, const PortModelSetup &setup, bool view_fixed, const GsPrim &p) {
    MeshMatrices m[4];
    for (int k = 0; k < 4; k++) {
        std::memcpy(m[k].screen, setup.screen[k], sizeof(m[k].screen));
        std::memcpy(m[k].clip, setup.clip[k], sizeof(m[k].clip));
        for (int f = 0; f < 4; f++) {
            m[k].fog[f] = vu_float(setup.fog[f]);
        }
        m[k].offset[0] = static_cast<float>(p.xyoffset[0]) / 16.0f;
        m[k].offset[1] = static_cast<float>(p.xyoffset[1]) / 16.0f;
        m[k].clip_test = setup.clip_test;
        m[k].flags = view_fixed ? mesh_view_fixed : 0u;
    }
    uint32_t n = static_cast<uint32_t>(scene.mesh_matrices.size());
    scene.mesh_matrices.insert(scene.mesh_matrices.end(), m, m + 4);
    return n;
}

// The camera a record is seen through, in scene.cameras: the last one kept when it is the same (a frame has a few:
// the world's, the view layers')
uint32_t record_camera(Scene &scene, const PortGsModelPlace &place, const MeshMatrices &first) {
    SceneCamera c;
    std::memcpy(c.matrices.screen, place.camera[0], sizeof(c.matrices.screen));
    std::memcpy(c.matrices.clip, place.camera[1], sizeof(c.matrices.clip));
    std::memcpy(c.matrices.fog, first.fog, sizeof(c.matrices.fog));
    std::memcpy(c.matrices.offset, first.offset, sizeof(c.matrices.offset));
    c.matrices.clip_test = 1; // (its clip is the clip test's camera, whether the record is tested or not)
    c.matrices.flags = first.flags;
    std::memcpy(c.view, place.view, sizeof(c.view));
    if (!scene.cameras.empty()) {
        const SceneCamera &last = scene.cameras.back();
        if (last.matrices == c.matrices && std::memcmp(last.view, c.view, sizeof(c.view)) == 0) {
            return static_cast<uint32_t>(scene.cameras.size() - 1);
        }
    }
    scene.cameras.push_back(c);
    return static_cast<uint32_t>(scene.cameras.size() - 1);
}

// The record's place, kept for the pictures between, its matrices at `matrices`
void keep_record(Scene &scene, const PortGsModelPlace &place, uint32_t matrices) {
    RecordPlace r;
    r.identity = place.identity;
    r.mesh = place.mesh;
    r.bone_count = std::clamp(place.bone_count, 1u, 4u);
    r.matrices = matrices;
    r.camera = record_camera(scene, place, scene.mesh_matrices[matrices]);
    r.view_fixed = place.view_fixed != 0;
    std::memcpy(r.bones, place.bones, sizeof(r.bones));
    scene.records.push_back(r);
}

void Builder::model(const PortModelSetup &setup, const PortGsModelPlace &place) {
    State &s = *s_;
    s.model_setup = static_cast<uint32_t>(s.scene.model_setups.size());
    s.scene.model_setups.push_back(setup);
    s.model_place = place;
    s.model_matrices = no_matrices;
}

void Builder::model_texture(uint64_t serial, std::span<const uint32_t> texels, uint32_t width, uint32_t height,
                            uint32_t levels) {
    State &s = *s_;
    (void)levels;
    if (texels.size() < static_cast<size_t>(width) * height) {
        return;
    }
    State::ModelTexture &t = s.model_textures[serial];
    if (t.id != no_texture) {
        s.scene.textures_dropped.push_back(t.id);
    }
    t.id = s.next_texture_id++;
    t.width = width;
    t.height = height;
    TextureMake make;
    make.texture = t.id;
    make.width = width;
    make.height = height;
    make.rgba.assign(texels.begin(), texels.begin() + static_cast<ptrdiff_t>(width) * height);
    make.mipmapped = true;
    if (s.texture_check) {
        t.level0 = make.rgba;
    }
    s.scene.textures.push_back(std::move(make));
    s.stats.model_textures++;
}

void Builder::model_texture_dropped(uint64_t serial) {
    State &s = *s_;
    auto found = s.model_textures.find(serial);
    if (found == s.model_textures.end()) {
        return;
    }
    s.scene.textures_dropped.push_back(found->second.id);
    s.model_textures.erase(found);
}

// A texture of the store an animation's layer reads: its number and size
struct LayerTexture {
    uint32_t id = no_texture;
    uint32_t width = 0, height = 0;
};

// One layer of an animated texture: its sprites as triangles into the texture (two each, as a GS sprite's), sampled
// wrapping, drawn in float as a model batch is (slice 3c): layer 0 replacing, the rest blending by their ALPHA
static Draw animation_layer(const PortGsAnimation &a, const PortGsAnimationLayer &layer, const LayerTexture &texture,
                            std::vector<Vertex> &vertices) {
    Draw d;
    d.source = TextureSource::texture;
    d.texture = texture.id;
    d.pipeline.colour_mask = 0xF;
    d.scissor[2] = static_cast<int32_t>(a.width) - 1;
    d.scissor[3] = static_cast<int32_t>(a.height) - 1;
    // (GS_PRIM's bits as a sprite's: magnified, or read at its first level, by MMAG)
    bool linear = field(layer.tex1, 5, 1) != 0;
    d.filter = linear ? Filter::linear : Filter::nearest;
    d.gpu_filter = linear;
    DrawConstants &c = d.constants;
    c.target_size[0] = static_cast<float>(a.width);
    c.target_size[1] = static_cast<float>(a.height);
    c.scale_x = c.scale_y = 1.0f;
    c.tex_size[0] = static_cast<float>(texture.width);
    c.tex_size[1] = static_cast<float>(texture.height);
    c.image_inv[0] = 1.0f / static_cast<float>(texture.width);
    c.image_inv[1] = 1.0f / static_cast<float>(texture.height);
    c.flags = DRAW_TEXTURE | DRAW_UV | DRAW_FLOAT | (layer.pixels.texture_alpha ? DRAW_TCC : 0u) |
              (linear ? DRAW_LINEAR : 0u);
    c.tex = layer.pixels.texture_function & 3u;
    if (layer.prim & PORT_PRIM_BLEND) {
        uint64_t alpha = static_cast<uint64_t>(layer.pixels.blend[0]) | static_cast<uint64_t>(layer.pixels.blend[1]) << 2 |
                         static_cast<uint64_t>(layer.pixels.blend[2]) << 4 |
                         static_cast<uint64_t>(layer.pixels.blend[3]) << 6 |
                         static_cast<uint64_t>(layer.pixels.blend_fix) << 32;
        d.pipeline.blend = choose_blend(alpha);
        c.tex |= static_cast<uint32_t>(d.pipeline.blend.source) << 16;
        c.tex |= static_cast<uint32_t>(d.pipeline.blend.c) << 18;
        c.tex |= static_cast<uint32_t>(d.pipeline.blend.dest) << 20;
        c.tex |= static_cast<uint32_t>(layer.pixels.blend_fix) << 24;
    } else {
        c.tex |= static_cast<uint32_t>(SourceScale::one) << 16;
    }
    d.first_vertex = static_cast<uint32_t>(vertices.size());
    for (uint32_t i = 0; i < layer.sprite_count && i < PORT_DRAW_ANIMATION_SPRITES; i++) {
        const PortDrawSprite &sp = layer.sprites[i];
        Vertex tl{sp.x0, sp.y0, 0.0f, layer.colour, sp.u0, sp.v0, 1.0f, 0.0f};
        Vertex tr = tl, bl = tl, br = tl;
        tr.x = br.x = sp.x1;
        bl.y = br.y = sp.y1;
        tr.s = br.s = sp.u1;
        bl.t = br.t = sp.v1;
        vertices.insert(vertices.end(), {tl, tr, bl, tr, br, bl});
    }
    d.vertex_count = static_cast<uint32_t>(vertices.size()) - d.first_vertex;
    return d;
}

void Builder::model_animation(const PortGsAnimation &a) {
    State &s = *s_;
    if (a.width == 0 || a.height == 0 || a.width > 1024 || a.height > 1024 || a.layer_count == 0 ||
        a.layer_count > PORT_DRAW_ANIMATION_LAYERS) {
        return;
    }
    State::ModelTexture &t = s.model_textures[PORT_GS_ANIMATION_TEXTURE(a.slot)];
    if (t.id == no_texture || t.width != a.width || t.height != a.height) {
        if (t.id != no_texture) {
            s.scene.textures_dropped.push_back(t.id);
        }
        t.id = s.next_texture_id++;
        t.width = a.width;
        t.height = a.height;
        TextureMake make;
        make.texture = t.id;
        make.width = a.width;
        make.height = a.height;
        make.mipmapped = true;
        make.drawn = true;
        s.scene.textures.push_back(std::move(make));
    }
    s.end_batch();
    AnimationPass pass;
    pass.texture = t.id;
    pass.width = a.width;
    pass.height = a.height;
    pass.first_draw = static_cast<uint32_t>(s.scene.draws.size());
    for (uint32_t i = 0; i < a.layer_count; i++) {
        const PortGsAnimationLayer &layer = a.layers[i];
        auto found = s.model_textures.find(layer.texture);
        if (found == s.model_textures.end() || found->second.id == no_texture || layer.sprite_count == 0) {
            continue;
        }
        const State::ModelTexture &lt = found->second;
        s.scene.draws.push_back(animation_layer(a, layer, LayerTexture{lt.id, lt.width, lt.height}, s.scene.vertices));
        s.stats.animation_layers++;
        s.stats.animation_layers_pabe += layer.pixels.pabe != 0 && (layer.prim & PORT_PRIM_BLEND) != 0;
    }
    pass.draw_count = static_cast<uint32_t>(s.scene.draws.size()) - pass.first_draw;
    if (s.texanim_check) {
        // (where TexAnim_Draw's FRAME puts it: FBP its TBP0 / 32, FBW its width / 64)
        uint32_t index = s.find_surface(a.vram_base / 32 * 32, std::max(a.width / 64, 1u), GS_PSMCT32, false);
        pass.check_surface = index != no_surface ? s.surfaces[index].id : no_surface;
    }
    s.scene.animations.push_back(pass);
    s.scene.steps.push_back(Step{Step::Kind::animation, static_cast<uint32_t>(s.scene.animations.size() - 1),
                                 no_surface});
    s.stats.model_animations++;
}

void Builder::model_batch(const GsPrim &registers, const ModelDraw &batch, uint64_t texture,
                          const PortDrawPixels *pixels) {
    State &s = *s_;
    if (s.model_setup == no_model || batch.vertex_count < 3) {
        return;
    }
    if (pixels != nullptr && s.material_check) {
        s.check_model_pixels(registers, *pixels);
    }
    auto found = texture != 0 ? s.model_textures.find(texture) : s.model_textures.end();
    s.model_texture = found != s.model_textures.end() ? &found->second : nullptr;
    s.model_pixels = pixels;
    GsPrim p = registers;
    p.type = GS_TRIANGLE;
    p = whole_scissor(p); // (placed on the GPU: what it may cover and sample taken whole, as a clipped mesh's)
    const PortModelSetup &setup = s.scene.model_setups[s.model_setup];
    if (s.model_matrices == no_matrices) {
        s.model_matrices = model_matrices(s.scene, setup, s.model_place.view_fixed != 0, p);
        keep_record(s.scene, s.model_place, s.model_matrices);
    }
    ModelDraw d = batch;
    d.setup = s.model_setup;
    d.matrices = s.model_matrices;
    d.flags = (p.flags & GS_PRIM_IIP) ? 0u : model_flat;
    s.model_draw = static_cast<uint32_t>(s.scene.model_draws.size());
    s.model_vertex_count = 3 * (batch.vertex_count - 2);
    s.scene.model_draws.push_back(d);
    s.stats.model_batches++;
    draw(p);
    s.model_draw = no_model;
    s.model_texture = nullptr;
    s.model_pixels = nullptr;
}

// A billboard run's camera as a record's four matrices (each the camera's screen and clip: no bone; XYOFFSET from
// the run's context), moved in pictures between and turned by instant mouse look as a record's
uint32_t billboard_matrices(Scene &scene, const PortGsBillboards &b, const GsPrim &p) {
    MeshMatrices m[4];
    for (int k = 0; k < 4; k++) {
        std::memcpy(m[k].screen, b.camera[0], sizeof(m[k].screen));
        std::memcpy(m[k].clip, b.camera[1], sizeof(m[k].clip));
        m[k].offset[0] = static_cast<float>(p.xyoffset[0]) / 16.0f;
        m[k].offset[1] = static_cast<float>(p.xyoffset[1]) / 16.0f;
        m[k].clip_test = 1;
        m[k].flags = b.view_fixed ? mesh_view_fixed : 0u;
    }
    uint32_t n = static_cast<uint32_t>(scene.mesh_matrices.size());
    scene.mesh_matrices.insert(scene.mesh_matrices.end(), m, m + 4);
    return n;
}

// Its place for the pictures between: a record of no instance (never paired with another: moved with its camera
// only, records_between) and one bone, the world as it is
PortGsModelPlace billboard_place(const PortGsBillboards &b) {
    PortGsModelPlace place{};
    place.identity = 0;
    place.mesh = 0xFFFFFFFFu;
    place.bone_count = 1;
    place.view_fixed = b.view_fixed;
    for (int i = 0; i < 4; i++) {
        place.bones[0][i][i] = 1.0f;
    }
    std::memcpy(place.camera, b.camera, sizeof(place.camera));
    std::memcpy(place.view, b.view, sizeof(place.view));
    return place;
}

BillboardParticle billboard_particle(const PortDrawParticle &from, const PortGsBillboards &b, uint32_t matrices) {
    BillboardParticle p;
    std::memcpy(p.place, from.place, sizeof(p.place));
    p.cosine = from.cosine;
    std::memcpy(p.st, from.st, sizeof(p.st));
    std::memcpy(p.size, from.size, sizeof(p.size));
    p.colour = from.colour;
    p.flags = from.flags;
    std::memcpy(p.size_x, b.camera[3][0], sizeof(p.size_x));
    std::memcpy(p.size_y, b.camera[3][1], sizeof(p.size_y));
    p.matrices = matrices;
    p.raise = b.raise;
    return p;
}

void Builder::billboards(const GsPrim &registers, const PortGsBillboards &b) {
    State &s = *s_;
    if (b.particle_count == 0 || b.particles == nullptr) {
        return;
    }
    auto found = b.texture != 0 ? s.model_textures.find(b.texture) : s.model_textures.end();
    s.model_texture = found != s.model_textures.end() ? &found->second : nullptr;
    s.model_pixels = &b.pixels;
    GsPrim p = registers;
    p.type = GS_TRIANGLE;
    p = whole_scissor(p); // (placed on the GPU: what it may cover and sample taken whole)
    uint32_t matrices = billboard_matrices(s.scene, b, p);
    keep_record(s.scene, billboard_place(b), matrices);
    uint32_t first = static_cast<uint32_t>(s.scene.billboard_particles.size());
    for (uint32_t i = 0; i < b.particle_count; i++) {
        s.scene.billboard_particles.push_back(billboard_particle(b.particles[i], b, matrices));
    }
    s.model_draw = billboard_vertices * first;
    s.model_vertex_count = billboard_vertices * b.particle_count;
    s.billboard_draw = true;
    s.stats.billboards++;
    s.stats.particles += b.particle_count;
    draw(p);
    s.billboard_draw = false;
    s.model_draw = no_model;
    s.model_texture = nullptr;
    s.model_pixels = nullptr;
}

void Builder::shadows(const GsPrim &registers, const PortGsShadows &shadows) {
    State &s = *s_;
    ShadowFound found;
    s.stats.shadows_from_records++;
    if (!shadow_tone(shadows.colour, registers.texa, found)) {
        s.stats.shadows_untoned++;
        return;
    }
    const GsContextRegs &ctx = registers.ctx;
    found.frame = ctx.frame;
    found.scissor = ctx.scissor;
    found.depth_base = field(ctx.zbuf, 0, 9) * 32;
    found.depth_width_64 = field(ctx.frame, 16, 6);
    found.depth_psm = field(ctx.zbuf, 24, 4) | 0x30u; // (ZBUF's PSM: a Z format's low four bits)
    found.offset[0] = static_cast<float>(registers.xyoffset[0]) / 16.0f;
    found.offset[1] = static_cast<float>(registers.xyoffset[1]) / 16.0f;
    found.volumes.reserve(shadows.vertex_count);
    for (uint32_t i = 0; i < shadows.vertex_count; i++) {
        const PortGsShadowVertex &from = shadows.vertices[i];
        Vertex v{};
        v.x = from.x - found.offset[0];
        v.y = from.y - found.offset[1];
        v.z = from.z;
        v.s = from.sign;
        found.volumes.push_back(v);
    }
    s.draw_shadow(found);
}

// TEX0's place, width, format, size and palette (not the texture's function and alpha, nor the CLUT's load)
static bool same_bound(uint64_t a, uint64_t b) {
    constexpr uint64_t bound = 0x3FFFFFFFFull | 0x7FFFFull << 37; // (bits 0-33 and 37-55)
    return ((a ^ b) & bound) == 0;
}

void Builder::begin_flat(uint64_t texture, uint64_t tex0) {
    State &s = *s_;
    s.flat_open = true;
    s.flat_texture = texture;
    s.flat_tex0 = tex0;
    s.stats.flats++;
}

void Builder::end_flat() {
    State &s = *s_;
    s.flat_open = false;
    s.model_texture = nullptr;
}

void Builder::draw(const GsPrim &prim) {
    State &s = *s_;
    if (s.native_shadows && s.shadows.see(prim) == ShadowWatch::Part::stretch && s.draw_shadow(s.shadows.found())) {
        return;
    }
    const PortGsMeshVertex *mesh_v[3] = {};
    bool from_model = s.model_draw != no_model;
    bool from_mesh = !from_model && mesh_triangle(s.mesh, s.mesh_first_serial, prim, mesh_v);
    GsPrim clipped;
    bool whole = from_mesh && (mesh_v[2]->flags & PORT_GS_MESH_CLIPPED);
    Rect box;
    // A mesh triangle wholly off the picture (beside it, inside VU1's clip region: not clipped) draws nothing in the
    // game's frame, but the pictures between move it, and as the view swings back toward the frame before it comes
    // into the picture: left out, the edge of the picture it came into stayed empty, a black strip a turn's step wide
    // (the wall faced, in a turn back and forth), and instant mouse look's turn ahead showed nothing past a third of
    // a picture beyond the frame's. So with pictures between every one is kept, drawn in them only, placed by its
    // matrices and clipped by the GPU as a clipped one is (its strip's place, the GS's 16 bits, wraps that far off),
    // and takes the whole scissor rectangle and texture. VU1's clipper pieces (the game's frame only) are left out
    // as before.
    bool off_picture = false;
    if (from_mesh && !whole && !prim_box(prim, box)) {
        if (!s.pictures_between || s.frame_piece) {
            return;
        }
        off_picture = true;
    }
    if (whole || off_picture) {
        clipped = whole_scissor(prim);
    }
    const GsPrim &p = whole || off_picture ? clipped : prim;
    uint64_t frame = p.ctx.frame, zbuf = p.ctx.zbuf, test = p.ctx.test;
    uint32_t fbp = field(frame, 0, 9) * 32, fbw = field(frame, 16, 6), fpsm = field(frame, 24, 6);
    uint32_t fbmsk = field(frame, 32, 32);
    uint32_t zbp = field(zbuf, 0, 9) * 32, zpsm = field(zbuf, 24, 4) | 0x30u;
    bool zmsk = field(zbuf, 32, 1) != 0;
    bool zte = field(test, 16, 1) != 0;
    uint32_t ztst = field(test, 17, 2);
    bool ate = field(test, 0, 1) != 0;
    uint32_t atst = field(test, 1, 3), aref = field(test, 4, 8), afail = field(test, 12, 2);
    uint64_t alpha = p.ctx.alpha;
    bool pabe = field(p.pabe, 0, 1) != 0;
    uint32_t tfx = field(p.ctx.tex0, 35, 2);
    bool tcc = field(p.ctx.tex0, 34, 1) != 0;
    // (a model batch's pixels as the game chose them, slice 3c, or a billboard run's, 4b: its tests, blend and texture
    // function from them, the frame and depth buffers' from the registers; the depth test greater or equal (a
    // billboard's greater), the alpha test greater than its reference, the pixels it fails drawn nowhere)
    const PortDrawPixels *game = from_model ? s.model_pixels : nullptr;
    if (game != nullptr) {
        zte = true;
        ztst = game->depth_test == PORT_DEPTH_TEST_GREATER ? 3u : game->depth_test ? 2u : 1u;
        zmsk = zmsk || !game->depth_write;
        ate = game->alpha_test != 0;
        atst = ate ? 6u : 0u;
        aref = game->alpha_ref;
        afail = 0;
        alpha = static_cast<uint64_t>(game->blend[0]) | static_cast<uint64_t>(game->blend[1]) << 2 |
                static_cast<uint64_t>(game->blend[2]) << 4 | static_cast<uint64_t>(game->blend[3]) << 6 |
                static_cast<uint64_t>(game->blend_fix) << 32;
        pabe = game->pabe != 0;
        tfx = game->texture_function;
        tcc = game->texture_alpha != 0;
    }

    if (!prim_box(p, box)) {
        return;
    }
    s.stats.prims++;
    if (from_mesh) {
        s.stats.mesh_prims++;
        s.stats.mesh_prims_clipped += (mesh_v[2]->flags & PORT_GS_MESH_CLIPPED) ? 1 : 0;
        s.stats.mesh_prims_off_picture += off_picture ? 1 : 0;
    }
    if (zte && ztst == 0) {
        return; // the depth test never passes
    }
    if (ate && atst == 1) {
        ate = false; // always passes
    }
    bool fail_only = ate && atst == 0;          // never passes: only the fail's writes
    bool two_passes = ate && !fail_only && afail != 0;
    bool use_depth = zte && (ztst != 1 || !zmsk);
    bool cpsm16 = is_16bit(fpsm);
    if (field(test, 14, 1)) {
        s.stats.date++;
    }
    if (fbmsk != 0 && fbmsk != 0xFFFFFFFFu) {
        uint32_t ok = 0;
        for (int i = 0; i < 4; i++) {
            uint32_t byte = (fbmsk >> (8 * i)) & 0xFFu;
            ok += byte == 0 || byte == 0xFF;
        }
        if (ok != 4) {
            s.stats.fbmsk++;
        }
    }
    if (p.type == GS_LINE || p.type == GS_POINT) {
        s.stats.lines_points++;
    }

    // the colour surface (always: a draw that writes no colour still has it, as the GS has a FRAME), and the depth's
    uint32_t colour = s.surface(fbp, fbw, surface_psm(fpsm), false, static_cast<uint32_t>(box.y1) + 1);
    uint32_t depth = no_surface;
    if (use_depth) {
        depth = s.surface(zbp, fbw, surface_psm(zpsm), true, static_cast<uint32_t>(box.y1) + 1);
    }

    // (a 2D record's: its texture where the GS's TEX0 is the one it was bound with, else the GS's)
    if (s.flat_open) {
        s.stats.flat_prims++;
        s.model_texture = nullptr;
        if (p.flags & GS_PRIM_TME) {
            auto found = s.flat_texture != 0 ? s.model_textures.find(s.flat_texture) : s.model_textures.end();
            if (found != s.model_textures.end() && same_bound(p.ctx.tex0, s.flat_tex0)) {
                s.model_texture = &found->second;
                s.stats.flat_prims_textured++;
            } else {
                s.stats.flat_prims_by_gs++;
            }
        }
    }

    // the texture first: it may move blocks (a spill of the surface drawn into among them)
    State::Sampled tex;
    if ((p.flags & GS_PRIM_TME) && s.model_texture != nullptr) {
        // (a model batch's texture decoded from its file: not GS memory)
        tex.source = TextureSource::texture;
        tex.texture = s.model_texture->id;
        tex.image_w = static_cast<float>(s.model_texture->width);
        tex.image_h = static_cast<float>(s.model_texture->height);
        s.stats.model_textured++;
        if (s.texture_check && !s.model_texture->level0.empty()) { // (an animation's has none: 3f's check is its own)
            s.check_model_texture(p, *s.model_texture);
        }
    } else if (p.flags & GS_PRIM_TME) {
        tex = s.sample(p, colour);
        if (tex.feedback) {
            TextureFormat f = texture_format(p.ctx.tex0, p.texa);
            uint64_t wrap = p.ctx.clamp;
            s.feedback(colour, State::read_rect(p, f), field(wrap, 0, 2) >= 2 || field(wrap, 2, 2) >= 2);
            tex.source = TextureSource::copy;
        }
        uint64_t clamp = p.ctx.clamp;
        if (field(clamp, 0, 2) >= 2 || field(clamp, 2, 2) >= 2) {
            s.stats.region_wrap++;
        }
    }

    // the surfaces brought in sync with the pages drawn over, then written
    bool writes_colour = fbmsk != 0xFFFFFFFFu && !(fail_only && afail == 2);
    bool writes_depth = use_depth && !zmsk && !(fail_only && (afail == 1 || afail == 3));
    if (writes_colour) {
        // (not left unfilled where a sprite covers whole pages: the GS's coverage is not every GPU's at the edges;
        // llvmpipe left rows of an overwritten page as they were)
        s.claim(colour, box, true);
        s.note_written(colour, State::covered_rect(p));
    }
    // (a depth buffer neither read, the test passing always, nor written needs no content)
    if (depth != no_surface && (writes_depth || ztst != 1)) {
        s.claim(depth, box, writes_depth);
    }

    // the draw's state
    Draw d;
    d.colour = s.surfaces[colour].id;
    d.depth = depth != no_surface ? s.surfaces[depth].id : no_surface;
    d.pipeline.depth_test = use_depth;
    d.pipeline.depth_compare = static_cast<uint8_t>(use_depth ? ztst : 1);
    d.pipeline.depth_write = writes_depth;
    uint8_t mask = 0;
    for (int i = 0; i < 4; i++) {
        mask |= ((fbmsk >> (8 * i)) & 0xFFu) != 0xFFu ? (1u << i) : 0u;
    }
    if (fpsm == GS_PSMCT24) {
        mask &= 0x7; // no alpha in a 24-bit buffer
    }
    d.pipeline.colour_mask = writes_colour ? mask : 0;
    d.pipeline.mesh = from_mesh;
    d.pipeline.model = from_model && !s.billboard_draw;
    d.pipeline.billboard = from_model && s.billboard_draw;
    d.shown = s.frame_piece ? Shown::frame_only
              : off_picture || (from_mesh && (mesh_v[2]->flags & PORT_GS_MESH_BETWEEN_ONLY)) ? Shown::between_only
                                                                                             : Shown::always;
    if ((p.flags & GS_PRIM_ABE) != 0) {
        d.pipeline.blend = choose_blend(alpha);
        if (!d.pipeline.blend.exact) {
            s.stats.inexact_blend++;
        }
        if (pabe) {
            s.stats.inexact_blend++; // PABE: not done
        }
    }
    DrawConstants &c = d.constants;
    c.target_size[0] = static_cast<float>(s.surfaces[colour].desc.width);
    c.target_size[1] = static_cast<float>(s.surfaces[colour].desc.height);
    c.scale_x = static_cast<float>(s.scale_x);
    c.scale_y = static_cast<float>(s.scale_y);
    c.depth_scale = 1.0f / static_cast<float>(depth_max(zpsm));
    uint32_t flags = 0;
    if (p.flags & GS_PRIM_TME) {
        TextureFormat f = texture_format(p.ctx.tex0, p.texa);
        uint64_t clamp = p.ctx.clamp;
        flags |= DRAW_TEXTURE;
        flags |= (p.flags & GS_PRIM_FST) ? DRAW_UV : 0;
        flags |= tcc ? DRAW_TCC : 0;
        c.tex_size[0] = static_cast<float>(f.width);
        c.tex_size[1] = static_cast<float>(f.height);
        c.image_inv[0] = 1.0f / tex.image_w;
        c.image_inv[1] = 1.0f / tex.image_h;
        c.tex |= tfx;
        d.source = tex.source;
        d.texture = tex.texture;
        bool linear = State::linear_filter(p);
        d.filter = linear ? Filter::linear : Filter::nearest;
        d.grazing = linear && tex.source == TextureSource::texture && p.type == GS_TRIANGLE;
        d.gpu_filter = linear && (from_model || s.flat_open) && s.model_texture != nullptr;
        d.clamp_u = field(clamp, 0, 2) != 0;
        d.clamp_v = field(clamp, 2, 2) != 0;
        if (tex.source != TextureSource::texture) {
            // a surface's image keeps the colours drawn: the texture's format's alpha is the shader's
            flags |= f.psm == GS_PSMCT24 ? DRAW_TEX_ALPHA24 : is_16bit(f.psm) ? DRAW_TEX_ALPHA16 : 0;
            c.texa = f.ta0 | f.ta1 << 8 | (f.aem ? 1u << 16 : 0u);
            // a surface is bigger than the texture's size: its repeat is the shader's
            flags |= d.clamp_u ? 0 : DRAW_REPEAT_U;
            flags |= d.clamp_v ? 0 : DRAW_REPEAT_V;
            d.clamp_u = d.clamp_v = true;
        }
        flags |= linear ? DRAW_LINEAR : 0;
        flags |= d.clamp_u ? DRAW_CLAMP_U : 0;
        flags |= d.clamp_v ? DRAW_CLAMP_V : 0;
    }
    if (p.flags & GS_PRIM_FGE) {
        flags |= DRAW_FOG;
        c.fogcol = static_cast<uint32_t>(p.fogcol & 0xFFFFFFu);
    }
    if (field(p.ctx.fba, 0, 1)) {
        flags |= DRAW_FBA;
    }
    // (a 2D record's drawn in float, as a batch is, but into a 16-bit buffer as the GS draws: its rounding there)
    const bool flat_float = s.flat_open && !cpsm16;
    if (cpsm16 && game == nullptr) {
        flags |= DRAW_16BIT;
        if (field(p.dthe, 0, 1)) {
            flags |= DRAW_DITHER;
            c.dimx[0] = static_cast<uint32_t>(p.dimx);
            c.dimx[1] = static_cast<uint32_t>(p.dimx >> 32);
        }
    }
    // the source's part of the blend (Cs as it is when there is no blend)
    c.tex |= static_cast<uint32_t>(d.pipeline.blend.enable ? d.pipeline.blend.source : SourceScale::one) << 16;
    if (d.pipeline.blend.enable) {
        c.tex |= static_cast<uint32_t>(d.pipeline.blend.c) << 18;
        c.tex |= static_cast<uint32_t>(d.pipeline.blend.dest) << 20;
        c.tex |= field(alpha, 32, 8) << 24;
    }
    c.tex |= atst << 2 | aref << 8;
    if (game != nullptr || flat_float) {
        flags |= DRAW_FLOAT; // (the colour's maths in float: none of the GS's integer steps)
    } else if (d.pipeline.blend.enable) {
        // (the GS truncates the blend's sum, the blend unit rounds it: the shader moves the source by just under half
        // a level the way that makes the rounding a truncation)
        flags |= d.pipeline.blend.op == BlendOp::reverse_subtract ? DRAW_BLEND_UP : DRAW_BLEND_DOWN;
    }
    c.flags = flags;
    d.scissor[0] = static_cast<int32_t>(field(p.ctx.scissor, 0, 11));
    d.scissor[1] = static_cast<int32_t>(field(p.ctx.scissor, 32, 11));
    d.scissor[2] = static_cast<int32_t>(field(p.ctx.scissor, 16, 11));
    d.scissor[3] = static_cast<int32_t>(field(p.ctx.scissor, 48, 11));

    // the passes: one, or the alpha test's two (where it passes, then where it fails, with AFAIL's writes)
    Draw passes[2];
    int pass_count = 0;
    if (!ate) {
        passes[pass_count++] = d;
    } else {
        if (!fail_only) {
            passes[pass_count] = d;
            passes[pass_count].constants.flags |= DRAW_ALPHA_PASS;
            pass_count++;
        }
        if (fail_only || two_passes) {
            Draw f = d;
            f.constants.flags |= DRAW_ALPHA_FAIL;
            switch (afail) {
            case 1: f.pipeline.depth_write = false; break;                    // FB_ONLY
            case 2: f.pipeline.colour_mask = 0; break;                        // ZB_ONLY
            case 3: f.pipeline.depth_write = false; f.pipeline.colour_mask &= 0x7; break; // RGB_ONLY
            default: break;
            }
            passes[pass_count++] = f;
        }
    }

    // added to the batch when every pass matches its draw there
    size_t first_vertex = s.scene.vertices.size();
    if (from_model) {
        // (no vertices of the scene's: its ModelDraw, three a triangle of its strip)
    } else if (from_mesh) {
        if (s.mesh_matrices == no_matrices) {
            s.mesh_matrices = place_matrices(s.scene, *s.mesh, p);
            s.scene.mesh_instances.push_back(mesh_instance({s.mesh->vertices, s.mesh->count}, s.mesh_matrices));
        }
        mesh_corners(p, mesh_v, s.mesh_matrices, whole || off_picture ? mesh_clipped_bit : 0u, s.scene.vertices);
    } else {
        corners(p, s.scene.vertices);
    }
    uint32_t added = static_cast<uint32_t>(s.scene.vertices.size() - first_vertex);
    if (from_model) {
        first_vertex = s.model_draw;
        added = s.model_vertex_count;
    }
    if (s.world_points && !from_mesh && (p.type == GS_TRIANGLE || p.type == GS_SPRITE)) {
        note_world_points(s.scene.world_points, p, static_cast<uint32_t>(first_vertex), added);
    }
    bool gpu_clipped = whole || off_picture;
    if (s.batch_open && !from_model && s.batch_count == static_cast<size_t>(pass_count)) {
        bool same = true;
        for (int i = 0; i < pass_count && same; i++) {
            const Draw &b = s.scene.draws[s.batch_first + static_cast<size_t>(i)];
            const Draw &n = passes[i];
            same = b.colour == n.colour && b.depth == n.depth && b.shown == n.shown && b.pipeline == n.pipeline &&
                   b.constants == n.constants && b.source == n.source && b.texture == n.texture &&
                   b.filter == n.filter && b.clamp_u == n.clamp_u && b.clamp_v == n.clamp_v &&
                   b.grazing == n.grazing &&
                   std::equal(std::begin(b.scissor), std::end(b.scissor), std::begin(n.scissor));
        }
        if (same) {
            for (int i = 0; i < pass_count; i++) {
                Draw &b = s.scene.draws[s.batch_first + static_cast<size_t>(i)];
                b.vertex_count += added;
                b.clipped = b.clipped || gpu_clipped;
            }
            return;
        }
    }
    s.end_batch();
    s.batch_first = s.scene.draws.size();
    s.batch_count = static_cast<size_t>(pass_count);
    for (int i = 0; i < pass_count; i++) {
        passes[i].first_vertex = static_cast<uint32_t>(first_vertex);
        passes[i].vertex_count = added;
        passes[i].clipped = gpu_clipped;
        s.scene.draws.push_back(passes[i]);
        s.scene.steps.push_back(Step{Step::Kind::draw, static_cast<uint32_t>(s.scene.draws.size() - 1), no_surface});
        s.stats.draws++;
    }
    s.batch_open = true;
}

void Builder::upload(const GsUpload &u) {
    State &s = *s_;

    if (u.first_byte == 0) {
        s.uploading = true;
        s.upload_data.clear();
        s.upload_regs[0] = u.bitbltbuf;
        s.upload_regs[1] = u.trxpos;
        s.upload_regs[2] = u.trxreg;
    }
    if (!s.uploading) {
        return;
    }
    s.upload_data.insert(s.upload_data.end(), u.data, u.data + u.bytes);
    if (s.upload_data.size() < Memory::upload_bytes(s.upload_regs[0], s.upload_regs[2])) {
        return;
    }
    s.uploading = false;
    // the same bytes to the same place, nothing written there since: the CPU's copy has them already
    // (compared byte for byte: a memcmp is many times faster than hashing them, and most uploads are the same again)
    UploadKey key{s.upload_regs[0], s.upload_regs[1], s.upload_regs[2]};
    auto seen = s.uploads_seen.find(key);
    if (seen != s.uploads_seen.end() && seen->second.data == s.upload_data &&
        s.books.newest(seen->second.blocks) == seen->second.newest &&
        s.books.in_sync(cpu_holder, seen->second.blocks)) {
        s.stats.uploads_skipped++;
        return;
    }
    s.stats.uploads_done++;
    s.stats.upload_bytes += s.upload_data.size();
    std::vector<uint32_t> whole, part;
    s.mem.upload(s.upload_regs[0], s.upload_regs[1], s.upload_regs[2], s.upload_data, whole, part);
    for (uint32_t b : whole) {
        s.books.wrote(cpu_holder, b);
    }
    std::vector<uint32_t> gpu_part;
    for (uint32_t b : part) {
        if (s.books.in_sync(cpu_holder, b)) {
            s.books.wrote(cpu_holder, b);
        } else {
            gpu_part.push_back(b);
        }
    }
    if (gpu_part.empty()) {
        UploadSeen &u2 = s.uploads_seen[key];
        s.uploads_seen_bytes += s.upload_data.size() - u2.data.size();
        std::swap(u2.data, s.upload_data); // (kept without a copy; the next upload clears what comes back)
        u2.blocks = whole;
        u2.blocks.insert(u2.blocks.end(), part.begin(), part.end());
        u2.newest = s.books.newest(u2.blocks);
        if (s.uploads_seen.size() > 4096 || s.uploads_seen_bytes > uploads_seen_most) {
            s.uploads_seen.clear(); // (not met: the game uploads to a few hundred places)
            s.uploads_seen_bytes = 0;
        }
        return;
    }
    if (auto gone = s.uploads_seen.find(key); gone != s.uploads_seen.end()) {
        s.uploads_seen_bytes -= gone->second.data.size();
        s.uploads_seen.erase(gone);
    }
    // blocks written in part whose newest content the CPU's copy does not have: the transfer is written into the
    // GPU's copy too, made in sync with them first
    s.gpu_in_sync(gpu_part);
    GpuUpload g;
    g.bitbltbuf = s.upload_regs[0];
    g.trxpos = s.upload_regs[1];
    g.trxreg = s.upload_regs[2];
    g.data = s.upload_data;
    s.scene.uploads.push_back(std::move(g));
    s.add_step(Step::Kind::gpu_upload, static_cast<uint32_t>(s.scene.uploads.size() - 1));
    for (uint32_t b : gpu_part) {
        s.books.wrote(gpu_holder, b);
    }
    s.stats.gpu_uploads++;
}

void Builder::copy(uint64_t bitbltbuf, uint64_t trxpos, uint64_t trxreg) {
    State &s = *s_;
    uint32_t rrw = field(trxreg, 0, 12), rrh = field(trxreg, 32, 12);
    std::vector<uint32_t> from, to;

    if (rrw == 0 || rrh == 0) {
        return;
    }
    rect_blocks(field(bitbltbuf, 24, 6), field(bitbltbuf, 0, 14), field(bitbltbuf, 16, 6), field(trxpos, 0, 11),
                field(trxpos, 16, 11), field(trxpos, 0, 11) + rrw - 1, field(trxpos, 16, 11) + rrh - 1, from);
    rect_blocks(field(bitbltbuf, 56, 6), field(bitbltbuf, 32, 14), field(bitbltbuf, 48, 6), field(trxpos, 32, 11),
                field(trxpos, 48, 11), field(trxpos, 32, 11) + rrw - 1, field(trxpos, 48, 11) + rrh - 1, to);
    s.gpu_in_sync(from);
    s.gpu_in_sync(to);
    s.scene.copies.push_back(LocalCopy{bitbltbuf, trxpos, trxreg});
    s.add_step(Step::Kind::local_copy, static_cast<uint32_t>(s.scene.copies.size() - 1));
    for (uint32_t b : to) {
        s.books.wrote(gpu_holder, b);
    }
    s.stats.local_copies++;
}

void Builder::load_clut(uint64_t tex0, uint64_t texclut) {
    State &s = *s_;
    uint32_t cbp = field(tex0, 37, 14), cpsm = field(tex0, 51, 4);
    std::vector<uint32_t> blocks;

    rect_blocks(cpsm == GS_PSMCT24 ? GS_PSMCT32 : cpsm, cbp, field(tex0, 55, 1) ? field(texclut, 0, 6) : 1, 0, 0, 15,
                15, blocks);
    if (!s.books.in_sync(cpu_holder, blocks)) {
        s.stats.clut_stale++; // drawn into on the GPU since: the CPU's copy's colours are used
    }
    s.mem.load_clut(tex0, texclut);
    std::span<const uint16_t> clut = s.mem.clut();
    s.clut_hash = hash_bytes(std::span<const uint8_t>(reinterpret_cast<const uint8_t *>(clut.data()), clut.size() * 2),
                             0xC1u);
}

void Builder::spill_for_state(Scene &out) {
    State &s = *s_;
    std::vector<uint32_t> blocks;

    for (uint32_t b = 0; b < block_count; b++) {
        if (!s.books.in_sync(cpu_holder, b) && !s.books.in_sync(gpu_holder, b)) {
            blocks.push_back(b);
        }
    }
    s.gpu_in_sync(blocks);
    s.end_batch();
    out.clear();
    std::swap(out, s.scene);
}

bool Builder::state(PortStateIo *io, std::span<const uint8_t> gpu_copy) {
    State &s = *s_;
    std::vector<uint8_t> image(GS_VRAM_BYTES);
    std::vector<uint16_t> clut(s.mem.clut().begin(), s.mem.clut().end());
    uint64_t upload_bytes = s.upload_data.size();
    uint8_t uploading = s.uploading ? 1 : 0;

    if (!io->loading) {
        for (uint32_t b = 0; b < block_count; b++) {
            std::span<const uint8_t> from = s.mem.block(b);
            if (!s.books.in_sync(cpu_holder, b)) {
                if (!s.books.in_sync(gpu_holder, b) || gpu_copy.size() != GS_VRAM_BYTES) {
                    return false; // (spill_for_state and the drawer's read-back first)
                }
                from = gpu_copy.subspan(size_t(b) * 256, 256);
            }
            std::memcpy(image.data() + size_t(b) * 256, from.data(), from.size());
        }
    }
    port_state_bytes(io, image.data(), image.size());
    port_state_bytes(io, clut.data(), clut.size() * sizeof(uint16_t));
    PORT_STATE(io, uploading);
    PORT_STATE(io, s.upload_regs);
    PORT_STATE(io, upload_bytes);
    if (upload_bytes > GS_VRAM_BYTES) {
        return false; // (a transfer is never more than the GS's memory)
    }
    s.upload_data.resize(upload_bytes);
    port_state_bytes(io, s.upload_data.data(), s.upload_data.size());
    if (io->loading) {
        s.uploading = uploading != 0;
        if (!s.mem.restore(image, clut)) {
            return false;
        }
        std::span<const uint16_t> restored = s.mem.clut();
        s.clut_hash = hash_bytes(
            std::span<const uint8_t>(reinterpret_cast<const uint8_t *>(restored.data()), restored.size() * 2), 0xC1u);
    }
    return true;
}

void Builder::vblank(const uint64_t *privileged, Scene &out, Scanout &scan) {
    State &s = *s_;
    auto reg = [&](size_t r) { return privileged[r * 2]; };
    uint64_t pmode = reg(0), smode2 = reg(2);
    bool field_mode = field(smode2, 0, 1) && field(smode2, 1, 1);
    uint32_t min_x = 0xFFFFFFFFu, min_y = 0xFFFFFFFFu;

    scan = Scanout();
    for (int i = 0; i < 2; i++) {
        uint64_t fb = reg(i == 0 ? 7 : 9), disp = reg(i == 0 ? 8 : 10);
        uint32_t magh = field(disp, 23, 4) + 1;
        Scanout::Circuit &c = scan.c[i];

        if (!field(pmode, i, 1)) {
            continue;
        }
        uint32_t psm = field(fb, 15, 5), width = (field(disp, 32, 12) + 1) / magh, height = field(disp, 44, 11) + 1;
        c.enabled = true;
        c.dbx = field(fb, 32, 11);
        c.dby = field(fb, 43, 11);
        c.out_x = field(disp, 0, 12) / magh;
        c.out_y = field(disp, 12, 11);
        c.y_shift = field_mode;
        c.ct24 = psm == GS_PSMCT24;
        c.ct16 = is_16bit(psm);
        uint32_t rows = c.dby + (field_mode ? (height + 1) / 2 : height);
        uint32_t index = s.surface(field(fb, 0, 9) * 32, field(fb, 9, 6), surface_psm(psm), false, rows);
        std::vector<uint32_t> blocks;
        rect_blocks(s.surfaces[index].desc.psm, s.surfaces[index].desc.base, s.surfaces[index].desc.width_64, c.dbx,
                    c.dby, std::min(c.dbx + width, s.surfaces[index].desc.width) - 1,
                    std::min(rows, s.surfaces[index].desc.height) - 1, blocks);
        s.surface_in_sync(index, blocks);
        c.surface = s.surfaces[index].id;
        min_x = std::min(min_x, c.out_x);
        min_y = std::min(min_y, c.out_y);
        scan.width = std::max(scan.width, width);
        scan.height = std::max(scan.height, height);
    }
    for (auto &c : scan.c) {
        if (c.enabled) {
            c.out_x -= min_x;
            c.out_y -= min_y;
        }
    }
    scan.width = std::min(scan.width, 2048u);
    scan.height = std::min(scan.height, 2048u);
    scan.pmode = static_cast<uint32_t>(pmode);
    scan.bgcolor = static_cast<uint32_t>(reg(14));

    // textures decoded on the GPU are this vblank's alone; textures unused for long are let go
    s.scene.textures_dropped.insert(s.scene.textures_dropped.end(), s.gpu_textures.begin(), s.gpu_textures.end());
    s.gpu_textures.clear();
    s.gpu_decoded.clear();
    s.texture_checked.clear();
    for (auto it = s.textures.begin(); it != s.textures.end();) {
        if (s.vblank - it->second.last_used > texture_keep_vblanks) {
            if (it->second.id != no_texture) {
                s.scene.textures_dropped.push_back(it->second.id);
            }
            it = s.textures.erase(it);
        } else {
            ++it;
        }
    }
    for (Surface &surface : s.surfaces) {
        surface.copy_made = false; // (a copy is the scene's)
        surface.written.clear();
        surface.written_all = false;
    }
    s.end_batch();
    s.last.valid = false;
    s.vblank++;
    std::swap(out, s.scene);
    s.scene.clear();
}

} // namespace scn
