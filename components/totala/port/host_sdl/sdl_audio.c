/* SPDX-License-Identifier: MIT */
/*
 * The output device of the software mixer (port/host_audio) on SDL2:
 * 44100 Hz, 16-bit stereo, 1024 frames a block. SDL calls back on its own
 * thread and the mixer fills the block.
 */
#include "../host_audio/ta_mixer.h"
#include "../host_audio/ta_music.h"
#include "../ta_port.h"
#include "sdl_local.h"

#define DEVICE_RATE 44100
#define DEVICE_FRAMES 1024

static SDL_AudioDeviceID g_device;

static void fill(void *unused, Uint8 *stream, int bytes)
{
    (void)unused;
    ta_mixer_render((short *)(void *)stream, bytes / 4);
    ta_music_mix((short *)(void *)stream, bytes / 4);
}

static SDL_AudioDeviceID open_device(void)
{
    SDL_AudioSpec want;
    SDL_AudioSpec have;

    SDL_zero(want);
    want.freq = DEVICE_RATE;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = DEVICE_FRAMES;
    want.callback = fill;
    /* No change allowed: SDL converts when the hardware differs. */
    return SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
}

int ta_audio_device_open(void)
{
    if (g_device != 0) {
        return 1;
    }
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) == 0) {
        g_device = open_device();
        if (g_device == 0) {
            ta_log("pres: sound device: %s", SDL_GetError());
            SDL_QuitSubSystem(SDL_INIT_AUDIO);
        }
    } else {
        ta_log("pres: sound: %s", SDL_GetError());
    }
    if (g_device == 0) {
        /*
         * No sound card: a device that plays into nothing keeps the game's
         * sound code running (buffers end, the stream advances) without its
         * "no sound driver" box.
         */
        if (SDL_AudioInit("dummy") == 0) {
            g_device = open_device();
            if (g_device == 0) {
                SDL_AudioQuit();
            } else {
                ta_log("pres: no sound device, the game runs silent");
            }
        }
    }
    if (g_device == 0) {
        return 0;
    }
    ta_mixer_init(DEVICE_RATE);
    SDL_PauseAudioDevice(g_device, 0);
    ta_log("pres: sound on SDL driver %s, %d Hz, %d frames", SDL_GetCurrentAudioDriver(), DEVICE_RATE, DEVICE_FRAMES);
    return 1;
}

void ta_audio_device_close(void)
{
    if (g_device != 0) {
        /* Returns when the callback no longer runs. */
        SDL_CloseAudioDevice(g_device);
        g_device = 0;
    }
}
