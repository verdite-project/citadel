// The overlays as the GPU drew them against what was recorded (overlay_check.hpp)
#include "overlay_check.hpp"

#include <algorithm>
#include <cstring>

namespace ui {
namespace {

constexpr size_t KEPT = 48; // pictures between two readings (a reading waits for the GPU: the pictures after it start
                            // with none waiting)

SDL_Texture *target(SDL_Renderer *renderer, int width, int height) {
    return SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, width, height);
}

void draw_into(SDL_Renderer *renderer, SDL_Texture *texture, const Frame &frame, const OverlayCheck::DrawFrame &draw) {
    if (!SDL_SetRenderTarget(renderer, texture) || !SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0) ||
        !SDL_RenderClear(renderer)) {
        std::fprintf(stderr, "[ui] the overlays' check: %s\n", SDL_GetError());
    }
    draw(frame);
}

struct Bounds {
    int x0, y0, x1, y1;
};

// where a draw's triangles reach
Bounds bounds_of(const Frame &frame, const Draw &draw) {
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    for (uint32_t i = 0; i < draw.index_count; i++) {
        const Vertex &v = frame.vertices[draw.vertex_offset + frame.indices[draw.first_index + i]];
        x0 = std::min(x0, v.x), y0 = std::min(y0, v.y), x1 = std::max(x1, v.x), y1 = std::max(y1, v.y);
    }
    return {std::max(0, int(x0 + draw.translate_x) - 1), std::max(0, int(y0 + draw.translate_y) - 1),
            std::min(frame.width, int(x1 + draw.translate_x) + 2), std::min(frame.height, int(y1 + draw.translate_y) + 2)};
}

// everything that places a text draw's letters
uint64_t hash_of(const Frame &frame, const Draw &draw) {
    uint64_t hash = 14695981039346656037u;
    const auto mix = [&hash](const void *data, size_t size) {
        for (size_t i = 0; i < size; i++) {
            hash = (hash ^ static_cast<const unsigned char *>(data)[i]) * 1099511628211u;
        }
    };
    for (uint32_t i = 0; i < draw.index_count; i++) {
        mix(&frame.vertices[draw.vertex_offset + frame.indices[draw.first_index + i]], sizeof(Vertex));
    }
    mix(&draw.texture, sizeof(draw.texture));
    mix(&draw.translate_x, sizeof(float));
    mix(&draw.translate_y, sizeof(float));
    return hash;
}

} // namespace

OverlayCheck::OverlayCheck() {
    const char *path = SDL_getenv("STA_OVERLAY_CHECK");
    file_ = path != nullptr ? std::fopen(path, "w") : nullptr;
}

OverlayCheck::~OverlayCheck() { // (the textures go with the renderer)
    if (file_ != nullptr) {
        std::fclose(file_);
    }
}

void OverlayCheck::picture(SDL_Renderer *renderer, const Frame &frame, bool again, double now_s, const DrawFrame &draw) {
    kept_.resize(KEPT);
    Kept &kept = kept_[count_++];
    if (kept.texture == nullptr || kept.texture->w != frame.width || kept.texture->h != frame.height) {
        SDL_DestroyTexture(kept.texture);
        kept.texture = target(renderer, frame.width, frame.height);
    }
    kept.frame.width = frame.width, kept.frame.height = frame.height;
    kept.frame.vertices = frame.vertices;
    kept.frame.indices = frame.indices;
    kept.frame.draws = frame.draws;
    kept.again = again;
    kept.at_s = now_s;
    draw_into(renderer, kept.texture, frame, draw);
    SDL_SetRenderTarget(renderer, nullptr);
    if (count_ == KEPT) {
        compare(renderer, draw);
        count_ = 0;
    }
}

void OverlayCheck::compare(SDL_Renderer *renderer, const DrawFrame &draw) {
    // the text's own places, as the GPU left them (a reading waits for the GPU, and is slow: no more than that)
    struct Text {
        const Draw *draw;
        SDL_Rect at;
        SDL_Surface *drawn;
    };
    std::vector<std::vector<Text>> texts(kept_.size());
    const auto read = [&](const SDL_Rect &at) {
        SDL_Surface *got = SDL_RenderReadPixels(renderer, &at);
        SDL_Surface *rgba = got != nullptr ? SDL_ConvertSurface(got, SDL_PIXELFORMAT_RGBA32) : nullptr;
        SDL_DestroySurface(got);
        return rgba;
    };
    for (size_t n = 0; n < kept_.size(); n++) {
        SDL_SetRenderTarget(renderer, kept_[n].texture);
        for (const Draw &d : kept_[n].frame.draws) {
            const Bounds b = bounds_of(kept_[n].frame, d);
            if (d.texture != 0 && b.x1 > b.x0 && b.y1 > b.y0) {
                const SDL_Rect at{b.x0, b.y0, b.x1 - b.x0, b.y1 - b.y0};
                texts[n].push_back({&d, at, read(at)});
            }
        }
    }
    for (size_t n = 0; n < kept_.size(); n++) {
        const Kept &kept = kept_[n];
        const Frame &frame = kept.frame;
        long letters = 0, wrong = 0;
        size_t before_text = 0, fresh = 0;
        for (const Draw &d : frame.draws) {
            if (d.texture != 0) {
                break;
            }
            before_text += d.index_count / 3;
        }
        draw_into(renderer, kept.texture, frame, draw);
        std::vector<uint64_t> text_now;
        for (Text &text : texts[n]) {
            text_now.push_back(hash_of(frame, *text.draw));
            fresh += std::find(text_before_.begin(), text_before_.end(), text_now.back()) == text_before_.end();
            SDL_Surface *right = read(text.at);
            if (right != nullptr && text.drawn != nullptr) {
                // the letters' solid middles: the text's colour, whatever is under them
                const Vertex &v = frame.vertices[text.draw->vertex_offset + frame.indices[text.draw->first_index]];
                const uint8_t colour[4] = {v.r, v.g, v.b, 255};
                for (int y = 0; y < right->h; y++) {
                    for (int x = 0; x < right->w; x++) {
                        const size_t at = size_t(y) * size_t(right->pitch) + size_t(x) * 4;
                        if (std::memcmp(static_cast<const char *>(right->pixels) + at, colour, 4) == 0) {
                            letters++;
                            wrong += std::memcmp(static_cast<const char *>(text.drawn->pixels) + at, colour, 4) != 0;
                        }
                    }
                }
                if (const char *folder = SDL_getenv("STA_OVERLAY_CHECK_PICTURES"); folder != nullptr && wrong > 0) {
                    char path[512];
                    for (SDL_Surface *s : {text.drawn, right}) {
                        std::snprintf(path, sizeof(path), "%s/%06llu_%d_%s.bmp", folder,
                                      static_cast<unsigned long long>(number_), int(&text - texts[n].data()),
                                      s == right ? "right" : "drawn");
                        SDL_SaveBMP(s, path);
                    }
                }
            }
            SDL_DestroySurface(right);
            SDL_DestroySurface(text.drawn);
        }
        text_before_ = std::move(text_now);
        std::fprintf(file_, "%llu %.4f %d %ld %ld %zu %zu %zu\n", static_cast<unsigned long long>(number_++), kept.at_s,
                     kept.again ? 1 : 0, letters, wrong, texts[n].size(), fresh, before_text);
    }
    std::fflush(file_);
    SDL_SetRenderTarget(renderer, nullptr);
}

} // namespace ui
