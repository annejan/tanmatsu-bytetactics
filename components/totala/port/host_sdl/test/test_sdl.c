/* SPDX-License-Identifier: MIT */
/*
 * Test of the two things that test_pres cannot see through host.h:
 *   - what the SDL renderer really shows (read back from the renderer), and
 *   - the translation of SDL events to the game's. Key, text, button and
 *     window events are handed to the translator directly (the SDL2 library
 *     here is a layer over SDL3 and crashes on a pushed text event); pointer
 *     moves and the quit event go through SDL's own queue.
 * For the SDL dummy video driver.
 *
 *   test_sdl <folder>             writes scanout.ppm, the renderer's picture, in <folder>
 *   test_sdl <folder> noinput     the same without the event checks, for a real
 *                                 screen, where the pointer adds events of its own
 *   test_sdl <folder> fullscreen  with TA_FULLSCREEN=1: the frame in the middle of a larger window
 */
#include "../../../btm/interfaces/host.h"

#include "../../ta_port.h"
#include "../sdl_local.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_checks;
static int g_failed;

#define CHECK(cond, ...) \
    do { \
        g_checks++; \
        if (!(cond)) { \
            g_failed++; \
            printf("FAIL %s:%d: %s: ", __FILE__, __LINE__, #cond); \
            printf(__VA_ARGS__); \
            printf("\n"); \
        } \
    } while (0)

static unsigned char g_palette[1024];
static SDL_Window *g_window;

static void settle(void)
{
    int i;

    /* The scan-out runs in the pump, at most once in 1/60 s. */
    for (i = 0; i < 6; i++) {
        host_pump_events(0);
        SDL_Delay(10);
    }
}

/* Compares the renderer's output with the frame on the screen, scaled by a whole number. */
static void check_scanout(const char *what, int width, int height, const char *save)
{
    SDL_Renderer *renderer = SDL_GetRenderer(g_window);
    unsigned char *frame = malloc((size_t)width * (size_t)height);
    unsigned char palette[1024];
    Uint32 *out;
    int out_width = 0, out_height = 0, scale, left, top, x, y, wrong = 0;

    settle();
    CHECK(renderer != NULL, "%s: no renderer", what);
    CHECK(host_frame_read(frame, width, palette) == 1, "%s: read", what);
    SDL_GetRendererOutputSize(renderer, &out_width, &out_height);
    /* The frame is in the middle, scaled by the largest whole number that fits, with black around it. */
    scale = out_width / width < out_height / height ? out_width / width : out_height / height;
    if (scale < 1) {
        printf("%s: renderer output %dx%d is smaller than the frame %dx%d: not compared\n", what, out_width, out_height, width, height);
        free(frame);
        return;
    }
    left = (out_width - width * scale) / 2;
    top = (out_height - height * scale) / 2;
    out = malloc((size_t)out_width * (size_t)out_height * 4);
    CHECK(SDL_RenderReadPixels(renderer, NULL, SDL_PIXELFORMAT_ARGB8888, out, out_width * 4) == 0, "%s: read back: %s", what, SDL_GetError());
    for (y = 0; y < out_height; y++) {
        for (x = 0; x < out_width; x++) {
            int fx = x - left, fy = y - top;
            Uint32 want = 0;

            if (fx >= 0 && fy >= 0 && fx < width * scale && fy < height * scale) {
                const unsigned char *p = palette + 4 * frame[(fy / scale) * width + fx / scale];

                want = ((Uint32)p[0] << 16) | ((Uint32)p[1] << 8) | p[2];
            }
            wrong += (out[y * out_width + x] & 0xffffffu) != want;
        }
    }
    printf("%s: frame %dx%d, renderer output %dx%d (scale %d, frame at %d,%d), %d pixels differ\n", what, width, height, out_width, out_height,
           scale, left, top, wrong);
    CHECK(wrong == 0, "%s: %d pixels of the window are not the frame's", what, wrong);
    if (save != NULL) {
        FILE *f = fopen(save, "wb");

        if (f != NULL) {
            fprintf(f, "P6\n%d %d\n255\n", out_width, out_height);
            for (x = 0; x < out_width * out_height; x++) {
                fputc((int)(out[x] >> 16) & 0xff, f);
                fputc((int)(out[x] >> 8) & 0xff, f);
                fputc((int)out[x] & 0xff, f);
            }
            fclose(f);
        }
    }
    free(out);
    free(frame);
}

static void draw(int width, int height)
{
    static const char *lines[] = {
        " !\"#$%&'()*+,-./0123456789:;<=>?",
        "@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_",
        "the quick brown fox jumps over the lazy dog {|}~",
    };
    struct host_frame back;
    int x, y, i;

    CHECK(host_frame_lock(HOST_FRAME_BACK, &back) == HOST_FRAME_OK, "lock");
    for (y = 0; y < height; y++) {
        for (x = 0; x < width; x++) {
            /* Columns of one pixel at the left, to catch a wrong scale or an offset. */
            back.pixels[y * back.pitch + x] = (unsigned char)(x < 64 ? ((x ^ y) & 1 ? 255 : 0) : (x * 200 / width + y * 50 / height));
        }
    }
    host_frame_unlock(HOST_FRAME_BACK);
    for (i = 0; i < 3; i++) {
        CHECK(host_frame_text(HOST_FRAME_BACK, NULL, 80, 20 + 12 * i, lines[i], (int)strlen(lines[i]), 0x00ff00) == 1, "text");
    }
    CHECK(host_frame_present(0) == HOST_FRAME_OK, "present");
}

/* ---- SDL events ------------------------------------------------------------ */

static struct host_event g_seen[64];
static int g_seen_count;

static void take(void)
{
    struct host_event ev;

    g_seen_count = 0;
    CHECK(host_pump_events(0) == 1, "pump");
    while (host_event_next(&ev)) {
        if (g_seen_count < 64) {
            g_seen[g_seen_count++] = ev;
        }
    }
}

static void expect(const char *what, int count, ...)
{
    va_list args;
    int i;
    int bad = count != g_seen_count;

    va_start(args, count);
    for (i = 0; i < count; i++) {
        unsigned type = va_arg(args, unsigned);
        unsigned a = va_arg(args, unsigned);

        if (i < g_seen_count && (g_seen[i].type != type || g_seen[i].a != a)) {
            bad = 1;
        }
    }
    va_end(args);
    CHECK(!bad, "%s: %d events", what, g_seen_count);
    if (bad) {
        for (i = 0; i < g_seen_count; i++) {
            printf("    got %03x a=%02x x=%d y=%d buttons=%x\n", g_seen[i].type, g_seen[i].a, g_seen[i].x, g_seen[i].y, g_seen[i].buttons);
        }
    }
}

static void key(SDL_Scancode scancode, SDL_Keycode sym, int down, Uint16 mod)
{
    SDL_Event e;

    SDL_zero(e);
    e.type = down ? SDL_KEYDOWN : SDL_KEYUP;
    e.key.windowID = SDL_GetWindowID(g_window);
    e.key.state = down ? SDL_PRESSED : SDL_RELEASED;
    e.key.keysym.scancode = scancode;
    e.key.keysym.sym = sym;
    e.key.keysym.mod = mod;
    ta_sdl_handle_event(&e);
}

static void text(const char *utf8)
{
    SDL_Event e;

    SDL_zero(e);
    e.type = SDL_TEXTINPUT;
    e.text.windowID = SDL_GetWindowID(g_window);
    SDL_strlcpy(e.text.text, utf8, sizeof(e.text.text));
    ta_sdl_handle_event(&e);
}

static void motion(int x, int y)
{
    SDL_Event e;

    SDL_zero(e);
    e.type = SDL_MOUSEMOTION;
    e.motion.windowID = SDL_GetWindowID(g_window);
    e.motion.x = x;
    e.motion.y = y;
    SDL_PushEvent(&e);
}

static void button(int which, int down, int x, int y)
{
    SDL_Event e;

    SDL_zero(e);
    e.type = down ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
    e.button.windowID = SDL_GetWindowID(g_window);
    e.button.button = (Uint8)which;
    e.button.state = down ? SDL_PRESSED : SDL_RELEASED;
    e.button.x = x;
    e.button.y = y;
    ta_sdl_handle_event(&e);
}

static void window_event(int what)
{
    SDL_Event e;

    SDL_zero(e);
    e.type = SDL_WINDOWEVENT;
    e.window.windowID = SDL_GetWindowID(g_window);
    e.window.event = (Uint8)what;
    ta_sdl_handle_event(&e);
}

static void check_input(void)
{
    SDL_Event e;
    int x, y;

    take();
    SDL_SetModState(KMOD_NONE);

    /* A letter: the key, then its character from SDL's text event. */
    key(SDL_SCANCODE_A, SDLK_a, 1, 0);
    text("a");
    key(SDL_SCANCODE_A, SDLK_a, 0, 0);
    take();
    expect("letter", 3, HOST_EVENT_KEY_DOWN, 0x41, HOST_EVENT_CHAR, 'a', HOST_EVENT_KEY_UP, 0x41);

    /* A layout where the key at Q types "a": the virtual key follows the letter, as on Windows. */
    key(SDL_SCANCODE_Q, SDLK_a, 1, 0);
    key(SDL_SCANCODE_Q, SDLK_a, 0, 0);
    take();
    expect("letter by layout", 2, HOST_EVENT_KEY_DOWN, 0x41, HOST_EVENT_KEY_UP, 0x41);

    /* Keys without a text event from SDL still give the character the game waits for. */
    key(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, 1, 0);
    key(SDL_SCANCODE_ESCAPE, SDLK_ESCAPE, 0, 0);
    key(SDL_SCANCODE_RETURN, SDLK_RETURN, 1, 0);
    key(SDL_SCANCODE_RETURN, SDLK_RETURN, 0, 0);
    key(SDL_SCANCODE_BACKSPACE, SDLK_BACKSPACE, 1, 0);
    key(SDL_SCANCODE_TAB, SDLK_TAB, 1, 0);
    key(SDL_SCANCODE_KP_ENTER, SDLK_KP_ENTER, 1, 0);
    take();
    expect("control characters", 12, HOST_EVENT_KEY_DOWN, 0x1B, HOST_EVENT_CHAR, 27, HOST_EVENT_KEY_UP, 0x1B, HOST_EVENT_KEY_DOWN, 0x0D,
           HOST_EVENT_CHAR, 13, HOST_EVENT_KEY_UP, 0x0D, HOST_EVENT_KEY_DOWN, 0x08, HOST_EVENT_CHAR, 8, HOST_EVENT_KEY_DOWN, 0x09,
           HOST_EVENT_CHAR, 9, HOST_EVENT_KEY_DOWN, 0x0D, HOST_EVENT_CHAR, 13);
    key(SDL_SCANCODE_BACKSPACE, SDLK_BACKSPACE, 0, 0);
    key(SDL_SCANCODE_TAB, SDLK_TAB, 0, 0);
    key(SDL_SCANCODE_KP_ENTER, SDLK_KP_ENTER, 0, 0);
    take();

    /* Keys the game polls or handles by code. */
    key(SDL_SCANCODE_LEFT, SDLK_LEFT, 1, 0);
    take();
    expect("arrow", 1, HOST_EVENT_KEY_DOWN, 0x25);
    CHECK((host_key_state(0x25) & 0x8000) != 0, "arrow is down in the key state");
    key(SDL_SCANCODE_LEFT, SDLK_LEFT, 0, 0);
    key(SDL_SCANCODE_F1, SDLK_F1, 1, 0);
    key(SDL_SCANCODE_F1, SDLK_F1, 0, 0);
    key(SDL_SCANCODE_F10, SDLK_F10, 1, 0);
    key(SDL_SCANCODE_F10, SDLK_F10, 0, 0);
    key(SDL_SCANCODE_PAUSE, SDLK_PAUSE, 1, 0);
    key(SDL_SCANCODE_PAUSE, SDLK_PAUSE, 0, 0);
    key(SDL_SCANCODE_KP_PLUS, SDLK_KP_PLUS, 1, 0);
    key(SDL_SCANCODE_KP_PLUS, SDLK_KP_PLUS, 0, 0);
    key(SDL_SCANCODE_MINUS, SDLK_MINUS, 1, 0);
    key(SDL_SCANCODE_MINUS, SDLK_MINUS, 0, 0);
    key(SDL_SCANCODE_GRAVE, SDLK_BACKQUOTE, 1, 0);
    key(SDL_SCANCODE_GRAVE, SDLK_BACKQUOTE, 0, 0);
    key(SDL_SCANCODE_KP_4, SDLK_KP_4, 1, KMOD_NUM);
    key(SDL_SCANCODE_KP_4, SDLK_KP_4, 0, KMOD_NUM);
    key(SDL_SCANCODE_KP_4, SDLK_KP_4, 1, 0);
    key(SDL_SCANCODE_KP_4, SDLK_KP_4, 0, 0);
    take();
    CHECK((host_key_state(0x25) & 0x8000) == 0, "arrow is up in the key state");
    expect("other keys", 17, HOST_EVENT_KEY_UP, 0x25, HOST_EVENT_KEY_DOWN, 0x70, HOST_EVENT_KEY_UP, 0x70, HOST_EVENT_SYS_KEY_DOWN, 0x79,
           HOST_EVENT_SYS_KEY_UP, 0x79, HOST_EVENT_KEY_DOWN, 0x13, HOST_EVENT_KEY_UP, 0x13, HOST_EVENT_KEY_DOWN, 0x6B, HOST_EVENT_KEY_UP, 0x6B,
           HOST_EVENT_KEY_DOWN, 0xBD, HOST_EVENT_KEY_UP, 0xBD, HOST_EVENT_KEY_DOWN, 0xC0, HOST_EVENT_KEY_UP, 0xC0, HOST_EVENT_KEY_DOWN, 0x64,
           HOST_EVENT_KEY_UP, 0x64, HOST_EVENT_KEY_DOWN, 0x25, HOST_EVENT_KEY_UP, 0x25);

    /* Shift: one virtual key for both sides, the side in the key state. */
    key(SDL_SCANCODE_RSHIFT, SDLK_RSHIFT, 1, 0);
    take();
    expect("shift", 1, HOST_EVENT_KEY_DOWN, 0x10);
    CHECK((host_key_state(0x10) & 0x8000) && (host_key_state(0xA1) & 0x8000) && !(host_key_state(0xA0) & 0x8000), "right Shift in the key state");
    key(SDL_SCANCODE_RSHIFT, SDLK_RSHIFT, 0, 0);
    take();
    CHECK(!(host_key_state(0x10) & 0x8000), "Shift up");

    /* Ctrl with a letter types a control character; SDL's own text for it is dropped. */
    key(SDL_SCANCODE_LCTRL, SDLK_LCTRL, 1, 0);
    SDL_SetModState(KMOD_LCTRL);
    key(SDL_SCANCODE_C, SDLK_c, 1, KMOD_LCTRL);
    text("c");
    key(SDL_SCANCODE_C, SDLK_c, 0, KMOD_LCTRL);
    key(SDL_SCANCODE_LCTRL, SDLK_LCTRL, 0, 0);
    take();
    SDL_SetModState(KMOD_NONE);
    expect("Ctrl+C", 5, HOST_EVENT_KEY_DOWN, 0x11, HOST_EVENT_KEY_DOWN, 0x43, HOST_EVENT_CHAR, 3, HOST_EVENT_KEY_UP, 0x43, HOST_EVENT_KEY_UP, 0x11);

    /* Alt with a key: system keys, and no character. */
    key(SDL_SCANCODE_LALT, SDLK_LALT, 1, 0);
    SDL_SetModState(KMOD_LALT);
    key(SDL_SCANCODE_X, SDLK_x, 1, KMOD_LALT);
    text("x");
    key(SDL_SCANCODE_X, SDLK_x, 0, KMOD_LALT);
    key(SDL_SCANCODE_RETURN, SDLK_RETURN, 1, KMOD_LALT);
    key(SDL_SCANCODE_RETURN, SDLK_RETURN, 0, KMOD_LALT);
    key(SDL_SCANCODE_LALT, SDLK_LALT, 0, 0);
    take();
    SDL_SetModState(KMOD_NONE);
    expect("Alt+X", 6, HOST_EVENT_SYS_KEY_DOWN, 0x12, HOST_EVENT_SYS_KEY_DOWN, 0x58, HOST_EVENT_SYS_KEY_UP, 0x58, HOST_EVENT_SYS_KEY_DOWN, 0x0D,
           HOST_EVENT_SYS_KEY_UP, 0x0D, HOST_EVENT_SYS_KEY_UP, 0x12);

    /* Text outside ASCII arrives as Windows-1252; what that has no code for is dropped. */
    text("\xC3\xA9\xE2\x82\xAC\xE4\xB8\xAD!");
    take();
    expect("text", 3, HOST_EVENT_CHAR, 0xE9, HOST_EVENT_CHAR, 0x80, HOST_EVENT_CHAR, '!');

    /* The pointer: window pixels to frame pixels. */
    motion(641, 481);
    take();
    expect("move", 1, HOST_EVENT_MOUSE_MOVE, 0);
    CHECK(g_seen[0].x == 320 && g_seen[0].y == 240, "window 641,481 is frame %d,%d", g_seen[0].x, g_seen[0].y);
    host_cursor_get(&x, &y);
    CHECK(x == 320 && y == 240, "cursor %d,%d", x, y);
    motion(100, 100);
    motion(1279, 959);
    take();
    expect("several moves are one", 1, HOST_EVENT_MOUSE_MOVE, 0);
    CHECK(g_seen[0].x == 639 && g_seen[0].y == 479, "the last one: %d,%d", g_seen[0].x, g_seen[0].y);
    motion(5000, -30);
    take();
    CHECK(g_seen_count == 1 && g_seen[0].x == 639 && g_seen[0].y == 0, "a position outside is kept inside: %d,%d", g_seen[0].x, g_seen[0].y);

    button(SDL_BUTTON_LEFT, 1, 200, 300);
    button(SDL_BUTTON_LEFT, 0, 200, 300);
    button(SDL_BUTTON_LEFT, 1, 203, 301);
    button(SDL_BUTTON_LEFT, 0, 203, 301);
    button(SDL_BUTTON_LEFT, 1, 240, 300);
    button(SDL_BUTTON_LEFT, 0, 240, 300);
    button(SDL_BUTTON_RIGHT, 1, 240, 300);
    button(SDL_BUTTON_RIGHT, 0, 240, 300);
    button(SDL_BUTTON_MIDDLE, 1, 240, 300);
    button(SDL_BUTTON_MIDDLE, 0, 240, 300);
    button(SDL_BUTTON_X1, 1, 240, 300);
    take();
    expect("buttons", 10, HOST_EVENT_LBUTTON_DOWN, 0, HOST_EVENT_LBUTTON_UP, 0, HOST_EVENT_LBUTTON_DOUBLE, 0, HOST_EVENT_LBUTTON_UP, 0,
           HOST_EVENT_LBUTTON_DOWN, 0, HOST_EVENT_LBUTTON_UP, 0, HOST_EVENT_RBUTTON_DOWN, 0, HOST_EVENT_RBUTTON_UP, 0,
           HOST_EVENT_MBUTTON_DOWN, 0, HOST_EVENT_MBUTTON_UP, 0);
    CHECK(g_seen[0].x == 100 && g_seen[0].y == 150 && g_seen[0].buttons == HOST_BUTTON_LEFT, "press at %d,%d buttons %x", g_seen[0].x, g_seen[0].y,
          g_seen[0].buttons);
    CHECK(g_seen[2].x == 101 && g_seen[4].x == 120, "second press 1 frame pixel away is a double click, 19 more is not");
    /* More than 500 ms after a press: a new single click. */
    button(SDL_BUTTON_LEFT, 1, 240, 300);
    button(SDL_BUTTON_LEFT, 0, 240, 300);
    take();
    expect("first press", 2, HOST_EVENT_LBUTTON_DOWN, 0, HOST_EVENT_LBUTTON_UP, 0);
    SDL_Delay(550);
    button(SDL_BUTTON_LEFT, 1, 240, 300);
    button(SDL_BUTTON_LEFT, 0, 240, 300);
    take();
    expect("slow second press", 2, HOST_EVENT_LBUTTON_DOWN, 0, HOST_EVENT_LBUTTON_UP, 0);
    /* And a quick third one after it is a double click again. */
    button(SDL_BUTTON_LEFT, 1, 240, 300);
    take();
    expect("quick third press", 1, HOST_EVENT_LBUTTON_DOUBLE, 0);
    button(SDL_BUTTON_LEFT, 0, 240, 300);
    take();

    SDL_zero(e);
    e.type = SDL_MOUSEWHEEL;
    e.wheel.y = -2;
    ta_sdl_handle_event(&e);
    take();
    expect("wheel", 1, HOST_EVENT_WHEEL, (unsigned)-240);

    /* Focus, once for each change. The close button asks; it does not close. */
    window_event(SDL_WINDOWEVENT_FOCUS_LOST);
    window_event(SDL_WINDOWEVENT_FOCUS_LOST);
    take();
    expect("focus lost", 1, HOST_EVENT_FOCUS, 0);
    CHECK(host_window_has_focus() == 0, "no focus");
    window_event(SDL_WINDOWEVENT_FOCUS_GAINED);
    take();
    expect("focus gained", 1, HOST_EVENT_FOCUS, 1);
    /* Lost and gained before the game looked: nothing happened. */
    window_event(SDL_WINDOWEVENT_FOCUS_LOST);
    window_event(SDL_WINDOWEVENT_FOCUS_GAINED);
    take();
    expect("focus lost and back", 0);
    CHECK(host_window_has_focus() == 1, "focus");
    window_event(SDL_WINDOWEVENT_CLOSE);
    SDL_zero(e);
    e.type = SDL_QUIT;
    SDL_PushEvent(&e);
    take();
    expect("close button", 1, HOST_EVENT_CLOSE, 0);
    CHECK(host_pump_events(0) == 1 && SDL_GetWindowID(g_window) != 0, "the window is still there");
}

int main(int argc, char **argv)
{
    char path[512];
    unsigned char blue[4] = { 0, 0, 255, 0 };
    int fullscreen = argc > 2 && strcmp(argv[2], "fullscreen") == 0;
    int i;

    setvbuf(stdout, NULL, _IOLBF, 0);
    for (i = 0; i < 256; i++) {
        g_palette[i * 4] = (unsigned char)i;
        g_palette[i * 4 + 1] = (unsigned char)(255 - i);
        g_palette[i * 4 + 2] = (unsigned char)(i * 3);
    }
    unsetenv("TA_SCRIPT");
    unsetenv("TA_SHOT_DIR");
    unsetenv("TA_EXIT_AFTER_MS");
    if (fullscreen) {
        setenv("TA_FULLSCREEN", "1", 1);
    }
    ta_pres_init();
    g_window = host_window_open("PRES SDL test", 640, 480, 1);
    CHECK(g_window != NULL, "window");
    if (g_window == NULL) {
        return 1;
    }
    CHECK(strcmp(SDL_GetWindowTitle(g_window), "PRES SDL test") == 0, "title %s", SDL_GetWindowTitle(g_window));
    CHECK(SDL_ShowCursor(SDL_QUERY) == SDL_DISABLE, "the system cursor is hidden");

    CHECK(host_display_mode_set(640, 480, 0, g_palette) == HOST_DISPLAY_OK, "mode set");
    draw(640, 480);
    snprintf(path, sizeof(path), "%s/scanout.ppm", argc > 1 ? argv[1] : ".");
    check_scanout("640x480", 640, 480, path);

    /* New colours for the picture that is shown: no frame call, only the palette. */
    CHECK(host_palette_set(255, 1, blue) == 1, "palette set");
    check_scanout("after a palette change", 640, 480, NULL);

    if (fullscreen) {
        /* The dummy screen is 1024x768: the 640x480 frame is at 192,144, one window pixel for one frame pixel. */
        int w = 0, h = 0, x, y;

        SDL_GetWindowSize(g_window, &w, &h);
        CHECK(w > 640 && h > 480, "the window has the size of the screen: %dx%d", w, h);
        take();
        motion((w - 640) / 2 + 100, (h - 480) / 2 + 50);
        take();
        CHECK(g_seen_count == 1 && g_seen[0].x == 100 && g_seen[0].y == 50, "pointer in a centred frame: %d,%d", g_seen[0].x, g_seen[0].y);
        motion(3, 3);
        take();
        CHECK(g_seen_count == 1 && g_seen[0].x == 0 && g_seen[0].y == 0, "pointer in the border: %d,%d", g_seen[0].x, g_seen[0].y);
        motion(w - 1, h - 1);
        take();
        CHECK(g_seen_count == 1 && g_seen[0].x == 639 && g_seen[0].y == 479, "pointer in the far border: %d,%d", g_seen[0].x, g_seen[0].y);
        host_cursor_set(200, 100);
        host_cursor_get(&x, &y);
        take();
        CHECK(x == 200 && y == 100 && (g_seen_count == 0 || (g_seen[g_seen_count - 1].x == 200 && g_seen[g_seen_count - 1].y == 100)),
              "cursor set in a centred frame: %d,%d", x, y);
    } else if (argc < 3 || strcmp(argv[2], "noinput") != 0) {
        check_input();
    }

    /* A larger mode: the window follows. */
    CHECK(host_display_mode_set(800, 600, 0, g_palette) == HOST_DISPLAY_OK, "800x600");
    draw(800, 600);
    check_scanout("800x600", 800, 600, NULL);
    host_display_close();
    CHECK(host_display_mode_set(640, 480, HOST_DISPLAY_WINDOWED, g_palette) == HOST_DISPLAY_OK, "windowed");
    {
        struct host_frame frame;

        host_frame_lock(HOST_FRAME_BACK, &frame);
        for (i = 0; i < 640 * 480; i++) {
            frame.pixels[i] = (unsigned char)(i % 640 + i / 640);
        }
        host_frame_unlock(HOST_FRAME_BACK);
        host_frame_present_rect(0, 0, 640, 480);
    }
    check_scanout("windowed 640x480", 640, 480, NULL);

    host_display_close();
    host_window_close();
    ta_pres_shutdown();
    printf("test_sdl: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed != 0;
}
