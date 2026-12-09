/* The 3D view's field (Holyland's --fov, game/fov.c): the horizontal field at 4:3 the player chooses, as a scale of
   the game's projection.

   STA's projection (Camera_UpdateView, patched) has a focal length of 320 / tan(fov / 2) for the 640-wide picture,
   fov being game_settings.fov: 75 degrees across at 4:3 (the bow's scope narrows it while it zooms). Multiplying
   the focal length by a factor scales the picture's x and y together, as a zoom; the widescreen scales x alone. The
   chosen field is turned into that factor: the tangent of half the game's field over the tangent of half the
   chosen one, so a scope's zoom is kept, relative to the chosen field. The model culling (Mdl_Draw's frustum) is
   widened by the same factor. 75 is exactly 1: a run with the default sends the game the same matrices as before.

   (the game's thread) */
#ifndef PORT_FOV_H
#define PORT_FOV_H

#ifdef __cplusplus
extern "C" {
#endif

#define PORT_FOV_GAME 75  /* degrees across at 4:3: the game's own (game_settings.fov) */
#define PORT_FOV_LEAST 30 /* --fov and settings.json's "fov" range (Holyland's) */
#define PORT_FOV_MOST 120

/* The projection's scale for a field of `degrees` across at 4:3: 1 for PORT_FOV_GAME (exactly) and for anything
   outside PORT_FOV_LEAST..PORT_FOV_MOST; less than 1 wider, more than 1 narrower */
float port_fov_scale_of(int degrees);

/* port_fov_scale_of(port_options.fov) */
float port_fov_scale(void);

#ifdef __cplusplus
}
#endif

#endif
