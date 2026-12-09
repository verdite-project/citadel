// The overlays over the game's picture (port/include/port/overlay.h): RmlUi on the window's SDL_Renderer, as
// Holyland's launcher draws its pages (launcher/window.cpp). One context holds the profiler's document and the
// notice's; each present, while either shows, the context is laid out and recorded (ui_render.hpp) and the recording
// drawn as triangles with SDL_RenderGeometryRaw. Nothing is laid out or drawn while neither shows.
//
// The game's thread only.
#include <SDL3/SDL.h>

#include <RmlUi/Core.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "automap_view.hpp"
#include "key_glyphs.hpp"
#include "player_menu.hpp"
#include "profiler_charts.hpp"
#include "profiler_overlay.hpp"
#include "stats_overlay.hpp"
#include "ui_frame.hpp"
#include "ui_render.hpp"
#include "ui_ties.hpp"

extern "C" {
#include "port/automap.h"
#include "port/overlay.h"
#include "port/platform.h"
}

namespace {

// The profiler is laid out for 1260 x 780 dp (profiler.rcss): the dp fitted to the window, never below 0.4 pixels
const float LAYOUT_WIDTH_DP = 1260.0f, LAYOUT_HEIGHT_DP = 780.0f, LEAST_DP = 0.4f;

// Text as RML: its markup escaped, '\n' a line break
std::string notice_rml(std::string_view text) {
    std::string out;
    for (char c : text) {
        switch (c) {
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '&': out += "&amp;"; break;
        case '"': out += "&quot;"; break;
        case '\n': out += "<br/>"; break;
        default: out += c; break;
        }
    }
    return out;
}

// The overlays' images: the keys' pictures (key_glyphs.hpp)
class KeyPictures final : public ui::ImageSource {
  public:
    bool has(const std::string &source) const override { return ui::is_key_glyph_source(source); }
    std::optional<ui::TextureUpload> load(const std::string &source) const override {
        return ui::load_key_glyph(source);
    }
};

class Overlays {
public:
    // false when RmlUi, its context or its documents did not start (said on stderr)
    bool start(SDL_Window *window, SDL_Renderer *renderer);
    ~Overlays();

    bool event(const SDL_Event &event) {
        if (profiler_.event(event)) {
            return true;
        }
        if (!menu_.shown()) {
            menu_for_tools_ = false;
        }
        return menu_.event(event);
    }
    ui::PlayerMenu &menu() {
        return menu_;
    }
    // (the menu opened for --debug-at's pictures: the game goes on)
    void show_menu_for_tools(const char *tab_id) {
        if (menu_.shown()) {
            menu_.close();
            return;
        }
        menu_.open(tab_id);
        menu_for_tools_ = true;
    }
    // (the setup opened for --debug-at's pictures: the game goes on)
    void show_setup_for_tools() {
        menu_.run_setup();
        menu_for_tools_ = true;
    }
    bool holds_game() const {
        return (menu_.shown() && !menu_for_tools_ && (port_options.pause_when_open || menu_.in_setup())) ||
               port_automap_holds_game();
    }
    bool press(char key) {
        return profiler_.press(key);
    }
    ui::ProfilerOverlay &profiler() {
        return profiler_;
    }
    void notice(const char *text, double seconds);
    void draw();
    void draw_again();

private:
    bool notice_showing();
    void draw_frame(const ui::Frame &frame);
    void draw_triangles(const ui::Frame &frame);

    SDL_Window *window_ = nullptr;
    SDL_Renderer *renderer_ = nullptr;
    ui::SystemTies system_;
    ui::AssetFiles files_;
    ui::Recorder recorder_;
    KeyPictures key_pictures_;
    bool rml_started_ = false;
    Rml::Context *context_ = nullptr;
    ui::ProfilerOverlay profiler_;
    ui::PlayerMenu menu_;
    ui::StatsOverlay stats_;
    ui::AutomapView automap_;
    bool menu_for_tools_ = false;
    Rml::ElementDocument *notice_document_ = nullptr;
    std::string notice_text_;
    double notice_until_ = 0.0; // (port_wall_seconds)
    bool notice_shown_ = false;
    bool drew_ = false; // (draw_again) the last draw drew a frame
    std::unordered_map<ui::TextureId, SDL_Texture *> textures_;
    std::vector<float> xy_, uv_;
    std::vector<SDL_FColor> colours_;
};

bool Overlays::start(SDL_Window *window, SDL_Renderer *renderer) {
    window_ = window;
    renderer_ = renderer;
    Rml::SetSystemInterface(&system_);
    Rml::SetFileInterface(&files_);
    recorder_.set_images(&key_pictures_);
    Rml::SetRenderInterface(&recorder_);
    if (!Rml::Initialise()) {
        std::fprintf(stderr, "[ui] RmlUi did not start: no overlays\n");
        return false;
    }
    rml_started_ = true;
    ui::register_profiler_charts();
    ui::register_automap_element();
    context_ = Rml::CreateContext("overlays", Rml::Vector2i(1280, 720));
    if (context_ == nullptr || !ui::load_fonts()) {
        std::fprintf(stderr, "[ui] RmlUi's context or font did not load: no overlays\n");
        return false;
    }
    if (!menu_.load(*context_)) {
        std::fprintf(stderr, "[ui] no player menu (F1)\n");
    }
    if (!automap_.load(*context_)) {
        std::fprintf(stderr, "[ui] no automap\n");
    }
    if (!stats_.load(*context_)) {
        std::fprintf(stderr, "[ui] no extended stats' panel\n");
    }
    if (!profiler_.load(*context_)) {
        std::fprintf(stderr, "[ui] no profiler (Shift+P)\n");
    }
    notice_document_ = context_->LoadDocument("notice.rml");
    if (notice_document_ == nullptr) {
        std::fprintf(stderr, "[ui] the notice's document did not load: notices are only logged\n");
    }
    return true;
}

Overlays::~Overlays() {
    if (rml_started_) {
        Rml::Shutdown(); // (its textures' releases go to the recorder: all of the SDL ones go below)
    }
    for (auto &[id, texture] : textures_) {
        SDL_DestroyTexture(texture);
    }
}

void Overlays::notice(const char *text, double seconds) {
    notice_text_ = text != nullptr ? text : "";
    notice_until_ = port_wall_seconds() + seconds;
    if (notice_document_ != nullptr) {
        if (Rml::Element *element = notice_document_->GetElementById("text")) {
            element->SetInnerRML(notice_rml(notice_text_));
        }
    }
}

bool Overlays::notice_showing() {
    bool showing = notice_document_ != nullptr && !notice_text_.empty() && port_wall_seconds() < notice_until_;
    if (showing != notice_shown_) {
        notice_shown_ = showing;
        if (showing) {
            notice_document_->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
        } else {
            notice_document_->Hide();
        }
    }
    return showing;
}

void Overlays::draw() {
    bool notice_now = notice_showing();
    drew_ = false;
    stats_.update(); // (whether it shows: read before the context is laid out)
    automap_.update();
    const bool hint_now = menu_.update_hint();
    if (!profiler_.shown() && !menu_.shown() && !stats_.shown() && !automap_.shown() && !notice_now && !hint_now) {
        return;
    }
    int width = 0, height = 0;
    if (!SDL_GetCurrentRenderOutputSize(renderer_, &width, &height) || width <= 0 || height <= 0) {
        return; // (minimised)
    }
    drew_ = true;
    float dp = std::max(std::min(float(width) / LAYOUT_WIDTH_DP, float(height) / LAYOUT_HEIGHT_DP), LEAST_DP);
    recorder_.begin_frame(width, height);
    context_->SetDimensions(Rml::Vector2i(width, height));
    context_->SetDensityIndependentPixelRatio(dp);
    profiler_.update();
    menu_.update();
    if (notice_now) {
        notice_document_->PullToFront(); // (over the profiler)
    }
    context_->Update();
    context_->Render();
    recorder_.end_frame();
    draw_frame(recorder_.frame());
}

// The last frame drawn again (its textures already made, none let go)
void Overlays::draw_again() {
    if (drew_) {
        draw_triangles(recorder_.frame());
    }
}

// The recorded frame (ui_frame.hpp) on SDL's renderer, in its output's pixels: its new textures made, its triangles
// drawn (colours and textures premultiplied), its textures no longer used let go. launcher/window.cpp's, over the
// picture instead of a cleared window.
void Overlays::draw_frame(const ui::Frame &frame) {
    for (const ui::TextureUpload &upload : frame.uploads) {
        SDL_Texture *texture = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC,
                                                 upload.width, upload.height);
        if (texture == nullptr || !SDL_UpdateTexture(texture, nullptr, upload.rgba.data(), upload.width * 4) ||
            !SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND_PREMULTIPLIED) ||
            !SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_LINEAR)) {
            port_log("overlay: a texture: %s", SDL_GetError());
            if (texture != nullptr) {
                SDL_DestroyTexture(texture);
            }
            continue;
        }
        textures_[upload.id] = texture;
    }
    draw_triangles(frame);
    for (ui::TextureId id : frame.releases) {
        auto found = textures_.find(id);
        if (found != textures_.end()) {
            SDL_DestroyTexture(found->second);
            textures_.erase(found);
        }
    }
}

// The frame's triangles, its textures made
void Overlays::draw_triangles(const ui::Frame &frame) {
    if (!SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND_PREMULTIPLIED)) {
        port_log("overlay: %s", SDL_GetError());
    }
    for (const ui::Draw &draw : frame.draws) {
        SDL_Texture *texture = nullptr;
        if (draw.texture != 0) {
            auto found = textures_.find(draw.texture);
            if (found == textures_.end()) {
                continue;
            }
            texture = found->second;
        }
        if (draw.index_count == 0 || size_t(draw.first_index) + draw.index_count > frame.indices.size()) {
            continue;
        }
        // the draw's vertices: those its indices reach, from vertex_offset (indices are relative to it)
        uint32_t highest = 0;
        for (uint32_t i = 0; i < draw.index_count; i++) {
            highest = std::max(highest, frame.indices[draw.first_index + i]);
        }
        size_t count = size_t(highest) + 1;
        if (draw.vertex_offset + count > frame.vertices.size()) {
            continue;
        }
        xy_.resize(count * 2);
        colours_.resize(count);
        uv_.resize(count * 2);
        for (size_t i = 0; i < count; i++) {
            const ui::Vertex &v = frame.vertices[draw.vertex_offset + i];
            xy_[i * 2] = v.x + draw.translate_x;
            xy_[i * 2 + 1] = v.y + draw.translate_y;
            colours_[i] = SDL_FColor{float(v.r) / 255.0f, float(v.g) / 255.0f, float(v.b) / 255.0f, float(v.a) / 255.0f};
            uv_[i * 2] = v.u;
            uv_[i * 2 + 1] = v.v;
        }
        SDL_Rect clip{draw.clip.x, draw.clip.y, draw.clip.width, draw.clip.height};
        if (!SDL_SetRenderClipRect(renderer_, draw.clipped ? &clip : nullptr) ||
            !SDL_RenderGeometryRaw(renderer_, texture, xy_.data(), sizeof(float) * 2, colours_.data(),
                                   sizeof(SDL_FColor), uv_.data(), sizeof(float) * 2, int(count),
                                   &frame.indices[draw.first_index], int(draw.index_count), sizeof(uint32_t))) {
            port_log("overlay: drawing: %s", SDL_GetError());
        }
    }
    if (!SDL_SetRenderClipRect(renderer_, nullptr) || !SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_NONE)) {
        port_log("overlay: %s", SDL_GetError());
    }
}

std::unique_ptr<Overlays> overlays;

} // namespace

extern "C" int port_overlay_init(void *sdl_window, void *sdl_renderer) {
    auto made = std::make_unique<Overlays>();
    if (!made->start(static_cast<SDL_Window *>(sdl_window), static_cast<SDL_Renderer *>(sdl_renderer))) {
        return -1;
    }
    overlays = std::move(made);
    return 0;
}

extern "C" void port_overlay_shutdown(void) {
    overlays.reset();
}

extern "C" int port_overlay_event(const void *sdl_event) {
    return overlays != nullptr && overlays->event(*static_cast<const SDL_Event *>(sdl_event));
}

extern "C" void port_overlay_draw(void) {
    if (overlays != nullptr) {
        overlays->draw();
    }
}

extern "C" void port_overlay_draw_again(void) {
    if (overlays != nullptr) {
        overlays->draw_again();
    }
}

extern "C" void port_overlay_notice(const char *text, double seconds) {
    port_log("%s", text != nullptr ? text : "");
    if (overlays != nullptr) {
        overlays->notice(text, seconds);
    }
}

extern "C" int port_overlay_holds_input(void) {
    return overlays != nullptr && overlays->menu().shown();
}

extern "C" int port_overlay_holds_game(void) {
    return overlays != nullptr && overlays->holds_game();
}

extern "C" void port_overlay_menu_show(const char *tab_id) {
    if (overlays == nullptr) {
        port_log("menu: no player menu without a window");
        return;
    }
    overlays->show_menu_for_tools(tab_id);
}

extern "C" void port_overlay_menu_setup(void) {
    if (overlays == nullptr) {
        port_log("menu: no setup without a window");
        return;
    }
    overlays->show_setup_for_tools();
}

extern "C" void port_overlay_menu_press(const char *input) {
    if (overlays == nullptr || !overlays->menu().press(input != nullptr ? input : "")) {
        port_log("menu: %s not taken (the menu is not open, or no such input)", input != nullptr ? input : "");
    }
}

extern "C" int port_overlay_profiler_shown(void) {
    return overlays != nullptr && overlays->profiler().shown();
}

extern "C" void port_overlay_profiler_show(int shown) {
    if (overlays != nullptr) {
        overlays->profiler().show(shown != 0);
    }
}

extern "C" void port_overlay_profiler_key(char key) {
    if (overlays == nullptr || !overlays->press(key)) {
        port_log("profiler: Shift+%c not taken (the profiler is not shown, or there is no window)", key);
    }
}
