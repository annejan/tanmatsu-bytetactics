/* SPDX-License-Identifier: MIT */
/*
 * The clock of the presentation layer and its service thread. No SDL here.
 *
 * The thread runs the options for unattended use, all read once at the
 * start:
 *   TA_SCRIPT=<file>        input at given times (format below)
 *   TA_SHOT_DIR=<folder>    screenshots as shot_<ms, 7 digits>.ppm
 *   TA_SHOT_EVERY_MS=<n>    their period, default 1000
 *   TA_EXIT_AFTER_MS=<n>    posts HOST_EVENT_DESTROY at that time, and ends
 *                           the program 3000 ms later if it still runs
 *   TA_STATS_EVERY_MS=<n>   period of the log line, default 5000, 0 for none
 *
 * Script lines, with the time in ms since the start:
 *   <ms> key <vk hex>       key down, its character when it has one, up 50 ms later
 *   <ms> keydown <vk hex>   key down and its character, no release
 *   <ms> keyup <vk hex>
 *   <ms> text <string>      characters only
 *   <ms> move <x> <y>       frame coordinates
 *   <ms> click <x> <y>      move, left button down, up 50 ms later
 *   <ms> rclick <x> <y>     the same with the right button
 *   <ms> ldown|lup|rdown|rup <x> <y>   one half of a click, for a drag
 *   <ms> shot               a screenshot now, also when nothing changed
 *   <ms> quit               HOST_EVENT_DESTROY, as the game's own quit posts it
 *   <ms> close              HOST_EVENT_CLOSE, as a click on the window's close button
 * Lines that start with # are comments.
 */
#include "../../btm/interfaces/host.h"

#include "../host_audio/ta_mixer.h"
#include "../host_audio/ta_music.h"
#include "../ta_port.h"
#include "ta_pres.h"

#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#endif

#define KEY_UP_DELAY_MS 50u
#define EXIT_GRACE_MS 3000u
#define EXIT_MAIN_GRACE_MS 500u

enum {
    ACT_KEY_DOWN,
    ACT_KEY_UP,
    ACT_TEXT,
    ACT_MOVE,
    ACT_BUTTON_DOWN,
    ACT_BUTTON_UP,
    ACT_SHOT,
    ACT_QUIT,
    ACT_CLOSE
};

struct action {
    unsigned ms;
    unsigned order;
    int kind;
    int a;      /* virtual key, or button */
    int x;
    int y;
    char *text;
};

static pthread_once_t g_clock_once = PTHREAD_ONCE_INIT;
static struct timespec g_start;

static struct action *g_actions;
static unsigned g_action_count;
static unsigned g_action_next;

static char g_shot_dir[400];
static unsigned g_shot_every = 1000;
static uint64_t g_shot_hash;
static int g_shot_width;
static int g_shot_height;
static int g_shot_any;

static long g_exit_after = -1;
static unsigned g_stats_every = 5000;

static pthread_t g_thread;
static int g_thread_started;
#ifdef ESP_PLATFORM
static TaskHandle_t g_task;
#endif
static atomic_int g_stop;
static atomic_int g_exit_due;
static atomic_int g_exit_claimed;

/* ---- Clock --------------------------------------------------------------- */

static void clock_start(void)
{
    clock_gettime(CLOCK_MONOTONIC, &g_start);
}

uint64_t ta_pres_us(void)
{
    struct timespec now;

    pthread_once(&g_clock_once, clock_start);
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)(now.tv_sec - g_start.tv_sec) * 1000000u + (uint64_t)(now.tv_nsec / 1000)
        - (uint64_t)(g_start.tv_nsec / 1000);
}

unsigned ta_pres_ms(void)
{
    return (unsigned)(ta_pres_us() / 1000u);
}

/* ---- Script -------------------------------------------------------------- */

static void action_add(unsigned ms, int kind, int a, int x, int y, const char *text)
{
    struct action *grown = realloc(g_actions, (g_action_count + 1) * sizeof(*grown));

    if (grown == NULL) {
        return;
    }
    g_actions = grown;
    g_actions[g_action_count].ms = ms;
    g_actions[g_action_count].order = g_action_count;
    g_actions[g_action_count].kind = kind;
    g_actions[g_action_count].a = a;
    g_actions[g_action_count].x = x;
    g_actions[g_action_count].y = y;
    g_actions[g_action_count].text = text != NULL ? strdup(text) : NULL;
    g_action_count++;
}

static int action_compare(const void *pa, const void *pb)
{
    const struct action *a = pa;
    const struct action *b = pb;

    if (a->ms != b->ms) {
        return a->ms < b->ms ? -1 : 1;
    }
    return a->order < b->order ? -1 : 1;
}

static void script_load(const char *path)
{
    FILE *f = fopen(path, "r");
    char line[512];
    int number = 0;

    if (f == NULL) {
        ta_log("pres: script %s: %s", path, strerror(errno));
        return;
    }
    while (fgets(line, sizeof(line), f) != NULL) {
        char word[16];
        unsigned ms = 0;
        unsigned vk = 0;
        int x = 0, y = 0;
        int used = 0;
        char *rest;
        size_t length = strlen(line);
        int ok = 1;

        number++;
        while (length != 0 && (line[length - 1] == '\n' || line[length - 1] == '\r')) {
            line[--length] = 0;
        }
        rest = line + strspn(line, " \t");
        if (*rest == 0 || *rest == '#') {
            continue;
        }
        if (sscanf(rest, "%u %15s%n", &ms, word, &used) != 2) {
            ta_log("pres: script line %d: not understood", number);
            continue;
        }
        rest += used;
        if (*rest == ' ' || *rest == '\t') {
            rest++;
        }
        if (strcmp(word, "key") == 0 && sscanf(rest, "%x", &vk) == 1) {
            action_add(ms, ACT_KEY_DOWN, (int)vk, 0, 0, NULL);
            action_add(ms + KEY_UP_DELAY_MS, ACT_KEY_UP, (int)vk, 0, 0, NULL);
        } else if (strcmp(word, "keydown") == 0 && sscanf(rest, "%x", &vk) == 1) {
            action_add(ms, ACT_KEY_DOWN, (int)vk, 0, 0, NULL);
        } else if (strcmp(word, "keyup") == 0 && sscanf(rest, "%x", &vk) == 1) {
            action_add(ms, ACT_KEY_UP, (int)vk, 0, 0, NULL);
        } else if (strcmp(word, "text") == 0) {
            action_add(ms, ACT_TEXT, 0, 0, 0, rest);
        } else if (strcmp(word, "move") == 0 && sscanf(rest, "%d %d", &x, &y) == 2) {
            action_add(ms, ACT_MOVE, 0, x, y, NULL);
        } else if ((strcmp(word, "click") == 0 || strcmp(word, "rclick") == 0) && sscanf(rest, "%d %d", &x, &y) == 2) {
            int button = word[0] == 'r';

            action_add(ms, ACT_MOVE, 0, x, y, NULL);
            action_add(ms, ACT_BUTTON_DOWN, button, x, y, NULL);
            action_add(ms + KEY_UP_DELAY_MS, ACT_BUTTON_UP, button, x, y, NULL);
        } else if ((strcmp(word, "ldown") == 0 || strcmp(word, "rdown") == 0 || strcmp(word, "lup") == 0
                    || strcmp(word, "rup") == 0) && sscanf(rest, "%d %d", &x, &y) == 2) {
            action_add(ms, ACT_MOVE, 0, x, y, NULL);
            action_add(ms, word[1] == 'd' ? ACT_BUTTON_DOWN : ACT_BUTTON_UP, word[0] == 'r', x, y, NULL);
        } else if (strcmp(word, "shot") == 0) {
            action_add(ms, ACT_SHOT, 0, 0, 0, NULL);
        } else if (strcmp(word, "quit") == 0) {
            action_add(ms, ACT_QUIT, 0, 0, 0, NULL);
        } else if (strcmp(word, "close") == 0) {
            action_add(ms, ACT_CLOSE, 0, 0, 0, NULL);
        } else {
            ok = 0;
        }
        if (!ok) {
            ta_log("pres: script line %d: not understood", number);
        }
    }
    fclose(f);
    if (g_action_count != 0) {
        qsort(g_actions, g_action_count, sizeof(*g_actions), action_compare);
    }
    ta_log("pres: script %s: %u actions", path, g_action_count);
}

/* ---- Screenshots --------------------------------------------------------- */

/* Rows that go to the file at once. */
#define SHOT_ROWS 16

/*
 * Writes the monitor picture as a binary PPM. Without `always`, only when it
 * differs from the last file. Takes 340 KB for a picture of 640x480 and gives
 * it back: the badge's game needs it.
 */
static void shot_write(int always)
{
    unsigned char *rgb = NULL;
    unsigned char *indexed = NULL;
    const unsigned char *pixels;
    const uint32_t *colours;
    uint32_t table[256];
    char name[480];
    char temp[490];
    uint64_t hash = 1469598103934665603ull;
    size_t count, piece, i, k;
    int width, height;
    FILE *f;

    if (g_shot_dir[0] == 0) {
        return;
    }
    ta_frames_screen_lock(&pixels, &width, &height, &colours, 0);
    count = (size_t)width * (size_t)height;
    if (pixels == NULL || count == 0) {
        ta_frames_screen_unlock();
        return;
    }
    piece = (size_t)width * SHOT_ROWS;
    rgb = malloc(piece * 3);
    indexed = malloc(count);
    if (rgb == NULL || indexed == NULL) {
        ta_frames_screen_unlock();
        goto done;
    }
    memcpy(indexed, pixels, count);
    memcpy(table, colours, sizeof(table));
    ta_frames_screen_unlock();

    for (i = 0; i < count; i++) {
        uint32_t c = table[indexed[i]];

        hash = (hash ^ (c >> 16 & 0xff)) * 1099511628211ull;
        hash = (hash ^ (c >> 8 & 0xff)) * 1099511628211ull;
        hash = (hash ^ (c & 0xff)) * 1099511628211ull;
    }
    if (!always && g_shot_any && hash == g_shot_hash && width == g_shot_width && height == g_shot_height) {
        goto done;
    }
    snprintf(name, sizeof(name), "%s/shot_%07u.ppm", g_shot_dir, ta_pres_ms());
    snprintf(temp, sizeof(temp), "%s.part", name);
    f = fopen(temp, "wb");
    if (f == NULL) {
        ta_log("pres: screenshot %s: %s", temp, strerror(errno));
        goto done;
    }
    fprintf(f, "P6\n%d %d\n255\n", width, height);
    for (i = 0; i < count; i += k) {
        for (k = 0; k < piece && i + k < count; k++) {
            uint32_t c = table[indexed[i + k]];

            rgb[k * 3] = (unsigned char)(c >> 16);
            rgb[k * 3 + 1] = (unsigned char)(c >> 8);
            rgb[k * 3 + 2] = (unsigned char)c;
        }
        fwrite(rgb, 3, k, f);
    }
    fclose(f);
    /* The name appears only when the file is whole. */
    rename(temp, name);
    g_shot_hash = hash;
    g_shot_width = width;
    g_shot_height = height;
    g_shot_any = 1;
done:
    free(rgb);
    free(indexed);
}

/* ---- The thread ---------------------------------------------------------- */

static void action_run(const struct action *act)
{
    const char *p;
    unsigned ch;

    switch (act->kind) {
    case ACT_KEY_DOWN:
        ta_ev_key((unsigned)act->a, 0, 1);
        ch = ta_ev_char_for_vk((unsigned)act->a);
        if (ch != 0) {
            ta_ev_char(ch);
        }
        break;
    case ACT_KEY_UP:
        ta_ev_key((unsigned)act->a, 0, 0);
        break;
    case ACT_TEXT:
        for (p = act->text; p != NULL && *p != 0; p++) {
            ta_ev_char((unsigned char)*p);
        }
        break;
    case ACT_MOVE:
        ta_ev_mouse_move(act->x, act->y);
        break;
    case ACT_BUTTON_DOWN:
    case ACT_BUTTON_UP:
        ta_ev_mouse_button(act->a, act->kind == ACT_BUTTON_DOWN, act->x, act->y);
        break;
    case ACT_SHOT:
        shot_write(1);
        break;
    case ACT_QUIT:
        ta_ev_push(HOST_EVENT_DESTROY, 0, 0);
        break;
    case ACT_CLOSE:
        ta_ev_push(HOST_EVENT_CLOSE, 0, 0);
        break;
    default:
        break;
    }
}

static void stats_log(unsigned period_ms)
{
    static unsigned last_presents, last_calls, last_delivered, last_underruns;
    struct ta_mixer_stats mixer;
    struct ta_music_stats music;
    unsigned presents = ta_frames_presents();
    unsigned calls = ta_frames_calls();
    unsigned delivered = ta_ev_delivered();
    double seconds = period_ms / 1000.0;

    ta_mixer_stats_get(&mixer);
    ta_log("pres: %.1f presents/s, %.1f frame calls/s, %u events, %u underruns, %d voices",
           (presents - last_presents) / seconds, (calls - last_calls) / seconds,
           delivered - last_delivered, mixer.underruns - last_underruns, mixer.active_voices);
    ta_frames_log(seconds);
    if (ta_music_stats_get(&music) && music.track != 0) {
        ta_log("music: track %d%s, %u ms ready, %u gaps; a piece of 26 ms takes %u us, longest %u us", music.track,
               music.paused ? " (paused)" : "", music.buffered_ms, music.gaps, music.decode_us, music.longest_us);
    }
    last_presents = presents;
    last_calls = calls;
    last_delivered = delivered;
    last_underruns = mixer.underruns;
}

static void *service_main(void *unused)
{
    unsigned next_shot = g_shot_every;
    unsigned next_stats = g_stats_every;
    int exit_posted = 0;
    int busy = g_action_count != 0 || g_exit_after >= 0;

    (void)unused;
#ifdef ESP_PLATFORM
    g_task = xTaskGetCurrentTaskHandle();
#endif
    while (!atomic_load(&g_stop)) {
        struct timespec nap = { 0, busy ? 2000000 : 20000000 };
        unsigned now = ta_pres_ms();

        while (g_action_next < g_action_count && g_actions[g_action_next].ms <= now) {
            action_run(&g_actions[g_action_next++]);
        }
        if (g_shot_dir[0] != 0 && now >= next_shot) {
            shot_write(0);
            next_shot += g_shot_every;
            if (next_shot <= now) {
                next_shot = now + g_shot_every;
            }
        }
        if (g_exit_after >= 0) {
            unsigned at = (unsigned)g_exit_after;

            if (!exit_posted && now >= at) {
                exit_posted = 1;
                ta_log("pres: TA_EXIT_AFTER_MS: quit posted");
                ta_ev_push(HOST_EVENT_DESTROY, 0, 0);
            }
            if (now >= at + EXIT_GRACE_MS) {
                /* The main thread ends the program at its next host call. */
                atomic_store(&g_exit_due, 1);
            }
            if (now >= at + EXIT_GRACE_MS + EXIT_MAIN_GRACE_MS && ta_service_claim_exit()) {
                ta_log("pres: TA_EXIT_AFTER_MS: the main thread does not answer, exit from the service thread");
                ta_rt_exit(0);
            }
        }
        if (g_stats_every != 0 && now >= next_stats) {
            stats_log(g_stats_every);
            next_stats += g_stats_every;
            if (next_stats <= now) {
                next_stats = now + g_stats_every;
            }
        }
        nanosleep(&nap, NULL);
    }
    return NULL;
}

static long env_number(const char *name, long fallback)
{
    const char *value = getenv(name);
    char *end;
    long n;

    if (value == NULL || *value == 0) {
        return fallback;
    }
    n = strtol(value, &end, 10);
    return end != value && n >= 0 ? n : fallback;
}

/* The service thread itself may end the program and so stop the service. */
static int on_service_thread(void)
{
#ifdef ESP_PLATFORM
    /* pthread_self() stops the program on a task that pthread_create() did not make. */
    return xTaskGetCurrentTaskHandle() == g_task;
#else
    return pthread_equal(pthread_self(), g_thread);
#endif
}

void ta_service_start(void)
{
    const char *value;

    if (g_thread_started) {
        return;
    }
    pthread_once(&g_clock_once, clock_start);
    value = getenv("TA_SHOT_DIR");
    if (value != NULL && *value != 0 && strlen(value) < sizeof(g_shot_dir)) {
        strcpy(g_shot_dir, value);
        if (mkdir(g_shot_dir, 0777) != 0 && errno != EEXIST) {
            ta_log("pres: TA_SHOT_DIR %s: %s", g_shot_dir, strerror(errno));
        }
    }
    g_shot_every = (unsigned)env_number("TA_SHOT_EVERY_MS", 1000);
    if (g_shot_every == 0) {
        g_shot_every = 1000;
    }
    g_exit_after = env_number("TA_EXIT_AFTER_MS", -1);
    g_stats_every = (unsigned)env_number("TA_STATS_EVERY_MS", 5000);
    value = getenv("TA_SCRIPT");
    if (value != NULL && *value != 0) {
        script_load(value);
    }
    atomic_store(&g_stop, 0);
    if (pthread_create(&g_thread, NULL, service_main, NULL) == 0) {
        g_thread_started = 1;
    } else {
        ta_log("pres: no service thread: script, screenshots and timed exit are off");
    }
}

void ta_service_stop(void)
{
    /* The music's thread reads files: it ends before the card and the sound device go. */
    ta_music_shutdown();
    if (!g_thread_started) {
        return;
    }
    atomic_store(&g_stop, 1);
    if (!on_service_thread()) {
        pthread_join(g_thread, NULL);
        g_thread_started = 0;
    }
}

int ta_service_exit_due(void)
{
    return atomic_load(&g_exit_due);
}

int ta_service_claim_exit(void)
{
    return atomic_exchange(&g_exit_claimed, 1) == 0;
}
