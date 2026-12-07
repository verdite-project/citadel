/* The window on SDL3 (port/include/port/window.h): the scanned-out picture in a streaming texture drawn 4:3 and
   letterboxed, and the keyboard and first gamepad as the DualShock 2 (port/include/port/input.h). The bindings
   are tables: a new one is a new row. The developer menu (port/include/port/dev_menu.h) gets every event first,
   draws over the picture, filters the pad while it is open, and holds the game here while it is paused. The overlays
   (port/include/port/overlay.h: the profiler, the notices) get the events after it and draw under it; F8 is the flash
   recorder's (port/include/port/flash_recorder.h). */
#include <SDL3/SDL.h>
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
#include "port/window.h"

#define WINDOW_WIDTH 1280
#define WINDOW_HEIGHT 960

static SDL_Window *window;
static SDL_Renderer *renderer;
static SDL_Texture *texture;
static int texture_width, texture_height;
static int sharp; /* the texture's scale mode: nearest (1) or linear (0) */
static PortGsFrame last_picture; /* the last picture shown (the menu's screenshot) */
static int shot_wanted;          /* port_window_request_shot: at the next show */
#define SHOWN_TIMES 256          /* presents' times kept, for the pictures shown a second (more than a second's) */
static double shown_at[SHOWN_TIMES];
static unsigned shown_count;
static SDL_Gamepad *gamepad;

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

int port_window_open(void) {
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        port_log("window: SDL did not start: %s", SDL_GetError());
        return 0;
    }
    if (!SDL_CreateWindowAndRenderer("Citadel", WINDOW_WIDTH, WINDOW_HEIGHT, SDL_WINDOW_RESIZABLE, &window,
                                     &renderer)) {
        port_log("window: no window: %s", SDL_GetError());
        SDL_Quit();
        return 0;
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

static void close_window(void) {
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
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    renderer = NULL;
    window = NULL;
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
            break;
        case SDL_EVENT_QUIT:
            close_window();
            port_log("window closed");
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

static void apply_scale_mode(void) {
    if (texture != NULL && !SDL_SetTextureScaleMode(texture, sharp ? SDL_SCALEMODE_NEAREST : SDL_SCALEMODE_LINEAR)) {
        port_log("window: %s", SDL_GetError());
    }
}

int port_window_sharp(void) {
    return sharp;
}

void port_window_set_sharp(int value) {
    sharp = value != 0;
    apply_scale_mode();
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

    if (!SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) || !SDL_RenderClear(renderer) ||
        (texture != NULL && !SDL_RenderTexture(renderer, texture, NULL, &rect))) {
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

void port_window_present(const PortGsFrame *frame) {
    if (window == NULL) {
        return;
    }
    handle_events();
    if (window == NULL) {
        return;
    }
    if (frame->width != 0 && frame->height != 0 && upload(frame)) {
        last_picture = *frame;
        shown_at[shown_count++ % SHOWN_TIMES] = port_wall_seconds();
    }
    show();
    hold_game();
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
