/* The window on SDL3 (port/include/port/window.h): the scanned-out picture drawn 4:3 and letterboxed, and the
   keyboard, the mouse's buttons and the first gamepad as the DualShock 2 (port/include/port/input.h), through the
   player's bindings (port/include/port/controls.h). On the renderer's Vulkan device (the
   scene renderer's) SDL's Vulkan renderer draws the picture from the renderer's own image, wrapped as a texture;
   otherwise the picture's pixels go into a streaming texture. The port's
   own keys are a table: a new one is a new row. The developer menu (port/include/port/dev_menu.h) gets every event first,
   draws over the picture, filters the pad while it is open, and holds the game here while it is paused. The overlays
   (port/include/port/overlay.h: the profiler, the notices) get the events after it and draw under it; F8 is the flash
   recorder's (port/include/port/flash_recorder.h). */
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "port/audio_out.h"
#include "port/automap.h"
#include "port/captures.h"
#include "port/controls.h"
#include "port/dev_menu.h"
#include "port/flash_recorder.h"
#include "port/host.h"
#include "port/input.h"
#include "port/key_hints.h"
#include "port/key_script.h"
#include "port/menu_mouse.h"
#include "port/mouse_lead.h"
#include "port/mouse_look.h"
#include "port/overlay.h"
#include "port/platform.h"
#include "port/play_controls.h"
#include "port/png.h"
#include "port/quicksave.h"
#include "port/refresh_clock.h"
#include "port/savestate.h"
#include "port/se_player.h"
#include "port/stats.h"
#include "port/vertex_slots.h"
#include "port/widescreen.h"
#include "port/window.h"

#define WINDOW_WIDTH 1280
#define WINDOW_HEIGHT 960

static SDL_Window *window;
static SDL_Renderer *renderer;
static VkInstance shared_instance; /* with the renderer's device: its instance, and the surface made in it */
static VkSurfaceKHR shared_surface;
static SDL_Texture *texture; /* pictures given as pixels */
static int texture_width, texture_height;
#define WRAPPED_MOST 16 /* the renderer's picture images (a slot's own and later ones) wrapped as textures, made once each */
static struct {
    uint64_t image;
    SDL_Texture *texture;
} wrapped[WRAPPED_MOST];
static SDL_Texture *shown;   /* the picture's texture: texture or a wrapped image; NULL: none yet */

/* Every wrapped picture image's texture destroyed; nothing shown until the next picture */
static void forget_wrapped(void) {
    for (int i = 0; i < WRAPPED_MOST; i++) {
        if (wrapped[i].texture != NULL) {
            SDL_DestroyTexture(wrapped[i].texture);
        }
        wrapped[i].texture = NULL;
        wrapped[i].image = 0;
    }
    shown = NULL;
}
static SDL_FRect shown_part; /* the picture in it */
static int sharp; /* the textures' scale mode: nearest (1) or linear (0) */
static PortGsFrame last_picture; /* the last picture shown: its pixels the caller's, or none when shown from an image */
static PortGsFrame read_picture; /* port_window_picture's, read back from an image */
static int read_current;         /* read_picture is the last picture's */
static int shot_wanted;          /* port_window_request_shot: at the next show */
#define SHOWN_TIMES 256          /* presents' times kept, for the pictures shown a second (more than a second's) */
static double shown_at[SHOWN_TIMES];
static unsigned shown_count;
static SDL_Gamepad *gamepad;
static PortPadMotors motors_last; /* as the gamepad was last told (port_input_host_rumble) */
static int waits_for_screen; /* --vsync or --adaptive-sync, and SDL took it: each present waits for a refresh */
static int screen_hz;        /* the screen's rate as the system names it, rounded; 0 not known */
static double screen_named_hz; /* and as named (119.88, say) */
static RefreshClock refresh;  /* the screen's refreshes, from the presents' times (waits_for_screen) */
#define HELD_PRESENTS 8       /* presents held back this many times running: the window stops waiting (held_back) */
static int held_count;        /* presents held back running */
static int held_back;         /* the compositor held the presents back (a covered window): no waiting until shown */
static void (*lock_queue)(void), (*unlock_queue)(void); /* the renderer's queue, shared (PortGsDevice) */

/* SDL's rendering on the renderer's device holds its queue (the scene renderer submits from a thread of its own) */
static void hold_queue(void) {
    if (lock_queue != NULL) {
        lock_queue();
    }
}

static void free_queue(void) {
    if (unlock_queue != NULL) {
        unlock_queue();
    }
}

static int hidden_sweep;

static SDL_WindowFlags test_window_flags(void) {
    // Exercise the swapchain and the extra presentation phases in unattended
    // timing tests. A hidden window cannot measure scanout or input latency.
    const int hidden = getenv("STA_HIDDEN_WINDOW") != NULL;
    hidden_sweep = hidden && getenv("STA_MOUSE_SWEEP") != NULL;
    return hidden ? SDL_WINDOW_HIDDEN : 0;
}

/* The window with SDL's Vulkan renderer on the renderer's device: 1 when made, else nothing is left made */
static int open_on_device(const PortGsDevice *gpu) {
    VkInstance instance = (VkInstance)gpu->instance;
    VkPhysicalDevice physical = (VkPhysicalDevice)gpu->physical_device;
    VkSurfaceKHR surface = 0;
    SDL_PropertiesID props;

    window = SDL_CreateWindow("Citadel", WINDOW_WIDTH, WINDOW_HEIGHT,
                              SDL_WINDOW_RESIZABLE | SDL_WINDOW_VULKAN | test_window_flags());
    if (window == NULL) {
        port_log("window: no Vulkan window: %s", SDL_GetError());
        return 0;
    }
    if (!SDL_Vulkan_GetPresentationSupport(instance, physical, gpu->queue_family)) {
        port_log("window: the renderer's queue cannot show pictures in a window");
        goto fail;
    }
    if (!SDL_Vulkan_CreateSurface(window, instance, NULL, &surface)) {
        port_log("window: no Vulkan surface: %s", SDL_GetError());
        goto fail;
    }
    props = SDL_CreateProperties();
    if (props == 0) {
        port_log("window: %s", SDL_GetError());
        goto fail;
    }
    if (!SDL_SetPointerProperty(props, SDL_PROP_RENDERER_CREATE_WINDOW_POINTER, window) ||
        !SDL_SetStringProperty(props, SDL_PROP_RENDERER_CREATE_NAME_STRING, "vulkan") ||
        !SDL_SetPointerProperty(props, SDL_PROP_RENDERER_CREATE_VULKAN_INSTANCE_POINTER, instance) ||
        !SDL_SetNumberProperty(props, SDL_PROP_RENDERER_CREATE_VULKAN_SURFACE_NUMBER, (Sint64)(uintptr_t)surface) ||
        !SDL_SetPointerProperty(props, SDL_PROP_RENDERER_CREATE_VULKAN_PHYSICAL_DEVICE_POINTER, physical) ||
        !SDL_SetPointerProperty(props, SDL_PROP_RENDERER_CREATE_VULKAN_DEVICE_POINTER, gpu->device) ||
        !SDL_SetNumberProperty(props, SDL_PROP_RENDERER_CREATE_VULKAN_GRAPHICS_QUEUE_FAMILY_INDEX_NUMBER,
                               gpu->queue_family) ||
        !SDL_SetNumberProperty(props, SDL_PROP_RENDERER_CREATE_VULKAN_PRESENT_QUEUE_FAMILY_INDEX_NUMBER,
                               gpu->queue_family)) {
        port_log("window: %s", SDL_GetError());
        SDL_DestroyProperties(props);
        goto fail;
    }
    renderer = SDL_CreateRendererWithProperties(props);
    SDL_DestroyProperties(props);
    if (renderer == NULL) {
        port_log("window: no Vulkan renderer on the renderer's device: %s", SDL_GetError());
        goto fail;
    }
    shared_instance = instance;
    shared_surface = surface;
    lock_queue = gpu->lock_queue;
    unlock_queue = gpu->unlock_queue;
    return 1;

fail:
    if (surface != 0) {
        SDL_Vulkan_DestroySurface(instance, surface, NULL);
    }
    SDL_DestroyWindow(window);
    window = NULL;
    return 0;
}

/* Each present waits for a refresh (wait 1) or not (0); 1 when SDL took it. The refresh clock starts again. */
static int wait_for_screen(int wait) {
    held_count = 0;
    refresh_clock_init(&refresh, screen_named_hz);
    if (!SDL_SetRenderVSync(renderer, wait)) {
        port_log("window: VSync not %s: %s", wait ? "on" : "off", SDL_GetError());
        return 0;
    }
    return 1;
}

/* The screen's rate, and VSync where asked for (--vsync, --adaptive-sync): each present waits for a refresh, and its
   time feeds the refresh clock */
static void learn_screen(void) {
    const SDL_DisplayMode *mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window));

    screen_named_hz = mode != NULL && mode->refresh_rate > 0.0f ? (double)mode->refresh_rate : 0.0;
    screen_hz = (int)(screen_named_hz + 0.5);
    refresh_clock_init(&refresh, screen_named_hz);
    if (port_options.vsync || port_options.adaptive_sync) {
        waits_for_screen = wait_for_screen(1);
    }
    port_log("window: the screen at %d a second (%s)%s", screen_hz, mode != NULL ? "the system's" : "not known",
             waits_for_screen ? port_options.adaptive_sync ? ", adaptive sync" : ", VSync" : "");
}

/* A present that began at began_s returned: with VSync, at a refresh (give or take). The presents are the game's
   thread's, so one held back holds the game: a compositor holds a covered window's back (KDE's Wayland, 50 ms each,
   2026-12-09), and after HELD_PRESENTS running past 2.5 refreshes the window stops waiting for the screen until it
   is shown again (show_again_waiting) */
static void presented(double began_s) {
    const double now = port_wall_seconds();
    const double refresh_s = 1.0 / (screen_hz > 0 ? (double)screen_hz : 60.0);

    if (!waits_for_screen) {
        return;
    }
    held_count = now - began_s > 2.5 * refresh_s ? held_count + 1 : 0;
    if (held_count < HELD_PRESENTS) {
        refresh_clock_add(&refresh, now);
        return;
    }
    port_log("window: the screen holds the pictures back (a covered window?): not waiting for it until shown");
    waits_for_screen = 0;
    held_back = 1;
    wait_for_screen(0);
}

/* The window shown, restored or focused: waiting for the screen again, where it was held back */
static void show_again_waiting(void) {
    if (!held_back) {
        return;
    }
    held_back = 0;
    waits_for_screen = wait_for_screen(1);
}

/* (port_window_facts) a line's printf into out at *used, kept within size */
static void add_fact(char *out, size_t size, size_t *used, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
static void add_fact(char *out, size_t size, size_t *used, const char *fmt, ...) {
    va_list args;
    int n;

    if (*used >= size) {
        return;
    }
    va_start(args, fmt);
    n = vsnprintf(out + *used, size - *used, fmt, args);
    va_end(args);
    *used = n < 0 ? size : *used + (size_t)n < size ? *used + (size_t)n : size;
}

void port_window_facts(char *out, size_t size) {
    const int version = SDL_GetVersion();
    const char *video = SDL_GetCurrentVideoDriver();
    const char *sound = SDL_GetCurrentAudioDriver();
    SDL_DisplayID *displays;
    SDL_JoystickID *pads;
    size_t used = 0;
    int count = 0;

    if (size == 0) {
        return;
    }
    out[0] = '\0';
    add_fact(out, size, &used, "SDL: %d.%d.%d (%s)\nVideo driver: %s\n", SDL_VERSIONNUM_MAJOR(version),
             SDL_VERSIONNUM_MINOR(version), SDL_VERSIONNUM_MICRO(version), SDL_GetRevision(),
             video != NULL ? video : "none");
    displays = SDL_GetDisplays(&count);
    for (int k = 0; displays != NULL && k < count; k++) {
        const SDL_DisplayMode *mode = SDL_GetCurrentDisplayMode(displays[k]);
        const char *name = SDL_GetDisplayName(displays[k]);

        add_fact(out, size, &used, "Display %d: %s", k + 1, name != NULL ? name : "?");
        if (mode != NULL) {
            add_fact(out, size, &used, ", %d x %d at %.2f Hz", mode->w, mode->h, (double)mode->refresh_rate);
        }
        add_fact(out, size, &used, ", scale %.2f%s\n", (double)SDL_GetDisplayContentScale(displays[k]),
                 displays[k] == SDL_GetPrimaryDisplay() ? " (primary)" : "");
    }
    SDL_free(displays);
    if (window != NULL) {
        int w = 0, h = 0, pw = 0, ph = 0;

        if (!SDL_GetWindowSize(window, &w, &h) || !SDL_GetWindowSizeInPixels(window, &pw, &ph)) {
            port_log("window: %s", SDL_GetError());
        }
        add_fact(out, size, &used, "Window: %d x %d (%d x %d pixels), %s, SDL's %s renderer%s; VSync %s\n", w, h, pw,
                 ph, (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) ? "fullscreen" : "windowed",
                 SDL_GetRendererName(renderer), shared_surface != 0 ? " on the renderer's device" : "",
                 waits_for_screen ? "on" : held_back ? "held back (a covered window)" : "off");
    } else {
        add_fact(out, size, &used, "Window: none (headless)\n");
    }
    add_fact(out, size, &used, "Sound driver: %s\n", sound != NULL ? sound : "none");
    count = 0;
    pads = SDL_GetGamepads(&count);
    for (int k = 0; pads != NULL && k < count; k++) {
        const char *name = SDL_GetGamepadNameForID(pads[k]);

        add_fact(out, size, &used, "Controller %d: %s (%s, %04x:%04x)\n", k + 1, name != NULL ? name : "?",
                 SDL_GetGamepadStringForType(SDL_GetGamepadTypeForID(pads[k])),
                 (unsigned)SDL_GetJoystickVendorForID(pads[k]), (unsigned)SDL_GetJoystickProductForID(pads[k]));
    }
    if (pads == NULL || count == 0) {
        add_fact(out, size, &used, "Controllers: none\n");
    }
    SDL_free(pads);
}

int port_window_open_url(const char *url) {
    if (!SDL_OpenURL(url)) {
        port_log("window: %s did not open: %s", url, SDL_GetError());
        return 0;
    }
    return 1;
}

int port_window_refresh_hz(void) {
    return window != NULL ? screen_hz : 0;
}

void port_window_set_size(int width, int height) {
    if (window != NULL && !SDL_SetWindowSize(window, width, height)) {
        port_log("window: %s", SDL_GetError());
    }
}

void port_window_ask_quit(void) {
    SDL_Event quit = {.type = SDL_EVENT_QUIT};

    if (!SDL_PushEvent(&quit)) {
        port_log("window: could not quit: %s", SDL_GetError());
    }
}

int port_window_refresh(int every, double *at_s, double *period_s) {
    if (window == NULL || !waits_for_screen || !refresh_clock_locked(&refresh)) {
        return 0;
    }
    *period_s = every * refresh_clock_period_s(&refresh);
    *at_s = refresh_clock_next_of_s(&refresh, port_wall_seconds(), every);
    return 1;
}

static int vertices_shared; /* the renderer is SDL's Vulkan one: its pictures need vertex_slots.h */
static PortVertexSlots vertex_slots;

int port_window_open(const PortGsDevice *gpu) {
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        port_log("window: SDL did not start: %s", SDL_GetError());
        return 0;
    }
    if (gpu == NULL || !open_on_device(gpu)) {
        if (gpu != NULL) {
            port_log("window: pictures read back to the CPU instead");
        }
        if (!SDL_CreateWindowAndRenderer("Citadel", WINDOW_WIDTH, WINDOW_HEIGHT,
                                         SDL_WINDOW_RESIZABLE | test_window_flags(), &window, &renderer)) {
            port_log("window: no window: %s", SDL_GetError());
            SDL_Quit();
            return 0;
        }
    }
    port_log("window: SDL's %s renderer%s", SDL_GetRendererName(renderer),
             shared_surface != 0 ? ", on the renderer's device (pictures shown from the GPU)" : "");
    vertices_shared = strcmp(SDL_GetRendererName(renderer), "vulkan") == 0;
    vertex_slots = (PortVertexSlots){port_vertex_slots_flush_kind(SDL_GetVersion()), 0};
    learn_screen();
    if (!port_input_scripted()) {
        port_key_hints_live();
    }
    if (dev_menu_init(window, renderer) != 0) {
        port_log("window: no developer menu");
    }
    if (port_overlay_init(window, renderer) != 0) {
        port_log("window: no overlays (no profiler, notices only logged)");
    }
    return 1;
}

int port_window_is_open(void) {
    return window != NULL;
}

int port_window_takes_images(void) {
    return shared_surface != 0;
}

static void close_gamepad(void) {
    (void)SDL_RumbleGamepad(gamepad, 0, 0, 0); /* (one pulled out has no motors to stop) */
    SDL_CloseGamepad(gamepad);
    gamepad = NULL;
    motors_last = (PortPadMotors){0, 0};
}

void port_window_close(void) {
    if (window == NULL) {
        return;
    }
    hold_queue();
    dev_menu_shutdown();
    port_overlay_shutdown();
    if (gamepad != NULL) {
        close_gamepad();
    }
    if (texture != NULL) {
        SDL_DestroyTexture(texture);
        texture = NULL;
    }
    forget_wrapped();
    SDL_DestroyRenderer(renderer);
    if (shared_surface != 0) {
        SDL_Vulkan_DestroySurface(shared_instance, shared_surface, NULL);
        shared_surface = 0;
        shared_instance = NULL;
    }
    SDL_DestroyWindow(window);
    renderer = NULL;
    window = NULL;
    free_queue();
    lock_queue = unlock_queue = NULL;
    free(read_picture.rgba);
    read_picture.rgba = NULL;
    SDL_Quit();
}

/* The port's own actions (port/include/port/controls.h: F2, F4, F5, F7, F8, F11 unless rebound) */
static void state_save(void) {
    port_state_request_save(0); /* the quick save state, as Holyland's (port/include/port/savestate.h) */
}

static void state_load(void) {
    port_play_stop_auto_walk(); /* (a loaded game starts standing still) */
    port_state_request_load(0);
}

static void game_save(void) {
    /* quick saves in the game's own format (port/include/port/quicksave.h), to the current save slot */
    port_quick_request_save(0);
}

static void game_load(void) {
    port_play_stop_auto_walk();
    port_quick_request_load(0);
}

static void toggle_fullscreen(void) {
    port_window_set_fullscreen(!port_window_fullscreen());
}

static void (*const host_actions[ACTION_COUNT - PORT_ACTION_HOST_FIRST])(void) = {
    [ACTION_STATE_SAVE - PORT_ACTION_HOST_FIRST] = state_save,
    [ACTION_STATE_LOAD - PORT_ACTION_HOST_FIRST] = state_load,
    [ACTION_GAME_SAVE - PORT_ACTION_HOST_FIRST] = game_save,
    [ACTION_GAME_LOAD - PORT_ACTION_HOST_FIRST] = game_load,
    [ACTION_FLASH_RECORD - PORT_ACTION_HOST_FIRST] = port_flash_record,
    [ACTION_FULLSCREEN - PORT_ACTION_HOST_FIRST] = toggle_fullscreen,
    [ACTION_STATS_PANEL - PORT_ACTION_HOST_FIRST] = port_stats_toggle_panel,
    [ACTION_AUTOMAP - PORT_ACTION_HOST_FIRST] = port_automap_toggle_full,
};

/* The window holds the mouse for mouse look while the game is in play, the window has the keyboard and the developer
   menu is shut (port/include/port/mouse_look.h) */
static int mouse_held;

static void hold_mouse_for_look(void) {
    int want = port_mouse_look_wanted() && SDL_GetKeyboardFocus() == window && !dev_menu_holds_input() &&
               !dev_menu_holds_game() && !port_overlay_holds_input();

    if (want == mouse_held) {
        return;
    }
    if (!SDL_SetWindowRelativeMouseMode(window, want)) {
        port_log("window: the mouse not %s: %s", want ? "held" : "let go", SDL_GetError());
        return;
    }
    mouse_held = want;
    if (!want) {
        port_mouse_look_released();
    }
}

/* A motion of the mouse: mouse look's, while the window holds it */
static void look_motion(const SDL_MouseMotionEvent *motion) {
    if (mouse_held) {
        port_mouse_look_motion(motion->xrel, motion->yrel,
                               port_mouse_look_event_s(motion->timestamp, SDL_GetTicksNS(), port_wall_seconds()));
    }
}

static SDL_FRect picture_rect(void);

/* The pointer in the game's menus (port/include/port/menu_mouse.h), from the window's coordinates to the picture's */
static void menu_mouse_event(const SDL_Event *event) {
    int motion = event->type == SDL_EVENT_MOUSE_MOTION;
    float density = SDL_GetWindowPixelDensity(window);
    float x = (motion ? event->motion.x : event->button.x) * density;
    float y = (motion ? event->motion.y : event->button.y) * density;
    SDL_FRect picture = picture_rect();

    if (mouse_held || picture.w <= 0.0f || picture.h <= 0.0f) {
        return; /* (mouse look's) */
    }
    x = (x - picture.x) * MENU_MOUSE_WIDTH / picture.w;
    y = (y - picture.y) * MENU_MOUSE_HEIGHT / picture.h;
    if (motion) {
        port_menu_mouse_moved(x, y);
    } else if (event->button.button == SDL_BUTTON_LEFT) {
        port_menu_mouse_left(event->type == SDL_EVENT_MOUSE_BUTTON_DOWN, x, y);
    }
}

static void handle_events(void) {
    SDL_Event event;

    while (SDL_PollEvent(&event)) {
        int action;

        port_controls_note_device(&event);
        if (port_controls_event(&event) || dev_menu_event(&event) || port_overlay_event(&event)) {
            continue;
        }
        action = port_controls_host_action(&event, port_play_in_menus());
        if (action >= PORT_ACTION_HOST_FIRST && host_actions[action - PORT_ACTION_HOST_FIRST] != NULL) {
            host_actions[action - PORT_ACTION_HOST_FIRST]();
        }
        switch (event.type) {
        case SDL_EVENT_MOUSE_MOTION:
            look_motion(&event.motion);
            menu_mouse_event(&event);
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
            menu_mouse_event(&event);
            break;
        case SDL_EVENT_WINDOW_MOUSE_LEAVE:
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            port_menu_mouse_away();
            break;
        case SDL_EVENT_QUIT:
            port_log("window closed");
            port_gs_shutdown(); /* (the window with it) */
            exit(0);
        case SDL_EVENT_GAMEPAD_ADDED:
            if (gamepad == NULL) {
                gamepad = SDL_OpenGamepad(event.gdevice.which);
                if (gamepad == NULL) {
                    port_log("window: a gamepad that did not open: %s", SDL_GetError());
                }
            }
            break;
        case SDL_EVENT_WINDOW_SHOWN:
        case SDL_EVENT_WINDOW_RESTORED:
        case SDL_EVENT_WINDOW_FOCUS_GAINED:
            show_again_waiting();
            break;
        case SDL_EVENT_GAMEPAD_REMOVED:
            if (gamepad != NULL && SDL_GetGamepadID(gamepad) == event.gdevice.which) {
                close_gamepad();
            }
            break;
        default:
            break;
        }
    }
    if (port_overlay_holds_input() || dev_menu_holds_input()) {
        port_menu_mouse_away(); /* (theirs) */
    }
    port_mouse_look_sweep(port_wall_seconds());
    hold_mouse_for_look();
}

int port_window_read_motion(void) {
    static double next_s;
    SDL_Event events[64];
    double now;
    int taken;

    if (window == NULL || (!mouse_held && !(hidden_sweep && port_mouse_look_wanted())) ||
        !port_mouse_look_lead()) {
        return 0;
    }
    now = port_wall_seconds();
    if (now < next_s) {
        return 1;
    }
    next_s = now + PORT_WINDOW_MOTION_EVERY_S;
    if (!mouse_held) {
        /* The hidden timing run has no keyboard focus. Sample its synthetic
           sweep on the live input clock without consuming physical events. */
        port_mouse_look_sweep(now);
        port_mouse_lead_read(now);
        return 1;
    }
    SDL_PumpEvents(); /* (the other events wait in SDL's queue for the vblank's) */
    do {
        taken = SDL_PeepEvents(events, 64, SDL_GETEVENT, SDL_EVENT_MOUSE_MOTION, SDL_EVENT_MOUSE_MOTION);
        for (int i = 0; i < taken; i++) {
            look_motion(&events[i].motion);
        }
    } while (taken == 64);
    if (taken < 0) {
        static int said;

        if (!said) {
            said = 1;
            port_log("window: the mouse's motion not read between vblanks: %s", SDL_GetError());
        }
        return 0;
    }
    port_mouse_look_sweep(port_wall_seconds());
    port_mouse_lead_read(port_wall_seconds());
    return 1;
}

/* the largest rectangle of the picture's shape (4:3, or the widescreen's: port/include/port/widescreen.h) in the
   window, centred */
static SDL_FRect picture_rect(void) {
    int width = WINDOW_WIDTH, height = WINDOW_HEIGHT;
    PortShape shape;
    SDL_FRect rect;

    if (!SDL_GetRenderOutputSize(renderer, &width, &height)) {
        port_log("window: %s", SDL_GetError());
    }
    port_widescreen_window_size(width, height);
    shape = port_picture_shape();
    rect.w = (float)width;
    rect.h = (float)width * (float)shape.down / (float)shape.across;
    if (rect.h > (float)height) {
        rect.h = (float)height;
        rect.w = (float)height * (float)shape.across / (float)shape.down;
    }
    rect.x = ((float)width - rect.w) / 2.0f;
    rect.y = ((float)height - rect.h) / 2.0f;
    return rect;
}

int port_window_picture_size(int *width, int *height) {
    SDL_FRect rect;

    if (renderer == NULL) {
        return 0;
    }
    rect = picture_rect();
    *width = (int)(rect.w + 0.5f);
    *height = (int)(rect.h + 0.5f);
    return 1;
}

static void set_scale_mode(SDL_Texture *t) {
    if (t != NULL && !SDL_SetTextureScaleMode(t, sharp ? SDL_SCALEMODE_NEAREST : SDL_SCALEMODE_LINEAR)) {
        port_log("window: %s", SDL_GetError());
    }
}

static void apply_scale_mode(void) {
    set_scale_mode(texture);
    for (int i = 0; i < WRAPPED_MOST; i++) {
        set_scale_mode(wrapped[i].texture);
    }
}

int port_window_sharp(void) {
    return sharp;
}

void port_window_set_sharp(int value) {
    sharp = value != 0;
    apply_scale_mode();
}

void port_window_set_vsync(int vsync) {
    const int wait = vsync != 0 || port_options.adaptive_sync != 0;

    port_options.vsync = vsync != 0;
    held_back = 0; /* (the player's choice from now on, held back or not) */
    if (renderer == NULL || wait == waits_for_screen) {
        return;
    }
    waits_for_screen = wait_for_screen(wait) ? wait : 0;
    port_log("window: %s", waits_for_screen ? port_options.adaptive_sync ? "adaptive sync" : "VSync" : "no VSync");
}

int port_window_fullscreen(void) {
    return window != NULL && (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0;
}

void port_window_set_fullscreen(int fullscreen) {
    if (window != NULL && !SDL_SetWindowFullscreen(window, fullscreen != 0)) {
        port_log("window: %s", SDL_GetError());
    }
}

void port_window_request_shot(void) {
    if (window == NULL) {
        port_log("shot: there is no window");
        return;
    }
    shot_wanted = 1;
}

double port_window_pictures_per_second(void) {
    double now = port_wall_seconds();
    unsigned n = 0;

    while (n < shown_count && n < SHOWN_TIMES && now - shown_at[(shown_count - 1 - n) % SHOWN_TIMES] <= 1.0) {
        n++;
    }
    return n;
}

/* The window as drawn so far into the captures folder (port/include/port/captures.h) */
static void write_shot(void) {
    char path[1024];
    SDL_Surface *read, *rgba;
    uint32_t *pixels;

    shot_wanted = 0;
    if (!port_capture_path("shot", port_vblank_count(), "png", path, sizeof(path))) {
        port_log("shot: no file name in %s", port_captures_folder());
        return;
    }
    read = SDL_RenderReadPixels(renderer, NULL);
    rgba = read != NULL ? SDL_ConvertSurface(read, SDL_PIXELFORMAT_RGBA32) : NULL;
    pixels = rgba != NULL ? malloc((size_t)rgba->w * (size_t)rgba->h * 4) : NULL;
    if (pixels == NULL) {
        port_log("shot: %s not written: %s", path, rgba == NULL ? SDL_GetError() : "no memory");
    } else {
        for (int y = 0; y < rgba->h; y++) {
            memcpy(pixels + (size_t)y * (size_t)rgba->w, (const uint8_t *)rgba->pixels + (size_t)y * (size_t)rgba->pitch,
                   (size_t)rgba->w * 4);
        }
        if (port_png_write(path, pixels, (uint32_t)rgba->w, (uint32_t)rgba->h)) {
            port_log("shot: %dx%d, %s", rgba->w, rgba->h, path);
        } else {
            port_log("shot: %s not written", path);
        }
    }
    free(pixels);
    SDL_DestroySurface(rgba);
    SDL_DestroySurface(read);
}

#define OVERLAYS_EVERY_S 0.0155 /* a vblank, less a picture's jitter */
static double laid_out_s; /* when the overlays and the developer menu were last laid out (show) */

static void flush_drawing(void) {
    if (!SDL_FlushRenderer(renderer)) {
        port_log("window: %s", SDL_GetError());
    }
}

static void queue_unseen(uint32_t triangles) {
    static const float at[3][2] = {{-8.0f, -8.0f}, {-8.0f, -8.0f}, {-8.0f, -8.0f}};
    static const SDL_FColor clear[3];
    static const uint8_t corners[PORT_VERTEX_SLOT_TRIANGLES * 3]; /* (all the first corner) */

    if (!SDL_RenderGeometryRaw(renderer, NULL, at[0], sizeof(at[0]), clear, sizeof(clear[0]), NULL, 0, 3, corners,
                               (int)(triangles * 3), 1)) {
        port_log("window: %s", SDL_GetError());
    }
}

/* The window cleared and the shown picture (if any) queued */
static void begin_picture(const SDL_FRect *rect) {
    static const PortVertexSlotCalls calls = {flush_drawing, queue_unseen};

    if (!SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) || !SDL_RenderClear(renderer)) {
        port_log("window: %s", SDL_GetError());
    }
    if (vertices_shared) {
        port_vertex_slots_begin(&vertex_slots, &calls);
    }
    if (shown != NULL && !SDL_RenderTexture(renderer, shown, &shown_part, rect)) {
        port_log("window: %s", SDL_GetError());
    }
}

/* the last picture (if any) 4:3 in the window, the overlays and the developer menu over it, shown */
static void show(void) {
    SDL_FRect rect = picture_rect();

    laid_out_s = port_wall_seconds();
    hold_queue();
    begin_picture(&rect);
    port_overlay_draw();
    dev_menu_draw(&last_picture);
    if (shot_wanted) {
        write_shot();
    }
    const double began_s = port_wall_seconds();
    if (!SDL_RenderPresent(renderer)) {
        port_log("window: %s", SDL_GetError());
    }
    presented(began_s);
    free_queue();
}

/* A later picture shown: the overlays and the menu as last laid out over it (the automap moved on) */
static void show_again(void) {
    SDL_FRect rect = picture_rect();

    hold_queue();
    begin_picture(&rect);
    port_overlay_draw_again();
    dev_menu_draw_again();
    const double began_s = port_wall_seconds();
    if (!SDL_RenderPresent(renderer)) {
        port_log("window: %s", SDL_GetError());
    }
    presented(began_s);
    free_queue();
}

/* The developer menu (paused) or the player menu (open) holds the game */
static int game_held(void) {
    return dev_menu_holds_game() || port_overlay_holds_game();
}

/* While a menu holds the game: the picture and the menu shown about 60 times a second (the map at the screen's rate),
   the sound stopped where it
   is. The kernel's pacing starts over once the game goes on (it fell behind). */
static void hold_game(void) {
    if (!game_held()) {
        return;
    }
    double mixed_s = 0.0, left_s;

    port_audio_out_pause(1);
    do {
        const double now_s = port_wall_seconds();
        /* (the map is dragged and zoomed: at the screen's rate) */
        const double hz = port_automap_holds_game() ? port_window_refresh_hz() : 60.0;

        handle_events();
        if (window == NULL) {
            return;
        }
        if (now_s - mixed_s >= 0.9 / 60.0) {
            mixed_s = now_s;
            se_player_menu_mix(); /* (the menu's sounds play on: AUDIO_LINE_MENU) */
        }
        port_automap_held_poll(); /* (the areas the map's cheats show go on being read) */
        show();
        left_s = 1.0 / (hz >= 60.0 ? hz : 60.0) - (hz > 60.0 ? port_wall_seconds() - now_s : 0.0);
        if (left_s > 0.0) {
            port_sleep(left_s);
        }
    } while (game_held());
    port_audio_out_pause(0);
}

/* the frame's pixels into the texture (made again when its size changes); 0 when they could not be */
static int upload(const PortGsFrame *frame) {
    if (texture == NULL || texture_width != (int)frame->width || texture_height != (int)frame->height) {
        if (texture != NULL) {
            SDL_DestroyTexture(texture);
        }
        texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING,
                                    (int)frame->width, (int)frame->height);
        if (texture == NULL) {
            PORT_FATAL("window: no texture: %s", SDL_GetError());
        }
        texture_width = (int)frame->width;
        texture_height = (int)frame->height;
        apply_scale_mode();
    }
    if (!SDL_UpdateTexture(texture, NULL, frame->rgba, (int)frame->width * 4)) {
        port_log("window: %s", SDL_GetError());
        return 0;
    }
    return 1;
}

/* The renderer's picture image as a texture (wrapped once, kept until the window closes or the renderer makes its
   images again); NULL when it cannot be */
static SDL_Texture *wrap(const PortGsImage *image) {
    SDL_PropertiesID props;
    SDL_Texture *t;
    int free_at = -1;

    for (int i = 0; i < WRAPPED_MOST; i++) {
        if (wrapped[i].image == image->handle) {
            return wrapped[i].texture;
        }
        if (free_at < 0 && wrapped[i].texture == NULL) {
            free_at = i;
        }
    }
    if (free_at < 0) {
        port_log("window: more than %d picture images", WRAPPED_MOST);
        return NULL;
    }
    props = SDL_CreateProperties();
    if (props == 0 || !SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_RGBA32) ||
        !SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_STATIC) ||
        !SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, image->image_width) ||
        !SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, image->image_height) ||
        !SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_VULKAN_TEXTURE_NUMBER, (Sint64)image->handle)) {
        port_log("window: %s", SDL_GetError());
        SDL_DestroyProperties(props);
        return NULL;
    }
    t = SDL_CreateTextureWithProperties(renderer, props);
    SDL_DestroyProperties(props);
    if (t == NULL) {
        port_log("window: the picture's image as a texture: %s", SDL_GetError());
        return NULL;
    }
    wrapped[free_at].image = image->handle;
    wrapped[free_at].texture = t;
    set_scale_mode(t);
    return t;
}

/* The picture frame gives, to be shown: 1 when there is one */
static int take(const PortGsFrame *frame) {
    if (frame->image.handle != 0) {
        SDL_Texture *t;

        hold_queue();
        t = wrap(&frame->image);
        free_queue();
        if (t == NULL) {
            return 0;
        }
        shown = t;
        shown_part = (SDL_FRect){0.0f, 0.0f, (float)frame->image.width, (float)frame->image.height};
        last_picture = (PortGsFrame){frame->image.width, frame->image.height, NULL, 0, {0, 0, 0, 0, 0}};
        return 1;
    }
    hold_queue();
    if (frame->width == 0 || frame->height == 0 || !upload(frame)) {
        free_queue();
        return 0;
    }
    free_queue();
    shown = texture;
    shown_part = (SDL_FRect){0.0f, 0.0f, (float)frame->width, (float)frame->height};
    last_picture = *frame;
    return 1;
}

void port_window_present(const PortGsFrame *frame) {
    if (window == NULL) {
        return;
    }
    handle_events();
    if (window == NULL) {
        return;
    }
    if (take(frame)) {
        read_current = 0;
        shown_at[shown_count++ % SHOWN_TIMES] = port_wall_seconds();
    }
    show();
    hold_game();
}

void port_window_poll(void) {
    if (window == NULL) {
        return;
    }
    handle_events();
    if (window != NULL) {
        hold_game();
    }
}

void port_window_forget_pictures(void) {
    if (renderer == NULL) {
        return;
    }
    hold_queue();
    if (!SDL_FlushRenderer(renderer)) {
        port_log("window: %s", SDL_GetError());
    }
    forget_wrapped();
    free_queue();
}

void port_window_present_later(const PortGsImage *image) {
    PortGsFrame frame = {0, 0, NULL, PORT_GS_IMAGE, *image, 0, 0.0f, 0};

    if (window == NULL || !take(&frame)) {
        return;
    }
    read_current = 0;
    shown_at[shown_count++ % SHOWN_TIMES] = port_wall_seconds();
    /* The overlays laid out again once a vblank. Above 60 pictures a second a vblank's own picture (port_window_present)
       is most often already taken as one of these by the time it is due, and until 2026-12-22 only that one laid them
       out: the automap, the stats' panel and the notices changed about twice a second. */
    if (port_wall_seconds() - laid_out_s >= OVERLAYS_EVERY_S) {
        show();
    } else {
        show_again();
    }
}

/* The shown picture's texture drawn at its own size into a target and read: into read_picture. 1 when it was. */
static int read_shown(void) {
    uint32_t w = last_picture.width, h = last_picture.height;
    SDL_Texture *target = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, (int)w, (int)h);
    SDL_Texture *before = SDL_GetRenderTarget(renderer);
    SDL_Surface *read = NULL, *rgba = NULL;
    int ok = 0;

    if (target == NULL) {
        port_log("window: the picture not read: %s", SDL_GetError());
        return 0;
    }
    hold_queue();
    if (read_picture.rgba == NULL) {
        read_picture.rgba = malloc((size_t)PORT_GS_FRAME_PIXELS * 4);
    }
    if (read_picture.rgba != NULL && SDL_SetTextureScaleMode(shown, SDL_SCALEMODE_NEAREST) &&
        SDL_SetRenderTarget(renderer, target) && SDL_RenderTexture(renderer, shown, &shown_part, NULL)) {
        read = SDL_RenderReadPixels(renderer, NULL);
        rgba = read != NULL ? SDL_ConvertSurface(read, SDL_PIXELFORMAT_RGBA32) : NULL;
    }
    if (rgba != NULL && (uint32_t)rgba->w == w && (uint32_t)rgba->h == h) {
        for (uint32_t y = 0; y < h; y++) {
            memcpy(read_picture.rgba + (size_t)y * w, (const uint8_t *)rgba->pixels + (size_t)y * (size_t)rgba->pitch,
                   (size_t)w * 4);
        }
        read_picture.width = w;
        read_picture.height = h;
        ok = 1;
    } else {
        port_log("window: the picture not read: %s", read_picture.rgba == NULL ? "no memory" : SDL_GetError());
    }
    if (!SDL_SetRenderTarget(renderer, before)) {
        port_log("window: %s", SDL_GetError());
    }
    set_scale_mode(shown);
    SDL_DestroySurface(rgba);
    SDL_DestroySurface(read);
    SDL_DestroyTexture(target);
    free_queue();
    return ok;
}

const PortGsFrame *port_window_picture(void) {
    if (window == NULL || shown == NULL || last_picture.width == 0 || last_picture.height == 0) {
        return NULL;
    }
    if (last_picture.rgba != NULL) {
        return &last_picture;
    }
    if (!read_current) {
        read_current = read_shown();
    }
    return read_current ? &read_picture : NULL;
}

/* whether the keyboard and the mouse are the window's */
static int input_focused(void) {
    return window != NULL && SDL_GetKeyboardFocus() == window;
}

PortPadState port_input_devices(void) {
    PortPadState none = {0, 0x80, 0x80, 0x80, 0x80};

    if (window == NULL && !port_key_script_any()) {
        return none;
    }
    return port_controls_read(input_focused(), gamepad, port_play_in_menus());
}

/* The buttons held as the player menu closed: the game's again once let go (Enter or Circle closing the menu does not
   reach the game as a press) */
static uint16_t held_as_menu_closed;

PortPadState port_input_host_state(void) {
    PortPadState state = port_input_devices();

    if (port_overlay_holds_input()) {
        PortPadState none = {0, 0x80, 0x80, 0x80, 0x80};

        held_as_menu_closed = state.buttons;
        return none;
    }
    held_as_menu_closed &= state.buttons;
    state.buttons &= (uint16_t)~held_as_menu_closed;
    if (dev_menu_holds_input()) {
        PortPadState none = {0, 0x80, 0x80, 0x80, 0x80};

        dev_menu_pad_filter(state.buttons); /* (it sees what is held as the menu closes) */
        return none;
    }
    state.buttons = dev_menu_pad_filter(state.buttons);
    return state;
}

#define RUMBLE_MS 120      /* the motors stop by themselves this long after the last word */
#define RUMBLE_AGAIN_MS 50 /* the same speeds are said again only this often */

void port_input_host_rumble(PortPadMotors motors) {
    static uint64_t said_ms;
    const uint64_t now_ms = SDL_GetTicks();
    int same;

    if (gamepad == NULL) {
        return;
    }
    if (!input_focused() || port_overlay_holds_input() || dev_menu_holds_input()) {
        motors = (PortPadMotors){0, 0};
    }
    same = motors.strong == motors_last.strong && motors.weak == motors_last.weak;
    if (same && ((motors.strong == 0 && motors.weak == 0) || now_ms - said_ms < RUMBLE_AGAIN_MS)) {
        return;
    }
    /* (false: a controller without motors, or one just pulled out) */
    (void)SDL_RumbleGamepad(gamepad, (uint16_t)(motors.strong * 257), (uint16_t)(motors.weak * 257), RUMBLE_MS);
    motors_last = motors;
    said_ms = now_ms;
}

/* The play actions held as the player menu or the developer menu closed (bit per action): 0 until let go, as the
   pad's buttons are */
static uint32_t play_held_as_menu_closed;
_Static_assert(PLAY_ACTION_COUNT <= 32, "a bit per play action");

uint32_t port_play_host_amounts(float out[PLAY_ACTION_COUNT]) {
    uint32_t held = 0;
    uint32_t from_stick;

    if (window == NULL && !port_key_script_any()) {
        memset(out, 0, sizeof(float) * PLAY_ACTION_COUNT);
        return 0;
    }
    from_stick = port_controls_read_play(input_focused(), gamepad, port_play_in_menus(), out);
    if (!(input_focused() || port_key_script_any()) || port_overlay_holds_input() || dev_menu_holds_input()) {
        port_play_stop_auto_walk();
    }
    for (int i = 0; i < PLAY_ACTION_COUNT; i++) {
        held |= out[i] > 0.0f ? 1u << i : 0u;
    }
    if (port_overlay_holds_input() || dev_menu_holds_input()) {
        play_held_as_menu_closed = held;
        memset(out, 0, sizeof(float) * PLAY_ACTION_COUNT);
        return 0;
    }
    play_held_as_menu_closed &= held;
    for (int i = 0; i < PLAY_ACTION_COUNT; i++) {
        if (play_held_as_menu_closed & (1u << i)) {
            out[i] = 0.0f;
        }
    }
    return from_stick;
}
