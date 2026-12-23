/* SPDX-License-Identifier: MIT */
/*
 * SDL events to the game's events. This file only translates: the rules of
 * Windows (system keys, double clicks, the button bits) are in ta_events.c.
 *
 * Key codes: letters follow the keyboard layout (the key that types "a" is
 * virtual key 'A', as on Windows). Digits, punctuation and the keypad go by
 * the key's position on a US keyboard.
 */
#include "../../btm/interfaces/host.h"

#include "sdl_local.h"
#include "ta_pres.h"

/* Only members of 32 bits or less are read from SDL_Event, so its layout does not depend on -malign-double. */
_Static_assert(sizeof(SDL_Event) == 56, "SDL_Event does not have the size of the SDL2 library");

#define VK_SHIFT 0x10
#define VK_CONTROL 0x11
#define VK_MENU 0x12

static Uint32 g_close_ticks;
static int g_close_seen;

static unsigned vk_from_key(const SDL_Keysym *key, unsigned *side)
{
    SDL_Scancode sc = key->scancode;
    int numlock = (key->mod & KMOD_NUM) != 0;

    *side = 0;
    if (key->sym == SDLK_MODE) {
        /* AltGr is not Alt. */
        return 0;
    }
    if (key->sym >= SDLK_a && key->sym <= SDLK_z) {
        return (unsigned)('A' + (key->sym - SDLK_a));
    }
    if (sc >= SDL_SCANCODE_A && sc <= SDL_SCANCODE_Z) {
        return (unsigned)('A' + (sc - SDL_SCANCODE_A));
    }
    if (sc >= SDL_SCANCODE_1 && sc <= SDL_SCANCODE_9) {
        return (unsigned)('1' + (sc - SDL_SCANCODE_1));
    }
    if (sc >= SDL_SCANCODE_F1 && sc <= SDL_SCANCODE_F12) {
        return (unsigned)(0x70 + (sc - SDL_SCANCODE_F1));
    }
    if (sc >= SDL_SCANCODE_KP_1 && sc <= SDL_SCANCODE_KP_9) {
        /* Without Num Lock the keypad is End, Down, Page Down, Left, Clear, Right, Home, Up, Page Up. */
        static const unsigned char nav[9] = { 0x23, 0x28, 0x22, 0x25, 0x0C, 0x27, 0x24, 0x26, 0x21 };

        return numlock ? (unsigned)(0x61 + (sc - SDL_SCANCODE_KP_1)) : nav[sc - SDL_SCANCODE_KP_1];
    }
    switch (sc) {
    case SDL_SCANCODE_0: return '0';
    case SDL_SCANCODE_RETURN: return 0x0D;
    case SDL_SCANCODE_ESCAPE: return 0x1B;
    case SDL_SCANCODE_BACKSPACE: return 0x08;
    case SDL_SCANCODE_TAB: return 0x09;
    case SDL_SCANCODE_SPACE: return 0x20;
    case SDL_SCANCODE_MINUS: return 0xBD;
    case SDL_SCANCODE_EQUALS: return 0xBB;
    case SDL_SCANCODE_LEFTBRACKET: return 0xDB;
    case SDL_SCANCODE_RIGHTBRACKET: return 0xDD;
    case SDL_SCANCODE_BACKSLASH: return 0xDC;
    case SDL_SCANCODE_NONUSHASH: return 0xDC;
    case SDL_SCANCODE_SEMICOLON: return 0xBA;
    case SDL_SCANCODE_APOSTROPHE: return 0xDE;
    case SDL_SCANCODE_GRAVE: return 0xC0;
    case SDL_SCANCODE_COMMA: return 0xBC;
    case SDL_SCANCODE_PERIOD: return 0xBE;
    case SDL_SCANCODE_SLASH: return 0xBF;
    case SDL_SCANCODE_NONUSBACKSLASH: return 0xE2;
    case SDL_SCANCODE_CAPSLOCK: return 0x14;
    case SDL_SCANCODE_PRINTSCREEN: return 0x2C;
    case SDL_SCANCODE_SCROLLLOCK: return 0x91;
    case SDL_SCANCODE_PAUSE: return 0x13;
    case SDL_SCANCODE_INSERT: return 0x2D;
    case SDL_SCANCODE_HOME: return 0x24;
    case SDL_SCANCODE_PAGEUP: return 0x21;
    case SDL_SCANCODE_DELETE: return 0x2E;
    case SDL_SCANCODE_END: return 0x23;
    case SDL_SCANCODE_PAGEDOWN: return 0x22;
    case SDL_SCANCODE_RIGHT: return 0x27;
    case SDL_SCANCODE_LEFT: return 0x25;
    case SDL_SCANCODE_DOWN: return 0x28;
    case SDL_SCANCODE_UP: return 0x26;
    case SDL_SCANCODE_NUMLOCKCLEAR: return 0x90;
    case SDL_SCANCODE_KP_DIVIDE: return 0x6F;
    case SDL_SCANCODE_KP_MULTIPLY: return 0x6A;
    case SDL_SCANCODE_KP_MINUS: return 0x6D;
    case SDL_SCANCODE_KP_PLUS: return 0x6B;
    case SDL_SCANCODE_KP_ENTER: return 0x0D;
    case SDL_SCANCODE_KP_0: return numlock ? 0x60 : 0x2D;
    case SDL_SCANCODE_KP_PERIOD: return numlock ? 0x6E : 0x2E;
    case SDL_SCANCODE_APPLICATION: return 0x5D;
    case SDL_SCANCODE_LGUI: return 0x5B;
    case SDL_SCANCODE_RGUI: return 0x5C;
    case SDL_SCANCODE_LSHIFT: *side = 0xA0; return VK_SHIFT;
    case SDL_SCANCODE_RSHIFT: *side = 0xA1; return VK_SHIFT;
    case SDL_SCANCODE_LCTRL: *side = 0xA2; return VK_CONTROL;
    case SDL_SCANCODE_RCTRL: *side = 0xA3; return VK_CONTROL;
    case SDL_SCANCODE_LALT: *side = 0xA4; return VK_MENU;
    case SDL_SCANCODE_RALT: *side = 0xA5; return VK_MENU;
    default: return 0;
    }
}

/* A Unicode character as a Windows-1252 byte, or 0 when it has none. */
static unsigned cp1252(unsigned cp)
{
    static const unsigned short high[][2] = {
        { 0x20AC, 0x80 }, { 0x201A, 0x82 }, { 0x0192, 0x83 }, { 0x201E, 0x84 }, { 0x2026, 0x85 }, { 0x2020, 0x86 },
        { 0x2021, 0x87 }, { 0x02C6, 0x88 }, { 0x2030, 0x89 }, { 0x0160, 0x8A }, { 0x2039, 0x8B }, { 0x0152, 0x8C },
        { 0x017D, 0x8E }, { 0x2018, 0x91 }, { 0x2019, 0x92 }, { 0x201C, 0x93 }, { 0x201D, 0x94 }, { 0x2022, 0x95 },
        { 0x2013, 0x96 }, { 0x2014, 0x97 }, { 0x02DC, 0x98 }, { 0x2122, 0x99 }, { 0x0161, 0x9A }, { 0x203A, 0x9B },
        { 0x0153, 0x9C }, { 0x017E, 0x9E }, { 0x0178, 0x9F },
    };
    unsigned i;

    if (cp < 0x80 || (cp >= 0xA0 && cp <= 0xFF)) {
        return cp;
    }
    for (i = 0; i < sizeof(high) / sizeof(high[0]); i++) {
        if (high[i][0] == cp) {
            return high[i][1];
        }
    }
    return 0;
}

static void text_input(const char *utf8)
{
    const unsigned char *p = (const unsigned char *)utf8;
    SDL_Keymod mod = SDL_GetModState();
    int ctrl = (mod & KMOD_CTRL) != 0;
    int left_alt = (mod & KMOD_LALT) != 0;
    int right_alt = (mod & KMOD_RALT) != 0;
    int alt_gr = (mod & KMOD_MODE) != 0;

    while (*p != 0) {
        unsigned cp = *p++;
        int more = cp >= 0xF0 ? 3 : cp >= 0xE0 ? 2 : cp >= 0xC0 ? 1 : 0;
        unsigned ch;

        if (more != 0) {
            cp &= 0x3Fu >> more;
            while (more-- > 0 && (*p & 0xC0) == 0x80) {
                cp = (cp << 6) | (*p++ & 0x3F);
            }
        }
        if (!alt_gr) {
            /* On Windows a key with Alt or with Ctrl types nothing. Ctrl with right Alt is AltGr. */
            if (left_alt || (ctrl && !right_alt)) {
                continue;
            }
            /* Right Alt alone: Alt on a US keyboard, AltGr on others. Letters and digits are taken as Alt. */
            if (right_alt && !ctrl && cp < 0x80 && SDL_isalnum((int)cp)) {
                continue;
            }
        }
        ch = cp1252(cp);
        if (ch >= 0x20 && ch != 0x7F) {
            ta_ev_char(ch);
        }
    }
}

static void close_request(void)
{
    Uint32 now = SDL_GetTicks();

    /* The close button gives a window event and a quit event: one request. */
    if (g_close_seen && now - g_close_ticks < 250) {
        return;
    }
    g_close_seen = 1;
    g_close_ticks = now;
    ta_ev_push(HOST_EVENT_CLOSE, 0, 0);
}

/* The pointer left the window: the game's cursor stops at the nearest edge, as at the edge of a screen. */
static void pointer_left(void)
{
    SDL_Window *window = ta_sdl_window();
    int gx, gy, wx, wy, x, y;

    if (window == NULL) {
        return;
    }
    SDL_GetGlobalMouseState(&gx, &gy);
    SDL_GetWindowPosition(window, &wx, &wy);
    ta_sdl_window_to_frame(gx - wx, gy - wy, &x, &y);
    ta_ev_mouse_move(x, y);
}

void ta_sdl_handle_event(const SDL_Event *event)
{
    unsigned vk, side;
    int x, y, button;

    switch (event->type) {
    case SDL_QUIT:
        close_request();
        break;
    case SDL_WINDOWEVENT:
        switch (event->window.event) {
        case SDL_WINDOWEVENT_CLOSE:
            close_request();
            break;
        case SDL_WINDOWEVENT_FOCUS_GAINED:
            ta_ev_focus(1);
            break;
        case SDL_WINDOWEVENT_FOCUS_LOST:
            if (!ta_sdl_keep_focus()) {
                ta_ev_focus(0);
            }
            break;
        case SDL_WINDOWEVENT_LEAVE:
            pointer_left();
            break;
        case SDL_WINDOWEVENT_SHOWN:
        case SDL_WINDOWEVENT_EXPOSED:
        case SDL_WINDOWEVENT_SIZE_CHANGED:
        case SDL_WINDOWEVENT_RESTORED:
            ta_frames_touch();
            break;
        default:
            break;
        }
        break;
    case SDL_KEYDOWN:
    case SDL_KEYUP:
        vk = vk_from_key(&event->key.keysym, &side);
        if (vk == 0) {
            break;
        }
        ta_ev_key(vk, side, event->type == SDL_KEYDOWN);
        if (event->type == SDL_KEYDOWN
            && (vk == 0x08 || vk == 0x09 || vk == 0x0D || vk == 0x1B || ta_ev_key_is_down(VK_CONTROL))) {
            /* SDL reports no text for these. Windows sends a character: Enter, Escape, Ctrl+A as 1 and so on. */
            unsigned ch = ta_ev_char_for_vk(vk);

            if (ch != 0 && (ch <= 0x20 || ch == 0x7F)) {
                ta_ev_char(ch);
            }
        }
        break;
    case SDL_TEXTINPUT:
        text_input(event->text.text);
        break;
    case SDL_MOUSEMOTION:
        ta_sdl_window_to_frame(event->motion.x, event->motion.y, &x, &y);
        ta_ev_mouse_move(x, y);
        break;
    case SDL_MOUSEBUTTONDOWN:
    case SDL_MOUSEBUTTONUP:
        button = event->button.button == SDL_BUTTON_LEFT ? 0
            : event->button.button == SDL_BUTTON_RIGHT ? 1
            : event->button.button == SDL_BUTTON_MIDDLE ? 2 : -1;
        if (button >= 0) {
            ta_sdl_window_to_frame(event->button.x, event->button.y, &x, &y);
            ta_ev_mouse_button(button, event->type == SDL_MOUSEBUTTONDOWN, x, y);
        }
        break;
    case SDL_MOUSEWHEEL:
        y = event->wheel.y;
        if (event->wheel.direction == SDL_MOUSEWHEEL_FLIPPED) {
            y = -y;
        }
        if (y != 0) {
            ta_ev_wheel(y * 120);
        }
        break;
    default:
        break;
    }
}
