// The automap over the game (automap_view.hpp)
#include "automap_view.hpp"

#include <SDL3/SDL.h>

#include <RmlUi/Core.h>
#include <RmlUi/Core/Geometry.h>
#include <RmlUi/Core/MeshUtilities.h>
#include <RmlUi/Core/RenderManager.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <future>
#include <map>
#include <string>
#include <vector>

#include "automap_draw.hpp"
#include "ui_render.hpp"

extern "C" {
#include "port/automap.h"
#include "port/platform.h"
}

namespace ui {
namespace {

constexpr uint32_t BACKGROUND = 0x0b0d10c8; // the minimap's glass
constexpr float STRETCH = 1.3f;            // the full map with every area shown (MapPicture::Still): stretched this far as
                                           // it zooms,
constexpr double AGAIN_S = 0.25;           // made again for what became known no sooner than this,
constexpr size_t SENT_AT_ONCE = 90000;     // and drawn this many corners of triangles a picture
constexpr float LEVELS_APART = 1650.0f;    // the minimap leaves out other areas this far above or below, with every area
                                           // shown
constexpr float MINI_MARGIN = 600.0f;       // drawn past the minimap's edge, world units: moved that far before it is
                                            // made again
constexpr float FLOOR_GRAIN = 25.0f;        // the heights' shades follow the player's in steps of this
constexpr float CLOSEST = 1200.0f;          // the full map's nearest: this many world units in the box's height
constexpr float PAN_SPEED = 0.9f;           // of the box's height, a second
constexpr float ZOOM_SPEED = 1.8f;          // e-folds a second, a key held
constexpr float FOOT = 60.0f; // the foot with a line of signs and the keys, dp, until it is laid out (automap.rcss)
constexpr float TITLE_BAR = 47.0f; // the title over it, dp
constexpr float WHEEL_STEP = 1.25f;
constexpr int STICK_DEAD = 6000;
constexpr float POINT_REACH = 12.0f; // a sign's label shows with the mouse this near its middle, dp
constexpr int OVER_NOTHING = 10; // an enemy over no floor shows with a floor seen this many cells from it
constexpr int OVER_WATER = 3;    // ... a person
constexpr int BEFORE_WALL = 3;   // ... something to read, by the nearest floor
constexpr float DONE = 0.4f;     // how strongly a sign shows of what is done with
constexpr float UNUSED = 0.6f;   // ... of a place to save, heal... not used yet
constexpr size_t HINT_LINES = 5;     // signs one over another named at most

Recorder *recorder = nullptr;

Rml::Colourb colour_of(uint32_t rgba, float strength) {
    return Rml::Colourb(static_cast<Rml::byte>(rgba >> 24), static_cast<Rml::byte>(rgba >> 16),
                        static_cast<Rml::byte>(rgba >> 8),
                        static_cast<Rml::byte>(static_cast<float>(rgba & 0xffu) * strength));
}

Rml::Mesh rml_mesh(const ChartMesh &from) {
    Rml::Mesh mesh;
    mesh.vertices.reserve(from.vertices.size());
    for (const ChartVertex &v : from.vertices) {
        Rml::Vertex vertex;
        vertex.position = Rml::Vector2f(v.x, v.y);
        vertex.colour = Rml::ColourbPremultiplied(v.r, v.g, v.b, v.a);
        vertex.tex_coord = Rml::Vector2f(0, 0);
        mesh.vertices.push_back(vertex);
    }
    mesh.indices = from.indices;
    return mesh;
}

// ---- The areas' charts -----------------------------------------------------------------------------------------------
// Made once an area, on a thread of their own (a few milliseconds for the largest); until one is ready, its last one,
// or none, is drawn.
class Charts {
  public:
    // the one there is, as `of` last gave it
    std::shared_ptr<const AreaChart> held(int map) { return charts_[map].chart; }
    std::shared_ptr<const AreaChart> of(int map) {
        const PortAutomapShape *shape = port_automap_shape(map);
        Kept &kept = charts_[map];
        if (shape == nullptr) {
            return nullptr;
        }
        if (kept.making.valid() && kept.making.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            kept.chart = kept.making.get();
            making_--;
            serial_++;
        }
        // (the whole game's come at once with its map shown: a few at a time)
        if (making_ < MOST_MAKING && !kept.making.valid() && (kept.chart == nullptr || kept.chart->version != shape->version)) {
            making_++;
            kept.making = std::async(std::launch::async,
                                     [triangles = std::vector(shape->triangles, shape->triangles + shape->triangle_count),
                                      from = *shape]() mutable {
                                         from.triangles = triangles.data();
                                         auto chart = std::make_unique<AreaChart>();
                                         chart->build(from);
                                         return chart;
                                     });
        }
        return kept.chart;
    }
    unsigned serial() const { return serial_; } // another when a chart was made

  private:
    struct Kept {
        std::shared_ptr<const AreaChart> chart;
        std::future<std::unique_ptr<AreaChart>> making;
    };
    static constexpr int MOST_MAKING = 3;
    std::map<int, Kept> charts_;
    int making_ = 0;
    unsigned serial_ = 0;
};

Charts &charts() {
    static Charts all;
    return all;
}

// the area is on the map: explored, or shown as if it were
bool area_shows(int map) { return port_automap.cheat_reveal != 0 || port_automap_area_seen(map) != 0; }

// `root` and every explored area it leads to, straight or through others, each where its frame lies in root's (the
// game's own table: MapSys.links); root first
std::vector<ChartArea> areas_from(int root) {
    struct Place {
        int map;
        float x, y, z;
    };
    std::vector<Place> places{{root, 0, 0, 0}};
    for (size_t n = 0; n < places.size() && places.size() < 64; n++) {
        const Place from = places[n];
        const PortAutomapShape *shape = port_automap_shape(from.map);
        for (int i = 0; shape != nullptr && i < shape->link_count; i++) {
            const PortAutomapLink &link = shape->links[i];
            const bool known = std::any_of(places.begin(), places.end(), [&](const Place &p) { return p.map == link.to; });
            if (!known && area_shows(link.to) && port_automap_shape(link.to) != nullptr) {
                places.push_back({link.to, from.x + link.x, from.y + link.y, from.z + link.z});
            }
        }
    }
    std::vector<ChartArea> areas;
    for (const Place &p : places) {
        const AreaChart *chart = charts().of(p.map).get(); // (kept till another is made of it)
        const PortAutomapPlan *plan = port_automap_plan_of(p.map);
        if (chart != nullptr && plan != nullptr && plan->layers != nullptr) {
            areas.push_back({chart, plan, p.x, p.y, p.z});
        }
    }
    return areas;
}

// ---- What can be pointed at on the full map ------------------------------------------------------------------------------
struct PlacedSign {
    float x, z; // in the box's frame, world units
    std::string label;
};
// the full map's, as last drawn
std::vector<PlacedSign> &placed_signs() {
    static std::vector<PlacedSign> all;
    return all;
}
// ... and which signs there are among them
std::array<bool, MAP_ICONS> &placed_icons() {
    static std::array<bool, MAP_ICONS> all{};
    return all;
}
// ... and those that move, as last shown
struct PlacedActor {
    PlacedSign sign;
    MapIcon icon;
};
std::vector<PlacedActor> &placed_actors() {
    static std::vector<PlacedActor> all;
    return all;
}

// ---- A map in a box ----------------------------------------------------------------------------------------------------
// What its triangles were made from: made again when any of it changes, or when the box has moved past what they cover
struct Made {
    int root = -1;
    unsigned fogs = 0, charts = 0;
    float pixels_per_unit = 0, floor_y = 0, opacity = 0;
    int options = 0;
    Rml::Vector2f size{-1, -1};
    bool operator==(const Made &) const = default;
};

struct Box {
    Rml::Vector2f at{0, 0}, size{0, 0}; // in the window, pixels
    MapView view;                       // where it looks
    float floor_y = 0;
    int root = -1;                      // the area whose frame it is in
    float dp = 1;
    bool mini = true;
    bool zooming = false;               // its scale is on its way to another
};

class MapPicture {
  public:
    void render(Rml::RenderManager &manager, const Box &box, const PortAutomapPlayer &player) {
        box_ = box;
        const std::vector<ChartArea> areas = areas_from(box.root);
        Made now{box.root,
                 0,
                 charts().serial(),
                 box.view.pixels_per_unit,
                 std::round(box.floor_y / FLOOR_GRAIN) * FLOOR_GRAIN,
                 box.mini ? static_cast<float>(port_automap.opacity) / 100.0f : 1.0f,
                 (port_automap.cheat_items != 0) | (port_automap.cheat_mechanisms != 0) << 1 |
                     (port_automap.cheat_reveal != 0) << 2 | (port_automap.cheat_enemies != 0) << 3,
                 box.size};
        const float half_x = box.size.x * 0.5f / box.view.pixels_per_unit;
        const float half_z = box.size.y * 0.5f / box.view.pixels_per_unit;
        const float margin =
            box.mini ? MINI_MARGIN : std::max(half_x, half_z) * (port_automap.cheat_reveal != 0 ? 0.5f : 1.0f);
        for (const ChartArea &area : areas) { // (one out of the minimap's reach has no say)
            const AreaChart &c = *area.chart;
            const float x = std::clamp(box.view.x, c.x_min + area.x, c.x_max + area.x) - box.view.x;
            const float z = std::clamp(box.view.z, c.z_min + area.z, c.z_max + area.z) - box.view.z;
            const bool far = box.mini && (std::fabs(x) > half_x + 2 * margin || std::fabs(z) > half_z + 2 * margin);
            now.fogs = now.fogs * 31 + (far ? 0 : area.plan->version);
        }
        ChartLook look;
        look.x = box.view.x, look.z = box.view.z;
        look.reach_x = half_x + margin, look.reach_z = half_z + margin;
        look.pixels_per_unit = now.pixels_per_unit;
        look.floor_y = now.floor_y;
        look.line = (box.mini ? 1.4f : 1.8f) * std::max(1.0f, box.dp);
        look.opacity = now.opacity;
        look.reveal = port_automap.cheat_reveal != 0;
        look.levels_apart = box.mini && look.reveal ? LEVELS_APART : 0;
        const float icon_size = std::clamp(std::sqrt(look.pixels_per_unit * 100.0f) * 2.6f, 6.0f, 11.0f) * std::max(1.0f, box.dp);
        if (!box.mini && look.reveal) { // (far more triangles than can be sent for each picture)
            render_still(manager, areas, now, look, icon_size, half_x, half_z);
        } else if (forget_still(); !(now == made_) || std::fabs(box.view.x - x_) > margin * 0.9f ||
                                   std::fabs(box.view.z - z_) > margin * 0.9f) {
            x_ = box.view.x;
            z_ = box.view.z;
            made_ = now;
            chart_mesh(areas, look, mesh_);
            add_icons(areas, look, icon_size);
            geometry_ = manager.MakeGeometry(rml_mesh(mesh_));
            arrow_geometry_ = {};
        }
        if (!arrow_geometry_) {
            mesh_.clear();
            automap_arrow(mesh_, 0, arrow_size());
            arrow_geometry_ = manager.MakeGeometry(rml_mesh(mesh_));
        }
        map_draw_ = draw(geometry_);
        if (Draw *map = recorded(recorder->frame_to_move(), map_draw_)) {
            map->texture = still_.texture;
        }
        stretch_ = still_.texture != 0 ? box.view.pixels_per_unit / still_.made.pixels_per_unit : 1;
        actor_draws_.clear();
        const PortAutomapActor *actors = nullptr;
        const int actor_count = port_automap_actors_shown(port_wall_seconds(), &actors);
        for (int i = 0; i < actor_count; i++) {
            const MapIcon icon = automap_actor_icon(actors[i].kind);
            Rml::Geometry &geometry = actor_geometry_[static_cast<size_t>(icon)];
            float x, z;
            if (shown_at(actors[i], &x, &z) <= 0) {
                continue;
            }
            if (!geometry) {
                mesh_.clear();
                automap_icon(mesh_, icon, 0, 0, icon_size_, 1);
                geometry = manager.MakeGeometry(rml_mesh(mesh_));
            }
            actor_draws_.push_back({actors[i].id, icon, draw(geometry)});
        }
        arrow_draw_ = player.in_play != 0 || !box.mini ? draw(arrow_geometry_) : -1;
        player_map_ = player.map;
    }

    // its recorded draws put where they belong at this moment
    void follow(Frame &frame, const PortAutomapPlayer &player) {
        if (box_.mini && player.map == player_map_) {
            box_.view.x = player.x;
            box_.view.z = player.z;
        }
        const Rect clip{static_cast<int32_t>(std::lround(box_.at.x)), static_cast<int32_t>(std::lround(box_.at.y)),
                        static_cast<int32_t>(std::lround(box_.size.x)), static_cast<int32_t>(std::lround(box_.size.y))};
        const float mx = box_.at.x + box_.size.x * 0.5f, my = box_.at.y + box_.size.y * 0.5f;
        const float scale = box_.view.pixels_per_unit;
        if (Draw *draw = recorded(frame, map_draw_)) {
            for (size_t i = 0; i < 4 && stretch_ != 1; i++) {
                Vertex &v = frame.vertices[draw->vertex_offset + i];
                v.x *= stretch_, v.y *= stretch_;
            }
            stretch_ = 1; // (once for each recording)
            draw->translate_x = mx + map_right(x_ - box_.view.x) * scale;
            draw->translate_y = my + (z_ - box_.view.z) * scale;
            if (still_.texture != 0) { // (its pixels on the window's)
                draw->translate_x = std::round(draw->translate_x);
                draw->translate_y = std::round(draw->translate_y);
            }
            draw->clipped = true;
            draw->clip = clip;
        }
        const PortAutomapActor *actors = nullptr;
        const int actor_count = port_automap_actors_shown(port_wall_seconds(), &actors);
        if (!box_.mini) {
            placed_actors().clear();
        }
        for (const ActorDraw &drawn : actor_draws_) {
            Draw *draw = recorded(frame, drawn.draw);
            if (draw == nullptr) {
                continue;
            }
            const PortAutomapActor *actor =
                std::find_if(actors, actors + actor_count, [&](const PortAutomapActor &a) { return a.id == drawn.id; });
            float x = 0, z = 0;
            const float strength = actor != actors + actor_count && automap_actor_icon(actor->kind) == drawn.icon
                                       ? shown_at(*actor, &x, &z)
                                       : 0;
            draw->translate_x = strength > 0 ? mx + map_right(x - box_.view.x) * scale : -1000.0f;
            draw->translate_y = strength > 0 ? my + (z - box_.view.z) * scale : -1000.0f;
            draw->clipped = true;
            draw->clip = clip;
            mesh_.clear();
            automap_icon(mesh_, drawn.icon, 0, 0, icon_size_, strength * made_.opacity);
            rewrite(frame, *draw);
            if (!box_.mini && strength > 0) {
                placed_actors().push_back({{x, z, automap_actor_label(*actor) + level_of(*actor)}, drawn.icon});
            }
        }
        if (Draw *draw = recorded(frame, arrow_draw_)) {
            float x, z;
            const bool here = place_of(player, &x, &z);
            draw->translate_x = here ? mx + map_right(x - box_.view.x) * scale : -1000.0f;
            draw->translate_y = here ? my + (z - box_.view.z) * scale : -1000.0f;
            draw->clipped = true;
            draw->clip = clip;
            mesh_.clear();
            automap_arrow(mesh_, player.heading, arrow_size());
            rewrite(frame, *draw);
        }
    }

    void forget_draws() {
        map_draw_ = arrow_draw_ = -1;
        actor_draws_.clear();
    }

    // (the full map closed, or not every area's any more: made again when it shows next)
    void forget_still() {
        if (still_.texture == 0 && next_.texture == 0 && !next_.going) {
            return;
        }
        for (TextureId texture : {still_.texture, next_.texture}) {
            if (texture != 0) {
                recorder->ReleaseTexture(texture);
            }
        }
        still_ = {};
        next_ = {};
        made_ = {};
        geometry_ = {};
    }

  private:
    // The full map with every area shown: drawn into a texture, which is all each picture then draws. Its triangles are
    // made on a thread of their own and drawn some with each picture; until all are, the last one stays, stretched and
    // moved to where the map looks now.
    struct Still {
        Made made;
        ChartLook look;
        float cover_x = 0, cover_z = 0; // how far from its middle the box may reach before it is made again
        double at_s = 0;
        TextureId texture = 0;
        int half_x = 0, half_y = 0; // its size, from the middle
    };
    struct NextStill : Still {
        bool going = false;
        std::future<ChartMesh> making;
        float icon_size = 0;
        ChartMesh mesh;
        size_t sent = 0; // indices of it
    };

    void render_still(Rml::RenderManager &manager, const std::vector<ChartArea> &areas, Made now, const ChartLook &look,
                      float icon_size, float half_x, float half_z) {
        // (on the way to another scale, and while areas come one after another as they are read, the last one does)
        const float stretch =
            still_.texture != 0 ? now.pixels_per_unit / still_.made.pixels_per_unit : STRETCH;
        if (box_.zooming && stretch > 1 / STRETCH && stretch < STRETCH) {
            now.pixels_per_unit = still_.made.pixels_per_unit;
        }
        if (still_.texture != 0 && port_wall_seconds() - still_.at_s < AGAIN_S) {
            now.fogs = still_.made.fogs, now.charts = still_.made.charts;
        }
        if (!next_.going && (still_.texture == 0 || !(now == still_.made) ||
                             std::fabs(box_.view.x - still_.look.x) + half_x > still_.cover_x ||
                             std::fabs(box_.view.z - still_.look.z) + half_z > still_.cover_z)) {
            next_ = {};
            next_.going = true;
            next_.made = now;
            next_.made.pixels_per_unit = look.pixels_per_unit;
            next_.look = look;
            next_.icon_size = icon_size;
            next_.cover_x = half_x + (look.reach_x - half_x) * 0.9f;
            next_.cover_z = half_z + (look.reach_z - half_z) * 0.9f;
            next_.half_x = static_cast<int>(std::ceil(look.reach_x * look.pixels_per_unit));
            next_.half_y = static_cast<int>(std::ceil(look.reach_z * look.pixels_per_unit));
            // (copies: with every area as if seen, nothing the plans point to is read)
            struct Area {
                std::shared_ptr<const AreaChart> chart;
                PortAutomapPlan plan;
                float x, y, z;
            };
            std::vector<Area> own;
            for (const ChartArea &area : areas) {
                own.push_back({charts().held(area.chart->map), *area.plan, area.x, area.y, area.z});
            }
            next_.making = std::async(std::launch::async, [own = std::move(own), look] {
                std::vector<ChartArea> all;
                for (const Area &area : own) {
                    all.push_back({area.chart.get(), &area.plan, area.x, area.y, area.z});
                }
                ChartMesh mesh;
                chart_mesh(all, look, mesh);
                return mesh;
            });
        } else if (next_.making.valid() &&
                   next_.making.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            mesh_ = next_.making.get();
            add_icons(areas, next_.look, next_.icon_size);
            std::swap(mesh_, next_.mesh);
        } else if (next_.going && !next_.making.valid()) {
            send_some();
        }
        if (next_.going && !next_.making.valid() && next_.texture != 0 && next_.sent == next_.mesh.indices.size()) {
            if (still_.texture != 0) {
                recorder->ReleaseTexture(still_.texture);
            }
            still_ = next_;
            still_.at_s = port_wall_seconds();
            next_ = {};
            made_ = still_.made;
            x_ = still_.look.x, z_ = still_.look.z;
            const float x = static_cast<float>(still_.half_x), y = static_cast<float>(still_.half_y);
            mesh_.clear();
            mesh_.vertices = {{-x, -y, 255, 255, 255, 255}, {x, -y, 255, 255, 255, 255}, {x, y, 255, 255, 255, 255},
                              {-x, y, 255, 255, 255, 255}};
            mesh_.indices = {0, 1, 2, 0, 2, 3};
            Rml::Mesh square = rml_mesh(mesh_);
            for (Rml::Vertex &v : square.vertices) {
                v.tex_coord = {v.position.x > 0 ? 1.0f : 0.0f, v.position.y > 0 ? 1.0f : 0.0f};
            }
            geometry_ = manager.MakeGeometry(std::move(square));
            arrow_geometry_ = {};
        }
    }

    // the next of the triangles of the texture being made drawn into it
    void send_some() {
        const ChartMesh &mesh = next_.mesh;
        const size_t end = std::min(next_.sent + SENT_AT_ONCE, mesh.indices.size());
        TextureDrawing drawing;
        drawing.id = next_.texture;
        drawing.width = 2 * next_.half_x, drawing.height = 2 * next_.half_y;
        if (next_.sent < end) {
            const auto [low, high] = std::minmax_element(mesh.indices.begin() + static_cast<std::ptrdiff_t>(next_.sent),
                                                         mesh.indices.begin() + static_cast<std::ptrdiff_t>(end));
            const float x = static_cast<float>(next_.half_x), y = static_cast<float>(next_.half_y);
            for (int i = *low; i <= *high; i++) {
                const ChartVertex &v = mesh.vertices[static_cast<size_t>(i)];
                drawing.vertices.push_back({v.x + x, v.y + y, v.r, v.g, v.b, v.a, 0, 0});
            }
            for (size_t i = next_.sent; i < end; i++) {
                drawing.indices.push_back(static_cast<uint32_t>(mesh.indices[i] - *low));
            }
        }
        next_.sent = end;
        next_.texture = recorder->draw_texture(std::move(drawing));
    }

    float arrow_size() const { return (box_.mini ? 13.0f : 17.0f) * std::max(1.0f, box_.dp); }

    // the mesh's vertices written over those of a recorded draw (as many: automap_arrow, automap_icon)
    void rewrite(Frame &frame, const Draw &draw) const {
        for (size_t i = 0; i < mesh_.vertices.size() && draw.vertex_offset + i < frame.vertices.size(); i++) {
            const ChartVertex &v = mesh_.vertices[i];
            Vertex &to = frame.vertices[draw.vertex_offset + i];
            to.x = v.x, to.y = v.y;
            to.r = v.r, to.g = v.g, to.b = v.b, to.a = v.a;
        }
    }

    // how strongly an actor shows and where in the box's frame; 0: not at all (an enemy without the cheat, or where the
    // player has not been: any area drawn may be the one it stands in now)
    float shown_at(const PortAutomapActor &actor, float *x, float *z) const {
        const bool enemy = actor.kind == PORT_AUTOMAP_ACTOR_ENEMY;
        const auto home = std::find_if(offsets_.begin(), offsets_.end(), [&](const Offset &o) { return o.map == actor.map; });
        if (home == offsets_.end() || (enemy && port_automap.cheat_enemies == 0)) {
            return 0;
        }
        *x = actor.x + home->x, *z = actor.z + home->z;
        const bool seen = std::any_of(offsets_.begin(), offsets_.end(), [&](const Offset &o) {
            const PortAutomapPlan *plan = port_automap_plan_of(o.map);
            return plan != nullptr &&
                   automap_seen_about(*plan, *x - o.x, *z - o.z, enemy ? OVER_NOTHING : OVER_WATER);
        });
        if (!seen && port_automap.cheat_reveal == 0) {
            return 0;
        }
        return level_of(actor).empty() ? 1.0f : 0.35f;
    }

    std::string level_of(const PortAutomapActor &actor) const {
        const auto home = std::find_if(offsets_.begin(), offsets_.end(), [&](const Offset &o) { return o.map == actor.map; });
        const float past = actor.y + (home != offsets_.end() ? home->y : 0) - box_.floor_y;
        return std::fabs(past) <= PORT_AUTOMAP_SIGHT_UP ? "" : past < 0 ? " (above)" : " (below)";
    }

    // the player in the box's frame; false when its area is not among those drawn
    bool place_of(const PortAutomapPlayer &player, float *x, float *z) const {
        if (player.map == box_.root) {
            *x = player.x, *z = player.z;
            return true;
        }
        for (const Offset &o : offsets_) {
            if (o.map == player.map) {
                *x = player.x + o.x, *z = player.z + o.z;
                return true;
            }
        }
        return false;
    }

    static Draw *recorded(Frame &frame, int n) {
        return n >= 0 && static_cast<size_t>(n) < frame.draws.size() ? &frame.draws[static_cast<size_t>(n)] : nullptr;
    }

    // drawn (follow puts it where it goes): its place among the frame's draws, -1 when it is empty
    static int draw(Rml::Geometry &geometry) {
        const size_t before = recorder->frame().draws.size();
        geometry.Render(Rml::Vector2f(0, 0));
        return recorder->frame().draws.size() > before ? static_cast<int>(before) : -1;
    }

    void add_icons(std::span<const ChartArea> areas, const ChartLook &look, float size) {
        offsets_.clear();
        icon_size_ = size * 1.15f;
        if (!box_.mini) {
            placed_signs().clear();
            placed_icons().fill(false);
        }
        for (const ChartArea &area : areas) {
            offsets_.push_back({area.chart->map, area.x, area.y, area.z});
        }
        const float beside = icon_size_ / look.pixels_per_unit; // (half of one still shows)
        for (const ChartArea &area : areas) {
            const auto show = [&](MapIcon icon, float x, float y, float z, float grow, float strength, std::string label) {
                if (!box_.mini) { // (the legend's: all of it, on the screen or not)
                    placed_icons()[static_cast<size_t>(icon)] = true;
                }
                if (std::fabs(x + area.x - look.x) > look.reach_x + beside ||
                    std::fabs(z + area.z - look.z) > look.reach_z + beside) {
                    return;
                }
                if (look.levels_apart > 0 && &area != &areas[0] &&
                    std::fabs(y + area.y - look.floor_y) > look.levels_apart) {
                    return;
                }
                const bool other_floor = std::fabs(y + area.y - look.floor_y) > PORT_AUTOMAP_SIGHT_UP;
                automap_icon(mesh_, icon, map_right(x + area.x - look.x) * look.pixels_per_unit,
                             (z + area.z - look.z) * look.pixels_per_unit, size * grow,
                             look.opacity * (other_floor ? 0.35f : 1.0f) * strength);
                if (!box_.mini) { // (y grows downward)
                    label += !other_floor ? "" : y + area.y < look.floor_y ? " (above)" : " (below)";
                    placed_signs().push_back({x + area.x, z + area.z, std::move(label)});
                }
            };
            const auto put = [&](MapIcon icon, float x, float y, float z, float grow, float strength, std::string label,
                                 int over = 0) {
                if (!look.reveal && !automap_seen_about(*area.plan, x, z, over)) {
                    return;
                }
                show(icon, x, y, z, grow, strength, std::move(label));
            };
            const PortAutomapMarker *markers = nullptr;
            const int marker_count = port_automap_markers_of(area.chart->map, &markers);
            for (int i = 0; i < marker_count; i++) {
                const PortAutomapMarker &m = markers[i];
                if (m.kind == PORT_AUTOMAP_MARK_MESSAGE) { // (no cheat: what is there to be read is no secret)
                    if (look.reveal || automap_seen_before(*area.plan, m.x, m.y, m.z, BEFORE_WALL)) {
                        show(MapIcon::message, m.x, m.y, m.z, 1.0f, 1.0f, automap_marker_label(m));
                    }
                    continue;
                }
                if (m.kind == PORT_AUTOMAP_MARK_MECHANISM || m.kind == PORT_AUTOMAP_MARK_DOOR
                        ? port_automap.cheat_mechanisms != 0
                                                          : port_automap.cheat_items != 0) {
                    put(automap_marker_icon(m.kind, m.flags), m.x, m.y, m.z, 0.9f,
                        (m.flags & PORT_AUTOMAP_MARK_DONE) != 0 ? DONE : 1.0f, automap_marker_label(m));
                }
            }
            const PortAutomapSpawn *spawns = nullptr;
            const int spawn_count =
                port_automap.cheat_enemies != 0 ? port_automap_spawns_of(area.chart->map, &spawns) : 0;
            for (int i = 0; i < spawn_count; i++) {
                if (automap_spawn_shows(spawns[i])) {
                    put(MapIcon::spawn, spawns[i].x, spawns[i].y, spawns[i].z, 1.0f, 1.0f,
                        automap_spawn_label(spawns[i]), OVER_NOTHING);
                }
            }
            // (a way to an area drawn beside it needs no sign)
            const PortAutomapWay *ways = nullptr;
            const int way_count = port_automap_ways_of(area.chart->map, &ways);
            for (int i = 0; i < way_count; i++) {
                if (std::none_of(areas.begin(), areas.end(),
                                 [&](const ChartArea &other) { return other.chart->map == ways[i].to; })) {
                    put(MapIcon::way, ways[i].x, ways[i].y, ways[i].z, 1.0f, 1.0f, automap_way_label(ways[i].to));
                }
            }
            const PortAutomapPlace *places = nullptr;
            const int place_count = port_automap_places_of(area.chart->map, &places);
            for (int i = 0; i < place_count; i++) {
                put(automap_place_icon(places[i].kind), places[i].x, places[i].y, places[i].z, 1.2f, 1.0f,
                    automap_place_label(places[i].kind));
            }
            // those not used yet: a cheat's
            std::array<PortAutomapPlace, PORT_AUTOMAP_PLACES> found;
            const int found_count = port_automap.cheat_reveal != 0 || port_automap.cheat_mechanisms != 0
                                        ? port_automap_found_of(area.chart->map, found.data())
                                        : 0;
            for (int i = 0; i < found_count; i++) {
                const PortAutomapPlace &p = found[static_cast<size_t>(i)];
                put(automap_place_icon(p.kind), p.x, p.y, p.z, 1.2f, UNUSED, automap_place_label(p.kind));
            }
        }
    }

    struct Offset {
        int map;
        float x, y, z;
    };
    struct ActorDraw {
        int id;
        MapIcon icon;
        int draw;
    };
    Box box_;
    Made made_;
    float x_ = 0, z_ = 0; // the mesh's (0, 0)
    Still still_; // what is drawn in its place, when it has a texture
    NextStill next_;
    float stretch_ = 1; // for the still just recorded: made at another scale
    ChartMesh mesh_;
    std::vector<Offset> offsets_; // the areas drawn
    Rml::Geometry geometry_, arrow_geometry_;
    std::array<Rml::Geometry, MAP_ICONS> actor_geometry_;
    std::vector<ActorDraw> actor_draws_; // the actors drawn, a draw each
    float icon_size_ = 10;               // theirs
    int map_draw_ = -1, arrow_draw_ = -1, player_map_ = -1;
};

// ---- The full map's view ------------------------------------------------------------------------------------------------
// a named part of the world on it, and the middle of what was explored of it
struct Region {
    int map; // an area of it
    float x, z;
};

struct FullMap {
    bool placed = false; // the view is set (since it opened)
    int root = -1;       // the area whose frame it is in: the player's, or another part's that was explored
    MapView view;
    float zoom_to = 0;                // the scale it is going to
    float hold_x = 0, hold_z = 0;     // ... about this place, kept
    float hold_px = 0, hold_py = 0;   // at this pixel from the box's middle
    float floor_y = 0;
    int floor = 0; // steps from the player's: up is positive
    Rml::Vector2f at{0, 0}, size{0, 0};
    float dp = 1;
    float least = 0.001f, most = 1; // the scale's ends
    size_t areas = 0; // how many were on it as it was measured
    MapBounds bounds;
    std::vector<Region> regions;
};

FullMap &full_map() {
    static FullMap map;
    return map;
}

// the two maps' pictures, their elements' own (gone with the document, before RmlUi is)
std::vector<MapPicture *> &pictures() {
    static std::vector<MapPicture *> all;
    return all;
}

class PlanElement final : public Rml::Element {
  public:
    explicit PlanElement(const Rml::String &tag) : Rml::Element(tag) { pictures().push_back(&picture_); }
    ~PlanElement() override { std::erase(pictures(), &picture_); }
    PlanElement(const PlanElement &) = delete;
    PlanElement &operator=(const PlanElement &) = delete;

  protected:
    void OnRender() override {
        const PortAutomapPlan *plan = port_automap_plan();
        if (plan == nullptr || recorder == nullptr) {
            return;
        }
        PortAutomapPlayer player;
        port_automap_player_shown(port_wall_seconds(), &player);
        Box box;
        box.at = GetAbsoluteOffset(Rml::BoxArea::Content);
        box.size = GetBox().GetSize(Rml::BoxArea::Content);
        box.dp = GetContext()->GetDensityIndependentPixelRatio();
        box.mini = GetAttribute<Rml::String>("mode", "mini") != "full";
        if (box.size.x < 1 || box.size.y < 1) {
            return;
        }
        if (box.mini) {
            const float reach = static_cast<float>(std::max(port_automap.minimap_zoom, 1)) * 100.0f;
            box.root = plan->map;
            box.view = {player.x, player.z, std::min(box.size.x, box.size.y) * 0.5f / reach};
            box.floor_y = player.y;
            if (size_ != box.size || opacity_ != port_automap.opacity) {
                Rml::Mesh mesh;
                size_ = box.size;
                opacity_ = port_automap.opacity;
                Rml::MeshUtilities::GenerateQuad(
                    mesh, Rml::Vector2f(0, 0), box.size,
                    colour_of(BACKGROUND, static_cast<float>(opacity_) / 100.0f).ToPremultiplied());
                glass_ = GetRenderManager()->MakeGeometry(std::move(mesh));
            }
            glass_.Render(box.at);
        } else {
            FullMap &full = full_map();
            full.at = box.at;
            full.size = box.size;
            full.dp = box.dp;
            if (!full.placed) {
                return; // (its size was not known yet: the next picture)
            }
            box.root = full.root;
            box.view = full.view;
            box.zooming = full.view.pixels_per_unit != full.zoom_to;
            box.floor_y = full.floor_y;
        }
        picture_.render(*GetRenderManager(), box, player);
    }

  private:
    MapPicture picture_;
    Rml::Geometry glass_;
    Rml::Vector2f size_{-1, -1};
    int opacity_ = -1;
};

// The legend's signs: <automap-sign icon="save"/>
constexpr std::array<const char *, MAP_ICONS> ICON_NAMES = {"item", "remains",  "container", "mechanism", "way",
                                                             "save", "merchant", "heal",      "repair",    "door", "door-open", "door-locked",
                                                             "enemy", "talker", "person", "spawn", "message"};

class SignElement final : public Rml::Element {
  public:
    using Rml::Element::Element;

  protected:
    void OnRender() override {
        const Rml::Vector2f size = GetBox().GetSize(Rml::BoxArea::Content);
        if (size != size_) {
            size_ = size;
            const std::string name = GetAttribute<Rml::String>("icon", "");
            ChartMesh mesh;
            for (size_t i = 0; i < ICON_NAMES.size(); i++) {
                if (name == ICON_NAMES[i]) {
                    automap_icon(mesh, static_cast<MapIcon>(i), size.x / 2, size.y / 2, size.x * 0.7f, 1);
                }
            }
            geometry_ = GetRenderManager()->MakeGeometry(rml_mesh(mesh));
        }
        geometry_.Render(GetAbsoluteOffset(Rml::BoxArea::Content));
    }

  private:
    Rml::Geometry geometry_;
    Rml::Vector2f size_{-1, -1};
};

const char *corner_class(int corner) {
    static const char *const names[] = {"top-right", "bottom-right", "top-left", "bottom-left"};
    return names[corner >= 0 && corner < 4 ? corner : 0];
}

std::string escaped(const std::string &text) {
    return Rml::StringUtilities::EncodeRml(text);
}

enum Held { LEFT, RIGHT, UP, DOWN, ZOOM_IN, ZOOM_OUT, HELD_COUNT };

struct KeyHeld {
    SDL_Scancode key;
    Held held;
};
constexpr KeyHeld KEYS_HELD[] = {
    {SDL_SCANCODE_LEFT, LEFT},   {SDL_SCANCODE_A, LEFT},          {SDL_SCANCODE_RIGHT, RIGHT},
    {SDL_SCANCODE_D, RIGHT},     {SDL_SCANCODE_UP, UP},           {SDL_SCANCODE_W, UP},
    {SDL_SCANCODE_DOWN, DOWN},   {SDL_SCANCODE_S, DOWN},          {SDL_SCANCODE_EQUALS, ZOOM_IN},
    {SDL_SCANCODE_KP_PLUS, ZOOM_IN}, {SDL_SCANCODE_MINUS, ZOOM_OUT}, {SDL_SCANCODE_KP_MINUS, ZOOM_OUT},
};

} // namespace

void register_automap_elements(Recorder &with) {
    static Rml::ElementInstancerGeneric<PlanElement> plan;
    static Rml::ElementInstancerGeneric<SignElement> sign;
    recorder = &with;
    Rml::Factory::RegisterElementInstancer("automap-plan", &plan);
    Rml::Factory::RegisterElementInstancer("automap-sign", &sign);
}

constexpr int NAMES = 24; // the full map's names of the places on it, at most

struct AutomapView::State {
    Rml::ElementDocument *document = nullptr;
    Rml::Element *mini = nullptr, *mini_name = nullptr, *full = nullptr, *title = nullptr, *floor = nullptr,
                 *keys = nullptr, *hint = nullptr;
    std::array<Rml::Element *, NAMES> names{};
    std::array<Rml::Element *, MAP_ICONS> legend_rows{};
    bool shown = false, mini_shown = false, full_shown = false, mini_named = false;
    int corner = -1, size = -1;
    std::map<Rml::Element *, std::string> text; // what each was last given
    bool held[HELD_COUNT] = {};
    bool pad = false; // a controller was used last
    bool dragging = false;
    bool pointing = false; // the mouse was used last, at:
    float mouse_x = 0, mouse_y = 0; // the window's pixels
    float stick_x = 0, stick_y = 0, pad_zoom_in = 0, pad_zoom_out = 0;
    double updated_s = 0;

    void put_text(Rml::Element *element, const std::string &rml) {
        std::string &was = text[element];
        if (element != nullptr && was != rml) {
            was = rml;
            element->SetInnerRML(rml);
        }
    }
    static float density(const SDL_Event &event) {
        SDL_Window *window = SDL_GetWindowFromEvent(&event);
        const float d = window != nullptr ? SDL_GetWindowPixelDensity(window) : 1.0f;
        return d > 0 ? d : 1;
    }

    static std::vector<int> parts();
    void look_at(int root);
    void measure();
    void open_full();
    void move_full(float dt);
    void zoom(float factor, float px, float py);
    void step_floor(bool up);
    void other_part(int step);
    void describe_full();
    void describe_pointed();
    float foot_height() const { // (it grows with the legend)
        Rml::Element *foot = keys != nullptr ? keys->GetParentNode() : nullptr;
        const float high = foot != nullptr ? foot->GetOffsetHeight() : 0;
        return high > 0 ? high : FOOT * full_map().dp;
    }
    void point_at(float x, float y);
    bool point_at_a_sign();
    void act(std::string_view input);
};

// The explored parts of the world with nothing between them known to join them: an area of each, the player's first
std::vector<int> AutomapView::State::parts() {
    const PortAutomapPlan *plan = port_automap_plan();
    std::vector<int> roots, reached;
    const auto take = [&](int map) {
        if (std::find(reached.begin(), reached.end(), map) != reached.end()) {
            return;
        }
        roots.push_back(map);
        reached.push_back(map);
        for (const ChartArea &area : areas_from(map)) {
            reached.push_back(area.chart->map);
        }
    };
    if (plan != nullptr) {
        take(plan->map);
    }
    std::vector<int> others;
    for (int i = 0; i < port_automap_area_count(); i++) {
        const int map = port_automap_area_at(i);
        if (area_shows(map) && port_automap_shape(map) != nullptr) {
            others.push_back(map);
        }
    }
    std::sort(others.begin(), others.end());
    for (int map : others) {
        take(map);
    }
    return roots;
}

// the full map on the part of the world `root` is in, all of it in the box
void AutomapView::State::look_at(int root) {
    FullMap &map = full_map();
    const std::vector<ChartArea> areas = areas_from(root);
    PortAutomapPlayer player;
    port_automap_player(&player);
    map.root = root;
    measure();
    map.view = automap_fit(map.bounds, map.size.x, std::max(map.size.y - 2 * std::max(foot_height(), TITLE_BAR * map.dp), 1.0f));
    map.floor = 0;
    if (root == player.map) {
        map.floor_y = player.y;
    } else { // the fullest height
        map.floor_y = automap_next_floor(areas, -1.0e5f, false, port_automap.cheat_reveal != 0);
    }
    map.zoom_to = map.view.pixels_per_unit;
    map.hold_x = map.view.x, map.hold_z = map.view.z;
    map.hold_px = map.hold_py = 0;
}

// how far what is on it goes, where its places' names stand and how far out it zooms (again as areas come onto it)
void AutomapView::State::measure() {
    FullMap &map = full_map();
    const std::vector<ChartArea> areas = areas_from(map.root);
    PortAutomapPlayer player;
    port_automap_player(&player);
    map.areas = areas.size();
    map.bounds = {};
    map.regions.clear();
    std::map<int, MapBounds> regions;
    for (const ChartArea &area : areas) {
        const MapBounds bounds = automap_explored(std::span(&area, 1), port_automap.cheat_reveal != 0);
        map.bounds.add(bounds);
        regions[area.chart->map / 10].add(bounds);
    }
    for (const auto &[region, bounds] : regions) {
        if (bounds.count > 0) {
            map.regions.push_back({region * 10, static_cast<float>(bounds.sum_x / bounds.count),
                                   static_cast<float>(bounds.sum_z / bounds.count)});
        }
    }
    if (!map.bounds.any) {
        map.bounds.add(player.x, player.z, 1000);
    }
    const float fits =
        automap_fit(map.bounds, map.size.x, std::max(map.size.y - 2 * std::max(foot_height(), TITLE_BAR * map.dp), 1.0f))
            .pixels_per_unit;
    map.least = fits * 0.6f;
    map.most = std::max(map.size.y / CLOSEST, fits);
}

void AutomapView::State::open_full() {
    FullMap &map = full_map();
    const PortAutomapPlan *plan = port_automap_plan();
    if (map.size.x < 1 || map.size.y < 1 || plan == nullptr) {
        return;
    }
    if (charts().of(plan->map) == nullptr) {
        return; // (its chart is being made: the next picture)
    }
    look_at(plan->map);
    PortAutomapPlayer player;
    port_automap_player(&player);
    // (a wide part of the world: closer than all of it, about the player)
    const float closer = map.size.y / 14000.0f;
    if (player.map == map.root && map.view.pixels_per_unit < closer) {
        // ... but no emptier than it must be: the box's edge no farther out than the explored part's
        const auto within = [](float at, float from, float to, float half) {
            return to - from <= 2 * half ? (from + to) / 2 : std::clamp(at, from + half, to - half);
        };
        const float half_x = map.size.x / 2 / closer - 800, half_z = map.size.y / 2 / closer - 1300; // (the bars)
        map.view.x = map.hold_x = within(player.x, map.bounds.x0, map.bounds.x1, half_x);
        map.view.z = map.hold_z = within(player.z, map.bounds.z0, map.bounds.z1, half_z);
        map.view.pixels_per_unit = map.zoom_to = closer;
    }
    map.placed = true;
}

// zoomed by `factor` about the pixel (px, py) from the box's middle
void AutomapView::State::zoom(float factor, float px, float py) {
    FullMap &map = full_map();
    map.hold_px = px, map.hold_py = py;
    map.hold_x = map.view.x + map_right(px) / map.view.pixels_per_unit;
    map.hold_z = map.view.z + py / map.view.pixels_per_unit;
    map.zoom_to = std::clamp(map.zoom_to * factor, map.least, map.most);
}

void AutomapView::State::step_floor(bool up) {
    FullMap &map = full_map();
    const float y = automap_next_floor(areas_from(map.root), map.floor_y, up, port_automap.cheat_reveal != 0);
    PortAutomapPlayer player;
    port_automap_player(&player);
    if (y == map.floor_y) {
        return;
    }
    map.floor += up ? 1 : -1;
    // (back on the player's: exactly its height)
    map.floor_y = map.floor == 0 && map.root == player.map ? player.y : y;
}

void AutomapView::State::other_part(int step) {
    const std::vector<int> roots = parts();
    const auto now = std::find(roots.begin(), roots.end(), full_map().root);
    if (roots.size() < 2) {
        return;
    }
    const int count = static_cast<int>(roots.size());
    const int at = now != roots.end() ? static_cast<int>(now - roots.begin()) : 0;
    look_at(roots[static_cast<size_t>((at + step + count) % count)]);
}

// each picture: what is held moves it, the zoom eased
void AutomapView::State::move_full(float dt) {
    FullMap &map = full_map();
    const float zooming = (held[ZOOM_IN] ? 1.0f : 0.0f) - (held[ZOOM_OUT] ? 1.0f : 0.0f) + pad_zoom_in - pad_zoom_out;
    if (zooming != 0) {
        zoom(std::exp(zooming * ZOOM_SPEED * dt), 0, 0);
    }
    if (map.view.pixels_per_unit != map.zoom_to) {
        const float to = std::log(map.zoom_to), was = std::log(map.view.pixels_per_unit);
        const float next = was + (to - was) * (1 - std::exp(-18 * dt));
        map.view.pixels_per_unit = std::fabs(to - next) < 0.002f ? map.zoom_to : std::exp(next);
        map.view.x = map.hold_x - map_right(map.hold_px) / map.view.pixels_per_unit;
        map.view.z = map.hold_z - map.hold_py / map.view.pixels_per_unit;
    }
    float x = (held[RIGHT] ? 1.0f : 0.0f) - (held[LEFT] ? 1.0f : 0.0f) + stick_x;
    float z = (held[DOWN] ? 1.0f : 0.0f) - (held[UP] ? 1.0f : 0.0f) + stick_y;
    x = map_right(std::clamp(x, -1.0f, 1.0f)), z = std::clamp(z, -1.0f, 1.0f);
    const float speed = PAN_SPEED * map.size.y / map.view.pixels_per_unit * dt;
    map.view.x += x * speed, map.hold_x += x * speed;
    map.view.z += z * speed, map.hold_z += z * speed;
    // (what was explored never leaves the box's middle)
    map.view.x = std::clamp(map.view.x, map.bounds.x0, map.bounds.x1);
    map.view.z = std::clamp(map.view.z, map.bounds.z0, map.bounds.z1);
}

// the full map's words: where the player is, the floor looked at, the signs on it, the names of its places
void AutomapView::State::describe_full() {
    const FullMap &map = full_map();
    const std::vector<ChartArea> areas = areas_from(map.root);
    PortAutomapPlayer player;
    port_automap_player(&player);
    const std::vector<int> roots = parts();
    std::string heading = escaped(automap_area_name(map.root));
    if (roots.size() > 1) {
        const auto at = std::find(roots.begin(), roots.end(), map.root);
        heading += "<span class=\"part\">" + std::to_string(at - roots.begin() + 1) + " of " +
                   std::to_string(roots.size()) + "</span>";
    }
    put_text(title, heading);
    const std::string floors = map.floor == 0 ? (map.root == player.map ? "Your level" : "")
                                              : std::to_string(std::abs(map.floor)) +
                                                    (std::abs(map.floor) == 1 ? " level " : " levels ") +
                                                    (map.floor > 0 ? "up" : "down");
    put_text(floor, floors);
    std::string help = pad ? "Stick: move &nbsp; LT RT: zoom &nbsp; LB RB: level &nbsp; Y: fit"
                           : "Drag or arrows: move &nbsp; Point: name &nbsp; Wheel: zoom &nbsp; Page Up / Down: level &nbsp; Home: fit";
    if (roots.size() > 1) {
        help += pad ? " &nbsp; X: other places" : " &nbsp; Tab: other places";
    }
    put_text(keys, help + (pad ? " &nbsp; B: close" : " &nbsp; M or Esc: close"));

    // the legend: only what the map shows
    bool used[MAP_ICONS] = {};
    const auto use = [&](MapIcon icon) { used[static_cast<size_t>(icon)] = true; };
    if (port_automap.cheat_items != 0) {
        use(MapIcon::item), use(MapIcon::remains), use(MapIcon::container);
    }
    if (port_automap.cheat_mechanisms != 0) {
        use(MapIcon::mechanism), use(MapIcon::door);
    }
    if (port_automap.cheat_enemies != 0) {
        use(MapIcon::enemy), use(MapIcon::spawn);
    }
    if (placed_icons()[static_cast<size_t>(MapIcon::message)]) {
        use(MapIcon::message);
    }
    for (const PlacedActor &actor : placed_actors()) { // (people: only when one is on the map)
        use(actor.icon);
    }
    for (const ChartArea &area : areas) {
        const PortAutomapPlace *places = nullptr;
        const int count = port_automap_places_of(area.chart->map, &places);
        for (int i = 0; i < count; i++) {
            use(automap_place_icon(places[i].kind));
        }
        for (MapIcon icon : {MapIcon::save, MapIcon::merchant, MapIcon::heal, MapIcon::repair}) { // (those not used yet)
            if (placed_icons()[static_cast<size_t>(icon)]) {
                use(icon);
            }
        }
        const PortAutomapWay *ways = nullptr;
        const int way_count = port_automap_ways_of(area.chart->map, &ways);
        for (int i = 0; i < way_count; i++) {
            if (std::none_of(areas.begin(), areas.end(),
                             [&](const ChartArea &other) { return other.chart->map == ways[i].to; })) {
                use(MapIcon::way);
            }
        }
    }
    for (size_t i = 0; i < legend_rows.size(); i++) {
        if (legend_rows[i] != nullptr) {
            legend_rows[i]->SetClass("shown", used[i]);
        }
    }

    // the places' names, when there is more than one
    for (size_t i = 0; i < names.size(); i++) {
        if (names[i] == nullptr) {
            continue;
        }
        if (map.regions.size() < 2 || i >= map.regions.size()) {
            names[i]->SetClass("shown", false);
            continue;
        }
        const Region &region = map.regions[i];
        put_text(names[i], escaped(automap_area_name(region.map)));
        const float x = map.size.x / 2 + map_right(region.x - map.view.x) * map.view.pixels_per_unit;
        const float y = map.size.y / 2 + (region.z - map.view.z) * map.view.pixels_per_unit;
        names[i]->SetProperty(Rml::PropertyId::Left, Rml::Property(std::round(x), Rml::Unit::PX));
        names[i]->SetProperty(Rml::PropertyId::Top, Rml::Property(std::round(y), Rml::Unit::PX));
        names[i]->SetClass("shown", x > 0 && y > 0 && x < map.size.x && y < map.size.y);
    }
}

// the signs under the mouse, named beside it
void AutomapView::State::describe_pointed() {
    const FullMap &map = full_map();
    const float x = mouse_x - map.at.x, y = mouse_y - map.at.y;
    std::vector<MapSign> signs;
    // (not through the bars)
    if (pointing && !dragging && x >= 0 && x < map.size.x && y >= TITLE_BAR * map.dp &&
        y < map.size.y - foot_height()) {
        const auto add = [&](const PlacedSign &sign) {
            signs.push_back({map.size.x / 2 + map_right(sign.x - map.view.x) * map.view.pixels_per_unit,
                             map.size.y / 2 + (sign.z - map.view.z) * map.view.pixels_per_unit, sign.label});
        };
        for (const PlacedActor &actor : placed_actors()) {
            add(actor.sign);
        }
        for (const PlacedSign &sign : placed_signs()) {
            add(sign);
        }
    }
    const std::vector<const MapSign *> near = automap_signs_at(signs, x, y, POINT_REACH * map.dp);
    hint->SetClass("shown", !near.empty());
    if (near.empty()) {
        return;
    }
    std::string lines;
    for (size_t i = 0; i < near.size() && i < HINT_LINES; i++) {
        lines += "<div>" + escaped(near[i]->label) + "</div>";
    }
    if (near.size() > HINT_LINES) {
        lines += "<div>and " + std::to_string(near.size() - HINT_LINES) + " more</div>";
    }
    put_text(hint, lines);
    // on the side of the mouse with the room
    const float beside = 16 * map.dp;
    const bool leftward = x > map.size.x * 0.7f, upward = y > map.size.y * 0.7f;
    const auto put = [&](Rml::PropertyId id, Rml::PropertyId other, float at) {
        hint->SetProperty(id, Rml::Property(std::round(at), Rml::Unit::PX));
        hint->SetProperty(other, Rml::Property(Rml::Style::Left::Auto));
    };
    if (leftward) {
        put(Rml::PropertyId::Right, Rml::PropertyId::Left, map.size.x - x + beside);
    } else {
        put(Rml::PropertyId::Left, Rml::PropertyId::Right, x + beside);
    }
    if (upward) {
        put(Rml::PropertyId::Bottom, Rml::PropertyId::Top, map.size.y - y + beside / 2);
    } else {
        put(Rml::PropertyId::Top, Rml::PropertyId::Bottom, y + beside / 2);
    }
}

void AutomapView::State::point_at(float x, float y) {
    mouse_x = x, mouse_y = y;
    pointing = true;
    pad = false;
}

// (for --debug-at map-point: as if the mouse moved to the sign nearest the middle)
bool AutomapView::State::point_at_a_sign() {
    const FullMap &map = full_map();
    const PlacedSign *best = nullptr;
    const auto away = [&](const PlacedSign &sign) { return std::hypot(sign.x - map.view.x, sign.z - map.view.z); };
    for (const PlacedSign &sign : placed_signs()) {
        if (best == nullptr || away(sign) < away(*best)) {
            best = &sign;
        }
    }
    for (const PlacedActor &actor : placed_actors()) {
        if (best == nullptr || away(actor.sign) < away(*best)) {
            best = &actor.sign;
        }
    }
    if (best == nullptr) {
        return false;
    }
    point_at(map.at.x + map.size.x / 2 + map_right(best->x - map.view.x) * map.view.pixels_per_unit,
             map.at.y + map.size.y / 2 + (best->z - map.view.z) * map.view.pixels_per_unit);
    return true;
}

AutomapView::AutomapView() : state_(std::make_unique<State>()) {}

AutomapView::~AutomapView() = default;

bool AutomapView::load(Rml::Context &context) {
    State &s = *state_;
    s.document = context.LoadDocument("automap.rml");
    if (s.document == nullptr) {
        return false;
    }
    s.mini = s.document->GetElementById("mini");
    s.mini_name = s.document->GetElementById("mini-name");
    s.full = s.document->GetElementById("full");
    s.title = s.document->GetElementById("title");
    s.floor = s.document->GetElementById("floor");
    s.keys = s.document->GetElementById("keys");
    s.hint = s.document->GetElementById("hint");
    for (size_t i = 0; i < s.legend_rows.size(); i++) {
        s.legend_rows[i] = s.document->GetElementById("legend-" + std::string(ICON_NAMES[i]));
    }
    if (Rml::Element *over = s.document->GetElementById("names")) {
        for (Rml::Element *&name : s.names) {
            name = over->AppendChild(s.document->CreateElement("place"));
        }
    }
    s.document->Hide();
    return s.mini != nullptr && s.mini_name != nullptr && s.full != nullptr && s.title != nullptr &&
           s.floor != nullptr && s.keys != nullptr && s.hint != nullptr;
}

void AutomapView::update() {
    State &s = *state_;
    for (MapPicture *picture : pictures()) {
        picture->forget_draws();
    }
    if (s.document == nullptr || s.mini == nullptr || s.full == nullptr || s.title == nullptr) {
        return;
    }
    PortAutomapPlayer player;
    port_automap_player(&player);
    const PortAutomapPlan *plan = port_automap_plan();
    const bool on = port_automap.enabled != 0 && plan != nullptr;
    const bool full = on && port_automap_full_open() != 0;
    const bool mini = on && !full && port_automap.minimap != 0 && player.in_play != 0 && player.map == plan->map;
    const double now = port_wall_seconds();
    const float dt = static_cast<float>(std::clamp(now - s.updated_s, 0.0, 0.1));
    s.updated_s = now;
    if (mini != s.mini_shown) {
        s.mini->SetClass("shown", mini);
        s.mini_shown = mini;
    }
    if (full != s.full_shown) {
        s.full->SetClass("shown", full);
        s.full_shown = full;
        full_map().placed = false;
        std::fill(std::begin(s.held), std::end(s.held), false);
        s.dragging = s.pointing = false;
        placed_signs().clear();
        placed_actors().clear();
        for (MapPicture *picture : pictures()) {
            picture->forget_still();
        }
        s.stick_x = s.stick_y = s.pad_zoom_in = s.pad_zoom_out = 0;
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
    if (mini) {
        const bool named = port_automap.minimap_name != 0;
        if (named != s.mini_named) {
            s.mini_named = named;
            s.mini_name->SetClass("shown", named);
        }
        if (named) {
            s.put_text(s.mini_name, escaped(automap_area_name(plan->map)));
        }
    }
    if (full) {
        if (!full_map().placed) {
            s.open_full();
        }
        if (full_map().placed) {
            if (areas_from(full_map().root).size() != full_map().areas) {
                s.measure(); // (more came onto it: the cheats' are read as it is looked at)
            }
            s.move_full(dt);
            s.describe_full();
            s.describe_pointed();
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

void AutomapView::follow(Frame &frame) {
    if (!state_->shown) {
        return;
    }
    PortAutomapPlayer player;
    port_automap_player_shown(port_wall_seconds(), &player);
    for (MapPicture *picture : pictures()) {
        picture->follow(frame, player);
    }
}

bool AutomapView::shown() const { return state_->shown; }

void AutomapView::State::act(std::string_view input) {
    FullMap &map = full_map();
    if (input == "close") {
        port_automap_set_full_open(0);
    } else if (input == "zoom-in") {
        zoom(WHEEL_STEP, 0, 0);
    } else if (input == "zoom-out") {
        zoom(1 / WHEEL_STEP, 0, 0);
    } else if (input == "floor-up" || input == "floor-down") {
        step_floor(input == "floor-up");
    } else if (input == "fit") {
        look_at(map.root);
    } else if (input == "next" || input == "previous") {
        other_part(input == "next" ? 1 : -1);
    }
}

bool AutomapView::press(std::string_view input) {
    static constexpr std::string_view inputs[] = {"close",    "zoom-in", "zoom-out", "floor-up",
                                                  "floor-down", "fit",     "next",     "previous", "point"};
    if (!state_->full_shown || !full_map().placed ||
        std::find(std::begin(inputs), std::end(inputs), input) == std::end(inputs)) {
        return false;
    }
    if (input == "point") {
        return state_->point_at_a_sign();
    }
    state_->act(input);
    return true;
}

bool AutomapView::event(const SDL_Event &event) {
    State &s = *state_;
    FullMap &map = full_map();
    if (port_automap_holds_game() == 0) {
        return false;
    }
    switch (event.type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP: {
        const bool down = event.type == SDL_EVENT_KEY_DOWN;
        const SDL_Scancode key = event.key.scancode;
        s.pad = false;
        for (const KeyHeld &k : KEYS_HELD) {
            if (k.key == key) {
                s.held[k.held] = down;
                return true;
            }
        }
        const char *act = key == SDL_SCANCODE_ESCAPE     ? "close"
                          : key == SDL_SCANCODE_PAGEUP   ? "floor-up"
                          : key == SDL_SCANCODE_PAGEDOWN ? "floor-down"
                          : key == SDL_SCANCODE_HOME     ? "fit"
                          : key != SDL_SCANCODE_TAB      ? nullptr
                          : (event.key.mod & SDL_KMOD_ALT) != 0 ? nullptr
                          : (event.key.mod & SDL_KMOD_SHIFT) != 0 ? "previous"
                                                                  : "next";
        if (act == nullptr) {
            return false; // (the map's own key, full screen, a quick save: the window's)
        }
        if (down && !event.key.repeat && (map.placed || key == SDL_SCANCODE_ESCAPE)) {
            s.act(act);
        }
        return true;
    }
    case SDL_EVENT_MOUSE_WHEEL:
        if (map.placed && event.wheel.y != 0) {
            if ((SDL_GetModState() & SDL_KMOD_SHIFT) != 0) {
                s.step_floor(event.wheel.y > 0);
            } else {
                const float d = State::density(event);
                s.zoom(std::pow(WHEEL_STEP, event.wheel.y), event.wheel.mouse_x * d - map.at.x - map.size.x / 2,
                       event.wheel.mouse_y * d - map.at.y - map.size.y / 2);
            }
        }
        return true;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        s.dragging = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button != SDL_BUTTON_RIGHT;
        return true;
    case SDL_EVENT_MOUSE_MOTION:
        s.point_at(event.motion.x * State::density(event), event.motion.y * State::density(event));
        if (s.dragging && map.placed) {
            const float d = State::density(event) / map.view.pixels_per_unit;
            const float x = map_right(event.motion.xrel) * d;
            map.view.x -= x, map.hold_x -= x;
            map.view.z -= event.motion.yrel * d, map.hold_z -= event.motion.yrel * d;
        }
        return true;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP: {
        const bool down = event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
        s.pad = true;
        s.pointing = false;
        const char *act = nullptr;
        switch (event.gbutton.button) {
        case SDL_GAMEPAD_BUTTON_DPAD_LEFT: s.held[LEFT] = down; return true;
        case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: s.held[RIGHT] = down; return true;
        case SDL_GAMEPAD_BUTTON_DPAD_UP: s.held[UP] = down; return true;
        case SDL_GAMEPAD_BUTTON_DPAD_DOWN: s.held[DOWN] = down; return true;
        case SDL_GAMEPAD_BUTTON_EAST: act = "close"; break;
        case SDL_GAMEPAD_BUTTON_NORTH: act = "fit"; break;
        case SDL_GAMEPAD_BUTTON_WEST: act = "next"; break;
        case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: act = "floor-up"; break;
        case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: act = "floor-down"; break;
        default: return false;
        }
        if (down) {
            s.act(act);
        }
        return true;
    }
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
        const float full = 32767.0f - STICK_DEAD;
        const float v = static_cast<float>(event.gaxis.value);
        const float past = std::fabs(v) <= STICK_DEAD ? 0.0f : std::copysign((std::fabs(v) - STICK_DEAD) / full, v);
        switch (event.gaxis.axis) {
        case SDL_GAMEPAD_AXIS_LEFTX: case SDL_GAMEPAD_AXIS_RIGHTX: s.stick_x = past; break;
        case SDL_GAMEPAD_AXIS_LEFTY: case SDL_GAMEPAD_AXIS_RIGHTY: s.stick_y = past; break;
        case SDL_GAMEPAD_AXIS_LEFT_TRIGGER: s.pad_zoom_out = std::max(past, 0.0f); break;
        case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER: s.pad_zoom_in = std::max(past, 0.0f); break;
        default: break;
        }
        if (past != 0) {
            s.pad = true;
            s.pointing = false;
        }
        return true;
    }
    default:
        return false;
    }
}

} // namespace ui
