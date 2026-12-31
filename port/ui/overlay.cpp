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
#include "overlay_check.hpp"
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
        if (menu_.event(event)) {
            if (menu_.shown() && port_automap_holds_game()) {
                port_automap_set_full_open(0); // (the menu opened over the map: in its place)
            }
            return true;
        }
        return automap_.event(event);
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
    bool press_automap(const char *input) {
        return automap_.press(input);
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
    void draw_picture(const ui::Frame &frame, bool again);
    void draw_triangles(const ui::Frame &frame);
    void draw_texture(const ui::TextureDrawing &drawing);
    void put(const ui::Vertex *vertices, size_t count, const uint32_t *indices, size_t index_count, float x, float y,
             SDL_Texture *texture);
    void log_picture(double began_s, bool again);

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
    ui::OverlayCheck check_;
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
    ui::register_automap_elements(recorder_);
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
    const double began_s = port_wall_seconds();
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
    automap_.follow(recorder_.frame_to_move());
    recorder_.end_frame();
    draw_frame(recorder_.frame());
    log_picture(began_s, false);
}

// The last frame drawn again (its textures already made, none let go), the automap moved on
void Overlays::draw_again() {
    const double began_s = port_wall_seconds();
    if (drew_) {
        automap_.follow(recorder_.frame_to_move());
        draw_picture(recorder_.frame(), true);
        log_picture(began_s, true);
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
    for (const ui::TextureDrawing &drawing : frame.drawings) {
        draw_texture(drawing);
    }
    draw_picture(frame, false);
    if (check_.on()) {
        return; // (it draws the frame again later)
    }
    for (ui::TextureId id : frame.releases) {
        auto found = textures_.find(id);
        if (found != textures_.end()) {
            SDL_DestroyTexture(found->second);
            textures_.erase(found);
        }
    }
}

void Overlays::draw_picture(const ui::Frame &frame, bool again) {
    if (check_.on()) {
        check_.picture(renderer_, frame, again, port_wall_seconds(), [this](const ui::Frame &f) { draw_triangles(f); });
    } else {
        draw_triangles(frame);
    }
}

// A texture made by drawing, or drawn on (the window drawn on again after it)
void Overlays::draw_texture(const ui::TextureDrawing &drawing) {
    const auto found = textures_.find(drawing.id);
    const bool made = found == textures_.end();
    SDL_Texture *texture = made ? SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET,
                                                    drawing.width, drawing.height)
                                : found->second;
    if (texture == nullptr || !SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND_PREMULTIPLIED) ||
        !SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_LINEAR) || !SDL_SetRenderTarget(renderer_, texture)) {
        port_log("overlay: a drawn texture, %dx%d: %s", drawing.width, drawing.height, SDL_GetError());
        if (made) {
            SDL_DestroyTexture(texture);
        }
        return;
    }
    if ((made && (!SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 0) || !SDL_RenderClear(renderer_))) ||
        !SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND_PREMULTIPLIED)) {
        port_log("overlay: %s", SDL_GetError());
    }
    put(drawing.vertices.data(), drawing.vertices.size(), drawing.indices.data(), drawing.indices.size(), 0, 0, nullptr);
    if (!SDL_SetRenderTarget(renderer_, nullptr)) {
        port_log("overlay: %s", SDL_GetError());
    }
    textures_[drawing.id] = texture;
}

// Triangles moved by (x, y)
void Overlays::put(const ui::Vertex *vertices, size_t count, const uint32_t *indices, size_t index_count, float x,
                   float y, SDL_Texture *texture) {
    xy_.resize(count * 2);
    colours_.resize(count);
    uv_.resize(count * 2);
    for (size_t i = 0; i < count; i++) {
        const ui::Vertex &v = vertices[i];
        xy_[i * 2] = v.x + x;
        xy_[i * 2 + 1] = v.y + y;
        colours_[i] = SDL_FColor{float(v.r) * (1.0f / 255.0f), float(v.g) * (1.0f / 255.0f), float(v.b) * (1.0f / 255.0f),
                                 float(v.a) * (1.0f / 255.0f)};
        uv_[i * 2] = v.u;
        uv_[i * 2 + 1] = v.v;
    }
    if (index_count != 0 &&
        !SDL_RenderGeometryRaw(renderer_, texture, xy_.data(), sizeof(float) * 2, colours_.data(), sizeof(SDL_FColor),
                               texture != nullptr ? uv_.data() : nullptr, sizeof(float) * 2, int(count), indices,
                               int(index_count), sizeof(uint32_t))) {
        port_log("overlay: drawing: %s", SDL_GetError());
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
        SDL_Rect clip{draw.clip.x, draw.clip.y, draw.clip.width, draw.clip.height};
        if (!SDL_SetRenderClipRect(renderer_, draw.clipped ? &clip : nullptr)) {
            port_log("overlay: %s", SDL_GetError());
        }
        put(&frame.vertices[draw.vertex_offset], count, &frame.indices[draw.first_index], draw.index_count,
            draw.translate_x, draw.translate_y, texture);
    }
    if (!SDL_SetRenderClipRect(renderer_, nullptr) || !SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_NONE)) {
        port_log("overlay: %s", SDL_GetError());
    }
}

// (developers) STA_OVERLAY_LOG=FILE: a line for each picture the overlays were asked to draw: when, 0 its own or 1 drawn
// again, what they took of the thread in microseconds, and a number that changes with anything drawn (how many of the
// pictures the automap really moved in: docs/AUTOMAP.md's measurements)
class PictureLog {
  public:
    PictureLog() {
        const char *path = SDL_getenv("STA_OVERLAY_LOG");
        file_ = path != nullptr ? std::fopen(path, "w") : nullptr;
    }
    ~PictureLog() {
        if (file_ != nullptr) {
            std::fclose(file_);
        }
    }
    bool on() const { return file_ != nullptr; }
    void add(double began_s, double ended_s, bool again, const ui::Frame &frame) {
        uint64_t hash = 14695981039346656037u;
        const auto mix = [&hash](const void *data, size_t size) {
            for (size_t i = 0; i < size; i++) {
                hash = (hash ^ static_cast<const unsigned char *>(data)[i]) * 1099511628211u;
            }
        };
        mix(frame.vertices.data(), frame.vertices.size() * sizeof(ui::Vertex));
        for (const ui::Draw &draw : frame.draws) {
            mix(&draw.translate_x, sizeof(float));
            mix(&draw.translate_y, sizeof(float));
        }
        std::fprintf(file_, "%.6f %d %.1f %016llx\n", began_s, again ? 1 : 0, (ended_s - began_s) * 1e6,
                     static_cast<unsigned long long>(hash));
    }

  private:
    std::FILE *file_;
};

std::unique_ptr<Overlays> overlays;

void Overlays::log_picture(double began_s, bool again) {
    static PictureLog log;
    if (log.on()) {
        log.add(began_s, port_wall_seconds(), again, recorder_.frame());
    }
}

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
    return overlays != nullptr && (overlays->menu().shown() || port_automap_holds_game() != 0);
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

extern "C" void port_overlay_automap_press(const char *input) {
    if (overlays == nullptr || !overlays->press_automap(input != nullptr ? input : "")) {
        port_log("automap: %s not taken (the full map is not open, or no such input)", input != nullptr ? input : "");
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
