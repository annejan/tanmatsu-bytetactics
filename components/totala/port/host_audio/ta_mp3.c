/* SPDX-License-Identifier: MIT */
/* See ta_mp3.h. */
#include "ta_mp3.h"

#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

/* The badge has no vector unit that minimp3 knows. The PC takes the same code, so that it tests it. */
#define MINIMP3_NO_SIMD
#define MINIMP3_ONLY_MP3
#define MINIMP3_IMPLEMENTATION
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#include "third_party/minimp3.h"
#pragma GCC diagnostic pop

/*
 * File data: reads of CHUNK bytes at a multiple of 4096, into a buffer that
 * is aligned to a cache line. The badge's SD driver then fills the buffer
 * itself. What is left of the chunk before goes in front of it.
 */
#define CHUNK 16384u
#define FRONT 4096u     /* more than two of the largest frames */
#define ALIGN 128u

struct ta_mp3 {
    mp3dec_t dec;
    short pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
    short *resampled;       /* RESAMPLED_FRAMES, only made for a file of another rate */
    short last[3][2];       /* the last three frames of the piece before, for the rate conversion */
    uint64_t at;            /* place in the input, 32.32, from last[1] on */
    int hz;                 /* of the piece before, 0 at the start */
    int fd;
    int ended;              /* the file has no more */
    int first;              /* the first frame is still to come */
    unsigned char *data;    /* FRONT + CHUNK bytes */
    unsigned begin;
    unsigned end;
};

/* The most from one piece: 576 frames at 8000 Hz. (1152 frames are for 32000 Hz or more.) */
#define RESAMPLED_FRAMES 3200

static void *memory_fast(size_t size)
{
#ifdef ESP_PLATFORM
    /* Used for every sample. PSRAM when internal memory is short. */
    void *p = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) > 128 * 1024
                  ? heap_caps_malloc(size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)
                  : NULL;

    return p != NULL ? p : heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
    return malloc(size);
#endif
}

static unsigned char *memory_file(size_t size)
{
#ifdef ESP_PLATFORM
    return heap_caps_aligned_alloc(ALIGN, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA);
#else
    return aligned_alloc(ALIGN, size);
#endif
}

ta_mp3 *ta_mp3_new(void)
{
    ta_mp3 *m = memory_fast(sizeof(*m));

    if (m == NULL) {
        return NULL;
    }
    memset(m, 0, sizeof(*m));
    m->fd = -1;
    m->data = memory_file(FRONT + CHUNK);
    if (m->data == NULL) {
        free(m);
        return NULL;
    }
    return m;
}

void ta_mp3_delete(ta_mp3 *m)
{
    if (m != NULL) {
        ta_mp3_close(m);
        free(m->resampled);
        free(m->data);
        free(m);
    }
}

void ta_mp3_close(ta_mp3 *m)
{
    if (m->fd >= 0) {
        close(m->fd);
        m->fd = -1;
    }
}

/* Reads the next chunk behind what is left. */
static void refill(ta_mp3 *m)
{
    unsigned left = m->end - m->begin;
    unsigned done = 0;

    if (left > FRONT) {
        return;
    }
    memmove(m->data + FRONT - left, m->data + m->begin, left);
    m->begin = FRONT - left;
    m->end = FRONT;
    while (done < CHUNK) {
        ssize_t n = read(m->fd, m->data + FRONT + done, CHUNK - done);

        if (n <= 0) {
            m->ended = 1;
            break;
        }
        done += (unsigned)n;
    }
    m->end += done;
}

/* Starts to read at a byte offset. */
static int start_at(ta_mp3 *m, unsigned offset)
{
    unsigned skip = offset % 4096u;

    if (lseek(m->fd, (off_t)(offset - skip), SEEK_SET) < 0) {
        return 0;
    }
    m->begin = m->end = FRONT;
    m->ended = 0;
    refill(m);
    m->begin = m->end - m->begin > skip ? m->begin + skip : m->end;
    return 1;
}

/* The bytes of an ID3v2 tag at the start of a file, which can hold a picture. */
static unsigned tag_size(const unsigned char *d, unsigned n)
{
    if (n < 10 || memcmp(d, "ID3", 3) != 0) {
        return 0;
    }
    return 10 + ((d[6] & 127u) << 21 | (d[7] & 127u) << 14 | (d[8] & 127u) << 7 | (d[9] & 127u))
        + ((d[5] & 0x10) ? 10 : 0);
}

/* The place of an encoder's "Xing" or "Info" mark in a frame, or 0. Such a frame has no sound. */
static unsigned info_mark(const unsigned char *d, unsigned n)
{
    unsigned i;

    for (i = 4; i + 12 <= n && i <= 40; i++) {
        if (memcmp(d + i, "Xing", 4) == 0 || memcmp(d + i, "Info", 4) == 0) {
            return i;
        }
    }
    return 0;
}

int ta_mp3_open(ta_mp3 *m, const char *path, int from_ms)
{
    unsigned tag;

    ta_mp3_close(m);
    m->fd = open(path, O_RDONLY);
    if (m->fd < 0) {
        return 0;
    }
    mp3dec_init(&m->dec);
    m->hz = 0;
    m->first = 1;
    if (!start_at(m, 0)) {
        ta_mp3_close(m);
        return 0;
    }
    tag = tag_size(m->data + m->begin, m->end - m->begin);
    if (tag != 0) {
        start_at(m, tag);
    }
    if (from_ms > 0) {
        mp3dec_frame_info_t info;

        /* The first frame's bit rate stands for the file's. */
        if (mp3dec_decode_frame(&m->dec, m->data + m->begin, (int)(m->end - m->begin), NULL, &info) > 0) {
            start_at(m, tag + (unsigned)((uint64_t)from_ms * (unsigned)info.bitrate_kbps / 8));
            m->first = 0;
        }
        mp3dec_init(&m->dec);
    }
    return 1;
}

static inline int clip16(int v)
{
    return v > 32767 ? 32767 : v < -32768 ? -32768 : v;
}

/*
 * To 44100 Hz, with a cubic curve through the four frames around each place.
 * The input goes on where the piece before ended: x[0] to x[2] are its last
 * three frames, and a place lies between x[1] and x[2].
 */
static int resample(ta_mp3 *m, int frames, int hz)
{
    const uint64_t step = ((uint64_t)(unsigned)hz << 32) / TA_MP3_RATE;
    const uint64_t end = (uint64_t)(unsigned)frames << 32;
    uint64_t at;
    int n = 0;

    if (m->resampled == NULL) {
        m->resampled = malloc(RESAMPLED_FRAMES * 2 * sizeof(short));
        if (m->resampled == NULL) {
            return 0;
        }
    }
    if (m->hz != hz) {
        /* The start, or a file that changes its rate. */
        memset(m->last, 0, sizeof(m->last));
        m->at = 0;
    }
    for (at = m->at; at < end && n < RESAMPLED_FRAMES; at += step, n++) {
        const int i = (int)(at >> 32);
        const float t = (float)(uint32_t)at * (1.0f / 4294967296.0f);
        int c;

        for (c = 0; c < 2; c++) {
            float x[4];
            int k;

            for (k = 0; k < 4; k++) {
                x[k] = i + k < 3 ? m->last[i + k][c] : m->pcm[2 * (i + k - 3) + c];
            }
            x[0] = x[1] + 0.5f * t * (x[2] - x[0] + t * (2.0f * x[0] - 5.0f * x[1] + 4.0f * x[2] - x[3]
                                                         + t * (3.0f * (x[1] - x[2]) + x[3] - x[0])));
            m->resampled[2 * n + c] = (short)clip16((int)(x[0] + (x[0] < 0.0f ? -0.5f : 0.5f)));
        }
    }
    m->at = at - end;
    memcpy(m->last, m->pcm + 2 * (frames - 3), sizeof(m->last));
    return n;
}

int ta_mp3_read(ta_mp3 *m, const short **samples)
{
    mp3dec_frame_info_t info;
    const unsigned char *d;
    unsigned n;
    int frames, i;

    if (m->fd < 0) {
        return 0;
    }
    if (m->end - m->begin < FRONT && !m->ended) {
        refill(m);
    }
    d = m->data + m->begin;
    n = m->end - m->begin;
    if (n == 0) {
        return 0;
    }
    memset(&info, 0, sizeof(info));
    if (m->first) {
        /* Look at the header alone: an information frame is left out. */
        frames = mp3dec_decode_frame(&m->dec, d, (int)n, NULL, &info);
        if (frames > 0) {
            unsigned at = (unsigned)info.frame_offset;

            m->first = 0;
            mp3dec_init(&m->dec);
            if (info_mark(d + at, n - at) != 0) {
                m->begin += (unsigned)info.frame_bytes;
                return -1;
            }
        }
    }
    frames = mp3dec_decode_frame(&m->dec, d, (int)n, m->pcm, &info);
    if (info.frame_bytes == 0) {
        /* No whole frame in what is there, and that is more than a frame, or all of the file. */
        if (m->ended) {
            return 0;
        }
        info.frame_bytes = 1;
    }
    m->begin += (unsigned)info.frame_bytes < n ? (unsigned)info.frame_bytes : n;
    if (frames <= 0 || info.hz <= 0) {
        return -1;
    }
    if (info.channels == 1) {
        for (i = frames - 1; i >= 0; i--) {
            m->pcm[2 * i] = m->pcm[2 * i + 1] = m->pcm[i];
        }
    }
    if (info.hz == TA_MP3_RATE) {
        /* The rate of every track of the Steam edition: the samples go through as they are. */
        *samples = m->pcm;
    } else {
        frames = resample(m, frames, info.hz);
        *samples = m->resampled;
    }
    m->hz = info.hz;
    return frames > 0 ? frames : -1;
}

int ta_mp3_length(const char *path)
{
    mp3dec_frame_info_t info;
    struct stat st;
    ta_mp3 *m = ta_mp3_new();
    int length = -1;

    if (m == NULL) {
        return -1;
    }
    if (stat(path, &st) == 0 && ta_mp3_open(m, path, 0)) {
        const unsigned char *d = m->data + m->begin;
        unsigned n = m->end - m->begin;
        int frames = mp3dec_decode_frame(&m->dec, d, (int)n, NULL, &info);

        if (frames > 0 && info.bitrate_kbps > 0 && info.hz > 0) {
            unsigned mark = info_mark(d + info.frame_offset, n - (unsigned)info.frame_offset);
            const unsigned char *x = d + info.frame_offset + mark;

            if (mark != 0 && (x[7] & 1)) {
                /* The encoder wrote the number of frames: right for a variable bit rate too. */
                unsigned count = (unsigned)x[8] << 24 | (unsigned)x[9] << 16 | (unsigned)x[10] << 8 | x[11];

                length = (int)((uint64_t)count * (unsigned)frames * 1000u / (unsigned)info.hz);
            } else {
                length = (int)((uint64_t)st.st_size * 8u / (unsigned)info.bitrate_kbps);
            }
        }
    }
    ta_mp3_delete(m);
    return length;
}
