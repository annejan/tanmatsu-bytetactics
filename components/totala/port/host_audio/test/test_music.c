/* SPDX-License-Identifier: MIT */
/*
 * Test of the music player (ta_music.c, ta_mp3.c). The test is the output
 * device: it calls ta_mixer_render() and ta_music_mix() itself. run.sh makes
 * the files with ffmpeg and starts this program once for each test, because
 * the player looks for its files once.
 *
 *   test_music <test> <data folder> [output file]
 */
#include "../../../btm/interfaces/host.h"

#include "../ta_mixer.h"
#include "../ta_mp3.h"
#include "../ta_music.h"

#include <math.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define BLOCK 512
#define PI 3.14159265358979323846

static const char *g_data;
static int g_checks, g_failed;
static atomic_int g_events, g_playing_at_event;
static atomic_int g_slow_every, g_slow_ms;
static FILE *g_out;

#define CHECK(cond, ...) \
    do { \
        g_checks++; \
        if (!(cond)) { \
            g_failed++; \
            printf("FAIL line %d: %s: ", __LINE__, #cond); \
            printf(__VA_ARGS__); \
            printf("\n"); \
        } \
    } while (0)

/* ---- What the port provides ----------------------------------------------- */

const char *ta_data_dir(void) { return g_data; }

void ta_log(const char *fmt, ...)
{
    va_list args;

    va_start(args, fmt);
    vfprintf(stderr, fmt, args);
    va_end(args);
    fputc('\n', stderr);
}

int ta_audio_device_open(void) { return 1; }
void ta_audio_device_close(void) { }

void ta_event_post(unsigned type, unsigned a, unsigned b)
{
    if (type == HOST_EVENT_MEDIA_NOTIFY && a == 1 && b == 0) {
        atomic_fetch_add(&g_playing_at_event, host_music_playing() == 1);
        atomic_fetch_add(&g_events, 1);
    }
}

/* A card that takes long for some reads (run.sh links with --wrap=read). */
ssize_t __real_read(int fd, void *buf, size_t n);
ssize_t __wrap_read(int fd, void *buf, size_t n)
{
    static atomic_int count;
    const int every = atomic_load(&g_slow_every);

    if (every != 0 && atomic_fetch_add(&count, 1) % every == every - 1) {
        usleep((useconds_t)atomic_load(&g_slow_ms) * 1000u);
    }
    return __real_read(fd, buf, n);
}

/* ---- Helpers --------------------------------------------------------------- */

static void block(short *out)
{
    ta_mixer_render(out, BLOCK);
    ta_music_mix(out, BLOCK);
    if (g_out != NULL) {
        fwrite(out, 4, BLOCK, g_out);
    }
}

static unsigned ready_ms(void)
{
    struct ta_music_stats s;

    return ta_music_stats_get(&s) ? s.buffered_ms : 0;
}

/* Fast, but never faster than the decoder: waits for 400 ms in stock, or for the last piece. */
static int pull(short *out)
{
    int k;

    for (k = 0; k < 60 && ready_ms() < 400 && host_music_playing() == 1; k++) {
        usleep(1000);
    }
    block(out);
    return host_music_playing() == 1;
}

/* Runs until the music ends. Returns the frames. */
static int run_out(void)
{
    short out[2 * BLOCK];
    int frames = 0;

    while (pull(out) && frames < 44100 * 1200) {
        frames += BLOCK;
    }
    usleep(50000);
    return frames;
}

static int loudest(const short *out, int samples)
{
    int i, top = 0;

    for (i = 0; i < samples; i++) {
        top = abs(out[i]) > top ? abs(out[i]) : top;
    }
    return top;
}

static double amplitude(const short *out, int n, int channel, double hz)
{
    double s = 0.0, c = 0.0;
    int i;

    for (i = 0; i < n; i++) {
        s += out[2 * i + channel] * sin(2.0 * PI * hz * i / 44100);
        c += out[2 * i + channel] * cos(2.0 * PI * hz * i / 44100);
    }
    return 2.0 * sqrt(s * s + c * c) / n;
}

/* ---- The tests -------------------------------------------------------------- */

/* The answers without files are those of ta_music_none.c. */
static void test_none(void)
{
    CHECK(host_music_open() == 0 && host_music_open() == 0, "open");
    CHECK(host_music_stop() == 0 && host_music_pause() == 0 && host_music_playing() == -1, "stop, pause, playing");
    CHECK(host_music_track_count() == -1 && host_music_track_is_audio(1) == -1, "count");
    CHECK(host_music_track_length(2) == -1 && host_music_track_start(2) == -1, "length, start");
    CHECK(host_music_current_track() == -1 && host_music_position() == -1, "position");
    CHECK(host_music_play_tracks(2, 3) == 0 && host_music_play_range(0, 1000) == 0, "play");
    CHECK(host_music_disc_serial() == 0, "serial");
    host_music_close();
    CHECK(atomic_load(&g_events) == 0, "event");
}

static void test_case(void)
{
    CHECK(host_music_open() == 1, "open");
    CHECK(host_music_track_count() == 17, "count %d", host_music_track_count());
    CHECK(host_music_track_is_audio(1) == 0 && host_music_track_is_audio(2) == 1 && host_music_track_is_audio(17) == 1
              && host_music_track_is_audio(18) == -1, "types");
    CHECK(host_music_disc_serial() != 0, "serial");
    CHECK(host_music_playing() == 0, "playing");
    CHECK(host_music_play_tracks(1, 2) == 0 && host_music_play_tracks(19, 0) == 0, "data track, no track");
}

/* Plays one track into the output file: run.sh compares it with ffmpeg. */
static void test_whole(int track)
{
    int frames;

    ta_mixer_line_set(TA_MIXER_LINE_CD, 0xffffffffu);
    CHECK(host_music_open() == 1, "open");
    CHECK(host_music_play_tracks(track, track + 1) == 1, "play");
    CHECK(host_music_playing() == 1 && host_music_current_track() == track, "playing");
    frames = run_out();
    printf("track %d: %.2f s heard, length says %.2f s\n", track, frames / 44100.0, host_music_track_length(track) / 1000.0);
    CHECK(fabs(frames / 44100.0 - host_music_track_length(track) / 1000.0) < 0.2, "length");
    CHECK(atomic_load(&g_events) == 1 && atomic_load(&g_playing_at_event) == 0, "events %d", atomic_load(&g_events));
}

/* The level that ffmpeg finds in a track: run.sh writes "track level" lines to levels.txt. */
static double wanted(int track)
{
    char path[600];
    double level = -1.0, l;
    int t;
    FILE *f;

    snprintf(path, sizeof(path), "%s/levels.txt", g_data);
    f = fopen(path, "r");
    while (f != NULL && fscanf(f, "%d %lf", &t, &l) == 2) {
        level = t == track ? l : level;
    }
    if (f != NULL) {
        fclose(f);
    }
    CHECK(level > 1000.0, "no level of track %d", track);
    return level;
}

/* Files of other rates: the tone keeps its pitch and its level. */
static void tone(int track, double volume)
{
    const double hz = 440;
    const double level = volume * wanted(track);
    static short out[2 * 44100];
    double l, r, whole = 0.0;
    int i;

    CHECK(host_music_play_tracks(track, track + 1) == 1, "play");
    for (i = 0; i < 44; i++) {
        pull(out);
    }
    for (i = 0; i + BLOCK <= 44100; i += BLOCK) {
        pull(out + 2 * i);
    }
    l = amplitude(out, 44032, 0, hz);
    r = amplitude(out, 44032, 1, hz);
    for (i = 0; i < 44032; i++) {
        whole += (double)out[2 * i] * out[2 * i];
    }
    whole = sqrt(2.0 * whole / 44032);
    printf("track %d: %.0f Hz at %.0f and %.0f, all sound %.0f, wanted %.0f\n", track, hz, l, r, whole, level);
    CHECK(fabs(l - level) < level * 0.03 + 1.0 && fabs(r - level) < level * 0.03 + 1.0, "level");
    CHECK(sqrt(fabs(whole * whole - l * l)) < level * 0.03 + 1.0, "other sounds");
    host_music_stop();
}

static void test_rates(void)
{
    ta_mixer_line_set(TA_MIXER_LINE_CD, 0xffffffffu);
    CHECK(host_music_open() == 1, "open");
    tone(2, 1.0);     /* 44100 stereo */
    tone(3, 1.0);     /* 48000 stereo */
    tone(4, 1.0);     /* 22050 mono */
    tone(5, 1.0);     /* 32000 mono */
    tone(6, 1.0);     /* 44100, variable rate, a tag of 40 KB in front */
    tone(7, 1.0);     /* 8000 mono */
    /* The music volume of the game's slider in the middle. */
    ta_mixer_line_set(TA_MIXER_LINE_CD, 0x80008000u);
    tone(2, 0.5);
    ta_mixer_line_set(TA_MIXER_LINE_CD, 0);
    tone(2, 0.0);
}

/* No file, an empty one, noise, a cut one: silence or what there is, then the event. */
static void test_broken(void)
{
    static const struct { int track; double least, most; int sound; } want[] = {
        { 8, 1.9, 2.3, 0 },     /* no file */
        { 9, 1.9, 2.3, 0 },     /* empty */
        { 11, 3.0, 3.3, 1 },    /* cut in the middle of a frame at 3.1 s */
        { 12, 5.0, 6.2, 1 },    /* 20 KB of noise in the middle of 6 s */
    };
    short out[2 * BLOCK];
    unsigned i;

    CHECK(host_music_open() == 1, "open");
    for (i = 0; i < sizeof(want) / sizeof(want[0]); i++) {
        int frames = 0, top = 0, events = atomic_load(&g_events);

        CHECK(host_music_play_tracks(want[i].track, want[i].track + 1) == 1, "play %d", want[i].track);
        while (pull(out) && frames < 44100 * 60) {
            frames += BLOCK;
            top = loudest(out, 2 * BLOCK) > top ? loudest(out, 2 * BLOCK) : top;
        }
        usleep(50000);
        printf("track %d: %.2f s, loudest %d\n", want[i].track, frames / 44100.0, top);
        CHECK(frames / 44100.0 >= want[i].least && frames / 44100.0 <= want[i].most, "time");
        CHECK((top > 1000) == want[i].sound, "sound");
        CHECK(atomic_load(&g_events) == events + 1, "event");
    }
    /* A file of noise: anything, but it ends. */
    CHECK(host_music_play_tracks(10, 11) == 1, "play noise");
    printf("noise: %.2f s\n", run_out() / 44100.0);
    CHECK(host_music_playing() == 0, "noise ends");
}

/* What the game does: pause and resume, play to the end of the disc, play in order past the end. */
static void test_orders(void)
{
    static short a[2 * BLOCK * 200], b[2 * BLOCK * 200];
    short out[2 * BLOCK];
    int i, position, frames, wrong = 0, seen16 = 0, seen17 = 0;

    ta_mixer_line_set(TA_MIXER_LINE_CD, 0xffffffffu);
    CHECK(host_music_open() == 1, "open");
    CHECK(host_music_play_tracks(2, 3) == 1, "play");
    for (i = 0; i < 200; i++) {
        pull(a + 2 * BLOCK * i);
    }
    CHECK(host_music_play_tracks(2, 3) == 1, "play again");
    for (i = 0; i < 100; i++) {
        pull(b + 2 * BLOCK * i);
    }
    /* Sound::PauseCdAudio() */
    CHECK(host_music_pause() == 1 && host_music_playing() == 0, "pause");
    position = host_music_position();
    CHECK(abs(position - 3600000 - 100 * BLOCK * 1000 / 44100) <= 1, "position %d", position);
    block(out);
    CHECK(loudest(out + 2 * 128, 2 * (BLOCK - 128)) == 0, "a pause is silent");
    for (i = 0; i < 20; i++) {
        block(out);
        CHECK(loudest(out, 2 * BLOCK) == 0, "a pause is silent");
    }
    CHECK(host_music_position() == position, "the position waits");
    CHECK(host_music_play_range(host_music_position(), host_music_track_start(3)) == 1, "resume");
    CHECK(host_music_playing() == 1, "playing after the pause");
    for (i = 100; i < 200; i++) {
        pull(b + 2 * BLOCK * i);
    }
    /* The first block after the start and after the pause has the volume coming up. */
    for (i = 0; i < 2 * BLOCK * 200; i++) {
        if (i / (2 * BLOCK) != 0 && i / (2 * BLOCK) != 100) {
            wrong += a[i] != b[i];
        }
    }
    CHECK(wrong == 0, "a pause loses nothing: %d samples differ", wrong);

    /* Tracks 16 and 17 are asked for with no end: 16 runs on into 17. */
    atomic_store(&g_events, 0);
    CHECK(host_music_play_tracks(16, 0) == 1, "play to the end");
    CHECK(host_music_play_range(-1, -1) == 1, "again from here");
    for (frames = 0; pull(out) && frames < 44100 * 60; frames += BLOCK) {
        seen16 += host_music_current_track() == 16;
        seen17 += host_music_current_track() == 17;
    }
    usleep(50000);
    printf("16 and 17: %d and %d blocks\n", seen16, seen17);
    CHECK(abs(seen16 - 4 * 44100 / BLOCK) < 12 && abs(seen17 - 5 * 44100 / BLOCK) < 12, "both tracks");
    CHECK(atomic_load(&g_events) == 1, "one event for both: %d", atomic_load(&g_events));

    CHECK(host_music_play_tracks(18, 0) == 1 && host_music_current_track() == 2, "after the last comes the first");
    /* A start in the middle of a file. */
    CHECK(host_music_play_range(host_music_track_start(16) + 3000, host_music_track_start(17)) == 1, "from the middle");
    printf("from 3 s of 4 s: %.2f s\n", (frames = run_out()) / 44100.0);
    CHECK(frames < 44100 * 2.3, "it starts in the middle");

    /* The game's fade, and a stop. */
    CHECK(host_music_play_tracks(2, 3) == 1, "play");
    for (i = 0; i < 20; i++) {
        pull(out);
    }
    atomic_store(&g_events, 0);
    CHECK(host_music_stop() == 1 && host_music_playing() == 0, "stop");
    block(out);
    CHECK(loudest(out + 2 * 128, 2 * (BLOCK - 128)) == 0, "silent");
    host_music_close();
    CHECK(host_music_playing() == -1 && host_music_play_tracks(2, 3) == 0, "closed");
    CHECK(host_music_open() == 1 && host_music_play_tracks(2, 3) == 1 && pull(out) == 1, "open again");
    CHECK(atomic_load(&g_events) == 0, "no event for a stop");
}

static atomic_int g_device_stop;
static atomic_uint g_worst_us;

/* A real device's pace: a block each 11.6 ms. */
static void *device(void *unused)
{
    struct timespec next;
    short out[2 * BLOCK];

    clock_gettime(CLOCK_MONOTONIC, &next);
    while (!atomic_load(&g_device_stop)) {
        struct timespec a, b;
        unsigned us;

        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &a);
        block(out);
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &b);
        us = (unsigned)((b.tv_sec - a.tv_sec) * 1000000 + (b.tv_nsec - a.tv_nsec) / 1000);
        if (us > atomic_load(&g_worst_us)) {
            atomic_store(&g_worst_us, us);
        }
        next.tv_nsec += 11609977;
        if (next.tv_nsec >= 1000000000) {
            next.tv_nsec -= 1000000000;
            next.tv_sec++;
        }
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL);
    }
    (void)unused;
    return NULL;
}

/* Orders at random for 8 s, some only microseconds apart, on a card that stalls. Then out with the music on. */
static void test_storm(void)
{
    struct timespec start, now;
    pthread_t thread;
    unsigned worst = 0, orders = 0;

    srand(1);
    CHECK(host_music_open() == 1, "open");
    atomic_store(&g_slow_every, 5);
    atomic_store(&g_slow_ms, 150);
    pthread_create(&thread, NULL, device, NULL);
    clock_gettime(CLOCK_MONOTONIC, &start);
    do {
        struct timespec a, b;
        unsigned us;

        clock_gettime(CLOCK_MONOTONIC, &a);
        switch (rand() % 8) {
        case 0: host_music_stop(); break;
        case 1: host_music_pause(); break;
        case 2: host_music_play_range(host_music_position(), host_music_track_start(host_music_current_track() + 1)); break;
        case 3: host_music_play_range(-1, -1); break;
        case 4: host_music_close(); host_music_open(); break;
        default: host_music_play_tracks(2 + rand() % 17, 0); break;
        }
        clock_gettime(CLOCK_MONOTONIC, &b);
        us = (unsigned)((b.tv_sec - a.tv_sec) * 1000000 + (b.tv_nsec - a.tv_nsec) / 1000);
        worst = us > worst ? us : worst;
        orders++;
        usleep(rand() % 4 == 0 ? (useconds_t)(rand() % 300000) : (useconds_t)(rand() % 300));
        clock_gettime(CLOCK_MONOTONIC, &now);
    } while (now.tv_sec - start.tv_sec < 8);
    host_music_play_tracks(2, 3);
    usleep(300000);
    CHECK(host_music_playing() == 1, "plays after all that");
    clock_gettime(CLOCK_MONOTONIC, &start);
    ta_music_shutdown();
    clock_gettime(CLOCK_MONOTONIC, &now);
    printf("%u orders, the longest took %u us; the end took %ld ms\n", orders, worst,
           (long)((now.tv_sec - start.tv_sec) * 1000 + (now.tv_nsec - start.tv_nsec) / 1000000));
    CHECK(worst < 100000, "an order never waits for the card (150 ms a read)");
    CHECK(host_music_open() == 0 && host_music_play_tracks(2, 3) == 0, "nothing after the end");
    ta_music_shutdown();
    usleep(50000);
    atomic_store(&g_device_stop, 1);
    pthread_join(thread, NULL);
}

/* 12 s at the real pace while each 12th read (4.9 s of music at 320 kbit/s) takes 900 ms. */
static void test_slow(void)
{
    struct ta_music_stats s;
    pthread_t thread;

    atomic_store(&g_slow_every, 12);
    atomic_store(&g_slow_ms, 900);
    CHECK(host_music_open() == 1 && host_music_play_tracks(2, 3) == 1, "play");
    pthread_create(&thread, NULL, device, NULL);
    sleep(12);
    CHECK(ta_music_stats_get(&s) == 1, "stats");
    printf("slow card: %u gaps, %u pieces, %u us a piece, longest %u us; the output's worst block took %u us\n", s.gaps,
           s.decoded, s.decode_us, s.longest_us, atomic_load(&g_worst_us));
    CHECK(s.longest_us > 800000, "the card was slow");
    CHECK(s.gaps == 0, "no gap");
    atomic_store(&g_device_stop, 1);
    pthread_join(thread, NULL);
}

int main(int argc, char **argv)
{
    const char *test = argc > 1 ? argv[1] : "";

    g_data = argc > 2 ? argv[2] : "/nonexistent";
    if (argc > 3) {
        g_out = fopen(argv[3], "wb");
    }
    ta_mixer_init(44100);
    if (strcmp(test, "none") == 0) {
        test_none();
    } else if (strcmp(test, "case") == 0) {
        test_case();
    } else if (strncmp(test, "whole", 5) == 0) {
        test_whole(atoi(test + 5));
    } else if (strcmp(test, "rates") == 0) {
        test_rates();
    } else if (strcmp(test, "broken") == 0) {
        test_broken();
    } else if (strcmp(test, "orders") == 0) {
        test_orders();
    } else if (strcmp(test, "storm") == 0) {
        test_storm();
    } else if (strcmp(test, "slow") == 0) {
        test_slow();
    } else {
        printf("no such test: %s\n", test);
        return 2;
    }
    ta_music_shutdown();
    if (g_out != NULL) {
        fclose(g_out);
    }
    printf("%s: %d checks, %d failed\n", test, g_checks, g_failed);
    return g_failed != 0;
}
