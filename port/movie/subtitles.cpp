// English subtitles by Mord of Swoonlight, timed to the original 640 x 448 movies.
// Keep the Japanese lettering in the prologue and place the English below it.
#include "subtitles.h"
#include "ui_assets.hpp"

#include <algorithm>
#include <cstring>
#include <new>
#include <string_view>

#include <ft2build.h>
#include FT_FREETYPE_H

namespace {
struct Cue {
    unsigned begin, end; // Display order, starting at zero. The end is exclusive.
    const char *text;
};

constexpr Cue opening[] = {
    {60, 330, "Deep in the dim forest, a young man was led by an old\nwoodland guide to a small deserted shrine in ruin."},
    {330, 570, "Darkness seeped from the abysmal entrance,\nsurrounded by the crumbling ruins of the shrine."},
    {570, 750, "The old guide bowed in reverence as the young man cautiously ventured in."},
    {750, 990, "And once again, a human was swallowed by darkness."},
};
constexpr Cue prologue[] = {
    {90, 240, "Long ago, a mighty kingdom flourished beyond this forest."},
    {240, 480, "Legend tells of a king who ruled this kingdom\nwith a mighty spear at his side,"},
    {480, 720, "and a mysterious power derived from a secret ceremony."},
    {720, 960, "With the power of the spear, the king brought\npeace to the neighboring kingdoms,"},
    {960, 1200, "and unprecedented prosperity to his own, but\nnot a soul knew of the secret ceremony."},
    {1200, 1500, "Innumerable years have since passed, and the name of\nthe spear king now fades, even from its own legend."},
    {1500, 1800, "But a young man, led by an old woodland guide, would\nsoon cross over into this legendary kingdom."},
};

constexpr int width = 640, height = 448, band = 52;

template<size_t N>
const Cue *at(const Cue (&cues)[N], unsigned picture) {
    for (const auto &cue : cues) {
        if (picture >= cue.begin && picture < cue.end) return &cue;
    }
    return nullptr;
}
} // namespace

struct MovieSubtitles {
    bool intro;
    FT_Library library;
    FT_Face face;
    const Cue *last;
    uint8_t ink[band][width];
    uint8_t edge[band][width];
};

MovieSubtitles *movie_subtitles_open(const char *path) {
    std::string_view name(path);
    name = name.substr(name.find_last_of("/\\") + 1);
    name = name.substr(0, name.find(';'));
    if (name != "OPENING.PSS" && name != "PROLOGUE.PSS") return nullptr;
    auto *s = new (std::nothrow) MovieSubtitles{};
    const UiAsset *font = ui_asset("fonts/BarlowSemiCondensed-SemiBold.ttf");
    if (!s || !font || FT_Init_FreeType(&s->library) ||
        FT_New_Memory_Face(s->library, font->data, static_cast<FT_Long>(font->size), 0, &s->face)) {
        movie_subtitles_close(s);
        return nullptr;
    }
    s->intro = name == "OPENING.PSS";
    return s;
}

void movie_subtitles_close(MovieSubtitles *s) {
    if (!s) return;
    if (s->face) FT_Done_Face(s->face);
    if (s->library) FT_Done_FreeType(s->library);
    delete s;
}

namespace {
int measure(FT_Face face, std::string_view line) {
    int pixels = 0;
    for (unsigned char ch : line) {
        if (!FT_Load_Char(face, ch, FT_LOAD_DEFAULT)) pixels += int(face->glyph->advance.x >> 6);
    }
    return pixels;
}

void line_at(MovieSubtitles &s, std::string_view line, int baseline) {
    int x = (width - measure(s.face, line)) / 2;
    for (unsigned char ch : line) {
        if (FT_Load_Char(s.face, ch, FT_LOAD_RENDER)) continue;
        const FT_GlyphSlot glyph = s.face->glyph;
        const FT_Bitmap &bitmap = glyph->bitmap;
        for (int i = 0; i < int(bitmap.rows); ++i) {
            int row = baseline - glyph->bitmap_top + i;
            if (row < 1 || row >= band - 1) continue;
            for (int j = 0; j < int(bitmap.width); ++j) {
                int col = x + glyph->bitmap_left + j;
                if (col < 1 || col >= width - 1) continue;
                uint8_t alpha = bitmap.buffer[i * bitmap.pitch + j];
                s.ink[row][col] = std::max(s.ink[row][col], alpha);
                for (int y = row - 1; y <= row + 1; ++y) {
                    for (int u = col - 1; u <= col + 1; ++u) {
                        s.edge[y][u] = std::max(s.edge[y][u], alpha);
                    }
                }
            }
        }
        x += int(glyph->advance.x >> 6);
    }
}

// Shape each caption once. Reading pictures out of order also works after a language switch.
void prepare(MovieSubtitles &s, const Cue &cue) {
    std::memset(s.ink, 0, sizeof(s.ink));
    std::memset(s.edge, 0, sizeof(s.edge));
    std::string_view text(cue.text);
    size_t split = text.find('\n');
    auto first = text.substr(0, split);
    auto second = split == text.npos ? std::string_view{} : text.substr(split + 1);
    int size = 20;
    for (; size >= 12; --size) {
        if (FT_Set_Pixel_Sizes(s.face, 0, unsigned(size))) return;
        if (std::max(measure(s.face, first), measure(s.face, second)) <= width - 32) break;
    }
    line_at(s, first, second.empty() ? 31 : 20);
    if (!second.empty()) line_at(s, second, 41);
}
} // namespace

void movie_subtitles_draw(MovieSubtitles *s, unsigned picture, uint8_t *rgba, int w, int h) {
    if (!s || w != width || h != height) return;
    const Cue *cue = s->intro ? at(opening, picture) : at(prologue, picture);
    if (!cue) return;
    if (s->last != cue) {
        prepare(*s, *cue);
        s->last = cue;
    }
    for (int y = 0; y < band; ++y) {
        uint8_t *pixel = rgba + (height - band + y) * width * 4;
        for (int x = 0; x < width; ++x, pixel += 4) {
            int edge = s->edge[y][x];
            if (!edge) continue;
            int ink = s->ink[y][x];
            pixel[0] = uint8_t(pixel[0] * (255 - edge) / 255 + ink);
            pixel[1] = uint8_t(pixel[1] * (255 - edge) / 255 + ink * 235 / 255);
            pixel[2] = uint8_t(pixel[2] * (255 - edge) / 255 + ink * 54 / 255);
        }
    }
}
