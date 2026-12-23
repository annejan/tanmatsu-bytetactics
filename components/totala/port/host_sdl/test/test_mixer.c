/* SPDX-License-Identifier: MIT */
/*
 * Test of port/host_audio without a device: the test is the device and
 * calls ta_mixer_render() itself, so every number is exact and repeatable.
 * The buffers are driven through interfaces/host.h as the game drives them.
 *
 * Links: ta_mixer.c ta_host_sound.c ta_music_none.c stand_ins.c (no SDL).
 */
#include "../../../btm/interfaces/host.h"

#include "../../host_audio/ta_mixer.h"

#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define OUT_RATE 44100
#define PI 3.14159265358979323846

static int g_checks;
static int g_failed;
static int g_device_opens;
static int g_device_open;
static unsigned g_posted;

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

/* ---- The platform's side, played by the test ----------------------------- */

int ta_audio_device_open(void)
{
    g_device_opens++;
    g_device_open = 1;
    ta_mixer_init(OUT_RATE);
    return 1;
}

void ta_audio_device_close(void)
{
    g_device_open = 0;
}

void ta_event_post(unsigned type, unsigned a, unsigned b)
{
    (void)type;
    (void)a;
    (void)b;
    g_posted++;
}

/* ---- Helpers -------------------------------------------------------------- */

/* Renders in blocks of 1024 frames, as the SDL device asks. */
static void render(short *out, int frames)
{
    while (frames > 0) {
        int n = frames < 1024 ? frames : 1024;

        ta_mixer_render(out, n);
        out += 2 * n;
        frames -= n;
    }
}

/* Amplitude of one frequency in a channel (0 left, 1 right) of n frames. */
static double amplitude(const short *out, int n, int channel, double hz)
{
    double s = 0.0, c = 0.0;
    int i;

    for (i = 0; i < n; i++) {
        double w = 2.0 * PI * hz * i / OUT_RATE;

        s += out[2 * i + channel] * sin(w);
        c += out[2 * i + channel] * cos(w);
    }
    return 2.0 * sqrt(s * s + c * c) / n;
}

static double rms(const short *out, int n, int channel)
{
    double sum = 0.0;
    int i;

    for (i = 0; i < n; i++) {
        sum += (double)out[2 * i + channel] * out[2 * i + channel];
    }
    return sqrt(sum / n);
}

static int all_zero(const short *out, int n)
{
    int i;

    for (i = 0; i < 2 * n; i++) {
        if (out[i] != 0) {
            return 0;
        }
    }
    return 1;
}

static void fill_u8_sine(void *buffer, unsigned bytes, double hz, int rate, int level)
{
    void *data = NULL;
    unsigned size = 0;
    unsigned i;

    CHECK(host_sound_buffer_lock(buffer, 0, bytes, &data, &size) == 1 && size == bytes, "lock %u", size);
    for (i = 0; i < size; i++) {
        ((unsigned char *)data)[i] = (unsigned char)(128 + lrint(level * sin(2.0 * PI * hz * i / rate)));
    }
    CHECK(host_sound_buffer_unlock(buffer, data, size) == 1, "unlock");
}

static short g_out[2 * OUT_RATE * 2];

/* ---- The tests ------------------------------------------------------------ */

/* The effect format: 11025 Hz, 8-bit, mono. A 440 Hz tone at the game's effect volume. */
static void test_tone(void)
{
    const unsigned bytes = 11025; /* one second */
    const double level = 100 * 256 * pow(10.0, -585 / 2000.0);
    void *tone;
    unsigned play = 99, write = 99;
    double a, r;
    int error = 0;
    int i, differ;

    CHECK(host_sound_buffer_create(bytes, 11025, 8, 1, 0) == NULL, "a buffer before host_sound_open");
    CHECK(host_sound_open(NULL, 22050, 16, 2, &error) != NULL, "open, error %d", error);
    CHECK(g_device_opens == 1 && g_device_open, "device opened %d times", g_device_opens);
    tone = host_sound_buffer_create(bytes, 11025, 8, 1, 0);
    CHECK(tone != NULL, "create");
    fill_u8_sine(tone, bytes, 440.0, 11025, 100);
    CHECK(host_sound_buffer_set_volume(tone, -585) == 1, "volume");
    CHECK(host_sound_buffer_status(tone) == 0, "status before play");
    CHECK(host_sound_buffer_position(tone, &play, &write) == 1 && play == 0 && write == 0, "position %u %u", play, write);

    /* Not playing: silence. */
    render(g_out, 1024);
    CHECK(all_zero(g_out, 1024), "silence before play");

    CHECK(host_sound_buffer_play(tone, 0) == 1, "play");
    CHECK(host_sound_buffer_status(tone) == HOST_SOUND_PLAYING, "status %d", host_sound_buffer_status(tone));
    /* 4410 frames are 0.1 s: 44 whole periods of 440 Hz. */
    render(g_out, 4410);
    a = amplitude(g_out, 4410, 0, 440.0);
    r = rms(g_out, 4410, 0) * sqrt(2.0);
    printf("tone: 440 Hz amplitude %.0f (ideal %.0f), all frequencies %.0f\n", a, level, r);
    /* Linear interpolation from 11025 Hz costs 0.5 % at 440 Hz. */
    CHECK(a > level * 0.98 && a < level * 1.005, "level %.0f, want %.0f", a, level);
    CHECK(r > a * 0.995 && r < a * 1.02, "other frequencies in the output: %.0f against %.0f", r, a);
    for (i = 0, differ = 0; i < 4410; i++) {
        differ += g_out[2 * i] != g_out[2 * i + 1];
    }
    CHECK(differ == 0, "mono is the same left and right: %d frames differ", differ);
    CHECK(amplitude(g_out, 4410, 0, 880.0) < level * 0.01, "880 Hz %.0f", amplitude(g_out, 4410, 0, 880.0));

    /* 4410 output frames read 1102.5 source frames. */
    CHECK(host_sound_buffer_position(tone, &play, &write) == 1, "position");
    printf("tone: after 4410 frames play %u write %u\n", play, write);
    CHECK(play == 1102, "play cursor %u", play);
    CHECK(write > play && write <= play + 1024 / 4 + 2, "write cursor %u", write);

    /* To the end: 44100 output frames in all. */
    render(g_out, 30000);
    CHECK(host_sound_buffer_status(tone) == HOST_SOUND_PLAYING, "still playing at 34410 frames");
    CHECK(host_sound_buffer_position(tone, &play, NULL) == 1 && play == (4410 + 30000) / 4, "play cursor %u", play);
    render(g_out, 9690 + 16);
    CHECK(host_sound_buffer_status(tone) == 0, "status at the end %d", host_sound_buffer_status(tone));
    CHECK(host_sound_buffer_position(tone, &play, &write) == 1 && play == 0 && write == 0, "position at the end %u %u", play, write);
    CHECK(all_zero(g_out + 2 * 9690, 16), "silence after the end");
    CHECK(rms(g_out, 9600, 0) > level * 0.6, "sound up to the end");

    /* A second play starts at the start. */
    CHECK(host_sound_buffer_play(tone, 0) == 1, "play again");
    render(g_out, 4410);
    CHECK(fabs(amplitude(g_out, 4410, 0, 440.0) - a) < 2.0, "second play level");
    CHECK(host_sound_buffer_stop(tone) == 1 && host_sound_buffer_status(tone) == 0, "stop");
    CHECK(host_sound_buffer_position(tone, &play, &write) == 1 && play == 1102 && write == 1102, "stop keeps the position %u %u", play, write);
    render(g_out, 512);
    CHECK(all_zero(g_out, 512), "silence after stop");

    /* Position and volume limits. */
    CHECK(host_sound_buffer_set_position(tone, 5000) == 1, "set position");
    CHECK(host_sound_buffer_position(tone, &play, NULL) == 1 && play == 5000, "position %u", play);
    CHECK(host_sound_buffer_set_position(tone, bytes) == 0, "position past the end");
    CHECK(host_sound_buffer_set_volume(tone, 1) == 0, "volume above 0");
    CHECK(host_sound_buffer_set_volume(tone, -10001) == 0, "volume below -10000");
    CHECK(host_sound_buffer_set_volume(tone, -10000) == 1, "volume -10000");
    CHECK(host_sound_buffer_set_position(tone, 0) == 1 && host_sound_buffer_play(tone, 0) == 1, "play silent");
    render(g_out, 1024);
    CHECK(all_zero(g_out, 1024), "-10000 is silent");
    CHECK(host_sound_buffer_status(tone) == HOST_SOUND_PLAYING, "a silent buffer still plays");
    host_sound_buffer_stop(tone);
    host_sound_buffer_free(tone);
}

/* Duplicates share the bytes and play on their own. Two at full level clip. */
static void test_duplicate_and_clip(void)
{
    static short one[2 * 4410];
    const unsigned bytes = 11025;
    void *a = host_sound_buffer_create(bytes, 11025, 8, 1, 0);
    void *b;
    void *data = NULL;
    unsigned size = 0, play = 9;
    int i, clipped = 0, wrong = 0;

    fill_u8_sine(a, bytes, 440.0, 11025, 100);
    CHECK(host_sound_buffer_set_volume(a, 0) == 1, "volume");
    host_sound_buffer_play(a, 0);
    render(one, 4410);
    host_sound_buffer_stop(a);
    host_sound_buffer_set_position(a, 0);

    b = host_sound_buffer_duplicate(a);
    CHECK(b != NULL && b != a, "duplicate");
    CHECK(host_sound_buffer_status(b) == 0, "a duplicate starts stopped");
    CHECK(host_sound_buffer_position(b, &play, NULL) == 1 && play == 0, "a duplicate starts at 0");
    host_sound_buffer_play(a, 0);
    host_sound_buffer_play(b, 0);
    render(g_out, 4410);
    for (i = 0; i < 2 * 4410; i++) {
        int want = 2 * one[i];

        if (want > 32767) {
            want = 32767;
            clipped++;
        } else if (want < -32768) {
            want = -32768;
            clipped++;
        }
        if (g_out[i] != want) {
            wrong++;
        }
    }
    printf("clip: %d of %d samples at the limit, %d wrong\n", clipped, 2 * 4410, wrong);
    CHECK(wrong == 0, "two voices are the sum, clipped: %d wrong", wrong);
    CHECK(clipped > 1000, "the sum reached the limit %d times", clipped);

    /* Own position and status. */
    host_sound_buffer_stop(a);
    render(g_out, 441);
    CHECK(host_sound_buffer_position(a, &play, NULL) == 1 && play == 1102, "stopped original at %u", play);
    CHECK(host_sound_buffer_position(b, &play, NULL) == 1 && play == 1212, "duplicate went on to %u", play);

    /* The bytes are shared: silence written through one is silence in the other. */
    CHECK(host_sound_buffer_lock(a, 0, bytes, &data, &size) == 1, "lock");
    memset(data, 0x80, size);
    host_sound_buffer_unlock(a, data, size);
    render(g_out, 441);
    CHECK(all_zero(g_out, 441), "the duplicate plays the new bytes");

    /* The original can go first. */
    host_sound_buffer_free(a);
    render(g_out, 441);
    CHECK(host_sound_buffer_status(b) == HOST_SOUND_PLAYING, "the duplicate outlives the original");
    host_sound_buffer_free(b);
}

/* 44100 Hz 16-bit stereo comes out bit for bit. The wave line scales it. */
static void test_stereo_and_lines(void)
{
    enum { FRAMES = 3000 };
    static short src[2 * FRAMES];
    void *buffer = host_sound_buffer_create(sizeof(src), 44100, 16, 2, 0);
    void *data = NULL;
    unsigned size = 0, volume = 0;
    const unsigned game = 27u << 10; /* the game's default effects volume */
    int i, wrong;

    for (i = 0; i < FRAMES; i++) {
        src[2 * i] = (short)(i * 21 - 31000);
        src[2 * i + 1] = (short)(30000 - i * 17);
    }
    src[0] = -32768;
    src[1] = 32767;
    CHECK(host_sound_buffer_lock(buffer, 0, sizeof(src), &data, &size) == 1 && size == sizeof(src), "lock");
    memcpy(data, src, sizeof(src));
    host_sound_buffer_unlock(buffer, data, size);

    host_sound_buffer_play(buffer, 0);
    render(g_out, FRAMES);
    CHECK(memcmp(g_out, src, sizeof(src)) == 0, "44100 Hz stereo at volume 0 is unchanged");

    CHECK(host_mixer_wave_count() == 1 && host_mixer_cd_device() == 0, "one wave device, CD line 0");
    CHECK(host_mixer_get(HOST_MIXER_WAVE, 0, &volume) == 1 && volume == 0xffffffffu, "wave line starts full: %08x", volume);
    CHECK(host_mixer_set(HOST_MIXER_WAVE, 0, (game << 16) | game) == 1, "set the wave line");
    CHECK(host_mixer_get(HOST_MIXER_WAVE, 0, &volume) == 1 && volume == ((game << 16) | game), "the wave line keeps its value: %08x", volume);
    host_sound_buffer_play(buffer, 0);
    render(g_out, FRAMES);
    for (i = 0, wrong = 0; i < 2 * FRAMES; i++) {
        if (g_out[i] != (short)((src[i] * (int)game) >> 16)) {
            wrong++;
        }
    }
    CHECK(wrong == 0, "wave line 27648 of 65535 scales the output: %d wrong", wrong);

    /* Left and right apart: left in the low word. */
    host_mixer_set(HOST_MIXER_WAVE, 0, 0x0000ffffu);
    host_sound_buffer_play(buffer, 0);
    render(g_out, FRAMES);
    for (i = 0, wrong = 0; i < FRAMES; i++) {
        if (g_out[2 * i] != src[2 * i] || g_out[2 * i + 1] != 0) {
            wrong++;
        }
    }
    CHECK(wrong == 0, "left full, right off: %d wrong", wrong);

    /* The CD line is kept, and does not touch effects. */
    host_mixer_set(HOST_MIXER_WAVE, 0, 0xffffffffu);
    CHECK(host_mixer_set(HOST_MIXER_CD, 0, 0x12345678u) == 1, "set the CD line");
    CHECK(host_mixer_get(HOST_MIXER_CD, 0, &volume) == 1 && volume == 0x12345678u, "the CD line keeps its value");
    host_sound_buffer_play(buffer, 0);
    render(g_out, FRAMES);
    CHECK(memcmp(g_out, src, sizeof(src)) == 0, "the CD line does not scale effects");
    CHECK(host_mixer_set(HOST_MIXER_WAVE, 1, 0) == 0 && host_mixer_get(HOST_MIXER_CD, 3, &volume) == 0, "no second device");
    CHECK(host_mixer_set(7, 0, 0) == 0, "no third line");
    host_sound_buffer_free(buffer);

    /* A music buffer (for the later player) goes through the CD line. */
    {
        ta_buffer *music = ta_mixer_buffer_create(sizeof(src), 44100, 16, 2, TA_MIXER_MUSIC);
        void *p1 = NULL;
        unsigned n1 = 0;

        ta_mixer_buffer_lock(music, 0, sizeof(src), &p1, &n1, NULL, NULL);
        memcpy(p1, src, sizeof(src));
        host_mixer_set(HOST_MIXER_CD, 0, 0x80008000u);
        ta_mixer_buffer_play(music, 0);
        render(g_out, FRAMES);
        for (i = 0, wrong = 0; i < 2 * FRAMES; i++) {
            if (g_out[i] != (short)((src[i] * 0x8001) >> 16)) {
                wrong++;
            }
        }
        CHECK(wrong == 0, "the CD line scales music: %d wrong", wrong);
        ta_mixer_buffer_free(music);
        host_mixer_set(HOST_MIXER_CD, 0, 0xffffffffu);
    }
}

/* The game's stream: 2 seconds, looping, refilled a half at a time by polling the play cursor. */
static void test_stream(void)
{
    enum { RATE = 22050, HALF = RATE * 2, SECONDS = 7 }; /* HALF bytes = one second of 16-bit mono */
    const unsigned bytes = 2 * HALF;
    static short out[2 * OUT_RATE * SECONDS];
    void *stream = host_sound_buffer_create(bytes, RATE, 16, 1, 0);
    unsigned long long written = 0; /* samples made so far */
    unsigned play = 0, write = 0, last_play = 0;
    int next_half = 0;
    int step, i, wraps = 0, refills = 0, max_jump = 0;
    double a;

    CHECK(stream != NULL, "create");
    /* The first half before the start, as the game does. */
    for (step = 0; step < 10 * SECONDS; step++) {
        int filled_half = -1;

        if (step == 0) {
            filled_half = 0;
        } else {
            CHECK(host_sound_buffer_position(stream, &play, &write) == 1, "position");
            if (play < last_play) {
                wraps++;
            }
            CHECK(play < bytes && write < bytes && (play & 1) == 0, "cursors %u %u", play, write);
            CHECK(((play + bytes - last_play) % bytes) == 4410, "0.1 s is 4410 bytes: %u after %u", play, last_play);
            CHECK(((write + bytes - play) % bytes) > 0 && ((write + bytes - play) % bytes) <= 1024, "write is just ahead: %u %u", play, write);
            last_play = play;
            /* The cursor is in one half: fill the other when it is the next one due. */
            if ((int)(play / HALF) != next_half) {
                filled_half = next_half;
            }
        }
        if (filled_half >= 0) {
            void *data = NULL;
            unsigned size = 0;
            short *s;

            CHECK(host_sound_buffer_lock(stream, (unsigned)filled_half * HALF, HALF, &data, &size) == 1 && size == HALF, "lock half");
            s = data;
            for (i = 0; i < HALF / 2; i++) {
                s[i] = (short)lrint(8000.0 * sin(2.0 * PI * 1000.0 * (double)(written + (unsigned)i) / RATE));
            }
            written += HALF / 2;
            host_sound_buffer_unlock(stream, data, size);
            next_half ^= 1;
            refills++;
        }
        if (step == 0) {
            CHECK(host_sound_buffer_play(stream, 1) == 1, "play looping");
            CHECK(host_sound_buffer_status(stream) == (HOST_SOUND_PLAYING | HOST_SOUND_LOOPING), "status %d", host_sound_buffer_status(stream));
        }
        /* 100 ms of output between two polls. */
        render(out + 2 * 4410 * step, 4410);
    }
    a = amplitude(out, OUT_RATE * SECONDS, 0, 1000.0);
    for (i = 1; i < OUT_RATE * SECONDS; i++) {
        int jump = abs(out[2 * i] - out[2 * i - 2]);

        if (jump > max_jump) {
            max_jump = jump;
        }
    }
    printf("stream: %d refills, %d wraps, 1000 Hz amplitude %.0f over %d s, largest step %d\n", refills, wraps, a, SECONDS, max_jump);
    CHECK(wraps == 3, "the play cursor wrapped %d times in 7 s", wraps);
    CHECK(refills == 8, "%d refills", refills);
    /* One unbroken sine: a late or wrong refill would lower this and make a jump. */
    CHECK(a > 8000 * 0.985 && a < 8000 * 1.001, "level %.0f", a);
    CHECK(max_jump < 1200, "a jump of %d in the output", max_jump);
    CHECK(host_sound_buffer_status(stream) == (HOST_SOUND_PLAYING | HOST_SOUND_LOOPING), "still looping");

    /* A lock across the end. The host interface gives the first part; the mixer's own call gives both. */
    {
        void *p1 = NULL, *p2 = NULL, *base = NULL;
        unsigned n1 = 0, n2 = 0, n0 = 0;

        CHECK(host_sound_buffer_lock(stream, 0, 16, &base, &n0) == 1 && n0 == 16, "lock at 0");
        CHECK(host_sound_buffer_lock(stream, bytes - 100, 300, &p1, &n1) == 1 && n1 == 100, "host lock at the wrap gives %u", n1);
        CHECK((unsigned char *)p1 == (unsigned char *)base + bytes - 100, "first part pointer");
        CHECK(ta_mixer_buffer_lock(stream, bytes - 100, 300, &p1, &n1, &p2, &n2) == 1 && n1 == 100 && n2 == 200 && p2 == base,
              "two parts: %u and %u", n1, n2);
        CHECK(ta_mixer_buffer_lock(stream, 100, 50, &p1, &n1, &p2, &n2) == 1 && n1 == 50 && n2 == 0 && p2 == NULL, "one part: %u and %u", n1, n2);
        CHECK(host_sound_buffer_lock(stream, bytes, 4, &p1, &n1) == 0, "lock past the end");
        CHECK(host_sound_buffer_lock(stream, 0, bytes + 1, &p1, &n1) == 0, "lock of more than the buffer");
    }
    host_sound_buffer_stop(stream);
    host_sound_buffer_free(stream);
}

/* The other speech formats and a 3D buffer. */
static void test_formats_and_space(void)
{
    static const struct {
        int rate, bits, channels;
    } formats[] = { { 22050, 16, 1 }, { 44100, 16, 2 }, { 11025, 8, 1 }, { 22050, 8, 2 }, { 8000, 16, 1 }, { 48000, 16, 2 } };
    float right[3] = { 10.0f, 0.0f, 0.0f };
    float ahead[3] = { 0.0f, 0.0f, 10.0f };
    float near[3] = { 0.0f, 0.0f, 0.5f };
    unsigned f;
    void *buffer;
    double l, r, full;

    for (f = 0; f < sizeof(formats) / sizeof(formats[0]); f++) {
        int rate = formats[f].rate, bits = formats[f].bits, channels = formats[f].channels;
        unsigned frames = (unsigned)rate / 2;
        unsigned bytes = frames * (unsigned)(bits / 8 * channels);
        void *data = NULL;
        unsigned size = 0, i;
        double want = bits == 8 ? 100 * 256 : 20000;

        buffer = host_sound_buffer_create(bytes, rate, bits, channels, 0);
        CHECK(buffer != NULL, "create %d/%d/%d", rate, bits, channels);
        host_sound_buffer_lock(buffer, 0, bytes, &data, &size);
        for (i = 0; i < frames; i++) {
            double s = sin(2.0 * PI * 440.0 * i / rate);
            int c;

            for (c = 0; c < channels; c++) {
                /* The right channel of a stereo buffer at half level. */
                double v = c == 0 ? s : s * 0.5;

                if (bits == 8) {
                    ((unsigned char *)data)[i * (unsigned)channels + (unsigned)c] = (unsigned char)(128 + lrint(100 * v));
                } else {
                    ((short *)data)[i * (unsigned)channels + (unsigned)c] = (short)lrint(20000 * v);
                }
            }
        }
        host_sound_buffer_unlock(buffer, data, size);
        host_sound_buffer_play(buffer, 0);
        render(g_out, 4410);
        l = amplitude(g_out, 4410, 0, 440.0);
        r = amplitude(g_out, 4410, 1, 440.0);
        printf("format %5d Hz %2d-bit %d ch: left %.0f right %.0f (ideal %.0f)\n", rate, bits, channels, l, r, want);
        CHECK(l > want * 0.975 && l < want * 1.005, "left level %.0f", l);
        CHECK(channels == 1 ? fabs(r - l) < 1.0 : fabs(r - l * 0.5) < want * 0.01, "right level %.0f", r);
        render(g_out, OUT_RATE / 2 - 4410 + 64);
        CHECK(host_sound_buffer_status(buffer) == 0, "%d Hz: half a second ends after half a second", rate);
        host_sound_buffer_free(buffer);
    }
    CHECK(host_sound_buffer_create(1000, 11025, 24, 1, 0) == NULL, "24-bit is refused");
    CHECK(host_sound_buffer_create(0, 11025, 8, 1, 0) == NULL, "0 bytes is refused");

    /* 3D: a constant level makes the factors easy to read. */
    buffer = host_sound_buffer_create(22050, 22050, 8, 1, HOST_SOUND_3D);
    {
        void *data = NULL;
        unsigned size = 0;

        host_sound_buffer_lock(buffer, 0, 22050, &data, &size);
        memset(data, 228, size);
        host_sound_buffer_unlock(buffer, data, size);
    }
    host_sound_buffer_play(buffer, 1);
    render(g_out, 64);
    full = g_out[0];
    CHECK(full == 25600 && g_out[1] == 25600, "unplaced: %d %d", g_out[0], g_out[1]);
    CHECK(host_sound_buffer_place(buffer, near, 1.0f, 100.0f) == 1, "place");
    render(g_out, 64);
    CHECK(g_out[0] == 25600 && g_out[1] == 25600, "inside the minimum distance: %d %d", g_out[0], g_out[1]);
    host_sound_buffer_place(buffer, ahead, 1.0f, 100.0f);
    render(g_out, 64);
    printf("3D: 10 units ahead %d %d", g_out[0], g_out[1]);
    CHECK(abs(g_out[0] - 2560) <= 2 && g_out[0] == g_out[1], "ahead at 10 times the minimum distance: %d %d", g_out[0], g_out[1]);
    host_sound_buffer_place(buffer, right, 1.0f, 100.0f);
    render(g_out, 64);
    printf(", 10 units to the right %d %d\n", g_out[0], g_out[1]);
    CHECK(abs(g_out[1] - 2560) <= 2 && abs(g_out[0] - 768) <= 2, "to the right: %d %d", g_out[0], g_out[1]);
    host_sound_buffer_place(buffer, right, 1.0f, 5.0f);
    render(g_out, 64);
    CHECK(abs(g_out[1] - 5120) <= 2, "no quieter beyond the maximum distance: %d", g_out[1]);
    host_sound_buffer_place(buffer, NULL, 0.0f, 0.0f);
    render(g_out, 64);
    CHECK(g_out[0] == 25600 && g_out[1] == 25600, "placed nowhere: %d %d", g_out[0], g_out[1]);
    host_sound_buffer_free(buffer);

    buffer = host_sound_buffer_create(100, 22050, 8, 1, 0);
    CHECK(host_sound_buffer_place(buffer, right, 1.0f, 100.0f) == 0, "a buffer without the 3D flag is not placed");
    host_sound_buffer_free(buffer);
}

static void put32(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
}

/* host_sound_wav_play: a RIFF image, played without a buffer of the game's. */
static void test_wav(void)
{
    enum { FRAMES = 2205 }; /* 0.1 s at 22050 Hz */
    static unsigned char wav[44 + 12 + 2 * FRAMES];
    unsigned char *p = wav;
    struct ta_mixer_stats stats;
    int i;

    memcpy(p, "RIFF", 4);
    put32(p + 4, sizeof(wav) - 8);
    memcpy(p + 8, "WAVE", 4);
    /* A chunk to skip, of odd length with its pad byte. */
    memcpy(p + 12, "LIST", 4);
    put32(p + 16, 3);
    p += 12 + 8 + 4;
    memcpy(p, "fmt ", 4);
    put32(p + 4, 16);
    p[8] = 1;                       /* PCM */
    p[10] = 1;                      /* mono */
    put32(p + 12, 22050);
    put32(p + 16, 44100);
    p[20] = 2;
    p[22] = 16;
    memcpy(p + 24, "data", 4);
    put32(p + 28, 2 * FRAMES);
    for (i = 0; i < FRAMES; i++) {
        short s = (short)lrint(10000.0 * sin(2.0 * PI * 500.0 * i / 22050));

        p[32 + 2 * i] = (unsigned char)s;
        p[33 + 2 * i] = (unsigned char)(s >> 8);
    }

    CHECK(host_sound_wav_play("not a wave file at all", 0) == 0, "a bad image is refused");
    CHECK(host_sound_wav_play(wav, 0) == 1, "play");
    memset(wav + 100, 0, 1000); /* the game may free its image at once */
    render(g_out, 2205);
    CHECK(amplitude(g_out, 2205, 0, 500.0) > 9000, "the wave is heard: %.0f", amplitude(g_out, 2205, 0, 500.0));
    CHECK(host_sound_wav_play(wav, HOST_WAV_KEEP) == 0, "KEEP while one plays");
    render(g_out, 4410);
    CHECK(all_zero(g_out + 2 * 2205 + 64, 2000), "it ends by itself");
    CHECK(host_sound_wav_play(wav, HOST_WAV_KEEP) == 1, "KEEP when none plays");
    CHECK(host_sound_wav_play(wav, HOST_WAV_LOOP) == 1, "a new wave replaces the old");
    render(g_out, 3 * 4410);
    CHECK(rms(g_out + 2 * 2 * 4410, 4410, 0) > 1000, "LOOP goes on");
    ta_mixer_stats_get(&stats);
    CHECK(stats.active_voices == 1, "%d voices", stats.active_voices);
    host_sound_wav_stop();
    render(g_out, 512);
    CHECK(all_zero(g_out, 512), "stopped");
    ta_mixer_stats_get(&stats);
    CHECK(stats.active_voices == 0 && stats.buffers == 0, "%d voices, %d buffers left", stats.active_voices, stats.buffers);
    host_sound_wav_stop();
}

static void test_close_and_reopen(void)
{
    void *buffer = host_sound_buffer_create(11025, 11025, 8, 1, 0);
    int error = 0;

    fill_u8_sine(buffer, 11025, 440.0, 11025, 100);
    host_sound_buffer_play(buffer, 1);
    CHECK(host_sound_native() == NULL, "no native device object");
    host_sound_close();
    CHECK(!g_device_open, "the device is closed");
    CHECK(host_sound_buffer_status(buffer) == 0, "close stops the buffers");
    CHECK(host_sound_buffer_create(100, 11025, 8, 1, 0) == NULL, "no buffer after close");
    host_sound_close();
    host_sound_buffer_free(buffer);
    CHECK(host_sound_open(NULL, 22050, 16, 2, &error) != NULL && g_device_open, "open again");
    buffer = host_sound_buffer_create(100, 11025, 8, 1, 0);
    CHECK(buffer != NULL, "a buffer after the second open");
    host_sound_buffer_free(buffer);
    host_sound_buffer_free(NULL);
    CHECK(host_sound_buffer_status(NULL) == -1 && host_sound_buffer_play(NULL, 0) == 0, "NULL handle");
}

/* The game on a machine without a CD drive. */
static void test_music(void)
{
    CHECK(host_music_open() == 0, "open");
    CHECK(host_music_stop() == 0 && host_music_pause() == 0, "stop, pause");
    CHECK(host_music_playing() == -1, "playing");
    CHECK(host_music_track_count() == -1, "track count");
    CHECK(host_music_track_is_audio(1) == -1 && host_music_track_length(1) == -1 && host_music_track_start(1) == -1, "track");
    CHECK(host_music_current_track() == -1 && host_music_position() == -1, "position");
    CHECK(host_music_play_tracks(2, 3) == 0 && host_music_play_range(0, 1000) == 0, "play");
    CHECK(host_music_disc_serial() == 0, "serial");
    CHECK(host_music_find_cd_player() == NULL, "CD player");
    host_music_close_cd_player(NULL);
    host_music_close();
    CHECK(g_posted == 0, "no music event");
}

static atomic_int g_render_stop;

static void *render_thread(void *unused)
{
    static short out[2 * 1024];

    (void)unused;
    while (!g_render_stop) {
        struct timespec nap = { 0, 200000 };

        ta_mixer_render(out, 1024);
        /* A device waits for its block to play. Without a pause this loop would keep the mixer's lock. */
        nanosleep(&nap, NULL);
    }
    return NULL;
}

/* The device thread renders while the game makes, plays and frees buffers. */
static void test_threads(void)
{
    pthread_t thread;
    struct ta_mixer_stats stats;
    void *keep[8] = { 0 };
    int i;

    g_render_stop = 0;
    pthread_create(&thread, NULL, render_thread, NULL);
    for (i = 0; i < 20000; i++) {
        int slot = i % 8;
        unsigned play, write;

        if (keep[slot] != NULL) {
            host_sound_buffer_free(keep[slot]);
        }
        keep[slot] = (i & 1) && keep[(slot + 7) % 8] != NULL ? host_sound_buffer_duplicate(keep[(slot + 7) % 8])
                                                            : host_sound_buffer_create(64 + (unsigned)(i % 500), 11025, 8, 1, 0);
        host_sound_buffer_set_volume(keep[slot], -(i % 3000));
        host_sound_buffer_play(keep[slot], i & 2);
        host_sound_buffer_position(keep[slot], &play, &write);
        host_sound_buffer_status(keep[slot]);
    }
    for (i = 0; i < 8; i++) {
        host_sound_buffer_free(keep[i]);
    }
    g_render_stop = 1;
    pthread_join(thread, NULL);
    ta_mixer_stats_get(&stats);
    CHECK(stats.buffers == 0 && stats.active_voices == 0, "%d buffers left", stats.buffers);
    printf("threads: 20000 buffers made and freed beside the render thread, %u frames rendered in all\n", stats.frames_lo);
}

/* A device that asks late has run dry: the mixer counts it for the log line. */
static void test_underrun(void)
{
    struct timespec nap = { 0, 150 * 1000000L };
    struct ta_mixer_stats before, after;

    render(g_out, 1024);
    render(g_out, 1024);
    ta_mixer_stats_get(&before);
    nanosleep(&nap, NULL);
    render(g_out, 1024);
    ta_mixer_stats_get(&after);
    CHECK(after.underruns == before.underruns + 1, "underruns %u then %u", before.underruns, after.underruns);
    CHECK(after.frames_lo == before.frames_lo + 1024, "frames counted");
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    test_tone();
    test_duplicate_and_clip();
    test_stereo_and_lines();
    test_stream();
    test_formats_and_space();
    test_wav();
    test_close_and_reopen();
    test_music();
    test_underrun();
    test_threads();
    host_sound_close();
    printf("test_mixer: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed != 0;
}
