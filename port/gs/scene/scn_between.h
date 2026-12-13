// Pictures between game frames (docs/SCENE_RENDERER.md, "Pictures between"): Holyland's design (its
// docs/plans/scene-renderer-design.md, part 7: "the frame's scene drawn again" at time t) cut to what Citadel's scene
// has. A picture between at time t (0: the game frame shown, 1: the frame drawn after it, shown next) is the frame
// drawn's scene drawn again, each mesh batch's matrices t of the way from where the frame before had them. This file
// finds each batch of the frame in the frame before, by its shape, and moves its matrices; the drawer
// (scn_vulkan.cpp) draws the scene again with them.
//
// No Vulkan, no state: any thread.
#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "port/gs_backend.h"
#include "port/mouse_lead.h"
#include "scn_scene.h"

namespace scn {

// A batch that turned more than this between two game frames (radians, as Holyland's INTERP_MAX_TURN), whose origin
// moved on the screen by more than between_max_move_pixels, or came nearer the eye or went farther by more than
// between_max_approach, jumped: a cut, drawn where the frame has it (a thing spinning fast, a jump of the camera, or
// two batches of one shape that are not the same thing, as a row of pillars along a corridor)
inline constexpr double between_max_turn = 0.8;
inline constexpr double between_max_move_pixels = 320.0; // (half the picture's width)
// (the world's units: the player walks about 14 a game frame; turning leaves the distance as it is)
inline constexpr double between_max_approach = 128.0;

// A game frame's mesh batches and model records, kept to be found again in the next one
struct FrameMeshes {
    std::vector<MeshInstance> instances;
    std::vector<MeshMatrices> matrices;
    std::vector<RecordPlace> records;
    std::vector<SceneCamera> cameras;

    bool empty() const { return instances.empty() && records.empty(); }
};

// What matrices_between did with the frame's batches and records
struct BetweenCount {
    uint32_t moved = 0;    // found in the frame before and moved
    uint32_t cut = 0;      // found, but jumped (is_cut): drawn where the frame has them (a record: moved with its
                           // camera only)
    uint32_t unpaired = 0; // not in the frame before (come into view, or their vertices changed; a record: moved with
                           // its camera only)
};

// Matrix a (the frame before's) t of the way to b (the frame's), element by element. Each is a projection (the same
// in both) times where the batch is seen from (the camera and the batch's own place, a rigid move), so this is the
// rigid move t of the way, element by element: a turn by an angle a comes out shrunk to |1 - t + t e^(ia)| of its
// size (cos(a / 2) half way: 0.13% smaller at the 0.1 radians a game frame of a fast turn). Holyland slerps its
// camera; Citadel's scene has no camera of its own, only each batch's matrices.
void matrix_between(const float a[16], const float b[16], float t, float out[16]);

// Whether moving a batch from a (the frame before's matrices, one index) to b (the frame's) is a cut: turned by more
// than between_max_turn (the angle of clip(b) times clip(a)'s inverse, a turn as the projection sees it), its origin's
// distance from the eye changed by more than between_max_approach, or its origin, in view in both, moved by more than
// between_max_move_pixels on the screen. Matrices with no inverse are a cut.
bool is_cut(const MeshMatrices &a, const MeshMatrices &b);

// The frame's mesh matrices (frame.mesh_matrices) at time t: each mesh batch found in `before` (the same shape; of
// several, the nearest pairs by the first clip matrix taken first, each taken once) moved t of the way from there,
// and each model record as records_between moves it
std::vector<MeshMatrices> matrices_between(const FrameMeshes &before, const Scene &frame, float t,
                                           BetweenCount &count);

// The model records' matrices at time t (into `out`, frame.mesh_matrices or a copy; docs/plans/native-renderer.md,
// step 2d). Each record is found in `before` by its identity and mesh (the n-th draw of one with the n-th) and the
// same count of bones; its cameras by their number in the frame. A record found is seen through its camera t of the
// way from the frame before's (element by element: the cameras of two frames differ by the eye's move, the view's
// turn being taken out before, frame_before_seen_from_frame) with its bones t of the way (bone_between); fixed to the
// view, its bones as the eye sees them (view times bone) t of the way, through the frame's projection. A record not
// found, or that jumped (is_cut, as a batch), is moved with its camera only (none when its camera is not paired or
// jumped). Each is the frame's matrices plus the change, worked in doubles, so at t 1 a record is where the frame has
// it to the bit.
void records_between(const FrameMeshes &before, const Scene &frame, float t, std::vector<MeshMatrices> &out,
                     BetweenCount &count);

// Bone matrix a (VU layout) t of the way to b: its rotation by the shorter turn (slerp), the rest of its linear part
// (its stretch) and its place along the line. False when either has no rotation in it (an axis of nothing) or they
// are turned nearly half way apart (more than 3 radians: which way round is not sure), or moved apart by more than
// bone_max_move.
inline constexpr double bone_max_move = 400.0; // the world's units (Holyland's INTERP_MAX_MOVE)
bool bone_between(const double a[16], const double b[16], double t, double out[16]);

// What turn_ahead did with the matrices
struct LeadCount {
    uint32_t turned = 0; // drawn through one of the frame's projections: turned
    uint32_t other = 0;  // through neither (not the player's view): drawn as they are
    uint32_t view_fixed = 0; // fixed to the view (mesh_view_fixed: the first-person arms): drawn as they are
};

// Instant mouse look (port/include/port/mouse_lead.h): each of `matrices` drawn as if the frame's view were turned on
// by `ahead` about the eye, its screen and clip matrices each multiplied by that projection's C
// (mouse_lead_clip_turn), the projection found by mouse_lead_projection_of; those fixed to the view (mesh_view_fixed)
// left where they are on the screen, as a turn of the view leaves them
LeadCount turn_ahead(std::vector<MeshMatrices> &matrices, const MouseLeadFrame &frame, MouseTurn ahead);

// Triangles placed on the frame (the game's shadow volumes, the world's triangles VU1 kicked: ScreenPoints; three
// points each: x, y the frame's GS pixels, less `offset`, its XYOFFSET; z the GS's), as turn_ahead turns the
// batches: seen through the frame's main projection, the view turned on by `ahead` about the eye; with
// PointTexture::perspective their S T Q too (divided by the turned point's w, not the frame's). A triangle with a
// corner turned behind the eye is left out (its corners made one). False (the points as they were) when that
// projection cannot be turned.
bool turn_screen_points(std::span<Vertex> points, const MouseLeadFrame &frame, MouseTurn ahead, const float offset[2],
                        PointTexture texture);

// A batch as the scene keeps it (its matrices the four from `matrices`): the shape of its vertices (object space, and
// the matrix that places each), and which matrices they use
MeshInstance mesh_instance(std::span<const PortGsMeshVertex> vertices, uint32_t matrices);

} // namespace scn
