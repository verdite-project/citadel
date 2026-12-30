/* The game's world moved as a whole. Each area has its own origin; when the player comes into another, the game puts
   the world's origin there and moves everything it holds, the view too (Map_RecenterWorld). A picture between the two
   frames either side of that needs the first one moved likewise (port/gs/scene/scn_model_motion.h, move_world). One
   thread: the game's. */
#ifndef PORT_WORLD_MOVE_H
#define PORT_WORLD_MOVE_H

#ifdef __cplusplus
extern "C" {
#endif

/* (Map_RecenterWorld) Everything is this much further on in the next frame sent */
void port_world_moved(float x, float y, float z);
/* (port_draw_frame_sent) */
void port_world_frame_sent(void);

typedef struct {
    double by[3];
} PortWorldMove;

/* How far the last frame sent has the world moved, in all since the start (posted with each vblank to the renderer) */
PortWorldMove port_world_move(void);

#ifdef __cplusplus
}
#endif

#endif
