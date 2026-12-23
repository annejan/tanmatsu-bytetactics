/* SPDX-License-Identifier: MIT */
/*
 * The music player behind the sixteen host_music_ functions, and its calls
 * for the platform layer. See ta_music.c.
 */
#ifndef TA_MUSIC_H
#define TA_MUSIC_H

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Adds the music to frames that ta_mixer_render() made, scaled by the CD
 * line of the mixer. For the output device's thread, right after that call.
 * It never waits for the decoder or the card.
 */
void ta_music_mix(short *stereo, int frames);

/*
 * Stops the music, ends its thread and frees its memory. Afterwards there is
 * no music. Safe to call twice. Waits for a read of the card that is under way.
 */
void ta_music_shutdown(void);

struct ta_music_stats {
    int track;              /* the disc's number of the track that is heard, 0 when stopped */
    int paused;
    unsigned buffered_ms;   /* decoded and not heard yet */
    unsigned gaps;          /* times the decoder came too late, since the start */
    unsigned decoded;       /* pieces (MP3 frames, 26 ms) decoded since the start */
    unsigned decode_us;     /* time for the average piece since the last call, with reads */
    unsigned longest_us;    /* the slowest piece since the last call: a slow read, or a wait for the processor */
};

/* Returns 0 when no music was ever started: there is nothing to say then. */
int ta_music_stats_get(struct ta_music_stats *stats);

#ifdef __cplusplus
}
#endif

#endif
