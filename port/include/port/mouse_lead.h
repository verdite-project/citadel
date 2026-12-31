/* Instant mouse look, as Holyland's (its port/include/port/mouse_lead.h): with pictures between the game's frames
   (docs/PACING.md, --frame-rate 60 and up), each picture between shows the mouse's turn by the time it is shown, not
   when the game's frame that spends it is.

   Without it, a turn of the mouse reaches the screen late: it is read on the window's thread, Player_Update spends
   it at the game's next pass (30 a second), Camera_Update builds the view from the turn of the pass before
   (ActorBody.prev_rot), and the pictures between then move the 3D to it over two more vblanks. With it, every
   picture between is drawn turned on by what the hand has moved that the picture does not show yet:

       the hand - (spent at the frame shown, A, mixed t of the way to the spent at the frame drawn, B)

   "Spent" is the mouse turn the game had added when it built that frame's view (MouseLeadFrame, posted to the
   renderer with each vblank): the total as the frame before's mark was kept, since the view is a pass behind the
   spending (Actors_UpdateAll copies rot into prev_rot before Player_Update adds the pass's turn; with this pass's
   turn counted too, every picture fell back by one pass's motion, a lag that changed with the mouse's speed);
   "the hand" is all the motion the window was given, the same amounts the game spends (Holyland's is the spent and
   what waits: Citadel's motion comes as the window's events, each a step of the hand). Their yaws are kept wrapped
   to [-pi, pi), and their differences too; their pitches are plain sums (a tilt is no circle: wrapped, a flick up
   of more than pi not yet spent turned the view down). The window reads the mouse every half millisecond while the
   game's thread waits and works (port_window_read_motion, as Holyland's), not only at each vblank, and each picture is turned as the
   renderer begins it, to the hand a steady time before it is shown (scn::TurnLead, port/gs/scene/scn_turn_lead.h, as
   Holyland's): the turn is on the screen a few milliseconds after the hand's (until 2026-12-12 the hand 33 ms before
   each picture's time, read once a vblank).

   Every picture of the 3D is a picture between, on one clock (docs/PACING.md), as Holyland's: a game frame's vblank
   too, at its tick, so none falls back from the one before (a frame's own drawing, made two vblanks before it is
   shown, could have only the hand from then). The pictures between take the view's turn out of their moving (the
   frame before seen from the frame's view) and turn the picture as one, so a fast turn neither shrinks the picture
   nor cuts its batches; they draw what the game's frame left out past its edge (docs/SCENE_RENDERER.md), and the game
   leaves out nothing around the eye while this is on (Gfx_SphereInFrustum: as Holyland's pictures between draw what
   its game leaves out behind the player), so the turn ahead is never held: a fast turn's is 100 degrees and more (the
   game's picture is about 110 ms behind the hand). Until 2026-12-12 the game's culling was widened by 48 degrees a
   side and the turn held to it: past about 450 degrees a second the picture fell up to 60 degrees behind the hand and
   caught up once the mouse slowed, a drag then a lurch.

   Where Citadel differs: Holyland turns a camera of its own; Citadel's scene renderer has none (it moves each
   batch's clip matrix, docs/SCENE_RENDERER.md). So the turn is given to the renderer as one matrix, C, that each
   3D batch's clip matrix is multiplied by (mouse_lead_clip_turn): the view turned about the eye, in the frame's own
   clip space. The view is turned as Camera_Update builds it (from the player's yaw, pitch, the fall's pitch and the
   roll), the pitch held within the game's limits.

   port/platform/mouse_lead.c. Its state is shared by the game's, the window's and the renderer's threads behind one
   lock. The setting: "controls": {"mouse_lead": false} (port/include/port/controls.h), off by default. */
#ifndef PORT_MOUSE_LEAD_H
#define PORT_MOUSE_LEAD_H

#ifdef __cplusplus
extern "C" {
#endif

/* The game's: Player_Update holds ActorBody.rot.x (positive up) between pi/3 down and 35 degrees up */
#define MOUSE_LEAD_PITCH_DOWN_LIMIT_RAD 1.0471976
#define MOUSE_LEAD_PITCH_UP_LIMIT_RAD 0.6108653
#define MOUSE_LEAD_READINGS 4096 /* readings kept: two a motion event and one a read of a moving mouse (an 8,000 Hz \
                                    mouse's are a sixth of a second's) */

typedef struct {
    double yaw_rad;   /* added to the player's yaw (ActorBody.rot.y's way: port_mouse_look's) */
    double pitch_rad; /* added to its pitch (rot.x's way: positive up) */
} MouseTurn;

/* The angles a frame's view was built from (Camera_Update): ActorBody.prev_rot, and ActorCtl.fall_pitch */
typedef struct {
    float pitch_rad; /* prev_rot.x: the player's, positive up, held within the limits */
    float fall_pitch_rad;
    float roll_rad; /* prev_rot.z */
    float yaw_rad;  /* prev_rot.y */
} MouseLeadView;

/* What a game frame's pictures are turned from: its view, the turn spent when it was built, and its two
   projections (libvu0's m[row][col]: the main one, Camera_UpdateView's proj_view_screen and proj_view_clip, and
   VU1's, proj_vu1_view_screen and proj_vu1_view_clip; a batch is drawn through one of them) */
typedef struct {
    int valid; /* 0: the frame's view is not the player's (a fixed camera, a cut scene): nothing turned */
    MouseLeadView view;
    MouseTurn spent;
    float view_screen[2][4][4];
    float view_clip[2][4][4];
} MouseLeadFrame;

/* ---- The game's thread ---- */

/* port_mouse_look: the turn the player's update adds this pass */
void port_mouse_lead_spent(MouseTurn spent);
/* Camera_UpdateView, after the projections: this pass's frame, kept as the newest. view: the angles the player's view
   was built from (Camera_LeadView), NULL when the view is not the player's or the setting is off
   (port_mouse_look_lead) */
void port_mouse_lead_frame(const MouseLeadView *view, const float view_screen[2][4][4], const float view_clip[2][4][4]);
/* The newest frame (posted with each vblank to the renderer) */
MouseLeadFrame port_mouse_lead_newest_frame(void);

/* The mouse's yaw spent in all: how much of the player's (ActorBody.rot.y) is the mouse's, by its last update (the
   automap's arrow) */
double port_mouse_lead_spent_yaw(void);

/* ---- The window's thread ---- */

/* The mouse moved by `moved` (port_mouse_look_turn of the same motion the game will spend), at at_s on the wall
   clock (port_wall_seconds): the hand moves by it, a step (the hand just before it kept as it was) */
void port_mouse_lead_moved(MouseTurn moved, double at_s);
/* Motion not spent let go of (port_mouse_look_released): the hand moved back by it */
void port_mouse_lead_dropped(MouseTurn dropped, double at_s);
/* The mouse read at at_s, its motion up to then given (port_window_read_motion): a reading of the hand as it is, so
   a picture shown after it knows the hand had not moved by then (a still mouse is read as well as a moving one) */
void port_mouse_lead_read(double at_s);

/* ---- The renderer's thread ---- */

/* The turn to add to a picture t of the way (0 to 1) from the frame shown to the frame drawn, given what each had
   spent: the hand at hand_s on the wall clock (the picture's time less scn::TurnLead's lead) less the turn spent
   between theirs, mixed t of the way: the yaw wrapped, the pitch as it is (any size: mouse_lead_turned holds the
   view's). None before the first reading. */
MouseTurn port_mouse_lead_ahead(MouseTurn spent_shown, MouseTurn spent_drawn, double t, double hand_s);
/* The hand at at_s (mixed between the readings about it; the oldest before them, the newest after): all the motion
   moved and not dropped, the yaw wrapped */
MouseTurn port_mouse_lead_hand(double at_s);
/* When the newest reading was read (-1: none yet) */
double port_mouse_lead_newest_s(void);
/* Forgets every reading, the spent total and the frames (the tests) */
void port_mouse_lead_reset(void);

/* ---- The math (any thread) ---- */

/* The frame's view angles turned on by `turn`: the yaw added, the pitch added and held within
   MOUSE_LEAD_PITCH_DOWN_LIMIT_RAD and _UP_LIMIT_RAD (or where it already is, past one) */
MouseLeadView mouse_lead_turned(MouseLeadView view, MouseTurn turn);
/* C, in libvu0's layout (m[row][col], row vectors: a point's clip place is p * clip): a matrix built from the view
   at `view` through the projection `projection` (model * view matrix * projection), multiplied by C, is the one
   built from the view turned on by `turn` about the eye: C = projection^-1 * Q * projection, Q the turn in the
   view's space. 0 (C the identity) when the projection has no inverse. */
int mouse_lead_clip_turn(const float projection[4][4], MouseLeadView view, MouseTurn turn, float c[4][4]);
/* Which of the frame's projections a batch's matrices (screen, clip: libvu0's layout, as `float[16]`) were built
   through: 0 the main, 1 VU1's, -1 neither. With clip: screen is clip * view_clip^-1 * view_screen, within 1e-5 of
   its largest element (its Z column not compared: found again through the clip's z less its w, it has lost its
   precision). clip NULL (a draw VU1 does not clip: the clip matrix in its memory is another draw's): screen *
   view_screen^-1 is a model turned and stretched along its own axes (its three axes square to each other, as the
   game builds every model: rocks stretched twice, grass bobbing); through both, the one that stretches it least. */
int mouse_lead_projection_of(const MouseLeadFrame *frame, const float screen[16], const float clip[16]);

#ifdef __cplusplus
}
#endif

#endif
