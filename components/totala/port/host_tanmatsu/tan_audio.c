/* SPDX-License-Identifier: MIT */
/*
 * The output device of the software mixer (port/host_audio) on the badge:
 * tpk_audio's task on core 1 asks the mixer for 512 stereo frames at a time
 * at 44100 Hz and waits in the I2S write, so the codec keeps the time.
 *
 * The block is a static array of tpk_audio, and the mixer's sums are on that
 * task's stack: both are in internal RAM. The voices' state is in small
 * heap blocks, which ESP-IDF also takes from internal RAM. Only the samples
 * are read from PSRAM, from start to end.
 */
#include "../host_audio/ta_mixer.h"
#include "../host_audio/ta_music.h"
#include "../ta_port.h"

#include "esp_err.h"
#include "tpk_audio.h"

static int g_open;

static void fill(int16_t *samples, int frames)
{
    ta_mixer_render(samples, frames);
    /* Decoded already, by a task of low priority. */
    ta_music_mix(samples, frames);
}

int ta_audio_device_open(void)
{
    esp_err_t err;

    if (g_open) {
        return 1;
    }
    ta_mixer_init(TPK_AUDIO_SAMPLE_RATE);
    err = tpk_audio_start(fill);
    if (err != ESP_OK) {
        ta_log("pres: sound: %s", esp_err_to_name(err));
        return 0;
    }
    g_open = 1;
    ta_log("pres: sound at %d Hz, volume %d", TPK_AUDIO_SAMPLE_RATE, tpk_audio_get_volume());
    return 1;
}

void ta_audio_device_close(void)
{
    if (g_open) {
        g_open = 0;
        /* Returns when the task has ended, at most half a second later. */
        tpk_audio_stop();
    }
}
