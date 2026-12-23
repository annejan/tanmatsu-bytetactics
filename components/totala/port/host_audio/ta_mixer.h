/* SPDX-License-Identifier: MIT */
/*
 * Software mixer for the sound buffers of interfaces/host.h.
 *
 * Plain C11 with pthread. There is no output device in this folder: the
 * platform layer (port/host_sdl on the PC, port/host_tanmatsu on the badge)
 * opens one and pulls samples with ta_mixer_render().
 *
 * A buffer is a block of PCM (8-bit unsigned or 16-bit signed little-endian,
 * mono or stereo, any rate) with its own play position, volume and loop
 * flag, as a DirectSound secondary buffer. The game may change the bytes of
 * a buffer while it plays (the 2-second stream buffer).
 *
 * Every function is safe to call from any thread.
 */
#ifndef TA_MIXER_H
#define TA_MIXER_H

#ifdef __cplusplus
extern "C" {
#endif

/* ---- For the output device -------------------------------------------- */

/*
 * Sets the output rate. Call before the device starts to pull samples, and
 * again when the rate changes. The output is always 16-bit stereo.
 */
void ta_mixer_init(int rate_hz);

/*
 * Writes the next frames of the mix as interleaved left and right samples.
 * Called from the device's own thread. Rates are converted with linear
 * interpolation. The sum is clipped, not wrapped.
 */
void ta_mixer_render(short *stereo_out, int frames);

/* ---- Buffers ----------------------------------------------------------- */

typedef struct ta_buffer ta_buffer;

/* Buffer flag: can be placed in space (the same value as HOST_SOUND_3D). */
#define TA_MIXER_3D 0x0001u
/*
 * Buffer flag: the buffer is music. Its output is scaled by the CD line
 * (TA_MIXER_LINE_CD) and not by the wave line. For a later music player.
 */
#define TA_MIXER_MUSIC 0x8000u

/* Status bits (the same values as HOST_SOUND_PLAYING and HOST_SOUND_LOOPING). */
#define TA_MIXER_PLAYING 0x01
#define TA_MIXER_LOOPING 0x04

/* NULL for 0 bytes, a format the mixer does not play, or no memory. */
ta_buffer *ta_mixer_buffer_create(unsigned bytes, int rate, int bits, int channels, unsigned flags);
/* A second buffer on the same bytes: stopped, position 0, the same volume. */
ta_buffer *ta_mixer_buffer_duplicate(ta_buffer *buffer);
void ta_mixer_buffer_free(ta_buffer *buffer);

/*
 * Write access to `bytes` bytes from `offset`. The range may pass the end
 * of the buffer: *p1 and *n1 are the part up to the end, *p2 and *n2 the
 * part that continues at the start. p2 and n2 may be NULL: the caller then
 * gets the first part only. The pointers are the mixer's own bytes.
 * Returns 1, or 0 for a range outside the buffer.
 */
int ta_mixer_buffer_lock(ta_buffer *buffer, unsigned offset, unsigned bytes,
                         void **p1, unsigned *n1, void **p2, unsigned *n2);
int ta_mixer_buffer_unlock(ta_buffer *buffer, void *p1, unsigned n1, void *p2, unsigned n2);

int ta_mixer_buffer_play(ta_buffer *buffer, int loop);
/* Keeps the position. */
int ta_mixer_buffer_stop(ta_buffer *buffer);
/* TA_MIXER_ bits, 0 when stopped, -1 for a bad handle. */
int ta_mixer_buffer_status(ta_buffer *buffer);
/*
 * Byte offsets. *play is the next byte the mixer reads. *write is ahead of
 * it by what the next ta_mixer_render() call can read; the two are equal
 * while the buffer is stopped.
 */
int ta_mixer_buffer_position(ta_buffer *buffer, unsigned *play, unsigned *write);
int ta_mixer_buffer_set_position(ta_buffer *buffer, unsigned offset);
/* 1/100 dB, 0 down to -10000 (silent). 0 is returned outside that range. */
int ta_mixer_buffer_set_volume(ta_buffer *buffer, int volume);
/*
 * Places a TA_MIXER_3D buffer for a listener at the origin that looks along
 * +z with +x to the right. NULL for xyz plays it unplaced. Returns 0 for a
 * buffer without TA_MIXER_3D.
 */
int ta_mixer_buffer_place(ta_buffer *buffer, const float *xyz, float min_distance, float max_distance);

/* Stops every buffer. Positions are kept. */
void ta_mixer_stop_all(void);

/* ---- Output lines (the Windows mixer lines of host_mixer_get/set) ------ */

#define TA_MIXER_LINE_WAVE 0
#define TA_MIXER_LINE_CD 1

/* Left volume in the low 16 bits, right in the high 16, each 0 to 0xffff. */
void ta_mixer_line_set(int line, unsigned volume);
unsigned ta_mixer_line_get(int line);

/* ---- Numbers for the log ----------------------------------------------- */

struct ta_mixer_stats {
    unsigned underruns;       /* render calls that came too late, since the start */
    int active_voices;        /* buffers playing now */
    int buffers;              /* buffers that exist now */
    unsigned frames_lo;       /* output frames rendered since the start, low 32 bits */
};

void ta_mixer_stats_get(struct ta_mixer_stats *stats);

/* ---- Provided by the platform layer ------------------------------------ */

/*
 * Opens the output device, calls ta_mixer_init() with its rate and starts
 * to call ta_mixer_render() from the device's thread. Returns 1, or 0 when
 * the machine has no sound output. Opening an open device returns 1.
 */
int ta_audio_device_open(void);
/* Stops the calls to ta_mixer_render() and closes the device. */
void ta_audio_device_close(void);

/*
 * Queues an event for the game window from any thread, after the events
 * already waiting. For the music player: HOST_EVENT_MEDIA_NOTIFY with
 * a == 1 when a play command reaches its end.
 */
void ta_event_post(unsigned type, unsigned a, unsigned b);

#ifdef __cplusplus
}
#endif

#endif
