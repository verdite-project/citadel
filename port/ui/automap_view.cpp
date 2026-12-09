// The automap over the game (automap_view.hpp): an element, <automap-plan mode="mini|full">, that draws the plan as
// automap_draw.cpp's rectangles and arrow, made again when the plan, the player's place or the box changes; the
// document places the two and shows them as the settings and the game's state say.
#include "automap_view.hpp"

#include <RmlUi/Core.h>
#include <RmlUi/Core/Geometry.h>
#include <RmlUi/Core/MeshUtilities.h>
#include <RmlUi/Core/RenderManager.h>

#include <cmath>
#include <string>

#include "automap_draw.hpp"

extern "C" {
#include "port/automap.h"
#include "port/platform.h"
}

namespace ui {
namespace {

constexpr const char *TAG = "automap-plan";
constexpr uint32_t ARROW = 0xe8c478ff;      // the player (amber)
constexpr uint32_t BACKGROUND = 0x0b0d10c8; // the minimap's glass

Rml::Colourb colour_of(uint32_t rgba) {
    return Rml::Colourb(static_cast<Rml::byte>(rgba >> 24), static_cast<Rml::byte>(rgba >> 16),
                        static_cast<Rml::byte>(rgba >> 8), static_cast<Rml::byte>(rgba));
}

void triangle(Rml::Mesh &mesh, const MapArrow &arrow, Rml::Colourb colour) {
    const int first = static_cast<int>(mesh.vertices.size());
    for (int c = 0; c < 3; c++) {
        Rml::Vertex vertex;
        vertex.position = Rml::Vector2f(arrow.x[c], arrow.y[c]);
        vertex.colour = colour.ToPremultiplied();
        vertex.tex_coord = Rml::Vector2f(0, 0);
        mesh.vertices.push_back(vertex);
    }
    mesh.indices.push_back(first);
    mesh.indices.push_back(first + 1);
    mesh.indices.push_back(first + 2);
}

// What the drawing was made from: made again when any of it changes
struct Made {
    unsigned version = ~0u;
    int map = -1;
    int cell_x = 0, cell_z = 0, heading = 0, floor = 0;
    Rml::Vector2f size{-1, -1};
    bool operator==(const Made &) const = default;
};

class PlanElement final : public Rml::Element {
  public:
    using Rml::Element::Element;

  protected:
    void OnRender() override {
        const PortAutomapPlan *plan = port_automap_plan();
        if (plan == nullptr) {
            return;
        }
        PortAutomapPlayer player;
        port_automap_player(&player);
        const Rml::Vector2f size = GetBox().GetSize(Rml::BoxArea::Content);
        const bool full = GetAttribute<Rml::String>("mode", "mini") == "full";
        // (the minimap follows the player by the pixel; the full map moves only its arrow)
        const float grain = full ? PORT_AUTOMAP_CELL : PORT_AUTOMAP_CELL * 0.25f;
        Made now{plan->version,
                 plan->map,
                 static_cast<int>(std::floor(player.x / grain)),
                 static_cast<int>(std::floor(player.z / grain)),
                 static_cast<int>(std::lround(player.heading * 32)),
                 static_cast<int>(std::lround(player.y / PORT_AUTOMAP_SAME_FLOOR)),
                 size};
        if (!(now == made_)) {
            const float reach = static_cast<float>(port_automap.minimap_zoom) * 100.0f;
            const MapView view = full ? automap_full_view(*plan, player, size.x, size.y)
                                      : automap_mini_view(player, std::min(size.x, size.y), reach);
            Rml::Mesh mesh;
            if (!full) {
                Rml::MeshUtilities::GenerateQuad(mesh, Rml::Vector2f(0, 0), size,
                                                 colour_of(BACKGROUND).ToPremultiplied());
            }
            const PortAutomapMarker *markers = nullptr;
            const int marker_count = port_automap_markers(&markers);
            std::vector<MapRect> rects = automap_rects(*plan, view);
            const std::vector<MapRect> marks =
                automap_marker_rects(*plan, view, std::span(markers, static_cast<size_t>(marker_count)));
            rects.insert(rects.end(), marks.begin(), marks.end());
            const PortAutomapWay *ways = nullptr;
            const int way_count = port_automap_ways(&ways);
            const std::vector<MapRect> exits =
                automap_way_rects(*plan, view, std::span(ways, static_cast<size_t>(way_count)));
            rects.insert(rects.end(), exits.begin(), exits.end());
            for (const MapRect &rect : rects) {
                Rml::MeshUtilities::GenerateQuad(mesh, Rml::Vector2f(rect.x, rect.y), Rml::Vector2f(rect.w, rect.h),
                                                 colour_of(rect.rgba).ToPremultiplied());
            }
            if (player.map == plan->map) {
                triangle(mesh, automap_arrow(view, player, full ? 16.0f : 12.0f), colour_of(ARROW));
            }
            geometry_ = GetRenderManager()->MakeGeometry(std::move(mesh));
            made_ = now;
        }
        geometry_.Render(GetAbsoluteOffset(Rml::BoxArea::Content));
    }

  private:
    Rml::Geometry geometry_;
    Made made_;
};

const char *corner_class(int corner) {
    static const char *const names[] = {"top-right", "bottom-right", "top-left", "bottom-left"};
    return names[corner >= 0 && corner < 4 ? corner : 0];
}

} // namespace

void register_automap_element() {
    static Rml::ElementInstancerGeneric<PlanElement> instancer;
    Rml::Factory::RegisterElementInstancer(TAG, &instancer);
}

struct AutomapView::State {
    Rml::ElementDocument *document = nullptr;
    Rml::Element *mini = nullptr, *full = nullptr, *title = nullptr;
    bool shown = false, mini_shown = false, full_shown = false;
    int corner = -1, size = -1, opacity = -1;
    unsigned title_version = 0; // the plan's version the title was made from
    std::string title_text;
};

AutomapView::AutomapView() : state_(std::make_unique<State>()) {}

AutomapView::~AutomapView() = default;

bool AutomapView::load(Rml::Context &context) {
    State &s = *state_;
    s.document = context.LoadDocument("automap.rml");
    if (s.document == nullptr) {
        return false;
    }
    s.mini = s.document->GetElementById("mini");
    s.full = s.document->GetElementById("full");
    s.title = s.document->GetElementById("title");
    s.document->Hide();
    return s.mini != nullptr && s.full != nullptr && s.title != nullptr;
}

void AutomapView::update() {
    State &s = *state_;
    if (s.document == nullptr || s.mini == nullptr || s.full == nullptr || s.title == nullptr) {
        return;
    }
    PortAutomapPlayer player;
    port_automap_player(&player);
    const PortAutomapPlan *plan = port_automap_plan();
    const bool on = port_automap.enabled != 0 && plan != nullptr;
    const bool full = on && port_automap_full_open() != 0;
    const bool mini = on && !full && port_automap.minimap != 0 && player.in_play != 0 && player.map == plan->map;
    if (mini != s.mini_shown) {
        s.mini->SetClass("shown", mini);
        s.mini_shown = mini;
    }
    if (full != s.full_shown) {
        s.full->SetClass("shown", full);
        s.full_shown = full;
    }
    if (port_automap.minimap_corner != s.corner) {
        s.mini->SetClass(corner_class(s.corner), false);
        s.corner = port_automap.minimap_corner;
        s.mini->SetClass(corner_class(s.corner), true);
    }
    if (port_automap.minimap_size != s.size) {
        s.size = port_automap.minimap_size;
        const std::string side = std::to_string(s.size) + "vh";
        s.mini->SetProperty("width", side);
        s.mini->SetProperty("height", side);
    }
    if (port_automap.opacity != s.opacity) {
        s.opacity = port_automap.opacity;
        s.mini->SetProperty("opacity", std::to_string(static_cast<float>(s.opacity) / 100.0f));
    }
    if (on && plan->version != s.title_version) { // (the area, or a way seen)
        s.title_version = plan->version;
        const PortAutomapWay *ways = nullptr;
        const int way_count = port_automap_ways(&ways);
        const std::string title = automap_title(*plan, std::span(ways, static_cast<size_t>(way_count)));
        if (title != s.title_text) {
            s.title_text = title;
            s.title->SetInnerRML(title);
        }
    }
    const bool show = mini || full;
    if (show != s.shown) {
        s.shown = show;
        if (show) {
            s.document->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
        } else {
            s.document->Hide();
        }
    }
}

bool AutomapView::shown() const { return state_->shown; }

} // namespace ui
