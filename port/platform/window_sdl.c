/* The window on SDL3 (port/include/port/window.h): the scanned-out picture drawn 4:3 and letterboxed, and the
   keyboard and first gamepad as the DualShock 2 (port/include/port/input.h). On the renderer's Vulkan device (the
   scene renderer's) SDL's Vulkan renderer draws the picture from the renderer's own image, wrapped as a texture;
   otherwise the picture's pixels go into a streaming texture. The bindings
   are tables: a new one is a new row. The developer menu (port/include/port/dev_menu.h) gets every event first,
   draws over the picture, filters the pad while it is open, and holds the game here while it is paused. The overlays
   (port/include/port/overlay.h: the profiler, the notices) get the events after it and draw under it; F8 is the flash
   recorder's (port/include/port/flash_recorder.h). */
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "port/audio_out.h"
#include "port/captures.h"
#include "port/dev_menu.h"
#include "port/flash_recorder.h"
#include "port/overlay.h"
#include "port/host.h"
#include "port/input.h"
#include "port/platform.h"
#include "port/png.h"
#include "port/quicksave.h"
#include "port/savestate.h"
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

/* Keyboard: a key held holds a button */
static const struct {
    SDL_Scancode key;
    uint16_t button;
} key_buttons[] = {
    {SDL_SCANCODE_UP, PAD_UP},         {SDL_SCANCODE_DOWN, PAD_DOWN},    {SDL_SCANCODE_LEFT, PAD_LEFT},
    {SDL_SCANCODE_RIGHT, PAD_RIGHT},   {SDL_SCANCODE_RETURN, PAD_CIRCLE}, {SDL_SCANCODE_BACKSPACE, PAD_CROSS},
    {SDL_SCANCODE_T, PAD_TRIANGLE},    {SDL_SCANCODE_F, PAD_SQUARE},     {SDL_SCANCODE_Q, PAD_L1},
    {SDL_SCANCODE_E, PAD_R1},          {SDL_SCANCODE_Z, PAD_L2},         {SDL_SCANCODE_C, PAD_R2},
    {SDL_SCANCODE_ESCAPE, PAD_START},  {SDL_SCANCODE_TAB, PAD_SELECT},   {SDL_SCANCODE_LSHIFT, PAD_L3},
    {SDL_SCANCODE_RSHIFT, PAD_R3},
};

/* Keyboard: keys that push a stick to its edge */
enum { STICK_LX, STICK_LY, STICK_RX, STICK_RY };
static const struct {
    SDL_Scancode key;
    int axis;
    int direction; /* -1 left/up, 1 right/down */
} key_sticks[] = {
    {SDL_SCANCODE_A, STICK_LX, -1}, {SDL_SCANCODE_D, STICK_LX, 1}, {SDL_SCANCODE_W, STICK_LY, -1},
    {SDL_SCANCODE_S, STICK_LY, 1},  {SDL_SCANCODE_J, STICK_RX, -1}, {SDL_SCANCODE_L, STICK_RX, 1},
    {SDL_SCANCODE_I, STICK_RY, -1}, {SDL_SCANCODE_K, STICK_RY, 1},
};

/* Gamepad: SDL's standard layout, the DualShock's names (south is cross) */
static const struct {
    SDL_GamepadButton pad_button;
    uint16_t button;
} gamepad_buttons[] = {
    {SDL_GAMEPAD_BUTTON_SOUTH, PAD_CROSS},        {SDL_GAMEPAD_BUTTON_EAST, PAD_CIRCLE},
    {SDL_GAMEPAD_BUTTON_WEST, PAD_SQUARE},        {SDL_GAMEPAD_BUTTON_NORTH, PAD_TRIANGLE},
    {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, PAD_L1},   {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, PAD_R1},
    {SDL_GAMEPAD_BUTTON_LEFT_STICK, PAD_L3},      {SDL_GAMEPAD_BUTTON_RIGHT_STICK, PAD_R3},
    {SDL_GAMEPAD_BUTTON_START, PAD_START},        {SDL_GAMEPAD_BUTTON_BACK, PAD_SELECT},
    {SDL_GAMEPAD_BUTTON_DPAD_UP, PAD_UP},         {SDL_GAMEPAD_BUTTON_DPAD_DOWN, PAD_DOWN},
    {SDL_GAMEPAD_BUTTON_DPAD_LEFT, PAD_LEFT},     {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, PAD_RIGHT},
};

static const SDL_GamepadAxis gamepad_sticks[4] = {SDL_GAMEPAD_AXIS_LEFTX, SDL_GAMEPAD_AXIS_LEFTY,
                                                  SDL_GAMEPAD_AXIS_RIGHTX, SDL_GAMEPAD_AXIS_RIGHTY};
#define TRIGGER_PRESSED 16384 /* of 32767 */

/* The window with SDL's Vulkan renderer on the renderer's device: 1 when made, else nothing is left made */
static int open_on_device(const PortGsDevice *gpu) {
    VkInstance instance = (VkInstance)gpu->instance;
    VkPhysicalDevice physical = (VkPhysicalDevice)gpu->physical_device;
    VkSurfaceKHR surface = 0;
    SDL_PropertiesID props;

    window = SDL_CreateWindow("Citadel", WINDOW_WIDTH, WINDOW_HEIGHT, SDL_WINDOW_RESIZABLE | SDL_WINDOW_VULKAN);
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

int port_window_open(const PortGsDevice *gpu) {
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        port_log("window: SDL did not start: %s", SDL_GetError());
        return 0;
    }
    if (gpu == NULL || !open_on_device(gpu)) {
        if (gpu != NULL) {
            port_log("window: pictures read back to the CPU instead");
        }
        if (!SDL_CreateWindowAndRenderer("Citadel", WINDOW_WIDTH, WINDOW_HEIGHT, SDL_WINDOW_RESIZABLE, &window,
                                         &renderer)) {
            port_log("window: no window: %s", SDL_GetError());
            SDL_Quit();
            return 0;
        }
    }
    port_log("window: SDL's %s renderer%s", SDL_GetRendererName(renderer),
             shared_surface != 0 ? ", on the renderer's device (pictures shown from the GPU)" : "");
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

void port_window_close(void) {
    if (window == NULL) {
        return;
    }
    hold_queue();
    dev_menu_shutdown();
    port_overlay_shutdown();
    if (gamepad != NULL) {
        SDL_CloseGamepad(gamepad);
        gamepad = NULL;
    }
    if (texture != NULL) {
        SDL_DestroyTexture(texture);
        texture = NULL;
    }
    for (int i = 0; i < WRAPPED_MOST; i++) {
        if (wrapped[i].texture != NULL) {
            SDL_DestroyTexture(wrapped[i].texture);
        }
        wrapped[i].texture = NULL;
        wrapped[i].image = 0;
    }
    shown = NULL;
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

static void handle_events(void) {
    SDL_Event event;

    while (SDL_PollEvent(&event)) {
        if (dev_menu_event(&event) || port_overlay_event(&event)) {
            continue;
        }
        switch (event.type) {
        case SDL_EVENT_KEY_DOWN:
            if (event.key.scancode == SDL_SCANCODE_F8 && !event.key.repeat) {
                port_flash_record();
            }
            if (event.key.scancode == SDL_SCANCODE_F11 && !event.key.repeat) {
                port_window_set_fullscreen(!port_window_fullscreen());
            }
            /* quick saves in the game's own format, as Holyland's F2 and F4 (port/include/port/quicksave.h) */
            if (event.key.scancode == SDL_SCANCODE_F2 && !event.key.repeat) {
                port_quick_request_save(0);
            }
            if (event.key.scancode == SDL_SCANCODE_F4 && !event.key.repeat) {
                port_quick_request_load(0);
            }
            /* the quick save state, as Holyland's F5 and F7 (port/include/port/savestate.h) */
            if (event.key.scancode == SDL_SCANCODE_F5 && !event.key.repeat) {
                port_state_request_save(0);
            }
            if (event.key.scancode == SDL_SCANCODE_F7 && !event.key.repeat) {
                port_state_request_load(0);
            }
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
        case SDL_EVENT_GAMEPAD_REMOVED:
            if (gamepad != NULL && SDL_GetGamepadID(gamepad) == event.gdevice.which) {
                SDL_CloseGamepad(gamepad);
                gamepad = NULL;
            }
            break;
        default:
            break;
        }
    }
}

/* the largest 4:3 rectangle in the window, centred */
static SDL_FRect picture_rect(void) {
    int width = WINDOW_WIDTH, height = WINDOW_HEIGHT;
    SDL_FRect rect;

    if (!SDL_GetRenderOutputSize(renderer, &width, &height)) {
        port_log("window: %s", SDL_GetError());
    }
    rect.w = (float)width;
    rect.h = (float)width * 3.0f / 4.0f;
    if (rect.h > (float)height) {
        rect.h = (float)height;
        rect.w = (float)height * 4.0f / 3.0f;
    }
    rect.x = ((float)width - rect.w) / 2.0f;
    rect.y = ((float)height - rect.h) / 2.0f;
    return rect;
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

/* the last picture (if any) 4:3 in the window, the overlays and the developer menu over it, shown */
static void show(void) {
    SDL_FRect rect = picture_rect();

    hold_queue();
    if (!SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) || !SDL_RenderClear(renderer) ||
        (shown != NULL && !SDL_RenderTexture(renderer, shown, &shown_part, &rect))) {
        port_log("window: %s", SDL_GetError());
    }
    port_overlay_draw();
    dev_menu_draw(&last_picture);
    if (shot_wanted) {
        write_shot();
    }
    if (!SDL_RenderPresent(renderer)) {
        port_log("window: %s", SDL_GetError());
    }
    free_queue();
}

/* A later picture shown: the overlays and the menu as last drawn over it */
static void show_again(void) {
    SDL_FRect rect = picture_rect();

    hold_queue();
    if (!SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) || !SDL_RenderClear(renderer) ||
        (shown != NULL && !SDL_RenderTexture(renderer, shown, &shown_part, &rect))) {
        port_log("window: %s", SDL_GetError());
    }
    port_overlay_draw_again();
    dev_menu_draw_again();
    if (!SDL_RenderPresent(renderer)) {
        port_log("window: %s", SDL_GetError());
    }
    free_queue();
}

/* While the developer menu holds the game: the picture and the menu shown about 60 times a second, the sound
   stopped where it is. The kernel's pacing starts over once the game goes on (it fell behind). */
static void hold_game(void) {
    if (!dev_menu_holds_game()) {
        return;
    }
    port_audio_out_pause(1);
    do {
        handle_events();
        if (window == NULL) {
            return;
        }
        show();
        port_sleep(1.0 / 60.0);
    } while (dev_menu_holds_game());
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

/* The renderer's picture image as a texture (wrapped once, kept until the window closes); NULL when it cannot be */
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

void port_window_present_later(const PortGsImage *image) {
    PortGsFrame frame = {0, 0, NULL, PORT_GS_IMAGE, *image, 0};

    if (window == NULL || !take(&frame)) {
        return;
    }
    read_current = 0;
    shown_at[shown_count++ % SHOWN_TIMES] = port_wall_seconds();
    show_again();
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

static uint8_t stick_byte(int16_t value) {
    return (uint8_t)((value + 32768) >> 8);
}

PortPadState port_input_devices(void) {
    PortPadState state = {0, 0x80, 0x80, 0x80, 0x80};
    uint8_t *sticks[4] = {&state.lx, &state.ly, &state.rx, &state.ry};
    const bool *keys;
    size_t i;

    if (window == NULL) {
        return state;
    }
    if (SDL_GetKeyboardFocus() == window) {
        keys = SDL_GetKeyboardState(NULL);
        for (i = 0; i < sizeof(key_buttons) / sizeof(key_buttons[0]); i++) {
            if (keys[key_buttons[i].key]) {
                state.buttons |= key_buttons[i].button;
            }
        }
        for (i = 0; i < sizeof(key_sticks) / sizeof(key_sticks[0]); i++) {
            if (keys[key_sticks[i].key]) {
                *sticks[key_sticks[i].axis] = key_sticks[i].direction < 0 ? 0x00 : 0xFF;
            }
        }
    }
    if (gamepad != NULL) {
        for (i = 0; i < sizeof(gamepad_buttons) / sizeof(gamepad_buttons[0]); i++) {
            if (SDL_GetGamepadButton(gamepad, gamepad_buttons[i].pad_button)) {
                state.buttons |= gamepad_buttons[i].button;
            }
        }
        if (SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > TRIGGER_PRESSED) {
            state.buttons |= PAD_L2;
        }
        if (SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > TRIGGER_PRESSED) {
            state.buttons |= PAD_R2;
        }
        for (i = 0; i < 4; i++) {
            int16_t value = SDL_GetGamepadAxis(gamepad, gamepad_sticks[i]);

            if (value < -8000 || value > 8000) { /* past the dead zone the gamepad's value wins */
                *sticks[i] = stick_byte(value);
            }
        }
    }
    return state;
}

PortPadState port_input_host_state(void) {
    PortPadState state = port_input_devices();

    if (dev_menu_holds_input()) {
        PortPadState none = {0, 0x80, 0x80, 0x80, 0x80};

        dev_menu_pad_filter(state.buttons); /* (it sees what is held as the menu closes) */
        return none;
    }
    state.buttons = dev_menu_pad_filter(state.buttons);
    return state;
}
