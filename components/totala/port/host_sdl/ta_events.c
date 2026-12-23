/* SPDX-License-Identifier: MIT */
/*
 * The game window's event queue, the key and button state and the cursor
 * position. No SDL in this file: sdl_input.c, the script (ta_service.c) and
 * host_inject_event() all feed it through the same calls.
 *
 * The events carry the Win32 message numbers and virtual-key codes that
 * interfaces/host.h defines, and follow the rules of Windows for which
 * message a key press becomes.
 */
#include "../../btm/interfaces/host.h"

#include "../host_audio/ta_mixer.h"
#include "../host_common/ta_sys.h"
#include "ta_pres.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
/* ESP-IDF's pthread_self() stops the program on a task that pthread_create() did not make. */
typedef TaskHandle_t thread_id;
#define thread_self() xTaskGetCurrentTaskHandle()
#define thread_same(a, b) ((a) == (b))
#else
typedef pthread_t thread_id;
#define thread_self() pthread_self()
#define thread_same(a, b) pthread_equal(a, b)
#endif

#define QUEUE_SIZE 256u

#define VK_LBUTTON 0x01
#define VK_RBUTTON 0x02
#define VK_MBUTTON 0x04
#define VK_SHIFT 0x10
#define VK_CONTROL 0x11
#define VK_MENU 0x12
#define VK_F10 0x79
#define VK_LSHIFT 0xA0
#define VK_RMENU 0xA5

/* Windows: a second press within this time and this box around the first is a double click. */
#define DOUBLE_CLICK_MS 500u
#define DOUBLE_CLICK_BOX 4

struct posted {
    unsigned type;
    unsigned a;
    unsigned b;
};

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static struct host_event g_queue[QUEUE_SIZE];
static unsigned g_head;
static unsigned g_count;
static struct posted g_posted[QUEUE_SIZE];
static unsigned g_posted_head;
static unsigned g_posted_count;
static struct {
    unsigned char down;
    unsigned char pressed;
} g_key[256];
static int g_cursor_x = 320;
static int g_cursor_y = 240;
static int g_window_open;
static int g_have_thread;
static thread_id g_thread;      /* the thread that opened the window */
static int g_focus;
static int g_quit;
static thread_id g_quit_thread;
static atomic_uint g_delivered;
static struct {
    unsigned time;
    int x;
    int y;
    int armed;
} g_click[3];

/* ---- The queue (all with g_lock held) ---------------------------------- */

static int droppable(unsigned type, int level)
{
    if (level == 0) {
        return type == HOST_EVENT_MOUSE_MOVE;
    }
    if (type == HOST_EVENT_CLOSE || type == HOST_EVENT_DESTROY) {
        return 0;
    }
    if (level == 1 && (type == HOST_EVENT_KEY_UP || type == HOST_EVENT_SYS_KEY_UP)) {
        return 0;
    }
    return 1;
}

/* Makes room in a full queue: a mouse move first, a key release late, never a close or destroy. */
static void drop_one(void)
{
    int level;
    unsigned i, j;

    for (level = 0; level < 3; level++) {
        for (i = 0; i < g_count; i++) {
            if (droppable(g_queue[(g_head + i) % QUEUE_SIZE].type, level)) {
                for (j = i; j + 1 < g_count; j++) {
                    g_queue[(g_head + j) % QUEUE_SIZE] = g_queue[(g_head + j + 1) % QUEUE_SIZE];
                }
                g_count--;
                return;
            }
        }
    }
    g_head = (g_head + 1) % QUEUE_SIZE;
    g_count--;
}

static void push(unsigned type, unsigned a, unsigned b, int x, int y, unsigned buttons, unsigned time_ms)
{
    struct host_event *ev;

    if (g_count == QUEUE_SIZE) {
        drop_one();
    }
    ev = &g_queue[(g_head + g_count) % QUEUE_SIZE];
    ev->type = type;
    ev->a = a;
    ev->b = b;
    ev->x = x;
    ev->y = y;
    ev->buttons = buttons;
    ev->time_ms = time_ms;
    g_count++;
}

static void set_key(unsigned vk, int down)
{
    if (vk >= 256) {
        return;
    }
    if (down && !g_key[vk].down) {
        g_key[vk].pressed = 1;
    }
    g_key[vk].down = down != 0;
    if (vk >= VK_LSHIFT && vk <= VK_RMENU) {
        /* A left or right key also moves the key without a side. */
        unsigned left = vk & ~1u;
        unsigned both = VK_SHIFT + (left - VK_LSHIFT) / 2;
        int any = g_key[left].down || g_key[left + 1].down;

        if (any && !g_key[both].down) {
            g_key[both].pressed = 1;
        }
        g_key[both].down = any != 0;
    }
}

static unsigned button_bits(void)
{
    unsigned bits = 0;

    if (g_key[VK_LBUTTON].down) {
        bits |= HOST_BUTTON_LEFT;
    }
    if (g_key[VK_RBUTTON].down) {
        bits |= HOST_BUTTON_RIGHT;
    }
    if (g_key[VK_MBUTTON].down) {
        bits |= HOST_BUTTON_MIDDLE;
    }
    if (g_key[VK_SHIFT].down) {
        bits |= HOST_BUTTON_SHIFT;
    }
    if (g_key[VK_CONTROL].down) {
        bits |= HOST_BUTTON_CONTROL;
    }
    return bits;
}

/* ---- Input from the platform, the script and the test -------------------- */

void ta_ev_window_opened(int frame_width, int frame_height)
{
    pthread_mutex_lock(&g_lock);
    g_thread = thread_self();
    g_have_thread = 1;
    g_cursor_x = frame_width / 2;
    g_cursor_y = frame_height / 2;
    if (!g_window_open) {
        g_window_open = 1;
        g_focus = 1;
        /* Windows activates a new window. The game draws nothing before this event. */
        push(HOST_EVENT_FOCUS, 1, 0, 0, 0, 0, ta_time_ms());
    }
    pthread_mutex_unlock(&g_lock);
}

void ta_ev_window_closed(void)
{
    pthread_mutex_lock(&g_lock);
    if (g_window_open) {
        g_window_open = 0;
        g_focus = 0;
        push(HOST_EVENT_DESTROY, 0, 0, 0, 0, 0, ta_time_ms());
    }
    pthread_mutex_unlock(&g_lock);
}

void ta_ev_key(unsigned vk, unsigned side, int down)
{
    unsigned type;
    int alt, ctrl, sys;

    if (vk == 0 || vk >= 256) {
        return;
    }
    if (side == 0 && vk >= VK_SHIFT && vk <= VK_MENU) {
        side = VK_LSHIFT + (vk - VK_SHIFT) * 2;
    }
    pthread_mutex_lock(&g_lock);
    alt = g_key[VK_MENU].down || vk == VK_MENU;
    ctrl = g_key[VK_CONTROL].down && vk != VK_CONTROL;
    /* A key with Alt held and Ctrl not held is a system key. So is F10. */
    sys = vk == VK_F10 || (alt && !ctrl);
    if (down) {
        type = sys ? HOST_EVENT_SYS_KEY_DOWN : HOST_EVENT_KEY_DOWN;
    } else {
        type = sys ? HOST_EVENT_SYS_KEY_UP : HOST_EVENT_KEY_UP;
    }
    set_key(side != 0 ? side : vk, down);
    push(type, vk, 0, 0, 0, 0, ta_time_ms());
    pthread_mutex_unlock(&g_lock);
}

void ta_ev_char(unsigned ch)
{
    if (ch == 0 || ch > 0xff) {
        return;
    }
    pthread_mutex_lock(&g_lock);
    push(HOST_EVENT_CHAR, ch, 0, 0, 0, 0, ta_time_ms());
    pthread_mutex_unlock(&g_lock);
}

void ta_ev_mouse_move(int x, int y)
{
    unsigned time = ta_time_ms();

    pthread_mutex_lock(&g_lock);
    g_cursor_x = x;
    g_cursor_y = y;
    if (g_count != 0 && g_queue[(g_head + g_count - 1) % QUEUE_SIZE].type == HOST_EVENT_MOUSE_MOVE) {
        /* Windows keeps one pending move. */
        g_count--;
    }
    push(HOST_EVENT_MOUSE_MOVE, 0, 0, x, y, button_bits(), time);
    pthread_mutex_unlock(&g_lock);
}

void ta_ev_mouse_button(int button, int down, int x, int y)
{
    static const unsigned char vk[3] = { VK_LBUTTON, VK_RBUTTON, VK_MBUTTON };
    static const unsigned short down_type[3] = { HOST_EVENT_LBUTTON_DOWN, HOST_EVENT_RBUTTON_DOWN, HOST_EVENT_MBUTTON_DOWN };
    static const unsigned short up_type[3] = { HOST_EVENT_LBUTTON_UP, HOST_EVENT_RBUTTON_UP, HOST_EVENT_MBUTTON_UP };
    static const unsigned short double_type[3] = { HOST_EVENT_LBUTTON_DOUBLE, HOST_EVENT_RBUTTON_DOUBLE, HOST_EVENT_MBUTTON_DOWN };
    unsigned time = ta_time_ms();
    unsigned type;
    int i;

    if (button < 0 || button > 2) {
        return;
    }
    pthread_mutex_lock(&g_lock);
    g_cursor_x = x;
    g_cursor_y = y;
    set_key(vk[button], down);
    if (!down) {
        type = up_type[button];
    } else if (g_click[button].armed && time - g_click[button].time <= DOUBLE_CLICK_MS
               && 2 * abs(x - g_click[button].x) <= DOUBLE_CLICK_BOX
               && 2 * abs(y - g_click[button].y) <= DOUBLE_CLICK_BOX) {
        type = double_type[button];
        g_click[button].armed = 0;
    } else {
        type = down_type[button];
        /* A press of one button ends a double click of another. */
        for (i = 0; i < 3; i++) {
            g_click[i].armed = 0;
        }
        g_click[button].armed = 1;
        g_click[button].time = time;
        g_click[button].x = x;
        g_click[button].y = y;
    }
    push(type, 0, 0, x, y, button_bits(), time);
    pthread_mutex_unlock(&g_lock);
}

void ta_ev_wheel(int distance)
{
    pthread_mutex_lock(&g_lock);
    push(HOST_EVENT_WHEEL, (unsigned)distance, 0, g_cursor_x, g_cursor_y, button_bits(), ta_time_ms());
    pthread_mutex_unlock(&g_lock);
}

void ta_ev_focus(int gained)
{
    unsigned i, j;

    pthread_mutex_lock(&g_lock);
    if (g_window_open && g_focus != (gained != 0)) {
        g_focus = gained != 0;
        /*
         * A focus event that the game has not taken yet and this one undo
         * each other: both go. A new window gets lost-then-gained from the
         * desktop right after the event that ta_ev_window_opened() queued.
         */
        for (i = 0; i < g_count; i++) {
            if (g_queue[(g_head + i) % QUEUE_SIZE].type == HOST_EVENT_FOCUS) {
                break;
            }
        }
        if (i < g_count) {
            for (j = i; j + 1 < g_count; j++) {
                g_queue[(g_head + j) % QUEUE_SIZE] = g_queue[(g_head + j + 1) % QUEUE_SIZE];
            }
            g_count--;
        } else {
            push(HOST_EVENT_FOCUS, (unsigned)g_focus, 0, 0, 0, 0, ta_time_ms());
        }
    }
    pthread_mutex_unlock(&g_lock);
}

void ta_ev_push(unsigned type, unsigned a, unsigned b)
{
    pthread_mutex_lock(&g_lock);
    push(type, a, b, 0, 0, 0, ta_time_ms());
    pthread_mutex_unlock(&g_lock);
}

int ta_ev_key_is_down(unsigned vk)
{
    int down;

    if (vk >= 256) {
        return 0;
    }
    pthread_mutex_lock(&g_lock);
    down = g_key[vk].down;
    pthread_mutex_unlock(&g_lock);
    return down;
}

int ta_ev_focused(void)
{
    int focus;

    pthread_mutex_lock(&g_lock);
    focus = g_window_open && g_focus;
    pthread_mutex_unlock(&g_lock);
    return focus;
}

unsigned ta_ev_char_for_vk(unsigned vk)
{
    static const char digit_shift[] = ")!@#$%^&*(";
    static const char oem_plain[] = ";=,-./`";
    static const char oem_shift[] = ":+<_>?~";
    static const char oem2_plain[] = "[\\]'";
    static const char oem2_shift[] = "{|}\"";
    static const char pad[] = "*+\0-./";
    int shift = ta_ev_key_is_down(VK_SHIFT);
    int ctrl = ta_ev_key_is_down(VK_CONTROL);
    int alt = ta_ev_key_is_down(VK_MENU);

    if (alt) {
        /* Alt alone makes a system key without a character. Ctrl with Alt is AltGr: the layout decides. */
        return 0;
    }
    if (ctrl) {
        if (vk >= 'A' && vk <= 'Z') {
            return vk - 0x40;
        }
        switch (vk) {
        case 0xDB: return 0x1b;
        case 0xDC: return 0x1c;
        case 0xDD: return 0x1d;
        case 0x0D: return 0x0a;
        case 0x08: return 0x7f;
        case 0x20: return 0x20;
        default: return 0;
        }
    }
    if (vk == 0x08 || vk == 0x09 || vk == 0x0D || vk == 0x1B || vk == 0x20) {
        return vk;
    }
    if (vk >= 'A' && vk <= 'Z') {
        return shift ? vk : vk + 0x20;
    }
    if (vk >= '0' && vk <= '9') {
        return shift ? (unsigned char)digit_shift[vk - '0'] : vk;
    }
    if (vk >= 0xBA && vk <= 0xC0) {
        return (unsigned char)(shift ? oem_shift : oem_plain)[vk - 0xBA];
    }
    if (vk >= 0xDB && vk <= 0xDE) {
        return (unsigned char)(shift ? oem2_shift : oem2_plain)[vk - 0xDB];
    }
    if (vk >= 0x60 && vk <= 0x69) {
        return '0' + (vk - 0x60);
    }
    if (vk >= 0x6A && vk <= 0x6F) {
        return (unsigned char)pad[vk - 0x6A];
    }
    return 0;
}

void ta_ev_flush_posted(void)
{
    pthread_mutex_lock(&g_lock);
    while (g_posted_count != 0) {
        struct posted p = g_posted[g_posted_head];

        g_posted_head = (g_posted_head + 1) % QUEUE_SIZE;
        g_posted_count--;
        push(p.type, p.a, p.b, 0, 0, 0, ta_time_ms());
    }
    pthread_mutex_unlock(&g_lock);
}

int ta_ev_take_quit(void)
{
    int quit = 0;

    pthread_mutex_lock(&g_lock);
    if (g_quit && thread_same(thread_self(), g_quit_thread)) {
        g_quit = 0;
        quit = 1;
    }
    pthread_mutex_unlock(&g_lock);
    return quit;
}

int ta_ev_pending(void)
{
    int pending;

    pthread_mutex_lock(&g_lock);
    pending = g_count != 0 || g_posted_count != 0;
    pthread_mutex_unlock(&g_lock);
    return pending;
}

unsigned ta_ev_delivered(void)
{
    return atomic_load(&g_delivered);
}

/* Only the messages that the Windows window procedure passes on to the game. */
static int known_type(unsigned type)
{
    switch (type) {
    case HOST_EVENT_DESTROY:
    case HOST_EVENT_FOCUS:
    case HOST_EVENT_CLOSE:
    case HOST_EVENT_KEY_DOWN:
    case HOST_EVENT_KEY_UP:
    case HOST_EVENT_CHAR:
    case HOST_EVENT_SYS_KEY_DOWN:
    case HOST_EVENT_SYS_KEY_UP:
    case HOST_EVENT_MOUSE_MOVE:
    case HOST_EVENT_LBUTTON_DOWN:
    case HOST_EVENT_LBUTTON_UP:
    case HOST_EVENT_LBUTTON_DOUBLE:
    case HOST_EVENT_RBUTTON_DOWN:
    case HOST_EVENT_RBUTTON_UP:
    case HOST_EVENT_RBUTTON_DOUBLE:
    case HOST_EVENT_MBUTTON_DOWN:
    case HOST_EVENT_MBUTTON_UP:
    case HOST_EVENT_WHEEL:
    case HOST_EVENT_DEVICE_CHANGE:
    case HOST_EVENT_PALETTE_QUERY:
    case HOST_EVENT_PALETTE_CHANGED:
    case HOST_EVENT_MEDIA_NOTIFY:
        return 1;
    default:
        return 0;
    }
}

void ta_event_post(unsigned type, unsigned a, unsigned b)
{
    if (!known_type(type)) {
        return;
    }
    pthread_mutex_lock(&g_lock);
    if (g_window_open) {
        struct posted *p;

        if (g_posted_count == QUEUE_SIZE) {
            g_posted_head = (g_posted_head + 1) % QUEUE_SIZE;
            g_posted_count--;
        }
        p = &g_posted[(g_posted_head + g_posted_count) % QUEUE_SIZE];
        p->type = type;
        p->a = a;
        p->b = b;
        g_posted_count++;
    }
    pthread_mutex_unlock(&g_lock);
}

/* ---- interfaces/host.h -------------------------------------------------- */

void host_window_post(unsigned int type)
{
    ta_event_post(type, 0, 0);
}

void host_post_quit(void)
{
    pthread_mutex_lock(&g_lock);
    g_quit = 1;
    g_quit_thread = thread_self();
    pthread_mutex_unlock(&g_lock);
}

int host_event_next(struct host_event *event)
{
    int got = 0;

    pthread_mutex_lock(&g_lock);
    /* Only the thread that opened the window has a queue, as on Windows. */
    if (event != NULL && g_have_thread && thread_same(thread_self(), g_thread) && g_count != 0) {
        *event = g_queue[g_head];
        g_head = (g_head + 1) % QUEUE_SIZE;
        g_count--;
        got = 1;
    }
    pthread_mutex_unlock(&g_lock);
    if (got) {
        atomic_fetch_add(&g_delivered, 1);
    }
    return got;
}

void host_inject_event(const struct host_event *event)
{
    unsigned type;
    unsigned time;

    if (event == NULL) {
        return;
    }
    type = event->type;
    if (!known_type(type)) {
        return;
    }
    time = event->time_ms != 0 ? event->time_ms : ta_time_ms();
    pthread_mutex_lock(&g_lock);
    switch (type) {
    case HOST_EVENT_KEY_DOWN:
    case HOST_EVENT_SYS_KEY_DOWN:
        set_key(event->a, 1);
        push(type, event->a, 0, 0, 0, 0, time);
        break;
    case HOST_EVENT_KEY_UP:
    case HOST_EVENT_SYS_KEY_UP:
        set_key(event->a, 0);
        push(type, event->a, 0, 0, 0, 0, time);
        break;
    case HOST_EVENT_LBUTTON_DOWN:
    case HOST_EVENT_LBUTTON_DOUBLE:
    case HOST_EVENT_LBUTTON_UP:
    case HOST_EVENT_RBUTTON_DOWN:
    case HOST_EVENT_RBUTTON_DOUBLE:
    case HOST_EVENT_RBUTTON_UP:
    case HOST_EVENT_MBUTTON_DOWN:
    case HOST_EVENT_MBUTTON_UP:
    case HOST_EVENT_MOUSE_MOVE:
        if (type == HOST_EVENT_LBUTTON_DOWN || type == HOST_EVENT_LBUTTON_DOUBLE) {
            set_key(VK_LBUTTON, 1);
        } else if (type == HOST_EVENT_LBUTTON_UP) {
            set_key(VK_LBUTTON, 0);
        } else if (type == HOST_EVENT_RBUTTON_DOWN || type == HOST_EVENT_RBUTTON_DOUBLE) {
            set_key(VK_RBUTTON, 1);
        } else if (type == HOST_EVENT_RBUTTON_UP) {
            set_key(VK_RBUTTON, 0);
        } else if (type == HOST_EVENT_MBUTTON_DOWN) {
            set_key(VK_MBUTTON, 1);
        } else if (type == HOST_EVENT_MBUTTON_UP) {
            set_key(VK_MBUTTON, 0);
        }
        g_cursor_x = event->x;
        g_cursor_y = event->y;
        push(type, 0, 0, event->x, event->y, button_bits(), time);
        break;
    case HOST_EVENT_FOCUS:
        g_focus = event->a != 0;
        push(type, event->a, event->b, 0, 0, 0, time);
        break;
    default:
        push(type, event->a, event->b, event->x, event->y, event->buttons, time);
        break;
    }
    pthread_mutex_unlock(&g_lock);
}

int host_key_state(int vk)
{
    int state;

    if (vk < 0 || vk >= 256) {
        return 0;
    }
    pthread_mutex_lock(&g_lock);
    state = (g_key[vk].down ? 0x8000 : 0) | (g_key[vk].pressed ? 1 : 0);
    g_key[vk].pressed = 0;
    pthread_mutex_unlock(&g_lock);
    return state;
}

void host_cursor_get(int *x, int *y)
{
    pthread_mutex_lock(&g_lock);
    if (x != NULL) {
        *x = g_cursor_x;
    }
    if (y != NULL) {
        *y = g_cursor_y;
    }
    pthread_mutex_unlock(&g_lock);
}

void host_cursor_set(int x, int y)
{
    /* The platform first: it may still report moves from before the jump. */
    ta_video_warp(x, y);
    pthread_mutex_lock(&g_lock);
    g_cursor_x = x;
    g_cursor_y = y;
    pthread_mutex_unlock(&g_lock);
}
