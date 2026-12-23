/* SPDX-License-Identifier: MIT */
/*
 * The sound and mixer-line functions of interfaces/host.h on the software
 * mixer. A buffer handle is a ta_buffer.
 */
#include "../../btm/interfaces/host.h"

#include "ta_mixer.h"

#include <pthread.h>
#include <stddef.h>
#include <string.h>

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_sound_open;        /* host_sound_open succeeded and host_sound_close did not follow */
static int g_device_open;       /* the output device runs */
static ta_buffer *g_wav;        /* the wave of host_sound_wav_play */
static int g_device_token;      /* its address is the device handle */

static int device_acquire(void)
{
    if (!g_device_open) {
        g_device_open = ta_audio_device_open();
    }
    return g_device_open;
}

static void wav_drop(void)
{
    if (g_wav != NULL) {
        ta_mixer_buffer_free(g_wav);
        g_wav = NULL;
    }
}

void *host_sound_open(void *window, int rate, int bits, int channels, int *error)
{
    int ok;

    /* The device has one format. Each buffer brings its own and the mixer converts. */
    (void)window;
    (void)rate;
    (void)bits;
    (void)channels;
    pthread_mutex_lock(&g_lock);
    ok = device_acquire();
    if (ok) {
        g_sound_open = 1;
    }
    pthread_mutex_unlock(&g_lock);
    if (!ok) {
        if (error != NULL) {
            *error = HOST_SOUND_NO_DRIVER;
        }
        return NULL;
    }
    return &g_device_token;
}

void host_sound_close(void)
{
    pthread_mutex_lock(&g_lock);
    if (g_device_open) {
        /* Buffers the game did not free stay valid, but silent. */
        ta_mixer_stop_all();
        wav_drop();
        ta_audio_device_close();
        g_device_open = 0;
    }
    g_sound_open = 0;
    pthread_mutex_unlock(&g_lock);
}

void *host_sound_native(void)
{
    /* There is no DirectSound object to hand to a video decoder. */
    return NULL;
}

void *host_sound_buffer_create(unsigned int bytes, int rate, int bits, int channels, unsigned int flags)
{
    if (!g_sound_open) {
        return NULL;
    }
    return ta_mixer_buffer_create(bytes, rate, bits, channels, flags & HOST_SOUND_3D);
}

void *host_sound_buffer_duplicate(void *buffer)
{
    if (!g_sound_open) {
        return NULL;
    }
    return ta_mixer_buffer_duplicate(buffer);
}

void host_sound_buffer_free(void *buffer)
{
    ta_mixer_buffer_free(buffer);
}

int host_sound_buffer_lock(void *buffer, unsigned int offset, unsigned int bytes, void **data, unsigned int *size)
{
    /* One region, as the game's host interface has it: the part up to the end of the buffer. */
    return ta_mixer_buffer_lock(buffer, offset, bytes, data, size, NULL, NULL);
}

int host_sound_buffer_unlock(void *buffer, void *data, unsigned int size)
{
    return ta_mixer_buffer_unlock(buffer, data, size, NULL, 0);
}

int host_sound_buffer_play(void *buffer, int loop)
{
    return ta_mixer_buffer_play(buffer, loop);
}

int host_sound_buffer_stop(void *buffer)
{
    return ta_mixer_buffer_stop(buffer);
}

int host_sound_buffer_status(void *buffer)
{
    return ta_mixer_buffer_status(buffer);
}

int host_sound_buffer_position(void *buffer, unsigned int *play, unsigned int *write)
{
    return ta_mixer_buffer_position(buffer, play, write);
}

int host_sound_buffer_set_position(void *buffer, unsigned int offset)
{
    return ta_mixer_buffer_set_position(buffer, offset);
}

int host_sound_buffer_set_volume(void *buffer, int volume)
{
    return ta_mixer_buffer_set_volume(buffer, volume);
}

int host_sound_buffer_place(void *buffer, const float *xyz, float min_distance, float max_distance)
{
    return ta_mixer_buffer_place(buffer, xyz, min_distance, max_distance);
}

static unsigned rd16(const unsigned char *p)
{
    return (unsigned)p[0] | ((unsigned)p[1] << 8);
}

static unsigned rd32(const unsigned char *p)
{
    return rd16(p) | (rd16(p + 2) << 16);
}

/* Finds the format and the samples of a RIFF WAVE image. Returns 1 for PCM the mixer plays. */
static int wav_parse(const unsigned char *wav, int *rate, int *bits, int *channels,
                     const unsigned char **samples, unsigned *bytes)
{
    unsigned end;
    unsigned at = 12;
    int have_format = 0;

    if (wav == NULL || memcmp(wav, "RIFF", 4) != 0 || memcmp(wav + 8, "WAVE", 4) != 0) {
        return 0;
    }
    end = rd32(wav + 4) + 8;
    while (at + 8 <= end) {
        unsigned size = rd32(wav + at + 4);
        const unsigned char *body = wav + at + 8;

        if (size > end - at - 8) {
            size = end - at - 8;
        }
        if (memcmp(wav + at, "fmt ", 4) == 0 && size >= 16) {
            if (rd16(body) != 1) {
                return 0;
            }
            *channels = (int)rd16(body + 2);
            *rate = (int)rd32(body + 4);
            *bits = (int)rd16(body + 14);
            have_format = 1;
        } else if (memcmp(wav + at, "data", 4) == 0) {
            *samples = body;
            *bytes = size;
            return have_format;
        }
        at += 8 + size + (size & 1);
    }
    return 0;
}

int host_sound_wav_play(const void *wav, unsigned int flags)
{
    const unsigned char *samples = NULL;
    unsigned bytes = 0;
    int rate = 0, bits = 0, channels = 0;
    ta_buffer *b;
    void *dst;
    unsigned got;
    int ok = 0;

    if (!wav_parse(wav, &rate, &bits, &channels, &samples, &bytes)) {
        return 0;
    }
    pthread_mutex_lock(&g_lock);
    if ((flags & HOST_WAV_KEEP) && g_wav != NULL && ta_mixer_buffer_status(g_wav) > 0) {
        /* A wave plays and the caller asked to keep it. */
        pthread_mutex_unlock(&g_lock);
        return 0;
    }
    wav_drop();
    /* This path needs no host_sound_open: the game uses it in place of the buffers. */
    if (device_acquire()) {
        /* A copy: the game may free its image while the device still reads. */
        b = ta_mixer_buffer_create(bytes, rate, bits, channels, 0);
        if (b != NULL && ta_mixer_buffer_lock(b, 0, bytes, &dst, &got, NULL, NULL)) {
            memcpy(dst, samples, got);
            g_wav = b;
            ok = ta_mixer_buffer_play(b, (flags & HOST_WAV_LOOP) != 0);
        } else if (b != NULL) {
            ta_mixer_buffer_free(b);
        }
    }
    pthread_mutex_unlock(&g_lock);
    return ok;
}

void host_sound_wav_stop(void)
{
    pthread_mutex_lock(&g_lock);
    wav_drop();
    pthread_mutex_unlock(&g_lock);
}

/*
 * The two Windows mixer lines. There is one wave device (number 0) and one
 * CD line (number 0). The game sets its effects volume on the wave line and
 * its music volume on the CD line; the mixer scales its output by them.
 */
int host_mixer_wave_count(void)
{
    return 1;
}

int host_mixer_cd_device(void)
{
    return 0;
}

static int line_of(int line, int device)
{
    if (device != 0) {
        return -1;
    }
    if (line == HOST_MIXER_WAVE) {
        return TA_MIXER_LINE_WAVE;
    }
    if (line == HOST_MIXER_CD) {
        return TA_MIXER_LINE_CD;
    }
    return -1;
}

int host_mixer_get(int line, int device, unsigned int *volume)
{
    int l = line_of(line, device);

    if (l < 0 || volume == NULL) {
        return 0;
    }
    *volume = ta_mixer_line_get(l);
    return 1;
}

int host_mixer_set(int line, int device, unsigned int volume)
{
    int l = line_of(line, device);

    if (l < 0) {
        return 0;
    }
    ta_mixer_line_set(l, volume);
    return 1;
}
