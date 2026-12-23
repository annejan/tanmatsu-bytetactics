/* SPDX-License-Identifier: MIT */
/*
 * Music: none. Every function answers as the Windows host does on a machine
 * without a CD drive, where each MCI command fails. The game then keeps its
 * music device closed and plays no music.
 *
 * A player for music files can replace this file behind the same sixteen
 * functions. It reports the end of a play command with
 * ta_event_post(HOST_EVENT_MEDIA_NOTIFY, 1, 0) (ta_mixer.h).
 */
#include "../../btm/interfaces/host.h"

#include <stddef.h>

int host_music_open(void)
{
    return 0;
}

void host_music_close(void)
{
}

int host_music_stop(void)
{
    return 0;
}

int host_music_pause(void)
{
    return 0;
}

int host_music_playing(void)
{
    return -1;
}

int host_music_track_count(void)
{
    return -1;
}

int host_music_track_is_audio(int track)
{
    (void)track;
    return -1;
}

int host_music_track_length(int track)
{
    (void)track;
    return -1;
}

int host_music_track_start(int track)
{
    (void)track;
    return -1;
}

int host_music_current_track(void)
{
    return -1;
}

int host_music_position(void)
{
    return -1;
}

int host_music_play_tracks(int first, int last)
{
    (void)first;
    (void)last;
    return 0;
}

int host_music_play_range(int from_ms, int to_ms)
{
    (void)from_ms;
    (void)to_ms;
    return 0;
}

unsigned int host_music_disc_serial(void)
{
    return 0;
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
