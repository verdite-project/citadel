// (developers) STA_OVERLAY_CHECK=FILE: whether the overlays reached the screen as they were recorded. Each picture's
// overlays are drawn into a texture of their own, with everything else of the picture left as it is; every so many
// pictures those textures are read, the same recordings drawn again with the GPU idle, and the two compared. A line for
// each picture:
//
//     picture  wall s  again  pixels of its letters  of them wrong  text draws  text draws new since the last picture
//     triangles before its text
//
// (docs/AUTOMAP.md, "Text that jittered".) The overlays are not on the window then: for a hidden one.
#pragma once

#include <SDL3/SDL.h>

#include <cstdint>
#include <cstdio>
#include <functional>
#include <vector>

#include "ui_frame.hpp"

namespace ui {

class OverlayCheck {
  public:
    using DrawFrame = std::function<void(const Frame &)>;
    OverlayCheck();
    ~OverlayCheck();
    OverlayCheck(const OverlayCheck &) = delete;
    OverlayCheck &operator=(const OverlayCheck &) = delete;

    bool on() const { return file_ != nullptr; }
    // `frame` drawn with `draw` into a texture, and looked at later
    void picture(SDL_Renderer *renderer, const Frame &frame, bool again, double now_s, const DrawFrame &draw);

  private:
    struct Kept {
        SDL_Texture *texture = nullptr;
        Frame frame;
        bool again = false;
        double at_s = 0;
    };
    void compare(SDL_Renderer *renderer, const DrawFrame &draw);
    std::FILE *file_ = nullptr;
    std::vector<Kept> kept_;
    size_t count_ = 0;
    uint64_t number_ = 0;
    std::vector<uint64_t> text_before_;
};

} // namespace ui
