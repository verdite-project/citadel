# RmlUi

[RmlUi](https://github.com/mikke89/RmlUi) 6.3 (tag `6.3`, commit `ba95ffe8bfb6370efb2cdcca927eaad4710c5413`),
copied as it is (the same copy as Holyland's). MIT licence: see `LICENSE.txt`.

The overlays over the game's picture (`port/ui/`, docs/PROFILING.md, docs/FLASH_RECORDER.md): the profiler (Shift+P)
and the notices (the flash recorder's, F8). Documents and style sheets laid out and drawn as triangles, which
`port/ui/ui_render.cpp` records and the window draws with SDL's renderer (`port/ui/overlay.cpp`). Built by
`cmake/rmlui.cmake` with its FreeType font engine (`third_party/freetype`).

Kept: `Include/RmlUi/{Core,Config,Core.h}` (with `Core/Containers/`: robin_hood and itlib, MIT, their licence in
`Containers/LICENSE.txt`) and `Source/Core`. Left out: the debugger, Lua, SVG and Lottie plugins, the backends,
samples, tests and its CMake files. To update: copy the same folders from a newer release, change the tag above,
check `cmake/rmlui.cmake`'s source list against `Source/Core/CMakeLists.txt`, and run the `ui_*` tests.

The F1 developer menu stays on Dear ImGui (`third_party/imgui`), as Holyland's F1 overlay does.
