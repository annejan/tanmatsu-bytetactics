/* SPDX-License-Identifier: MIT */
/*
 * Music: the CD functions of interfaces/host.h, played from MP3 files.
 *
 * The files are music/N.mp3 in the data folder, as in the Steam edition,
 * with the folder and the names in any letter case. They stand for a disc
 * of 17 tracks: track 1 is data, as on the game's CD, and track N is
 * music/N.mp3. The game needs those numbers: only for 16 audio tracks after
 * a data track does it know which are for building and which for battle.
 * With none of the files there is no disc, and every function answers as
 * Windows does without a CD drive. TA_MUSIC=0 in the environment does that too.
 *
 * Positions. Each track has a place of one hour on the disc, so that no file
 * has to be read to know where the next one starts. The game only hands
 * positions back that it got here.
 *
 * Three threads meet here, and share g_lock for a few instructions at a time:
 * - The game's thread gives orders. It never waits for the card, except in
 *   the search for the files at the start and in ta_music_shutdown().
 * - The player's thread, of low priority, reads and decodes into a ring of
 *   about one second. That is how long the card may take for one read.
 * - The output device's thread takes frames from the ring (ta_music_mix()).
 *
 * An order raises g_order. The player compares it after each piece of about
 * 26 ms, and drops what it did for an older order.
 */
#ifndef TA_NO_MUSIC

#include "ta_music.h"

#include "../../btm/interfaces/host.h"

#include "../ta_port.h"
#include "ta_mixer.h"
#include "ta_mp3.h"

#include <dirent.h>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "esp_pthread.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "tan_main.h"
#endif

#define FIRST_TRACK 2
#define LAST_TRACK 17
#define SLOT_MS 3600000             /* one track's place on the disc */
#define DISC_SERIAL 0x4d544153u     /* any number but 0: the game keeps its track lists by it */

#define RATE TA_MP3_RATE
#define RING_FRAMES 49152u          /* 1.1 s, 192 KB */
#define PRIME_FRAMES 8192u          /* decoded before the sound starts, 0.19 s */
#define SHORTEST_FRAMES (2u * RATE) /* a track without sound still takes 2 s, so that the game does not race through them */
#define FADE_FRAMES 128             /* against a click when the music stops at once */

#define NAP_MS 20
#define PLAYER_STACK (24u * 1024)   /* minimp3 takes 17 KB of it */

enum { STOPPED, PLAYING, PAUSED };

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

/* Only used by the game's thread. */
static int g_searched;
static int g_found;                 /* files of the disc */
static int g_open;
static int g_down;                  /* after ta_music_shutdown() */
static int g_running;               /* the player's thread exists */
static pthread_t g_thread;
/* The names as they are on disk. Written before the player's thread starts. */
static char g_folder[400];
static char g_names[LAST_TRACK + 1][12];

/* Under g_lock. */
static int g_state;
static unsigned g_order;            /* raised by each order */
static int g_from_ms;               /* the order: from here */
static int g_to_ms;                 /* to here; from == to: nothing to play */
static int g_quit;
static short *g_ring;
static uint64_t g_read;             /* frames taken from the ring since the start; the place is this modulo its size */
static uint64_t g_write;            /* frames put into it */
static int g_primed;
static int g_all_decoded;           /* the player has put the whole order into the ring */
static int g_track;                 /* the track that is heard */
static uint64_t g_track_read;       /* g_read where it had g_track_ms */
static int g_track_ms;
static int g_next_track;            /* the track behind it in the ring, or 0 */
static uint64_t g_next_read;
static unsigned g_gaps;
static unsigned g_pieces;
static unsigned g_period_pieces;
static uint64_t g_period_us;
static unsigned g_period_longest;

/* Only used by the output device's thread. */
static int g_scale[2];              /* the last volume, 65536 is 1.0 */
static int g_tail[2];               /* the last output */

static int track_start(int track)
{
    return (track - 1) * SLOT_MS;
}

/* ---- The files ------------------------------------------------------------ */

/* Finds the folder "music" and the numbers in it. */
static void search(void)
{
    const char *root = ta_data_dir();
    const char *off = getenv("TA_MUSIC");
    struct dirent *e;
    DIR *d;

    g_searched = 1;
    if ((off != NULL && strcmp(off, "0") == 0) || strlen(root) + 16 > sizeof(g_folder)) {
        return;
    }
    snprintf(g_folder, sizeof(g_folder), "%s/music", root);
    d = opendir(g_folder);
    if (d == NULL && (d = opendir(root)) != NULL) {
        int hit = 0;

        while (!hit && (e = readdir(d)) != NULL) {
            if (strcasecmp(e->d_name, "music") == 0) {
                snprintf(g_folder, sizeof(g_folder), "%s/%.8s", root, e->d_name);
                hit = 1;
            }
        }
        closedir(d);
        d = hit ? opendir(g_folder) : NULL;
    }
    if (d == NULL) {
        return;
    }
    while ((e = readdir(d)) != NULL) {
        char *rest;
        long n = strtol(e->d_name, &rest, 10);

        if (e->d_name[0] >= '0' && e->d_name[0] <= '9' && n >= FIRST_TRACK && n <= LAST_TRACK
            && strcasecmp(rest, ".mp3") == 0 && strlen(e->d_name) < sizeof(g_names[0]) && g_names[n][0] == 0) {
            strcpy(g_names[n], e->d_name);
            g_found++;
        }
    }
    closedir(d);
    if (g_found != 0) {
        ta_log("music: %d of %d tracks in %s", g_found, LAST_TRACK - FIRST_TRACK + 1, g_folder);
    }
}

static int track_path(int track, char *path, size_t size)
{
    if (track < FIRST_TRACK || track > LAST_TRACK || g_names[track][0] == 0) {
        return 0;
    }
    snprintf(path, size, "%s/%s", g_folder, g_names[track]);
    return 1;
}

/* ---- The player's thread --------------------------------------------------- */

static uint64_t now_us(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)(ts.tv_nsec / 1000);
}

static void nap(void)
{
    struct timespec ts = { 0, NAP_MS * 1000000L };

    nanosleep(&ts, NULL);
}

/* 1 while the order is the last one. Called with the lock held. */
static int current(unsigned order)
{
    return g_order == order && !g_quit;
}

static int still(unsigned order)
{
    int go_on;

    pthread_mutex_lock(&g_lock);
    go_on = current(order);
    pthread_mutex_unlock(&g_lock);
    return go_on;
}

/* Puts frames into the ring, silence for NULL. Waits for room. Returns 0 when a new order came. */
static int put(unsigned order, const short *samples, unsigned frames)
{
    while (frames != 0) {
        unsigned room, place;
        int go_on;

        pthread_mutex_lock(&g_lock);
        go_on = current(order);
        room = RING_FRAMES - (unsigned)(g_write - g_read);
        place = (unsigned)(g_write % RING_FRAMES);
        pthread_mutex_unlock(&g_lock);
        if (!go_on) {
            return 0;
        }
        if (room == 0) {
            nap();
            continue;
        }
        if (room > frames) {
            room = frames;
        }
        if (room > RING_FRAMES - place) {
            room = RING_FRAMES - place;
        }
        if (samples != NULL) {
            memcpy(g_ring + 2 * place, samples, room * 2 * sizeof(short));
            samples += 2 * room;
        } else {
            memset(g_ring + 2 * place, 0, room * 2 * sizeof(short));
        }
        frames -= room;
        pthread_mutex_lock(&g_lock);
        if (current(order)) {
            g_write += room;
        }
        pthread_mutex_unlock(&g_lock);
    }
    return 1;
}

/* Plays one track from from_ms and not further than most frames. Returns 0 when a new order came. */
static int play_track(ta_mp3 *mp3, unsigned order, int track, int from_ms, uint64_t most)
{
    char path[sizeof(g_folder) + sizeof(g_names[0]) + 1];
    uint64_t done = 0;

    if (!track_path(track, path, sizeof(path))) {
        ta_log("music: track %d has no file", track);
    } else if (!ta_mp3_open(mp3, path, from_ms)) {
        ta_log("music: %s does not open", path);
    } else {
        ta_log("music: track %d", track);
        while (done < most) {
            uint64_t start = now_us();
            const short *samples = NULL;
            int n = ta_mp3_read(mp3, &samples);
            unsigned us = (unsigned)(now_us() - start);

            pthread_mutex_lock(&g_lock);
            if (n > 0) {
                g_pieces++;
                g_period_pieces++;
                g_period_us += us;
                if (us > g_period_longest) {
                    g_period_longest = us;
                }
            }
            pthread_mutex_unlock(&g_lock);
            if (n == 0 || !still(order)) {
                break;
            }
            if (n > 0) {
                if ((uint64_t)n > most - done) {
                    n = (int)(most - done);
                }
                if (!put(order, samples, (unsigned)n)) {
                    break;
                }
                done += (unsigned)n;
            }
        }
        ta_mp3_close(mp3);
        if (done == 0 && from_ms == 0 && still(order)) {
            ta_log("music: no sound in %s", path);
        }
    }
    /* A track without a file or without sound is silence, and not an error of the game. */
    if (done < SHORTEST_FRAMES && done < most) {
        uint64_t rest = SHORTEST_FRAMES - done;

        return put(order, NULL, (unsigned)(rest < most - done ? rest : most - done));
    }
    return still(order);
}

/* Puts everything from from_ms to to_ms into the ring. Returns 0 when a new order came. */
static int play_order(ta_mp3 *mp3, unsigned order, int from_ms, int to_ms)
{
    while (from_ms < to_ms) {
        const int track = from_ms / SLOT_MS + 1;
        const int next = track_start(track + 1);
        const int stop = to_ms < next ? to_ms : next;

        if (!play_track(mp3, order, track, from_ms - track_start(track), (uint64_t)(stop - from_ms) * RATE / 1000)) {
            return 0;
        }
        from_ms = stop;
        if (from_ms < to_ms) {
            /* No track is shorter than the ring, so there is one such place at a time. */
            pthread_mutex_lock(&g_lock);
            if (current(order)) {
                g_next_track = track + 1;
                g_next_read = g_write;
            }
            pthread_mutex_unlock(&g_lock);
        }
    }
    return 1;
}

/* Waits until the last frame is heard, and tells the game. */
static void finish_order(unsigned order)
{
    for (;;) {
        int over, at_end;

        pthread_mutex_lock(&g_lock);
        over = !current(order);
        g_all_decoded = !over;
        at_end = !over && g_state == PLAYING && g_read == g_write;
        if (at_end) {
            /* First the state, then the event: the game asks for it when the event comes. */
            g_state = STOPPED;
        }
        pthread_mutex_unlock(&g_lock);
        if (at_end) {
            ta_event_post(HOST_EVENT_MEDIA_NOTIFY, 1, 0);
        }
        if (over || at_end) {
            return;
        }
        nap();
    }
}

static void *player_main(void *arg)
{
    ta_mp3 *mp3 = arg;
    unsigned done = 0;

    for (;;) {
        unsigned order;
        int from_ms, to_ms, quit;

        pthread_mutex_lock(&g_lock);
        quit = g_quit;
        order = g_order;
        from_ms = g_from_ms;
        to_ms = g_to_ms;
        pthread_mutex_unlock(&g_lock);
        if (quit) {
            break;
        }
        if (order == done) {
            /* No condition variable: ESP-IDF's puts a semaphore on this stack, which may be in PSRAM. */
            nap();
            continue;
        }
        done = order;
        if (from_ms < to_ms && play_order(mp3, order, from_ms, to_ms)) {
            finish_order(order);
        }
    }
    ta_mp3_delete(mp3);
#ifdef ESP_PLATFORM
    ta_log("music: the player ends, %u bytes of its stack never used", (unsigned)uxTaskGetStackHighWaterMark(NULL));
#endif
    return NULL;
}

/* Memory and thread, at the first play. Returns 1 when the player runs. */
static int player_start(void)
{
    static int failed;
    ta_mp3 *mp3;
    pthread_attr_t attr;
    int err;

    if (g_running) {
        return 1;
    }
    if (failed || g_down) {
        return 0;
    }
#ifdef ESP_PLATFORM
    /* The game needs the last of the memory more. The next play asks again. */
    if (heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < 2u * 1024 * 1024) {
        ta_log("music: too little memory, no music now");
        return 0;
    }
#endif
    mp3 = ta_mp3_new();
    g_ring = malloc(RING_FRAMES * 2 * sizeof(short));
    if (mp3 == NULL || g_ring == NULL) {
        err = -1;
    } else {
        pthread_attr_init(&attr);
#ifdef ESP_PLATFORM
        /* The settings belong to the calling thread: put back what it had. */
        esp_pthread_cfg_t before = esp_pthread_get_default_config();
        esp_pthread_cfg_t cfg = esp_pthread_get_default_config();

        esp_pthread_get_cfg(&before);
        cfg.stack_size = PLAYER_STACK;
        /* The decoder's tables of the moment are on its stack: internal memory when there is plenty. */
        cfg.stack_alloc_caps = MALLOC_CAP_8BIT
            | (heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) > 128 * 1024 ? MALLOC_CAP_INTERNAL
                                                                                         : MALLOC_CAP_SPIRAM);
        /* Below everything else on that core, the USB mouse's tasks (2) too. */
        cfg.prio = 1;
        cfg.pin_to_core = TAN_HELPER_CORE;
        cfg.thread_name = "ta-music";
        esp_pthread_set_cfg(&cfg);
        pthread_attr_setstacksize(&attr, PLAYER_STACK);
        err = pthread_create(&g_thread, &attr, player_main, mp3);
        esp_pthread_set_cfg(&before);
#else
        err = pthread_create(&g_thread, &attr, player_main, mp3);
#endif
        pthread_attr_destroy(&attr);
    }
    if (err != 0) {
        ta_log("music: no memory or no thread (error %d): off", err);
        ta_mp3_delete(mp3);
        free(g_ring);
        g_ring = NULL;
        failed = 1;
        return 0;
    }
    g_running = 1;
    return 1;
}

void ta_music_shutdown(void)
{
    g_down = 1;
    g_open = 0;
    if (!g_running) {
        return;
    }
    g_running = 0;
    pthread_mutex_lock(&g_lock);
    g_state = STOPPED;
    g_read = g_write;
    g_quit = 1;
    pthread_mutex_unlock(&g_lock);
    pthread_join(g_thread, NULL);
    /* The ring stays: the output device may be in the middle of ta_music_mix(). The app ends next. */
}

/* ---- The output ------------------------------------------------------------ */

static inline short clip16(int v)
{
    return (short)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
}

/* A line volume of 0xffff is exactly 1.0, as in ta_mixer.c. */
static inline int line_scale(unsigned v)
{
    v &= 0xffffu;
    return (int)(v + (v >> 15));
}

void ta_music_mix(short *stereo, int frames)
{
    const unsigned line = ta_mixer_line_get(TA_MIXER_LINE_CD);
    const int target[2] = { line_scale(line), line_scale(line >> 16) };
    unsigned n = 0, order, place, k;
    int c;

    if (frames <= 0) {
        return;
    }
    pthread_mutex_lock(&g_lock);
    order = g_order;
    place = (unsigned)(g_read % RING_FRAMES);
    if (g_state == PLAYING) {
        const uint64_t ready = g_write - g_read;

        if (!g_primed && (ready >= PRIME_FRAMES || g_all_decoded)) {
            g_primed = 1;
        }
        if (g_primed) {
            n = ready < (unsigned)frames ? (unsigned)ready : (unsigned)frames;
            if (n < (unsigned)frames && !g_all_decoded) {
                /* The decoder is late. Go on when there is a little in stock again. */
                g_primed = 0;
                g_gaps++;
            }
        }
    }
    pthread_mutex_unlock(&g_lock);

    if (n != 0) {
        /* A new volume comes in over the whole block, so that a fade has no steps. */
        for (c = 0; c < 2; c++) {
            const int step = (target[c] - g_scale[c]) / (int)n;
            int scale = target[c] - step * (int)n;
            unsigned at = place;

            for (k = 0; k < n; k++) {
                const int v = (g_ring[2 * at + (unsigned)c] * scale) >> 16;

                scale += step;
                stereo[2 * k + (unsigned)c] = clip16(stereo[2 * k + (unsigned)c] + v);
                g_tail[c] = v;
                if (++at == RING_FRAMES) {
                    at = 0;
                }
            }
            g_scale[c] = target[c];
        }
        pthread_mutex_lock(&g_lock);
        if (g_order == order) {
            g_read += n;
            if (g_next_track != 0 && g_read >= g_next_read) {
                g_track = g_next_track;
                g_track_ms = track_start(g_track);
                g_track_read = g_next_read;
                g_next_track = 0;
            }
        }
        pthread_mutex_unlock(&g_lock);
    }
    if (n < (unsigned)frames && (g_tail[0] | g_tail[1]) != 0) {
        /* The music stopped here: from its last value to nothing. */
        for (k = n; k < (unsigned)frames && k < n + FADE_FRAMES; k++) {
            for (c = 0; c < 2; c++) {
                const int v = g_tail[c] * (int)(n + FADE_FRAMES - k) / FADE_FRAMES;

                stereo[2 * k + (unsigned)c] = clip16(stereo[2 * k + (unsigned)c] + v);
            }
        }
        g_tail[0] = g_tail[1] = 0;
        /* It starts again from silence. */
        g_scale[0] = g_scale[1] = 0;
    }
}

int ta_music_stats_get(struct ta_music_stats *stats)
{
    if (g_ring == NULL) {
        return 0;
    }
    pthread_mutex_lock(&g_lock);
    stats->track = g_state == STOPPED ? 0 : g_track;
    stats->paused = g_state == PAUSED;
    stats->buffered_ms = (unsigned)((g_write - g_read) * 1000u / RATE);
    stats->gaps = g_gaps;
    stats->decoded = g_pieces;
    stats->decode_us = g_period_pieces != 0 ? (unsigned)(g_period_us / g_period_pieces) : 0;
    stats->longest_us = g_period_longest;
    g_period_pieces = 0;
    g_period_us = 0;
    g_period_longest = 0;
    pthread_mutex_unlock(&g_lock);
    return 1;
}

/* ---- interfaces/host.h ----------------------------------------------------- */

/* Drops what plays. from == to is a stop. Called with the lock held. */
static void order_locked(int state, int from_ms, int to_ms)
{
    g_order++;
    g_state = state;
    g_from_ms = from_ms;
    g_to_ms = to_ms;
    g_read = g_write;
    g_primed = 0;
    g_all_decoded = 0;
    g_next_track = 0;
    if (from_ms < to_ms) {
        g_track = from_ms / SLOT_MS + 1;
        g_track_ms = from_ms;
        g_track_read = g_read;
    }
}

/* Called with the lock held. */
static int position_locked(void)
{
    const uint64_t ms = g_track_ms + (g_read - g_track_read) * 1000u / RATE;
    const int last = track_start(g_track + 1) - 1;

    return ms < (uint64_t)last ? (int)ms : last;
}

int host_music_open(void)
{
    if (!g_searched) {
        search();
    }
    if (g_found == 0 || g_down) {
        return 0;
    }
    if (!g_open) {
        g_open = 1;
        pthread_mutex_lock(&g_lock);
        g_track = FIRST_TRACK;
        g_track_ms = track_start(FIRST_TRACK);
        g_track_read = g_read;
        pthread_mutex_unlock(&g_lock);
    }
    return 1;
}

int host_music_stop(void)
{
    if (!g_open) {
        return 0;
    }
    pthread_mutex_lock(&g_lock);
    if (g_state != STOPPED) {
        /* The position stays where the music stopped. */
        g_track_ms = position_locked();
        order_locked(STOPPED, 0, 0);
        g_track_read = g_read;
    }
    pthread_mutex_unlock(&g_lock);
    return 1;
}

void host_music_close(void)
{
    host_music_stop();
    g_open = 0;
}

int host_music_pause(void)
{
    if (!g_open) {
        return 0;
    }
    pthread_mutex_lock(&g_lock);
    if (g_state == PLAYING) {
        g_state = PAUSED;
    }
    pthread_mutex_unlock(&g_lock);
    return 1;
}

int host_music_playing(void)
{
    int playing;

    if (!g_open) {
        return -1;
    }
    pthread_mutex_lock(&g_lock);
    playing = g_state == PLAYING;
    pthread_mutex_unlock(&g_lock);
    return playing;
}

int host_music_track_count(void)
{
    return g_open ? LAST_TRACK : -1;
}

int host_music_track_is_audio(int track)
{
    if (!g_open || track < 1 || track > LAST_TRACK) {
        return -1;
    }
    return track >= FIRST_TRACK;
}

int host_music_track_length(int track)
{
    char path[sizeof(g_folder) + sizeof(g_names[0]) + 1];

    return g_open && track_path(track, path, sizeof(path)) ? ta_mp3_length(path) : -1;
}

int host_music_track_start(int track)
{
    return g_open && track >= 1 && track <= LAST_TRACK ? track_start(track) : -1;
}

int host_music_current_track(void)
{
    int track;

    if (!g_open) {
        return -1;
    }
    pthread_mutex_lock(&g_lock);
    track = g_track;
    pthread_mutex_unlock(&g_lock);
    return track;
}

int host_music_position(void)
{
    int ms;

    if (!g_open) {
        return -1;
    }
    pthread_mutex_lock(&g_lock);
    ms = position_locked();
    pthread_mutex_unlock(&g_lock);
    return ms;
}

int host_music_play_range(int from_ms, int to_ms)
{
    if (!g_open) {
        return 0;
    }
    if (to_ms < 0) {
        to_ms = track_start(LAST_TRACK + 1);
    }
    pthread_mutex_lock(&g_lock);
    if (from_ms < 0) {
        from_ms = position_locked();
    }
    if (g_state == PAUSED && from_ms == position_locked() && to_ms == g_to_ms) {
        /* The end of a pause: what is decoded is still good. */
        g_state = PLAYING;
        pthread_mutex_unlock(&g_lock);
        return 1;
    }
    pthread_mutex_unlock(&g_lock);
    if (from_ms < track_start(FIRST_TRACK) || from_ms >= to_ms || to_ms > track_start(LAST_TRACK + 1)
        || !player_start()) {
        return 0;
    }
    /* Open already when the game has sound effects. Without them the music opens it. */
    ta_audio_device_open();
    pthread_mutex_lock(&g_lock);
    order_locked(PLAYING, from_ms, to_ms);
    pthread_mutex_unlock(&g_lock);
    return 1;
}

int host_music_play_tracks(int first, int last)
{
    if (first == LAST_TRACK + 1) {
        /*
         * "Play in order" asks for the track after the last one and then sets
         * its own count back to the first. A CD drive refuses, and the music
         * ends there. The Steam edition's player goes on with the first
         * track, and so does this.
         */
        first = FIRST_TRACK;
        last = FIRST_TRACK + 1;
    }
    if (first < FIRST_TRACK || first > LAST_TRACK || last < 0 || last > LAST_TRACK + 1) {
        return 0;
    }
    /* A new play from the start of a track, also when that is where a pause was. */
    host_music_stop();
    return host_music_play_range(track_start(first), last != 0 ? track_start(last) : -1);
}

unsigned int host_music_disc_serial(void)
{
    return g_open ? DISC_SERIAL : 0;
}

void *host_music_find_cd_player(void)
{
    return NULL;
}

void host_music_close_cd_player(void *window)
{
    /* No window to close, so no wait either. */
    (void)window;
}

#endif /* TA_NO_MUSIC */
