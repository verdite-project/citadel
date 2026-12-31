// The scene renderer's builder (scn_build.h): the GS's work in the stream's order made into a scn::Scene.
//
// Memory: every transfer is written into the CPU's copy (scn::Memory). Surfaces are drawn into; whoever holds a
// block's newest content is in the books (scn::Blocks). When a surface must draw over blocks it is not in sync with,
// their content is brought to it through the GPU's copy (from the CPU's: blocks_to_gpu; from another surface: spill),
// then filled into it. Textures are decoded on the CPU from its copy when it holds their blocks, and kept by their
// content; a texture that is a surface's buffer is sampled from the surface's image; anything else is decoded on the
// GPU from its copy.
#include "scn_build.h"
#include "scn_clear.h"

#include <algorithm>
#include <optional>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <unordered_map>

#include "scn_between.h"
#include "scn_blocks.h"
#include "scn_shadow.h"
#include "scn_ui_state.h"
#include "scn_model_mips.h"

extern "C" {
#include "gs_swizzle.h"
}

namespace scn {
namespace {

constexpr uint32_t no_matrices = 0xFFFFFFFFu;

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
    struct FileImage { uint32_t id; uint64_t used, keep; };
    std::unordered_map<TextureKey, FileImage, TextureKeyHash> file_images;
    bool verify_materials = std::getenv("STA_MATERIAL_CHECK") != nullptr;
    bool use_materials = true;
    bool verify_images = std::getenv("STA_MODEL_TEXTURE_CHECK") != nullptr;
    bool use_images = std::getenv("STA_MODEL_TEXTURE_FALLBACK") == nullptr;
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
    bool native_images = false;
    std::unordered_map<uint32_t, UploadKey> palette_uploads;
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
        if (const char *m = std::getenv("STA_NATIVE_MATERIALS")) {
            use_materials = std::strcmp(m, "0") != 0;
        }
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
                stats.transfer_bytes += 256;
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
        stats.fill_bytes += missing.size() * 256;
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
    void claim(uint32_t index, const Rect &box, bool writes, bool replace = false) {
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
            // A native opaque full-viewport pass replaces every pixel of its
            // complete pages. Reading their old contents would only discard them.
            if (!replace || !writes || box.x0 || box.y0 || (box.x1 + 1) % info->page_width ||
                (box.y1 + 1) % info->page_height) {
                surface_in_sync(index, blocks);
            }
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
        stats.texture_bytes += t.blocks.size() * 256;
        mem.decode(f, make.rgba);
        scene.textures.push_back(std::move(make));
        stats.textures_cpu++;
        out.texture = t.id;
        return out;
    }

    uint64_t content_hash(std::span<const uint32_t> blocks) {
        stats.texture_bytes += blocks.size() * 256;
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
        stats.texture_bytes += blocks.size() * 256;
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

    void add_image(uint32_t id, uint32_t width, uint32_t height, std::span<const uint32_t> rgba,
                   uint32_t alpha, const TextureFormat &format) {
        TextureMake make;
        make.texture = id;
        make.width = width;
        make.height = height;
        make.format = format;
        make.rgba.assign(rgba.begin(), rgba.end());
        if (alpha && std::any_of(rgba.begin(), rgba.end(), [alpha](uint32_t c) { return (c >> 24) < alpha; })) {
            make.mips = model_cutout_mips(make.rgba, width, height, static_cast<uint8_t>(alpha));
        }
        scene.textures.push_back(std::move(make));
        stats.model_images++;
    }

    // TTIX data has already been decoded on the game side. A palette change produces a
    // fresh content key. Unsupported sources stay with the surface tracker.
    template<class Packet>
    std::optional<Sampled> sample_file(const GsPrim &p, const Packet &model, const PortDrawMaterial *material) {
        if (!model.image || !use_images) {
            return std::nullopt;
        }
        const ModelImage &image = *model.image;
        const TextureFormat f = material && !verify_images ? TextureFormat{} : texture_format(p.ctx.tex0, p.texa);
        // TEX0's texture and palette addresses are assigned when queued uploads run.
        constexpr uint64_t layout = (0x1FFFFull << 20) | (0x3FFull << 51);
        if (!material && (image.width != f.width || image.height != f.height || ((p.ctx.tex0 ^ model.tex0) & layout))) {
            return std::nullopt;
        }
        uint32_t alpha = 0;
        if (material) {
            if (material->alpha_test && material->texture_alpha && material->alpha_ref < 255) {
                alpha = material->alpha_ref + 1u;
            }
        } else if (field(p.ctx.test, 0, 1) && field(p.ctx.tex0, 34, 1)) {
            uint32_t test = field(p.ctx.test, 1, 3);
            uint32_t ref = field(p.ctx.test, 4, 8);
            if (test == 5 || (test == 6 && ref < 255)) {
                alpha = ref + (test == 6 ? 1u : 0u);
            }
        }
        TextureKey key{image.key, alpha, 0};
        bool generated = image.kind == PORT_TEXTURE_ANIMATED || image.kind == PORT_TEXTURE_LIGHT_MAP;
        auto [it, inserted] = file_images.try_emplace(key, FileImage{no_texture, vblank, generated ? 8 : texture_keep_vblanks});
        FileImage &entry = it->second;
        if (inserted) {
            if (verify_images && image.kind != PORT_TEXTURE_ANIMATED && image.kind != PORT_TEXTURE_EMPTY) {
                std::vector<uint32_t> check;
                mem.decode(f, check);
                if (check != image.rgba) {
                    if (++stats.model_mismatches <= 6) {
                        std::fprintf(stderr, "[port] model texture differs: %ux%u PSM %x, tex0 %llx\n",
                                     f.width, f.height, f.psm, static_cast<unsigned long long>(p.ctx.tex0));
                    }
                }
            }
            entry.id = next_texture_id++;
            add_image(entry.id, image.width, image.height, image.rgba, alpha, f);
        }
        entry.used = vblank;
        stats.model_textures++;
        return Sampled{TextureSource::texture, entry.id, static_cast<float>(image.width),
                       static_cast<float>(image.height)};
    }

    // Compare effective state rather than inactive register fields. A 2D draw's may differ where its picture does not
    // (scn_ui_state.h).
    const char *check_material(const GsPrim &p, const PortDrawMaterial &m, bool is_ui) const {
        uint64_t test = p.ctx.test;
        bool alpha = field(test, 0, 1) && field(test, 1, 3) != 1;
        bool fb_only = alpha && field(test, 1, 3) == 0 && field(test, 12, 2) == 1;
        auto enabled = [&](uint32_t bit) { return (p.flags & bit) != 0; };
        if (m.context != enabled(GS_PRIM_CTXT)) return "context";
        if (m.textured != enabled(GS_PRIM_TME)) return "texture";
        if (m.gouraud != enabled(GS_PRIM_IIP)) return "gouraud";
        if (m.fog != enabled(GS_PRIM_FGE)) return "fog";
        if (m.fog && m.fog_rgb != (p.fogcol & 0xFFFFFFu)) return "fog_rgb";
        if (m.blend != enabled(GS_PRIM_ABE)) return "blend";
        if (m.blend) {
            const uint32_t equation = m.alpha_a | m.alpha_b << 2 | m.alpha_c << 4 | m.alpha_d << 6;
            const bool same_cover = is_ui && !m.textured && covers_alike(p.v, equation, field(p.ctx.alpha, 0, 8));
            if (!same_cover && choose_blend(m.alpha_a, m.alpha_b, m.alpha_c, m.alpha_d) != choose_blend(p.ctx.alpha)) {
                return "equation";
            }
            if (m.alpha_c == 2 && m.alpha_fix != field(p.ctx.alpha, 32, 8)) return "fix";
            if (m.pabe != (p.pabe & 1u)) return "pabe";
        }
        if (m.alpha_test != (alpha && !fb_only)) return "alpha";
        if (m.alpha_test && (field(test, 1, 3) != 6 || m.alpha_ref != field(test, 4, 8) ||
                             field(test, 12, 2) != 0)) return "alpha_ref";
        if (m.depth_test != (field(test, 16, 1) ? field(test, 17, 2) : 1)) return "depth";
        if (m.depth_write != (field(test, 16, 1) && !field(p.ctx.zbuf, 32, 1) && !fb_only)) return "write";
        if (m.textured) {
            if (m.linear != linear_filter(p)) return "linear";
            const bool same_texels = is_ui && m.uv && within_texture(p.v, 1u << field(p.ctx.tex0, 26, 4),
                                                                     1u << field(p.ctx.tex0, 30, 4));
            if (!same_texels && (m.clamp_u != (field(p.ctx.clamp, 0, 2) != 0) ||
                                 m.clamp_v != (field(p.ctx.clamp, 2, 2) != 0))) {
                return "wrap";
            }
            if (m.texture_alpha != field(p.ctx.tex0, 34, 1)) return "texture_alpha";
            if (m.texture_function != field(p.ctx.tex0, 35, 2)) return "texture_function";
            if (m.uv != enabled(GS_PRIM_FST)) return "uv";
        }
        return nullptr;
    }

    const PortDrawMaterial *material_for(const GsPrim &p, const ModelPacket *model, const UiPacket *ui) {
        if (!model && !ui) return nullptr;
        const auto &m = model ? model->surface : ui->surface;
        const auto &image = model ? model->image : ui->image;
        unsigned kind = ui ? 3 : model_made_by_shader(model->pass) ? 2 : model->pass == PORT_MODEL_LIGHT_MAPPED ? 1 : 0;
        if (!m.valid || !use_materials || (m.textured && (!image || !use_images))) {
            ++stats.material_fallback[kind];
            return nullptr;
        }
        if (verify_materials || ui) {
            if (const char *why = check_material(p, m, ui != nullptr)) {
                ++stats.material_fallback[kind];
                if (++stats.material_mismatches[kind] <= 12 && verify_materials) {
                    std::fprintf(stderr, "[port] material mismatch %s v%llu kind %u prim %x test %llx zbuf %llx "
                                 "alpha %llx pabe %llu tex0 %llx tex1 %llx clamp %llx fog %06x "
                                 "record %d%d%d%d%d test %u/%u z %u/%u blend %u%u%u%u/%u "
                                 "sample %u/%u/%u/%u/%u uv %u fog %06x\n",
                                 why, static_cast<unsigned long long>(vblank), kind, p.flags,
                                 (unsigned long long)p.ctx.test, (unsigned long long)p.ctx.zbuf,
                                 (unsigned long long)p.ctx.alpha, (unsigned long long)p.pabe,
                                 (unsigned long long)p.ctx.tex0, (unsigned long long)p.ctx.tex1,
                                 (unsigned long long)p.ctx.clamp, (unsigned)p.fogcol, m.textured, m.gouraud, m.fog,
                                 m.blend, m.pabe, m.alpha_test, m.alpha_ref, m.depth_test, m.depth_write,
                                 m.alpha_a, m.alpha_b, m.alpha_c, m.alpha_d, m.alpha_fix, m.linear, m.clamp_u,
                                 m.clamp_v, m.texture_alpha, m.texture_function, m.uv, m.fog_rgb);
                }
                return nullptr;
            }
        }
        ++stats.materials[kind];
        return &m;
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
    bool draw_shadow(const ShadowFound &f, bool explicit_pass = false) {
        const uint32_t depth_psm = surface_psm(f.depth_psm);
        if (find_surface(f.depth_base, f.depth_width_64, depth_psm, true) == no_surface) {
            if (!explicit_pass) {
                return false;
            }
            if (!f.volumes.empty()) {
                surface(f.depth_base, f.depth_width_64, depth_psm, true, field(f.scissor, 48, 11) + 1);
            }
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
        pass.prisms = f.prisms;
        std::copy(std::begin(scissor), std::end(scissor), std::begin(pass.scissor));
        std::copy(std::begin(f.offset), std::end(f.offset), std::begin(pass.offset));
        pass.darken = f.darken;
        std::copy(std::begin(f.tint), std::end(f.tint), std::begin(pass.tint));
        pass.bias_z = shadow_bias_z;
        pass.bias_ref = shadow_bias_ref;
        pass.depth_scale = 1.0f / static_cast<float>(depth_max(depth_psm));
        scene.vertices.insert(scene.vertices.end(), f.volumes.begin(), f.volumes.end());
        scene.shadows.push_back(std::move(pass));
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

Builder::Builder(uint32_t scale_x, uint32_t scale_y, bool native) : s_(std::make_unique<State>(scale_x, scale_y)) {
    s_->native_images = native;
}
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

void Builder::shadow_volume(const PortGsShadow &shadow, const GsPrim &state) {
    if (shadow.pass.phase == PORT_GS_SHADOW_BEGIN) {
        s_->shadows.begin(shadow.pass, state);
    } else if (shadow.pass.phase == PORT_GS_SHADOW_END) {
        if (s_->shadows.end(shadow.pass, state)) {
            s_->draw_shadow(s_->shadows.found(), true);
        }
    } else {
        s_->shadows.volume(shadow, state);
    }
}

void Builder::draw(const GsPrim &prim, const ModelPacket *model) {
    if (!model) {
        ++s_->stats.gif_primitives;
        static const char *trace = std::getenv("STA_GIF_TRACE");
        if (trace && (std::strtoull(trace, nullptr, 10) == s_->vblank ||
                      (*trace == '+' && s_->vblank >= std::strtoull(trace + 1, nullptr, 10)))) {
            std::fprintf(stderr, "[scene GIF] v%llu type %u flags %x frame %llx zbuf %llx test %llx rgba %08x "
                         "bounds %d,%d %d,%d tex %llx\n", (unsigned long long)s_->vblank, prim.type, prim.flags,
                         (unsigned long long)prim.ctx.frame, (unsigned long long)prim.ctx.zbuf,
                         (unsigned long long)prim.ctx.test, prim.v[0].rgba, prim.v[0].x, prim.v[0].y,
                         prim.v[1].x, prim.v[1].y, (unsigned long long)prim.ctx.tex0);
        }
    }
    draw_primitive(prim, model, nullptr, {});
}

// Record 2D corners in float. The surface tracker only needs their conservative
// pixel and texture bounds. The draw itself uses the unrounded vertices.
void Builder::ui(const UiPacket &ui, const GsPrim &state) {
    GsPrim prim = state;
    prim.type = GS_TRIANGLE;
    Scene &scene = s_->scene;
    const uint64_t texture = (prim.flags & GS_PRIM_TME) ? (ui.image ? ui.image->key : prim.ctx.tex0) : 0;
    auto fixed = [](float v) {
        return static_cast<int32_t>(std::clamp(v * 16.0f, -1048576.0f, 1048576.0f));
    };
    for (const auto &quad : ui.quads) {
        const size_t first = scene.vertices.size();
        uint32_t emitted = 0;
        for (uint32_t t = 0; t < 2; ++t) {
            if (!(quad.triangles & (1u << t))) {
                continue;
            }
            Vertex corners[3];
            bool valid = true;
            for (uint32_t k = 0; k < 3; ++k) {
                const PortGsUiVertex &v = quad.v[k + t];
                if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z) ||
                    !std::isfinite(v.u) || !std::isfinite(v.v)) {
                    valid = false;
                    break;
                }
                Vertex &out = corners[k];
                out = {v.x - prim.xyoffset[0] / 16.0f, v.y - prim.xyoffset[1] / 16.0f, v.z,
                       (prim.flags & GS_PRIM_IIP) ? v.rgba : quad.v[t + 2].rgba, v.u, v.v, 1.0f, 255.0f};
                prim.v[k].x = fixed(out.x);
                prim.v[k].y = fixed(out.y);
                prim.v[k].rgba = out.rgba;
                prim.v[k].uv = (static_cast<uint32_t>(fixed(v.u)) & 0x3FFFu) |
                               ((static_cast<uint32_t>(fixed(v.v)) & 0x3FFFu) << 16);
            }
            if (valid) {
                size_t start = scene.vertices.size();
                draw_primitive(prim, nullptr, &ui, corners);
                if (scene.vertices.size() != start) {
                    emitted |= 1u << t;
                }
            }
        }
        if (emitted != 0) {
            scene.ui_instances.push_back({quad.identity, texture, static_cast<uint32_t>(first),
                                          static_cast<uint32_t>(scene.vertices.size() - first),
                                          (prim.flags << 2) | emitted});
        }
    }
}

// Keep the entire water grid or stack of glow rings in a single draw.
// The source remains immutable for all its copies, including on an in-between
// picture. Only an effect sampling the frame it draws into needs a snapshot.
// An upright quad's part on each even row of the picture, as the GS draws it with SCANMSK 3
static void push_even_rows(std::vector<Vertex> &out, const PortGsUiQuad &quad, const Rect &picture) {
    const PortGsUiVertex &top = quad.v[0], &bottom = quad.v[1];
    if (!(bottom.y > top.y)) {
        return;
    }
    const float step = (bottom.v - top.v) / (bottom.y - top.y);
    for (int32_t row = picture.y0 & ~1; row <= picture.y1; row += 2) {
        const float y0 = std::max(static_cast<float>(row), top.y);
        const float y1 = std::min(static_cast<float>(row + 1), bottom.y);
        if (y0 >= y1) {
            continue;
        }
        for (unsigned i : {0u, 1u, 2u, 1u, 2u, 3u}) {
            const PortGsUiVertex &v = quad.v[i];
            const float y = (i & 1) ? y1 : y0;
            out.push_back({v.x, y, 0, v.rgba, v.u, top.v + (y - top.y) * step, 1.0f, 255.0f});
        }
    }
}

void Builder::screen_layer(UiPacket &ui) {
    if (ui.quads.empty()) return;
    State &s = *s_;
    Scene &scene = s.scene;
    const PortScreenLayer &layer = ui.screen;
    const Rect frame{0, 0, 639, 447}, history{0, 0, 319, 223};
    const bool storing = layer.kind == PORT_LAYER_HISTORY, flashing = layer.kind == PORT_LAYER_FLASH;
    const Rect viewport = storing ? history : frame;
    uint32_t target = s.surface(layer.target, storing ? 5 : 10, GS_PSMCT32, false, storing ? 224 : 448);
    Draw draw;
    DrawConstants &c = draw.constants;
    c.flags = DRAW_SCREEN_LAYER;
    const bool clear = layer.kind == PORT_LAYER_CLEAR || layer.kind == PORT_LAYER_DEPTH;
    if (clear) {
        const uint32_t depth = s.surface(0x118 * 32, 10, GS_PSMZ16S, true, 448);
        s.claim(depth, viewport, true, layer.inset == 0);
        draw.depth = s.surfaces[depth].id;
        draw.pipeline.depth_test = draw.pipeline.depth_write = true;
        draw.pipeline.depth_compare = 1;
        draw.pipeline.colour_mask = layer.kind == PORT_LAYER_DEPTH ? 0 : 0xF;
        c.depth_scale = 1.0f / 65535.0f;
    } else if (layer.kind == PORT_LAYER_MOVIE) {
        if (!ui.movie.empty()) {
            TextureMake make;
            make.texture = s.next_texture_id++;
            make.video = true;
            make.width = 640;
            make.height = 448;
            make.rgba = std::move(ui.movie);
            draw.texture = make.texture;
            draw.source = TextureSource::texture;
            draw.clamp_u = draw.clamp_v = true;
            draw.filter = Filter::linear;
            c.flags |= DRAW_TEXTURE;
            c.image_inv[0] = 1.0f / 640;
            c.image_inv[1] = 1.0f / 448;
            scene.textures_dropped.push_back(make.texture);
            scene.textures.push_back(std::move(make));
        }
    } else if (layer.kind != PORT_LAYER_FILTER && layer.kind != PORT_LAYER_LETTERBOX) {
        uint32_t src = layer.source == layer.target ? target :
                       s.surface(layer.source, flashing ? 5 : 10, GS_PSMCT32, false, flashing ? 224 : 448);
        s.claim(src, flashing ? history : frame, false);
        draw.texture = s.surfaces[src].id;
        if (src == target) {
            scene.feedback_rects.push_back({0, 0, 640, 448});
            s.add_step(Step::Kind::screen_copy, static_cast<uint32_t>(scene.feedback_rects.size() - 1), draw.texture);
            draw.source = TextureSource::copy;
            ++s.stats.screen_copies;
        } else {
            draw.source = TextureSource::surface;
        }
        draw.filter = Filter::linear;
        draw.clamp_u = draw.clamp_v = true;
        c.flags |= DRAW_TEXTURE;
        c.image_inv[0] = 1.0f / s.surfaces[src].desc.width;
        c.image_inv[1] = 1.0f / s.surfaces[src].desc.height;
        c.tex_size[0] = layer.radius_x;
        c.tex_size[1] = layer.radius_y;
        c.fogcol = layer.tint;
    }
    if (layer.kind != PORT_LAYER_DEPTH) {
        s.claim(target, viewport, true, layer.kind == PORT_LAYER_MOVIE || storing ||
                                      (layer.kind == PORT_LAYER_CLEAR && !layer.inset));
    }
    s.note_written(target, viewport);
    draw.colour = s.surfaces[target].id;
    c.target_size[0] = static_cast<float>(s.surfaces[target].desc.width);
    c.target_size[1] = static_cast<float>(s.surfaces[target].desc.height);
    c.scale_x = static_cast<float>(s.scale_x);
    c.scale_y = static_cast<float>(s.scale_y);
    if (layer.kind == PORT_LAYER_FILTER || layer.kind == PORT_LAYER_BLUR || layer.kind == PORT_LAYER_ECHO) {
        draw.pipeline.blend = choose_blend(0, layer.kind == PORT_LAYER_BLUR ? 2 : 1, 0, 1);
    }
    draw.scissor[1] = static_cast<int32_t>(std::min(layer.inset, 223u));
    draw.scissor[2] = viewport.x1;
    draw.scissor[3] = viewport.y1 - draw.scissor[1];
    draw.first_vertex = static_cast<uint32_t>(scene.vertices.size());
    if (clear) {
        const auto &v = ui.quads.front().v[0];
        for (int i : {0, 1, 2, 1, 2, 3}) {
            scene.vertices.push_back({(i & 2) ? 640.f : 0.f, (i & 1) ? 448.f : 0.f, v.z,
                                      v.rgba, 0, 0, 1, 255});
        }
        c.flags = DRAW_SCREEN_CLEAR;
    } else {
        for (const PortGsUiQuad &q : ui.quads) {
            if (layer.kind == PORT_LAYER_SHIFT) {
                push_even_rows(scene.vertices, q, frame);
                continue;
            }
            for (unsigned i : {0u, 1u, 2u, 1u, 2u, 3u}) {
                const auto &v = q.v[i];
                scene.vertices.push_back({v.x, v.y, 0, v.rgba, v.u, v.v, 1.0f, 255.0f});
            }
        }
    }
    draw.vertex_count = static_cast<uint32_t>(scene.vertices.size()) - draw.first_vertex;
    if (!scene.steps.empty() && scene.steps.back().kind == Step::Kind::draw &&
        clears_over(scene.draws[scene.steps.back().index], draw)) {
        scene.draws[scene.steps.back().index] = draw; // (in the place of the clear before it)
        return;
    }
    scene.draws.push_back(draw);
    s.add_step(Step::Kind::draw, static_cast<uint32_t>(scene.draws.size() - 1));
    ++s.stats.draws;
}

void Builder::draw_primitive(const GsPrim &prim, const ModelPacket *model, const UiPacket *ui,
                             std::span<const Vertex> ui_vertices) {
    State &s = *s_;
    if (!ui && !model && s.native_shadows && s.shadows.see(prim) == ShadowWatch::Part::stretch && s.draw_shadow(s.shadows.found())) {
        return;
    }
    const PortGsMeshVertex *mesh_v[3] = {};
    bool from_mesh = mesh_triangle(s.mesh, s.mesh_first_serial, prim, mesh_v);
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
    if (model || whole || off_picture) {
        clipped = whole_scissor(prim);
    }
    const GsPrim &p = model || whole || off_picture ? clipped : prim;
    const PortDrawMaterial *material = s.material_for(p, model, ui);
    const bool textured = material ? material->textured != 0 : (p.flags & GS_PRIM_TME) != 0;
    const bool gouraud = material ? material->gouraud != 0 : (p.flags & GS_PRIM_IIP) != 0;
    uint64_t frame = p.ctx.frame, zbuf = p.ctx.zbuf, test = p.ctx.test;
    uint32_t fbp = field(frame, 0, 9) * 32, fbw = field(frame, 16, 6), fpsm = field(frame, 24, 6);
    uint32_t fbmsk = field(frame, 32, 32);
    uint32_t zbp = field(zbuf, 0, 9) * 32, zpsm = field(zbuf, 24, 4) | 0x30u;
    bool zmsk = material ? !material->depth_write : field(zbuf, 32, 1) != 0;
    bool zte = material || field(test, 16, 1) != 0;
    uint32_t ztst = material ? material->depth_test : field(test, 17, 2);
    bool ate = material ? material->alpha_test != 0 : field(test, 0, 1) != 0;
    uint32_t atst = material ? 6 : field(test, 1, 3);
    uint32_t aref = material ? material->alpha_ref : field(test, 4, 8);
    uint32_t afail = material ? 0 : field(test, 12, 2);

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
    if (!material && field(test, 14, 1)) {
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

    // the texture first: it may move blocks (a spill of the surface drawn into among them)
    State::Sampled tex;
    if (textured) {
        auto file = model ? s.sample_file(p, *model, material) : ui ? s.sample_file(p, *ui, material) : std::nullopt;
        if (file) {
            tex = *file;
        } else {
            s.stats.model_fallback += model || ui ? 1 : 0;
            tex = s.sample(p, colour);
        }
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
    d.pipeline.model = model != nullptr;
    d.pipeline.clip_lighting = model && !model_made_by_shader(model->pass) && model->pass != PORT_MODEL_INSIDE &&
                               model->pose->setup.clip_test;
    d.shown = s.frame_piece ? Shown::frame_only
              : off_picture || (from_mesh && (mesh_v[2]->flags & PORT_GS_MESH_BETWEEN_ONLY)) ? Shown::between_only
                                                                                             : Shown::always;
    if (material ? material->blend != 0 : (p.flags & GS_PRIM_ABE) != 0) {
        d.pipeline.blend = material ? choose_blend(material->alpha_a, material->alpha_b, material->alpha_c,
                                                    material->alpha_d) : choose_blend(p.ctx.alpha);
        if (!d.pipeline.blend.exact) {
            s.stats.inexact_blend++;
        }
        if ((material ? material->pabe : field(p.pabe, 0, 1)) &&
            (!material || d.pipeline.blend.op != BlendOp::add)) {
            s.stats.inexact_blend++;
        }
    }
    DrawConstants &c = d.constants;
    c.target_size[0] = static_cast<float>(s.surfaces[colour].desc.width);
    c.target_size[1] = static_cast<float>(s.surfaces[colour].desc.height);
    c.scale_x = static_cast<float>(s.scale_x);
    c.scale_y = static_cast<float>(s.scale_y);
    c.depth_scale = 1.0f / static_cast<float>(depth_max(zpsm));
    uint32_t flags = 0;
    if (textured) {
        TextureFormat f = material ? TextureFormat{} : texture_format(p.ctx.tex0, p.texa);
        uint64_t clamp = p.ctx.clamp;
        flags |= DRAW_TEXTURE;
        flags |= (material ? material->uv : p.flags & GS_PRIM_FST) ? DRAW_UV : 0;
        flags |= (material ? material->texture_alpha : field(p.ctx.tex0, 34, 1)) ? DRAW_TCC : 0;
        c.tex_size[0] = material ? tex.image_w : static_cast<float>(f.width);
        c.tex_size[1] = material ? tex.image_h : static_cast<float>(f.height);
        c.image_inv[0] = 1.0f / tex.image_w;
        c.image_inv[1] = 1.0f / tex.image_h;
        c.tex |= material ? material->texture_function : field(p.ctx.tex0, 35, 2);
        d.source = tex.source;
        d.texture = tex.texture;
        bool linear = material ? material->linear != 0 : State::linear_filter(p);
        d.filter = linear ? Filter::linear : Filter::nearest;
        d.grazing = !ui && linear && tex.source == TextureSource::texture && p.type == GS_TRIANGLE;
        d.clamp_u = material ? material->clamp_u != 0 : field(clamp, 0, 2) != 0;
        d.clamp_v = material ? material->clamp_v != 0 : field(clamp, 2, 2) != 0;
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
    if (material ? material->fog : p.flags & GS_PRIM_FGE) {
        flags |= DRAW_FOG;
        c.fogcol = material ? material->fog_rgb : static_cast<uint32_t>(p.fogcol & 0xFFFFFFu);
    }
    if (field(p.ctx.fba, 0, 1)) {
        flags |= DRAW_FBA;
    }
    if (cpsm16) {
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
        if (material && material->pabe && d.pipeline.blend.op == BlendOp::add) {
            // Set the destination weight per fragment, without reordering
            // opaque and blended fragments into separate draw calls.
            flags |= DRAW_PABE;
            d.pipeline.blend.dest = DestFactor::c;
        }
        c.tex |= (material ? uint32_t{material->alpha_fix} : field(p.ctx.alpha, 32, 8)) << 24;
    }
    c.tex |= atst << 2 | aref << 8;
    if (d.pipeline.blend.enable) {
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

    // The draw record keeps all corners, including those outside this frame.
    // Material transitions, surface ownership and both alpha passes stay in stream order.
    if (model) {
        auto &scene = s.scene;
        const auto &pose = *model->pose;
        if (scene.model_setups.empty() || scene.model_serial != pose.serial) {
            scene.model_setups.push_back(pose.setup);
            scene.model_motion.push_back(pose.motion);
            if (pose.skeleton) {
                // (a model's meshes, one after the other, share one)
                if (scene.skeletons.list.empty() || scene.skeleton != pose.skeleton) {
                    const ModelMotion &motion = pose.motion;
                    scene.skeletons.add(pose.skeleton->get(), motion.key.view_fixed ? &motion.view : nullptr);
                    scene.skeleton = pose.skeleton;
                }
                scene.model_motion.back().skeleton = static_cast<uint32_t>(scene.skeletons.list.size());
            }
            scene.model_serial = pose.serial;
        }
        uint32_t index = static_cast<uint32_t>(scene.model_draws.size());
        auto count = static_cast<uint32_t>(model->geometry->vertices.size());
        auto targets = static_cast<uint32_t>(model->geometry->targets.size());
        const bool over_map = !model_made_by_shader(model->pass) && !(pose.motion.record.flags & PORT_DRAW_MAP_PART);
        const uint32_t draw_flags = (gouraud ? 0u : model_draw_flat) | (over_map ? model_draw_over_map : 0u);
        scene.model_draws.push_back({static_cast<uint32_t>(scene.model_setups.size() - 1),
                                     model->pass, 0, draw_flags, 0, targets,
                                     {p.xyoffset[0] / 16.0f, p.xyoffset[1] / 16.0f}, model->material});
        scene.model_geometry.push_back(model->geometry);
        scene.model_looks.push_back({model->geometry->key, static_cast<uint32_t>(scene.model_setups.size() - 1),
                                     model->pass, model->material});
        s.end_batch();
        // Instance only adjacent particles with identical pipeline, texture and target.
        // An intervening step or an alpha-fail pass must retain its original order.
        if (model->pass == model_billboard && pass_count == 1 && !scene.steps.empty() &&
            scene.steps.back().kind == Step::Kind::draw) {
            Draw &prev = scene.draws[scene.steps.back().index];
            const Draw &next = passes[0];
            if (prev.pipeline.model && scene.model_draws[prev.model_index].pass == model_billboard &&
                prev.model_index + prev.instances == index && prev.pipeline == next.pipeline &&
                prev.colour == next.colour && prev.depth == next.depth && prev.constants == next.constants &&
                prev.source == next.source && prev.texture == next.texture && prev.filter == next.filter &&
                prev.clamp_u == next.clamp_u && prev.clamp_v == next.clamp_v && prev.grazing == next.grazing &&
                std::equal(std::begin(prev.scissor), std::end(prev.scissor), std::begin(next.scissor))) {
                ++prev.instances;
                return;
            }
        }
        for (int i = 0; i < pass_count; i++) {
            passes[i].model_index = index;
            passes[i].vertex_count = count > 2 ? (count - 2) * 3 : 0;
            scene.steps.push_back({Step::Kind::draw, static_cast<uint32_t>(scene.draws.size()), no_surface});
            scene.draws.push_back(passes[i]);
            s.stats.draws++;
        }
        return;
    }

    // added to the batch when every pass matches its draw there
    size_t first_vertex = s.scene.vertices.size();
    if (from_mesh) {
        if (s.mesh_matrices == no_matrices) {
            s.mesh_matrices = place_matrices(s.scene, *s.mesh, p);
            s.scene.mesh_instances.push_back(mesh_instance({s.mesh->vertices, s.mesh->count}, s.mesh_matrices));
        }
        mesh_corners(p, mesh_v, s.mesh_matrices, whole || off_picture ? mesh_clipped_bit : 0u, s.scene.vertices);
    } else if (ui) {
        s.scene.vertices.insert(s.scene.vertices.end(), ui_vertices.begin(), ui_vertices.end());
    } else {
        corners(p, s.scene.vertices);
    }
    uint32_t added = static_cast<uint32_t>(s.scene.vertices.size() - first_vertex);
    if (s.world_points && !from_mesh && (p.type == GS_TRIANGLE || p.type == GS_SPRITE)) {
        note_world_points(s.scene.world_points, p, static_cast<uint32_t>(first_vertex), added);
    }
    bool gpu_clipped = whole || off_picture;
    if (s.batch_open && s.batch_count == static_cast<size_t>(pass_count)) {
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
        // Retain a link to the original packed 16x16 or 8x2 palette for shared HUD
        // atlases. A fallback consumer can use the same palette as the file
        // image without reading the swizzled copy back from GS memory.
        if (s.native_images && field(key.bitbltbuf, 56, 6) == GS_PSMCT32 &&
            field(key.trxpos, 32, 11) == 0 && field(key.trxpos, 48, 11) == 0 &&
            ((u2.data.size() == 1024 && field(key.trxreg, 0, 12) == 16 && field(key.trxreg, 32, 12) == 16) ||
             (u2.data.size() == 64 && field(key.trxreg, 0, 12) == 8 && field(key.trxreg, 32, 12) == 2))) {
            s.palette_uploads[field(key.bitbltbuf, 32, 14)] = key;
        }
        if (s.uploads_seen.size() > 4096 || s.uploads_seen_bytes > uploads_seen_most) {
            s.uploads_seen.clear();
            s.palette_uploads.clear(); // (not met: the game uploads to a few hundred places)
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
    s.stats.local_bytes += from.size() * 256;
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
    uint32_t psm = field(tex0, 20, 6);
    std::span<const uint8_t> palette;
    if (s.native_images && cpsm == GS_PSMCT32 && !field(tex0, 55, 1)) {
        auto key = s.palette_uploads.find(cbp);
        if (key != s.palette_uploads.end()) {
            auto prev = s.uploads_seen.find(key->second);
            if (prev != s.uploads_seen.end() && s.books.newest(prev->second.blocks) == prev->second.newest &&
                s.books.in_sync(cpu_holder, prev->second.blocks)) {
                if (prev->second.data.size() == 1024 || (psm != GS_PSMT8 && psm != GS_PSMT8H)) {
                    palette = prev->second.data;
                }
            }
        }
    }
    if (palette.empty()) {
        s.stats.palette_bytes += (psm == GS_PSMT8 || psm == GS_PSMT8H ? 256 : 16) *
                                 (cpsm == GS_PSMCT32 || cpsm == GS_PSMCT24 ? 4 : 2);
    }
    static const char *trace = std::getenv("STA_GIF_TRACE");
    if (trace && std::strtoull(trace, nullptr, 10) == s.vblank) {
        std::fprintf(stderr, "[scene CLUT] tex0 %llx cbp %u\n", (unsigned long long)tex0, cbp);
    }
    s.mem.load_clut(tex0, texclut, palette);
    std::span<const uint16_t> clut = s.mem.clut();
    s.clut_hash = hash_bytes(std::span<const uint8_t>(reinterpret_cast<const uint8_t *>(clut.data()), clut.size() * 2),
                             0xC1u);
}

// An interpolated picture may be due immediately after loading. Keep only identities for the
// inputs to the last picture. Reuse the restored game's converted blocks
// and texture slots, rebuilding GPU resources in the next ordinary scene.
bool Builder::frame_resources(PortStateIo *io, Scene &frame) {
    State &s = *s_;
    const auto *assets = io->loading ? io->scene_assets : nullptr;
    bool ready = !io->loading || assets;
    std::unordered_map<uint64_t, const PortModelBatchVertices *> blocks;
    std::unordered_map<uint64_t, std::shared_ptr<ModelGeometry>> converted;
    std::unordered_map<uint64_t, const PortModelTexture *> textures;
    if (io->loading && assets) {
        for (size_t i = 0; i < assets->block_count; ++i) {
            const auto &v = assets->blocks[i];
            auto [entry, inserted] = blocks.emplace(v.key, &v);
            // Identical packed bytes can have different morph layouts.
            // Never guess which converted stream an old draw meant.
            if (!inserted && entry->second && entry->second->vertices != v.vertices) entry->second = nullptr;
        }
        for (size_t i = 0; i < assets->image_count; ++i) {
            const auto *t = assets->images[i];
            if (t) textures.emplace(t->key, t);
        }
    }
    for (size_t i = 0; i < frame.model_draws.size(); ++i) {
        uint64_t key = io->loading ? 0 : frame.model_geometry[i]->key;
        PORT_STATE(io, key);
        if (!io->loading || !ready) continue;
        auto &geometry = converted[key];
        if (!geometry) {
            geometry = std::make_shared<ModelGeometry>();
            geometry->key = key;
            if (model_made_by_shader(frame.model_draws[i].pass)) {
                geometry->vertices.resize(model_shader_vertices(frame.model_draws[i].pass));
            } else if (auto found = blocks.find(key); found != blocks.end() && found->second) {
                const auto &v = *found->second;
                geometry->vertices.assign(v.vertices, v.vertices + v.count);
                if (v.target_count) {
                    geometry->targets.resize(v.target_count);
                    std::memcpy(geometry->targets.data(), v.morph_targets, v.target_count * sizeof(*v.morph_targets));
                }
            } else {
                ready = false;
                continue;
            }
        }
        frame.model_geometry.push_back(geometry);
    }

    // Derive the set of required images from draw order on both sides.
    // The numbered GPU handles are local to this fresh builder.
    std::unordered_map<uint32_t, TextureKey> by_id;
    if (!io->loading) {
        for (const auto &[key, image] : s.file_images) by_id.emplace(image.id, key);
    }
    std::unordered_map<uint32_t, TextureKey> needed;
    for (const auto &d : frame.draws) {
        if (d.source != TextureSource::texture || needed.contains(d.texture)) continue;
        TextureKey key{};
        if (!io->loading && by_id.contains(d.texture)) key = by_id.at(d.texture);
        PORT_STATE(io, key);
        needed.emplace(d.texture, key);
        if (io->loading && !textures.contains(key.tex0)) ready = false;
    }
    uint32_t count = 0;
    if (!io->loading) {
        for (const auto &surface : s.surfaces) count += surface.id != no_surface;
    }
    PORT_STATE(io, count);
    if (count > surfaces_most) return false;
    if (!io->loading) {
        for (auto &surface : s.surfaces) {
            if (surface.id == no_surface) continue;
            PORT_STATE(io, surface.id);
            PORT_STATE(io, surface.desc);
        }
        return true;
    }
    std::vector<Surface> surfaces(count);
    for (auto &surface : surfaces) {
        PORT_STATE(io, surface.id);
        PORT_STATE(io, surface.desc);
    }
    if (!ready) return false;
    s.surfaces = std::move(surfaces);
    for (auto &surface : s.surfaces) {
        s.next_surface_id = std::max(s.next_surface_id, surface.id + 1);
        s.scene.surfaces_made.emplace_back(surface.id, surface.desc);
    }
    for (const auto &[id, key] : needed) {
        const auto &t = *textures.at(key.tex0);
        const bool generated = t.kind == PORT_TEXTURE_ANIMATED || t.kind == PORT_TEXTURE_LIGHT_MAP;
        s.file_images.emplace(key, State::FileImage{id, s.vblank, generated ? 8 : texture_keep_vblanks});
        s.next_texture_id = std::max(s.next_texture_id, id + 1);
        s.add_image(id, t.width, t.height, {t.rgba, size_t(t.width) * t.height}, static_cast<uint32_t>(key.texa), {});
    }
    for (const auto &motion : frame.model_motion) {
        PortModelState inputs{&motion.record, motion.camera, &motion.view, &motion.fog, &motion.waves,
                              motion.point_lights};
        frame.model_setups.push_back(port_model_setup(&inputs));
    }
    return true;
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
        s.palette_uploads.clear();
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
    for (auto it = s.file_images.begin(); it != s.file_images.end();) {
        if (s.vblank - it->second.used > it->second.keep) {
            s.scene.textures_dropped.push_back(it->second.id);
            it = s.file_images.erase(it);
        } else {
            ++it;
        }
    }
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
