/* SPDX-License-Identifier: MIT */
/*
 * Software mixer. See ta_mixer.h.
 *
 * One mutex guards every buffer and the list of buffers. The render call
 * holds it for one block; the game's calls hold it for a few instructions.
 * The bytes of a buffer are read without a copy, so a write through a lock
 * pointer is heard at once.
 */
#include "ta_mixer.h"

#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define BUFFER_MAGIC 0x46424154u /* "TABF" */
#define CHUNK_FRAMES 256
#define FRAC_BITS 14
#define FRAC_ONE (1 << FRAC_BITS)
#define GAIN_ONE 32768

struct ta_data {
    unsigned char *bytes;
    unsigned size;
    int refs;
};

struct ta_buffer {
    unsigned magic;
    struct ta_buffer *next;
    struct ta_buffer *prev;
    struct ta_data *data;
    int rate;
    int bits;
    int channels;
    unsigned flags;
    unsigned align;     /* bytes of one frame */
    unsigned frames;    /* whole frames in the data */
    uint64_t pos;       /* frame index, 32.32 fixed point */
    uint64_t step;      /* source frames for one output frame, 32.32 */
    int playing;
    int looping;
    int volume;         /* 1/100 dB */
    float space_l;      /* 3D factors, 1.0 when unplaced */
    float space_r;
    int gain_l;         /* volume times 3D factor, GAIN_ONE is 1.0 */
    int gain_r;
};

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static struct ta_buffer *g_first;
static int g_buffers;
static int g_rate = 44100;
static unsigned g_line[2] = { 0xffffffffu, 0xffffffffu };
static unsigned g_underruns;
static uint64_t g_frames_total;
static int g_last_block;        /* frames of the last render call */
static uint64_t g_last_render_us;

static uint64_t now_us(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)(ts.tv_nsec / 1000);
}

static struct ta_buffer *checked(struct ta_buffer *b)
{
    return (b != NULL && b->magic == BUFFER_MAGIC) ? b : NULL;
}

static void set_step(struct ta_buffer *b)
{
    b->step = ((uint64_t)(unsigned)b->rate << 32) / (unsigned)g_rate;
}

static void set_gain(struct ta_buffer *b)
{
    double g = b->volume <= -10000 ? 0.0 : pow(10.0, b->volume / 2000.0);

    b->gain_l = (int)lrint(g * b->space_l * GAIN_ONE);
    b->gain_r = (int)lrint(g * b->space_r * GAIN_ONE);
}

static void link_buffer(struct ta_buffer *b)
{
    b->prev = NULL;
    b->next = g_first;
    if (g_first != NULL) {
        g_first->prev = b;
    }
    g_first = b;
    g_buffers++;
}

void ta_mixer_init(int rate_hz)
{
    struct ta_buffer *b;

    if (rate_hz < 4000) {
        rate_hz = 4000;
    }
    pthread_mutex_lock(&g_lock);
    g_rate = rate_hz;
    for (b = g_first; b != NULL; b = b->next) {
        set_step(b);
    }
    g_last_render_us = 0;
    pthread_mutex_unlock(&g_lock);
}

ta_buffer *ta_mixer_buffer_create(unsigned bytes, int rate, int bits, int channels, unsigned flags)
{
    struct ta_buffer *b;
    struct ta_data *d;

    if (bytes == 0 || (bits != 8 && bits != 16) || (channels != 1 && channels != 2)
        || rate < 100 || rate > 200000) {
        return NULL;
    }
    b = calloc(1, sizeof(*b));
    d = calloc(1, sizeof(*d));
    if (b != NULL && d != NULL) {
        d->bytes = malloc(bytes);
    }
    if (b == NULL || d == NULL || d->bytes == NULL) {
        free(b);
        free(d);
        return NULL;
    }
    /* Silence, so that a buffer played before it is filled makes no noise. */
    memset(d->bytes, bits == 8 ? 0x80 : 0, bytes);
    d->size = bytes;
    d->refs = 1;
    b->magic = BUFFER_MAGIC;
    b->data = d;
    b->rate = rate;
    b->bits = bits;
    b->channels = channels;
    b->flags = flags;
    b->align = (unsigned)(bits / 8 * channels);
    b->frames = bytes / b->align;
    b->space_l = 1.0f;
    b->space_r = 1.0f;
    pthread_mutex_lock(&g_lock);
    set_step(b);
    set_gain(b);
    link_buffer(b);
    pthread_mutex_unlock(&g_lock);
    return b;
}

ta_buffer *ta_mixer_buffer_duplicate(ta_buffer *buffer)
{
    struct ta_buffer *src = checked(buffer);
    struct ta_buffer *b;

    if (src == NULL) {
        return NULL;
    }
    b = malloc(sizeof(*b));
    if (b == NULL) {
        return NULL;
    }
    pthread_mutex_lock(&g_lock);
    *b = *src;
    b->pos = 0;
    b->playing = 0;
    b->looping = 0;
    b->space_l = 1.0f;
    b->space_r = 1.0f;
    set_gain(b);
    b->data->refs++;
    link_buffer(b);
    pthread_mutex_unlock(&g_lock);
    return b;
}

void ta_mixer_buffer_free(ta_buffer *buffer)
{
    struct ta_buffer *b = checked(buffer);
    struct ta_data *d;

    if (b == NULL) {
        return;
    }
    pthread_mutex_lock(&g_lock);
    if (b->prev != NULL) {
        b->prev->next = b->next;
    } else {
        g_first = b->next;
    }
    if (b->next != NULL) {
        b->next->prev = b->prev;
    }
    g_buffers--;
    b->magic = 0;
    d = b->data;
    if (--d->refs > 0) {
        d = NULL;
    }
    pthread_mutex_unlock(&g_lock);
    if (d != NULL) {
        free(d->bytes);
        free(d);
    }
    free(b);
}

int ta_mixer_buffer_lock(ta_buffer *buffer, unsigned offset, unsigned bytes,
                         void **p1, unsigned *n1, void **p2, unsigned *n2)
{
    struct ta_buffer *b = checked(buffer);
    unsigned first;

    if (b == NULL || p1 == NULL || n1 == NULL || bytes == 0
        || offset >= b->data->size || bytes > b->data->size) {
        return 0;
    }
    first = b->data->size - offset;
    if (first > bytes) {
        first = bytes;
    }
    *p1 = b->data->bytes + offset;
    *n1 = first;
    if (p2 != NULL && n2 != NULL) {
        *p2 = first < bytes ? b->data->bytes : NULL;
        *n2 = bytes - first;
    }
    return 1;
}

int ta_mixer_buffer_unlock(ta_buffer *buffer, void *p1, unsigned n1, void *p2, unsigned n2)
{
    (void)p1;
    (void)n1;
    (void)p2;
    (void)n2;
    return checked(buffer) != NULL;
}

int ta_mixer_buffer_play(ta_buffer *buffer, int loop)
{
    struct ta_buffer *b = checked(buffer);

    if (b == NULL) {
        return 0;
    }
    pthread_mutex_lock(&g_lock);
    b->looping = loop != 0;
    b->playing = 1;
    pthread_mutex_unlock(&g_lock);
    return 1;
}

int ta_mixer_buffer_stop(ta_buffer *buffer)
{
    struct ta_buffer *b = checked(buffer);

    if (b == NULL) {
        return 0;
    }
    pthread_mutex_lock(&g_lock);
    b->playing = 0;
    pthread_mutex_unlock(&g_lock);
    return 1;
}

int ta_mixer_buffer_status(ta_buffer *buffer)
{
    struct ta_buffer *b = checked(buffer);
    int status = 0;

    if (b == NULL) {
        return -1;
    }
    pthread_mutex_lock(&g_lock);
    if (b->playing) {
        status = TA_MIXER_PLAYING | (b->looping ? TA_MIXER_LOOPING : 0);
    }
    pthread_mutex_unlock(&g_lock);
    return status;
}

int ta_mixer_buffer_position(ta_buffer *buffer, unsigned *play, unsigned *write)
{
    struct ta_buffer *b = checked(buffer);
    unsigned frame;
    unsigned ahead = 0;

    if (b == NULL) {
        return 0;
    }
    pthread_mutex_lock(&g_lock);
    frame = (unsigned)(b->pos >> 32);
    if (b->frames == 0 || frame >= b->frames) {
        frame = 0;
    }
    if (b->playing && b->frames != 0) {
        ahead = (unsigned)(((uint64_t)(unsigned)g_last_block * b->step) >> 32) + 1;
    }
    if (play != NULL) {
        *play = frame * b->align;
    }
    if (write != NULL) {
        *write = b->frames != 0 ? ((frame + ahead) % b->frames) * b->align : 0;
    }
    pthread_mutex_unlock(&g_lock);
    return 1;
}

int ta_mixer_buffer_set_position(ta_buffer *buffer, unsigned offset)
{
    struct ta_buffer *b = checked(buffer);

    if (b == NULL || offset >= b->data->size) {
        return 0;
    }
    pthread_mutex_lock(&g_lock);
    b->pos = (uint64_t)(offset / b->align) << 32;
    pthread_mutex_unlock(&g_lock);
    return 1;
}

int ta_mixer_buffer_set_volume(ta_buffer *buffer, int volume)
{
    struct ta_buffer *b = checked(buffer);

    if (b == NULL || volume > 0 || volume < -10000) {
        return 0;
    }
    pthread_mutex_lock(&g_lock);
    b->volume = volume;
    set_gain(b);
    pthread_mutex_unlock(&g_lock);
    return 1;
}

int ta_mixer_buffer_place(ta_buffer *buffer, const float *xyz, float min_distance, float max_distance)
{
    struct ta_buffer *b = checked(buffer);
    float l = 1.0f;
    float r = 1.0f;

    if (b == NULL || !(b->flags & TA_MIXER_3D)) {
        return 0;
    }
    if (xyz != NULL) {
        float d = sqrtf(xyz[0] * xyz[0] + xyz[1] * xyz[1] + xyz[2] * xyz[2]);
        float heard = d;
        float level = 1.0f;

        /* Full level inside min_distance, half for each doubling, no quieter beyond max_distance. */
        if (max_distance > min_distance && heard > max_distance) {
            heard = max_distance;
        }
        if (min_distance > 0.0f && heard > min_distance) {
            level = min_distance / heard;
        }
        l = level;
        r = level;
        if (d > 0.0f) {
            /* The far ear keeps 30 % at the side. */
            float side = xyz[0] / d;

            if (side > 0.0f) {
                l *= 1.0f - 0.7f * side;
            } else {
                r *= 1.0f + 0.7f * side;
            }
        }
    }
    pthread_mutex_lock(&g_lock);
    b->space_l = l;
    b->space_r = r;
    set_gain(b);
    pthread_mutex_unlock(&g_lock);
    return 1;
}

void ta_mixer_stop_all(void)
{
    struct ta_buffer *b;

    pthread_mutex_lock(&g_lock);
    for (b = g_first; b != NULL; b = b->next) {
        b->playing = 0;
    }
    pthread_mutex_unlock(&g_lock);
}

void ta_mixer_line_set(int line, unsigned volume)
{
    if (line == TA_MIXER_LINE_WAVE || line == TA_MIXER_LINE_CD) {
        pthread_mutex_lock(&g_lock);
        g_line[line] = volume;
        pthread_mutex_unlock(&g_lock);
    }
}

unsigned ta_mixer_line_get(int line)
{
    unsigned volume = 0;

    if (line == TA_MIXER_LINE_WAVE || line == TA_MIXER_LINE_CD) {
        pthread_mutex_lock(&g_lock);
        volume = g_line[line];
        pthread_mutex_unlock(&g_lock);
    }
    return volume;
}

void ta_mixer_stats_get(struct ta_mixer_stats *stats)
{
    struct ta_buffer *b;

    pthread_mutex_lock(&g_lock);
    stats->underruns = g_underruns;
    stats->buffers = g_buffers;
    stats->frames_lo = (unsigned)g_frames_total;
    stats->active_voices = 0;
    for (b = g_first; b != NULL; b = b->next) {
        stats->active_voices += b->playing;
    }
    pthread_mutex_unlock(&g_lock);
}

/* One frame of a buffer as two 16-bit values. */
static inline void fetch(const struct ta_buffer *b, const unsigned char *d, uint32_t i, int *l, int *r)
{
    if (b->bits == 8) {
        if (b->channels == 1) {
            *l = *r = ((int)d[i] - 128) * 256;
        } else {
            *l = ((int)d[2 * (size_t)i] - 128) * 256;
            *r = ((int)d[2 * (size_t)i + 1] - 128) * 256;
        }
    } else if (b->channels == 1) {
        const unsigned char *p = d + 2 * (size_t)i;

        *l = *r = (int16_t)(p[0] | (p[1] << 8));
    } else {
        const unsigned char *p = d + 4 * (size_t)i;

        *l = (int16_t)(p[0] | (p[1] << 8));
        *r = (int16_t)(p[2] | (p[3] << 8));
    }
}

/* Adds n output frames of one playing buffer to acc (left, right, left, ...). */
static void mix_buffer(struct ta_buffer *b, int *acc, int n)
{
    const unsigned char *d = b->data->bytes;
    const uint32_t frames = b->frames;
    const uint64_t length = (uint64_t)frames << 32;
    uint64_t pos = b->pos;
    int k;

    if (frames == 0) {
        b->playing = 0;
        b->pos = 0;
        return;
    }
    for (k = 0; k < n; k++) {
        uint32_t i0;
        uint32_t i1;
        int frac;
        int l0, r0, l1, r1;

        if (pos >= length) {
            if (!b->looping) {
                /* The end of a buffer that plays once: stopped, back at the start. */
                b->playing = 0;
                pos = 0;
                break;
            }
            pos %= length;
        }
        i0 = (uint32_t)(pos >> 32);
        i1 = i0 + 1;
        if (i1 >= frames) {
            i1 = b->looping ? 0 : i0;
        }
        frac = (int)((pos >> (32 - FRAC_BITS)) & (FRAC_ONE - 1));
        fetch(b, d, i0, &l0, &r0);
        fetch(b, d, i1, &l1, &r1);
        l0 += ((l1 - l0) * frac) >> FRAC_BITS;
        r0 += ((r1 - r0) * frac) >> FRAC_BITS;
        acc[2 * k] += (l0 * b->gain_l) >> 15;
        acc[2 * k + 1] += (r0 * b->gain_r) >> 15;
        pos += b->step;
    }
    if (pos >= length) {
        /* The end fell on the last frame of the block: say so now, not at the next block. */
        if (b->looping) {
            pos %= length;
        } else {
            b->playing = 0;
            pos = 0;
        }
    }
    b->pos = pos;
}

static inline int clip16(int v)
{
    if (v > 32767) {
        return 32767;
    }
    if (v < -32768) {
        return -32768;
    }
    return v;
}

/* A line volume of 0xffff is exactly 1.0. */
static inline int line_scale(unsigned v)
{
    v &= 0xffffu;
    return (int)(v + (v >> 15));
}

void ta_mixer_render(short *stereo_out, int frames)
{
    int wave[2 * CHUNK_FRAMES];
    int music[2 * CHUNK_FRAMES];
    int scale[2][2];
    uint64_t now;
    int line;

    if (stereo_out == NULL || frames <= 0) {
        return;
    }
    now = now_us();
    pthread_mutex_lock(&g_lock);
    if (g_last_render_us != 0 && g_last_block > 0) {
        /* The device asked later than twice the length of its last block: it ran dry. */
        uint64_t block_us = (uint64_t)g_last_block * 1000000u / (unsigned)g_rate;

        if (now - g_last_render_us > 2 * block_us + 20000) {
            g_underruns++;
        }
    }
    g_last_render_us = now;
    g_last_block = frames;
    g_frames_total += (unsigned)frames;
    for (line = 0; line < 2; line++) {
        scale[line][0] = line_scale(g_line[line]);
        scale[line][1] = line_scale(g_line[line] >> 16);
    }
    while (frames > 0) {
        int n = frames < CHUNK_FRAMES ? frames : CHUNK_FRAMES;
        struct ta_buffer *b;
        int have_music = 0;
        int i;

        memset(wave, 0, sizeof(int) * 2 * (size_t)n);
        memset(music, 0, sizeof(int) * 2 * (size_t)n);
        for (b = g_first; b != NULL; b = b->next) {
            if (!b->playing) {
                continue;
            }
            if (b->flags & TA_MIXER_MUSIC) {
                mix_buffer(b, music, n);
                have_music = 1;
            } else {
                mix_buffer(b, wave, n);
            }
        }
        /* Clip the mix first, then apply the line volume, as a sound card does. */
        for (i = 0; i < 2 * n; i++) {
            int v = (clip16(wave[i]) * scale[TA_MIXER_LINE_WAVE][i & 1]) >> 16;

            if (have_music) {
                v += (clip16(music[i]) * scale[TA_MIXER_LINE_CD][i & 1]) >> 16;
            }
            stereo_out[i] = (short)clip16(v);
        }
        stereo_out += 2 * n;
        frames -= n;
    }
    pthread_mutex_unlock(&g_lock);
}
