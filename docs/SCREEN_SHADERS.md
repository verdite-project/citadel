# Screen shaders

`--screen-shader NAME` (or `"screen_shader"` in settings.json) draws the picture like a CRT or a taped copy shows
it, as Holyland's. Off by default.

| Name          | What it does |
|---------------|--------------|
| `off`         | The picture as drawn. |
| `scanlines`   | Dark gaps between the game's lines. |
| `crt`         | Timothy Lottes' CRT (public domain): a flat tube, an aperture grille. |
| `crt_curved`  | The same on a curved tube, a shadow mask. |
| `crt_hyllian` | Hyllian's CRT (MIT, its licence in `screen_hyllian.glsl`): beams that widen with brightness, a phosphor mask. |
| `retro`       | The retro look: pixels, colour depth, dithering, tint, scanlines, curvature, vignette, and the tape's faults. |

Their settings are settings.json keys, each Holyland's name, range and default (`port_look_setting`'s table in
`port/platform/screen_shader.c`): `crt_mask` (0 none, 1 aperture, 2 aperture 4K, 3 slot, 4 slot 4K, 5 dot, 6 dot 4K,
7 TV), `crt_curvature`, `crt_scanlines`, `crt_brightness`, and `retro_pixels`, `retro_bits`, `retro_dither`
(0 none, 1 Bayer 2x2, 2 Bayer 4x4, 3 Bayer 8x8, 4 noise), `retro_dither_amount`, `retro_gray`, `retro_tint`
(0 none, 1 sepia, 2 green, 3 amber, 4 cold, 5 purple, 6 blue, 7 red, 8 pink), `retro_gamma`, `retro_contrast`,
`retro_saturation`, `retro_scanlines`, `retro_curvature`, `retro_vignette`, `retro_brightness`, and the tape's
`retro_vhs_chroma`, `retro_vhs_wobble`, `retro_vhs_noise`, `retro_vhs_cut`, `retro_vhs_slip`, `retro_vhs_bars`.

F1's menu shows them under the Screen Shader row in Graphics, as Holyland's Display rows do: CRT's with Hyllian CRT
chosen, Retro's and VHS's with Retro, and Retro's Preset row (Holyland's presets but its King's Field one: CRT, VHS,
PS1, Game Boy, Amber Terminal, 1-Bit), which sets every retro setting at once and reads Custom once a row changes one.

## Where it runs, and how that differs from Holyland

Holyland draws these into the window, at the window's size, in its own Vulkan presenter. Citadel's window draws
through SDL's renderer, which takes no shaders of ours, so here the shader is the scene renderer's last pass over the
picture (after the anti-aliasing), at the picture's size (`--scale`), before the window scales it: `record_screen` in
`port/gs/scene/scn_vulkan.cpp`, the shaders in `port/gs/scene/shaders/scn_screen_*.comp`, Holyland's turned into
compute (`screen.glsl`, `screen_main.glsl`). So:

- The beams follow the picture's pixels, not the window's: at `--scale 1` a beam is two lines and only 2 pixels
  high, too few for the gaps to show (they fade out below 3); `--scale 2` or `3` gives them room.
- The phosphor masks are in the picture's pixels, then scaled with it to the window.
- `--dump-frames` and the window's read-backs show the shader too.
- The tape's clock counts pictures (a sixtieth of a second each), not the wall's time.
- Only the scene renderer has it; the other renderers draw the picture as it is.
