# Anti-aliasing

`--antialias MODE` (or `"antialias"` in settings.json) smooths the picture's jagged edges. As Holyland's, it runs
over the finished picture at the renderer's resolution, after the scanout makes it and before anything reads it
(the window, a read-back, `--dump-frames`).

| Mode   | What it does |
|--------|--------------|
| `off`  | The picture as drawn. The default: the PS2's look, pixel for pixel. |
| `fxaa` | FXAA (the "quality" form, as Holyland's `pcr_fxaa.h`): where the brightness changes sharply, it finds the edge's direction and blends across it. Cheap; softens fine texture a little. |

Only the scene renderer (the default) has it. With `--renderer native` or `gs` the option is said in the log and the
picture is drawn as it is.

## How

`port/include/port/antialias.h` is the methods' table, by number and name. The scene renderer
(`port/gs/scene/scn_vulkan.cpp`, `record_shown`) has the scanout draw into a second image per picture slot (made the
first time a method is on) and runs `shaders/scn_fxaa.comp` from it into the slot's picture. Reads are kept inside
the picture, so its edges do not blend with what is past them.

## Not yet (Holyland has them)

- SMAA 1x and SMAA T2x (the temporal one: the 3D jittered each frame, the last picture reprojected).
- Anisotropic filtering. The scene renderer filters textures itself, as the GS does (`scn_filter.glsl`), so the GPU's
  own anisotropic filtering does not apply as it does in Holyland's renderer.
