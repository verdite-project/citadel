# Dear ImGui

[Dear ImGui](https://github.com/ocornut/imgui) by Omar Cornut, release `v1.92.9b` (the release Holyland and Zeptar
vendor), copied from the release unchanged. MIT licence: see `LICENSE.txt`.

It draws the F1 developer menu (`port/ui/dev_menu.cpp`, docs/DEV_MENU.md) over the game's picture.

| file | what it is |
| --- | --- |
| `imgui*.cpp`, `imgui*.h`, `imconfig.h`, `imstb_*.h` | the library |
| `backends/imgui_impl_sdl3.*` | the platform backend: SDL3's events, the mouse, the keyboard and game controllers |
| `backends/imgui_impl_sdlrenderer3.*` | the renderer backend: draws with the window's `SDL_Renderer` (port/platform/window_sdl.c) |

Not copied: the demo, the examples, the misc folder and the other backends.

Keep these files as they are upstream, so they can be updated by copying a newer release over them. The port's own
code goes in `port/ui/`.
