/* SPDX-License-Identifier: MIT */
/*
 * Reads one MP3 file as 16-bit stereo at 44100 Hz, a little at a time.
 * A thin layer over minimp3 (third_party/). For one thread at a time.
 */
#ifndef TA_MP3_H
#define TA_MP3_H

#define TA_MP3_RATE 44100

typedef struct ta_mp3 ta_mp3;

/*
 * The memory of a reader: about 12 KB of working data and 20 KB of file
 * data. It serves any number of files, one after the other. ta_mp3_read()
 * and ta_mp3_length() use about 17 KB of the caller's stack.
 */
ta_mp3 *ta_mp3_new(void);
void ta_mp3_delete(ta_mp3 *m);

/*
 * Opens a file and starts at from_ms, which is exact for 0 and near for a
 * file of constant bit rate. Closes the file before it. Returns 1, or 0 when
 * the file does not open.
 */
int ta_mp3_open(ta_mp3 *m, const char *path, int from_ms);
void ta_mp3_close(ta_mp3 *m);

/*
 * Decodes the next piece. Returns its frames and points *samples at them
 * (left, right, left, ...), valid until the next call. 0: the end. A piece
 * that does not decode is left out, and so is the last frame (26 ms) of most
 * files, which minimp3 cannot check. -1: nothing this time, call again.
 */
int ta_mp3_read(ta_mp3 *m, const short **samples);

/* The length of a file in ms, from its first frame and its size, or -1. */
int ta_mp3_length(const char *path);

#endif
