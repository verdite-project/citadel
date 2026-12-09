/* Instant mouse look, as Holyland's (its port/include/port/mouse_lead.h): with pictures between the game's frames
   (docs/PACING.md, --frame-rate 60 and up), each picture between shows the mouse's turn by the time it is shown, not
   when the game's frame that spends it is.

   Without it, a turn of the mouse reaches the screen late: it is read on the window's thread, Player_Update spends
   it at the game's next pass (30 a second), Camera_Update builds the view from the turn of the pass before
   (ActorBody.prev_rot), and the pictures between then move the 3D to it over two more vblanks. With it, every
   picture between is drawn turned on by what the hand has moved that the picture does not show yet:

       the hand - (spent at the frame shown, A, mixed t of the way to the spent at the frame drawn, B)

   "Spent" is the mouse turn the game had added when it built that frame's view (port_mouse_lead_spent_total, kept
   with the frame's camera); "the hand" is that and the motion read and not yet spent. Both are kept wrapped to
   [-pi, pi); their differences are wrapped too. Each picture is given the hand MOUSE_LEAD_DELAY_VBLANKS before its
   time, mixed between the readings about it: moving on in every picture, never past where the hand stopped.

   Where Citadel differs: Holyland turns a camera of its own; Citadel's scene renderer has none (it moves each
   batch's clip matrix, docs/SCENE_RENDERER.md). So the turn is given to the renderer as one matrix, C, that each
   3D batch's clip matrix is multiplied by (mouse_lead_clip_turn): the view turned about the eye, in the frame's own
   clip space. The view is turned as Camera_Update builds it (from the player's yaw, pitch, the fall's pitch and the
   roll), the pitch held within the game's limit.

   port/platform/mouse_lead.c. The spent total is the game's thread's; the readings are shared with the window's
   and the renderer's threads behind a lock. */
#ifndef PORT_MOUSE_LEAD_H
#define PORT_MOUSE_LEAD_H

#ifdef __cplusplus
extern "C" {
#endif

#define MOUSE_LEAD_PITCH_LIMIT_RAD 1.0471976 /* the game's: Player_Update holds ActorBody.rot.x within pi/3 */
#define MOUSE_LEAD_DELAY_VBLANKS 2.0         /* a picture shows the hand this long before its time */
#define MOUSE_LEAD_READINGS 512              /* readings kept */

typedef struct {
    double yaw_rad;   /* added to the player's yaw (ActorBody.rot.y's way: port_mouse_look's) */
    double pitch_rad; /* added to its pitch (rot.x's way) */
} MouseTurn;

/* The angles a frame's view was built from (Camera_Update): ActorBody.prev_rot, and ActorCtl.fall_pitch */
typedef struct {
    float pitch_rad; /* prev_rot.x: the player's, held within MOUSE_LEAD_PITCH_LIMIT_RAD */
    float fall_pitch_rad;
    float roll_rad; /* prev_rot.z */
    float yaw_rad;  /* prev_rot.y */
} MouseLeadView;

/* ---- The game's thread ---- */

/* port_mouse_look: the turn the player's update adds this pass, out of what was waiting (the hand is where it was) */
void port_mouse_lead_spent(MouseTurn spent);
/* All the turn spent so far, wrapped */
MouseTurn port_mouse_lead_spent_total(void);

/* ---- The window's thread (or any) ---- */

/* After each read of the mouse, at_vblanks the time of the read in vblanks (its vblank and how far into it): the
   motion read and not yet spent (zero outside play), with the spent total as the game's thread last gave it. A
   reading no later than the one before replaces it; one more than a vblank before it starts the readings again (a
   save state loaded). */
void port_mouse_lead_waiting(MouseTurn waiting, double at_vblanks);

/* ---- The renderer's thread ---- */

/* The turn to add to the picture t of the way (0 to 1) from the frame shown to the frame drawn, given what each
   had spent; the picture's time in vblanks */
MouseTurn port_mouse_lead_ahead(MouseTurn spent_shown, MouseTurn spent_drawn, double t, double picture_vblank);
/* The hand a picture at picture_vblank is given (MOUSE_LEAD_DELAY_VBLANKS before it) */
MouseTurn port_mouse_lead_hand(double picture_vblank);
/* What the hand has moved since `hand` to its place at at_vblanks, wrapped; none before the first reading */
MouseTurn port_mouse_lead_since(MouseTurn hand, double at_vblanks);
/* When the newest reading was read, in vblanks (-1: none yet) */
double port_mouse_lead_newest_vblanks(void);
/* Forgets every reading and the spent total (a new session; the tests) */
void port_mouse_lead_reset(void);

/* ---- The math (any thread) ---- */

/* The frame's view angles turned on by `turn`: the yaw added, the pitch added and held within
   MOUSE_LEAD_PITCH_LIMIT_RAD (or where it already is, past it) */
MouseLeadView mouse_lead_turned(MouseLeadView view, MouseTurn turn);
/* C, in libvu0's layout (m[row][col], row vectors: a point's clip place is p * clip): a clip matrix built from the
   view at `view` (clip = model * view matrix * view_clip), multiplied by C (clip * C), is the clip matrix built from
   the view turned on by `turn` about the eye: C = view_clip^-1 * Q * view_clip, Q the turn in the view's space.
   view_clip: the frame's (frame_view_clip). 0 (C the identity) when view_clip has no inverse. */
int mouse_lead_clip_turn(const float view_clip[4][4], MouseLeadView view, MouseTurn turn, float c[4][4]);

#ifdef __cplusplus
}
#endif

#endif
