// The profiler (Shift+P; docs/PROFILING.md): an RmlUi overlay over the whole window that shows everything at
// once, with no tabs or scrolling, while the game keeps the keyboard, mouse and controller. Its document is
// port/ui/res/profiler.rml (look: profiler.rcss), in the overlays' context (overlay.cpp). Ported from Holyland's.
//
// It shows the pictures shown against the screen's rate, the PC under the game (CPU speed, memory, the clock's cost);
// a bar a picture; one picture's timeline (every lane's zones, nested); each lane's and each zone's time a picture over
// the last seconds; the spikes; and the profile run's functions and GPU work. Its own keys, all with Shift and only
// while it shows (letters the game's keyboard controls leave free; Shift itself is L3 or R3, which the game sees
// pressed for as long as Shift is held, as in Holyland):
//
//   Shift+P  show / hide            Shift+O  hold what is shown still (the record goes on)
//   Shift+U  the timeline's picture: the newest, or the slowest of the last seconds
//   Shift+Y  the GPU's detail: by kind of work, or each dispatch
//   Shift+H  the profile run: start / stop      Shift+B  save it     Shift+N  copy everything as text
//
// While shown the frame profiler records (port_frame_profiler_want). All on the game's thread (the window's).
#pragma once

#include <memory>

union SDL_Event;

namespace Rml {
class Context;
}

namespace ui {

class ProfilerOverlay {
public:
    ProfilerOverlay();
    ~ProfilerOverlay();
    ProfilerOverlay(const ProfilerOverlay &) = delete;
    ProfilerOverlay &operator=(const ProfilerOverlay &) = delete;

    // Once, after Rml::Initialise and the fonts: its document loaded into context, hidden. False if it did not load.
    bool load(Rml::Context &context);
    // Its keys (above): true when the event was one of them, which nothing else may see
    bool event(const SDL_Event &event);
    // A key as if pressed with Shift ('P', 'O', 'U', 'Y', 'H', 'B', 'N'): true when it is one of its keys and the
    // overlay took it (the others only while it shows). --debug-at's.
    bool press(char key);
    void show(bool shown);
    bool shown() const;
    // Each picture it shows, before the context's Update: what is shown read again (a few times a second) and the
    // document's parts written where they changed
    void update();

    struct State; // (profiler_overlay.cpp's own)

private:
    std::unique_ptr<State> state_;
};

} // namespace ui
