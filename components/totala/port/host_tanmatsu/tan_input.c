/* SPDX-License-Identifier: MIT */
/*
 * The badge's keyboard, a USB keyboard and a USB mouse to the game's events.
 *
 * Total Annihilation is played with a mouse. The badge's keys stand in for
 * it (as in tanmatsu-redalert), and a USB mouse works at the same time:
 *
 *   Arrow keys           move the pointer: a tap a few pixels, faster the longer
 *                        they are held, two at once diagonally. Against the edge
 *                        of the picture the game scrolls the map.
 *   Left space bar       left mouse button. Hold it and move: a selection box.
 *   Right space bar      right mouse button
 *   Middle space bar     Space (held in a battle: the score table)
 *   Fn + arrows          the arrow keys of the game: scroll the map, choose in a menu
 *   F1 to F6             F1 to F6
 *   Fn + F1 to F6        F7 to F12
 *   Fn + P               Pause
 *   Fn + Backspace       Delete
 *   Fn + Tab             Insert
 *   Volume keys          loudness of the speaker
 *   Power button         leave the game, to the launcher
 *   all other keys       themselves, with Shift, Ctrl and Alt
 *
 * The game's own keys in a battle (src/ingame/keys.cpp and the order
 * buttons): A attack, B build, C capture, D D-gun, E reclaim, F fire orders,
 * G guard, L load, M move, O orders, P patrol, R repair, S stop, U unload,
 * V move orders, K cloak, X on or off, as the letters on the buttons say;
 * Shift with a click queues an order; Ctrl + A all units, Ctrl + C the
 * commander, Ctrl + S all units in view, Ctrl + Z units of the same kind,
 * Ctrl + D self-destruct (again to stop it), Ctrl + 1 to 9 make a squad,
 * 1 to 9 build menu page and Alt + 1 to 9 the squad (or the other way round:
 * the option SwitchAlt); comma and full stop turn the build menu's pages;
 * N next unit, T follow the unit, H share (network play only), backquote
 * damage bars, Enter chat, Tab the game menu (a list in network play),
 * + and - game speed, Esc cancel, F1 unit information, F2 game menu, F3 last
 * reporter, F4 score, F5 to F8 go to a place, Ctrl + F5 to F8 remember it.
 *
 * No key of the game is lost to the pointer: the arrows only scroll, which
 * the pointer at the edge and Fn + arrows do too.
 *
 * A task on core 1 does all this 100 times a second and feeds ta_events.c, which
 * takes calls from any thread. So the pointer moves smoothly while a frame
 * of the game takes long, and nothing is lost while the game loads.
 */
#include "../../btm/interfaces/host.h"

#include "../host_sdl/ta_pres.h"
#include "../ta_port.h"
#include "tan_local.h"
#include "tan_main.h"

#include <stdatomic.h>
#include <string.h>

#include "badge_hid_host.h"
#include "bsp/input.h"
#include "bsp/power.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "tpk_audio.h"

#define INPUT_STACK 8192
#define INPUT_PRIORITY 7
#define INPUT_CORE 1
/* How often the pointer moves and the USB mouse is read. A key wakes the task at once. */
#define LOOK_MS 10
/* The USB host starts after the game's own start. */
#define USB_DELAY_US 3000000
#define REPEAT_FIRST_US 400000
#define REPEAT_NEXT_US 100000
#define VOLUME_STEP 5
/* The release of a modifier key waits for this many pumps of the game, or for this long. */
#define HOLD_PUMPS 3
#define HOLD_US 600000

#define VK_BACK 0x08
#define VK_LEFT 0x25
#define VK_DOWN 0x28
#define VK_LSHIFT 0xA0

static QueueHandle_t g_queue;
static TaskHandle_t volatile g_task;
static atomic_bool g_stop;
static atomic_uint g_pumps;
static atomic_bool g_want_key;
static atomic_bool g_got_key;

/* ---- Key codes ----------------------------------------------------------- */

/* PC set 1 scancodes 0x00 to 0x58 as virtual keys, by the place on a US keyboard. */
static const uint8_t g_vk[0x59] = {
    /* 00 */ 0, 0x1B, '1', '2', '3', '4', '5', '6',
    /* 08 */ '7', '8', '9', '0', 0xBD, 0xBB, 0x08, 0x09,
    /* 10 */ 'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I',
    /* 18 */ 'O', 'P', 0xDB, 0xDD, 0x0D, 0xA2, 'A', 'S',
    /* 20 */ 'D', 'F', 'G', 'H', 'J', 'K', 'L', 0xBA,
    /* 28 */ 0xDE, 0xC0, 0xA0, 0xDC, 'Z', 'X', 'C', 'V',
    /* 30 */ 'B', 'N', 'M', 0xBC, 0xBE, 0xBF, 0xA1, 0x6A,
    /* 38 */ 0xA4, 0x20, 0x14, 0x70, 0x71, 0x72, 0x73, 0x74,
    /* 40 */ 0x75, 0x76, 0x77, 0x78, 0x79, 0x90, 0x91, 0x67,
    /* 48 */ 0x68, 0x69, 0x6D, 0x64, 0x65, 0x66, 0x6B, 0x61,
    /* 50 */ 0x62, 0x63, 0x60, 0x6E, 0, 0, 0, 0x7A,
    /* 58 */ 0x7B,
};

/* The virtual key of a scancode without its release bit, or 0. Shift, Ctrl and Alt as their left or right code. */
static unsigned vk_from_scancode(unsigned code)
{
    if (code < sizeof(g_vk)) {
        return g_vk[code];
    }
    switch (code) {
    case BSP_INPUT_SCANCODE_ESCAPED_KPENTER: return 0x0D;
    case BSP_INPUT_SCANCODE_ESCAPED_RCTRL: return 0xA3;
    case BSP_INPUT_SCANCODE_ESCAPED_RALT: return 0xA5;
    case BSP_INPUT_SCANCODE_ESCAPED_KPMINUS:            /* the BSP's name for keypad / (E0 35) */
    case BSP_INPUT_SCANCODE_ESCAPED_GREY_KPSLASH: return 0x6F;
    case BSP_INPUT_SCANCODE_ESCAPED_GREY_HOME: return 0x24;
    case BSP_INPUT_SCANCODE_ESCAPED_GREY_UP: return 0x26;
    case BSP_INPUT_SCANCODE_ESCAPED_GREY_PGUP: return 0x21;
    case BSP_INPUT_SCANCODE_ESCAPED_GREY_LEFT: return 0x25;
    case BSP_INPUT_SCANCODE_ESCAPED_GREY_RIGHT: return 0x27;
    case BSP_INPUT_SCANCODE_ESCAPED_GREY_END: return 0x23;
    case BSP_INPUT_SCANCODE_ESCAPED_GREY_DOWN: return 0x28;
    case BSP_INPUT_SCANCODE_ESCAPED_GREY_PGDN: return 0x22;
    case BSP_INPUT_SCANCODE_ESCAPED_GREY_INSERT: return 0x2D;
    case BSP_INPUT_SCANCODE_ESCAPED_GREY_DEL: return 0x2E;
    default: return 0;
    }
}

/* What a key is with Fn held. */
static unsigned vk_with_fn(unsigned vk)
{
    if (vk >= 0x70 && vk <= 0x75) {
        return vk + 6;
    }
    switch (vk) {
    case 'P': return 0x13;
    case 0x08: return 0x2E;
    case 0x09: return 0x2D;
    default: return vk;
    }
}

/* ---- A message box waits ------------------------------------------------- */

/* 1 when the press closes a message box and is not for the game. */
static int press_taken(void)
{
    if (atomic_exchange(&g_want_key, false)) {
        atomic_store(&g_got_key, true);
        return 1;
    }
    return 0;
}

void tan_input_wait_key(void)
{
    int64_t until;

    if (g_task == NULL) {
        return;
    }
    /* A key that goes down just now was meant for the game. */
    until = esp_timer_get_time() + 500000;
    while (esp_timer_get_time() < until) {
        tan_progress();
        vTaskDelay(1);
    }
    atomic_store(&g_got_key, false);
    atomic_store(&g_want_key, true);
    while (!atomic_load(&g_got_key) && !atomic_load(&g_stop)) {
        tan_progress();
        vTaskDelay(1);
    }
    atomic_store(&g_want_key, false);
}

void tan_input_pumped(void)
{
    atomic_fetch_add(&g_pumps, 1);
}

/* ---- Shift, Ctrl and Alt ------------------------------------------------- */

/*
 * The game asks whether Shift, Ctrl or Alt is down when it handles a key, not
 * when the key was pressed. A frame can take 200 ms here, and a quick
 * Ctrl + C is over by then. So the release waits until the game has pumped a
 * few times. Another press sends the release first, so Ctrl and then A stays
 * two keys.
 */
static struct {
    uint8_t down;
    uint8_t releasing;
    unsigned pumps;
    int64_t since;
} g_mod[6];

static void mod_event(int i, int down)
{
    ta_ev_key(0x10u + (unsigned)i / 2, VK_LSHIFT + (unsigned)i, down);
}

static void mods_release(int all)
{
    const int64_t now = esp_timer_get_time();
    int i;

    for (i = 0; i < 6; i++) {
        if (g_mod[i].releasing
            && (all || atomic_load(&g_pumps) - g_mod[i].pumps >= HOLD_PUMPS || now - g_mod[i].since >= HOLD_US)) {
            g_mod[i].releasing = 0;
            g_mod[i].down = 0;
            mod_event(i, 0);
        }
    }
}

static void mod_key(int i, int down)
{
    if (down) {
        if (g_mod[i].releasing) {
            /* Pressed again at once: it was never up for the game. */
            g_mod[i].releasing = 0;
        } else if (!g_mod[i].down) {
            g_mod[i].down = 1;
            mod_event(i, 1);
        }
    } else if (g_mod[i].down && !g_mod[i].releasing) {
        g_mod[i].releasing = 1;
        g_mod[i].pumps = atomic_load(&g_pumps);
        g_mod[i].since = esp_timer_get_time();
    }
}

/* ---- Keys ---------------------------------------------------------------- */

static uint8_t g_sent[512];         /* what each scancode sent when it went down */
static uint8_t g_arrow[4];          /* left, up, right, down: held for the pointer */
static int g_fn;
/* The space keys of the badge that are down: bit 0 left, 1 middle, 2 right. */
static int g_spaces;
static unsigned g_repeat_vk;
static int64_t g_repeat_at;

static void key_press(unsigned vk)
{
    unsigned ch;

    ta_ev_key(vk, 0, 1);
    ch = ta_ev_char_for_vk(vk);
    if (ch != 0) {
        ta_ev_char(ch);
    }
}

/* Windows repeats a held key. The game needs that for Backspace and for its arrow keys in lists. */
static void repeat(int64_t now)
{
    if (g_repeat_vk != 0 && now >= g_repeat_at) {
        g_repeat_at = now + REPEAT_NEXT_US;
        /* None while the game is behind: they would all arrive at once. */
        if (!ta_ev_pending()) {
            key_press(g_repeat_vk);
        }
    }
}

static void scancode(unsigned raw)
{
    static int usb_space;
    const int down = (raw & BSP_INPUT_SCANCODE_RELEASE_MODIFIER) == 0;
    const unsigned code = raw & ~(unsigned)BSP_INPUT_SCANCODE_RELEASE_MODIFIER;
    const unsigned slot = (code & 0x7f) | (code >= 0xe000 ? 0x100 : 0);
    unsigned vk;

    if (code == BSP_INPUT_SCANCODE_FN) {
        g_fn = down;
        return;
    }
    if (code == BSP_INPUT_SCANCODE_SPACE) {
        /* The badge's three space keys came as navigation events before this. A USB keyboard sends only this. */
        if (down && g_spaces == 0 && !usb_space) {
            if (press_taken()) {
                return;
            }
            usb_space = 1;
            mods_release(1);
            key_press(0x20);
        } else if (!down && usb_space) {
            usb_space = 0;
            ta_ev_key(0x20, 0, 0);
        }
        return;
    }
    vk = vk_from_scancode(code);
    if (vk == 0) {
        return;
    }
    if (vk >= VK_LSHIFT && vk < VK_LSHIFT + 6) {
        mod_key((int)(vk - VK_LSHIFT), down);
        return;
    }
    if (!down) {
        /* The key lets go of what it sent, whatever Fn does in the meantime. */
        const unsigned sent = g_sent[slot];

        g_sent[slot] = 0;
        if (vk >= VK_LEFT && vk <= VK_DOWN) {
            g_arrow[vk - VK_LEFT] = 0;
        }
        if (sent != 0) {
            if (sent == g_repeat_vk) {
                g_repeat_vk = 0;
            }
            ta_ev_key(sent, 0, 0);
        }
        return;
    }
    if (g_sent[slot] != 0 || press_taken()) {
        return;
    }
    if (vk >= VK_LEFT && vk <= VK_DOWN && !g_fn) {
        g_arrow[vk - VK_LEFT] = 1;
        return;
    }
    if (g_fn) {
        vk = vk_with_fn(vk);
    }
    mods_release(1);
    g_sent[slot] = (uint8_t)vk;
    key_press(vk);
    if (vk == VK_BACK || (vk >= VK_LEFT && vk <= VK_DOWN)) {
        g_repeat_vk = vk;
        g_repeat_at = esp_timer_get_time() + REPEAT_FIRST_US;
    }
}

/* ---- The pointer --------------------------------------------------------- */

static struct tan_pointer g_pointer;
/* Which of the badge's keys and the USB mouse hold each button: bit 0 the badge, bit 1 the mouse. */
static uint8_t g_button[3];

static void frame_size(int *width, int *height)
{
    ta_frames_screen_size(width, height);
    if (*width <= 0 || *height <= 0) {
        *width = 640;
        *height = 480;
    }
}

/* The game, the script and a new window put the pointer elsewhere: go on from there. */
static void pointer_take(void)
{
    int x, y;

    host_cursor_get(&x, &y);
    if (x != (int)g_pointer.x || y != (int)g_pointer.y) {
        g_pointer.x = (float)x + 0.25f;
        g_pointer.y = (float)y + 0.25f;
    }
}

static void pointer_tell(int old_x, int old_y)
{
    if ((int)g_pointer.x != old_x || (int)g_pointer.y != old_y) {
        ta_ev_mouse_move((int)g_pointer.x, (int)g_pointer.y);
    }
}

static void pointer_keys(float seconds)
{
    int width, height, x, y;
    const int dx = g_arrow[2] - g_arrow[0];
    const int dy = g_arrow[3] - g_arrow[1];

    if (dx == 0 && dy == 0) {
        g_pointer.held = 0.0f;
        return;
    }
    frame_size(&width, &height);
    pointer_take();
    x = (int)g_pointer.x;
    y = (int)g_pointer.y;
    tan_pointer_step(&g_pointer, dx, dy, seconds, width, height);
    pointer_tell(x, y);
}

static void button(int which, int source, int down)
{
    const uint8_t before = g_button[which];

    if (down) {
        if (press_taken()) {
            return;
        }
        g_button[which] |= (uint8_t)(1 << source);
    } else {
        g_button[which] &= (uint8_t)~(1 << source);
    }
    if ((before != 0) != (g_button[which] != 0)) {
        if (down) {
            mods_release(1);
        }
        pointer_take();
        ta_ev_mouse_button(which, down, (int)g_pointer.x, (int)g_pointer.y);
    }
}

/* ---- The badge's own keys ------------------------------------------------ */

static void navigation(const bsp_input_event_args_navigation_t *nav)
{
    int bit;

    switch (nav->key) {
    case BSP_INPUT_NAVIGATION_KEY_SPACE_L: bit = 1; break;
    case BSP_INPUT_NAVIGATION_KEY_SPACE_M: bit = 2; break;
    case BSP_INPUT_NAVIGATION_KEY_SPACE_R: bit = 4; break;
    case BSP_INPUT_NAVIGATION_KEY_VOLUME_UP:
    case BSP_INPUT_NAVIGATION_KEY_VOLUME_DOWN:
        if (nav->state) {
            tpk_audio_set_volume(tpk_audio_get_volume()
                                 + (nav->key == BSP_INPUT_NAVIGATION_KEY_VOLUME_UP ? VOLUME_STEP : -VOLUME_STEP));
        }
        return;
    default:
        /* Everything else also comes as a scancode. */
        return;
    }
    if (((g_spaces & bit) != 0) == (nav->state != 0)) {
        return;
    }
    g_spaces ^= bit;
    if (bit != 2) {
        button(bit == 4, 0, nav->state);
    } else if (!nav->state) {
        ta_ev_key(0x20, 0, 0);
    } else if (!press_taken()) {
        mods_release(1);
        key_press(0x20);
    }
}

/* ---- The USB mouse ------------------------------------------------------- */

static void usb_mouse(void)
{
    static uint32_t sequence;
    static int seen, last_x, last_y, last_wheel;
    badge_hid_state_t state;
    int i;

    badge_hid_take_state(&state, true, false);
    if (!state.mouse_seen || state.sequence == sequence) {
        return;
    }
    sequence = state.sequence;
    if (!seen) {
        /* The counts run from the start of the USB host. */
        seen = 1;
        last_x = state.mouse_x;
        last_y = state.mouse_y;
        last_wheel = state.mouse_scroll;
        ta_log("pres: USB mouse: %s %s", state.manufacturer, state.product);
    }
    if (state.mouse_x != last_x || state.mouse_y != last_y) {
        int width, height, x, y;

        frame_size(&width, &height);
        pointer_take();
        x = (int)g_pointer.x;
        y = (int)g_pointer.y;
        tan_pointer_move(&g_pointer, (float)(state.mouse_x - last_x), (float)(state.mouse_y - last_y), width, height);
        pointer_tell(x, y);
        last_x = state.mouse_x;
        last_y = state.mouse_y;
    }
    for (i = 0; i < 3; i++) {
        const int bit = 1 << i;

        /* A click between two looks: the release first, then the press, then how the button is now. */
        if (state.mouse_released & bit) {
            button(i, 1, 0);
        }
        if ((state.mouse_pressed & bit) && !(g_button[i] & 2)) {
            button(i, 1, 1);
        }
        if (!(state.mouse.buttons.val & bit) && (g_button[i] & 2)) {
            button(i, 1, 0);
        }
    }
    if (state.mouse_scroll != last_wheel) {
        ta_ev_wheel((state.mouse_scroll - last_wheel) * 120);
        last_wheel = state.mouse_scroll;
    }
}

static int usb_start(void)
{
    esp_err_t err = bsp_power_set_usb_host_boost_enabled(true);

    esp_log_level_set("BADGE_HID_HOST", ESP_LOG_WARN);
    if (err == ESP_OK) {
        /* A USB keyboard sends its keys through the BSP's queue, like the badge's own. */
        err = badge_hid_init(g_queue);
        if (err != ESP_OK) {
            bsp_power_set_usb_host_boost_enabled(false);
        }
    }
    ta_log("pres: USB host: %s", esp_err_to_name(err));
    return err == ESP_OK;
}

/* ---- The task ------------------------------------------------------------ */

static void event(const bsp_input_event_t *ev)
{
    switch (ev->type) {
    case INPUT_EVENT_TYPE_SCANCODE:
        scancode((unsigned)ev->args_scancode.scancode);
        break;
    case INPUT_EVENT_TYPE_NAVIGATION:
        navigation(&ev->args_navigation);
        break;
    case INPUT_EVENT_TYPE_ACTION:
        if (ev->args_action.type == BSP_INPUT_ACTION_TYPE_POWER_BUTTON && ev->args_action.state) {
            (void)press_taken();
            tan_leave();
        }
        break;
    default:
        break;
    }
}

static void input_main(void *unused)
{
    const int64_t start = esp_timer_get_time();
    int64_t last = start;
    int usb = 0;        /* 0 not started yet, 1 runs, -1 failed */

    (void)unused;
    while (!atomic_load(&g_stop)) {
        bsp_input_event_t ev;
        int64_t now;

        /* Never 0 ticks: a task that does not sleep takes the core from the scan-out. */
        if (xQueueReceive(g_queue, &ev, pdMS_TO_TICKS(LOOK_MS)) == pdTRUE) {
            do {
                event(&ev);
            } while (!atomic_load(&g_stop) && xQueueReceive(g_queue, &ev, 0) == pdTRUE);
        }
        now = esp_timer_get_time();
        mods_release(0);
        repeat(now);
        pointer_keys((float)(now - last) * 1e-6f);
        last = now;
        if (usb == 0 && now - start >= USB_DELAY_US) {
            usb = usb_start() ? 1 : -1;
        }
        if (usb == 1) {
            usb_mouse();
        }
    }
    g_task = NULL;
    vTaskDelete(NULL);
}

void tan_input_start(void)
{
    char name[configMAX_TASK_NAME_LEN];
    TaskHandle_t reader;
    TaskHandle_t task = NULL;

    if (g_task != NULL) {
        return;
    }
    if (bsp_input_get_queue(&g_queue) != ESP_OK || g_queue == NULL) {
        ta_log("pres: no input queue: no keys");
        return;
    }
    /*
     * The BSP's task that reads the keyboard has priority 0, and it reads
     * which keys are down, not what happened. With both cores busy a short
     * press is over before it looks (tanmatsu-unreal).
     */
    /* FreeRTOS keeps the start of the name only. */
    strlcpy(name, "Tanmatsu coprocessor interrupt task", sizeof(name));
    reader = xTaskGetHandle(name);
    if (reader != NULL) {
        vTaskPrioritySet(reader, INPUT_PRIORITY);
    } else {
        ta_log("pres: the keyboard's task was not found: short presses can be lost");
    }
    /* The key that started the app in the launcher is not for the game. */
    xQueueReset(g_queue);
    if (xTaskCreatePinnedToCore(input_main, "ta-input", INPUT_STACK, NULL, INPUT_PRIORITY, &task, INPUT_CORE)
        != pdPASS) {
        ta_log("pres: no memory for the input task: no keys");
        return;
    }
    g_task = task;
}

void tan_input_stop(void)
{
    int i;

    atomic_store(&g_stop, true);
    if (xTaskGetCurrentTaskHandle() == g_task) {
        /* It ends after this event. */
        return;
    }
    for (i = 0; i < 30 && g_task != NULL; i++) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
