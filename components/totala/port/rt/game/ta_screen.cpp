// SPDX-License-Identifier: LicenseRef-TotalAnnihilation-Derived
//
// The game's own frame, "OFFSCREEN", in memory that it keeps.
//
// When a match has another size than the menus, the game frees this frame and
// makes a new one after the match is loaded. On the badge the heap is in pieces
// then: 384,000 bytes in one piece were missing with 3 MB free, and the game
// ended with "Out of memory". So the memory for the match's size is taken before
// the match loads (the edits in tools/host/overlay.py), and the frames of the
// display do the same (host_sdl/ta_frames.c).
//
// Compiled on the game side.

#include "../../interfaces/host.h"
#include "util/engine_services.h"
#pragma pack(push, 1)
#include "game/game.h"
#pragma pack(pop)
#include "link/globals.h"
#include "graphics/surface.h"

void __stdcall InitSurface(Surface* s, int width, int height, int a, int b);
void __stdcall SetRestoreSurface(int surface);
void __stdcall SetOffscreenSurface(int surface);
extern "C" void __cdecl ta_frames_reserve(int width, int height);

// The game's lock for drawing (graphics/surface.cpp): the thread of the cursor
// reads the frame on the screen while it has it.
extern long g_gfxBlitLockHeld;
extern long g_gfxBlitLockOwner;
extern void* g_gfxBlitLockEvent;

namespace {

const int kHead = 0x30; // before the picture, as in AllocSurface()
void* s_frame;
int s_pixels; // for how many there is room

void* Take(int pixels)
{
    void* frame = GameAllocIgnoreTag("OFFSCREEN", pixels + kHead);
    s_pixels = pixels;
    return frame;
}

const int kMain = 0x4d41494e; // the owner's mark of the game's own thread

bool Lock()
{
    while (host_atomic_exchange((int*)&g_gfxBlitLockHeld, kMain) != 0) {
        if (g_gfxBlitLockOwner == kMain)
            return false; // this thread has it already
        host_event_wait(g_gfxBlitLockEvent, HOST_WAIT_FOREVER);
    }
    g_gfxBlitLockOwner = kMain;
    return true;
}

void Unlock()
{
    g_gfxBlitLockOwner = 0;
    host_atomic_exchange((int*)&g_gfxBlitLockHeld, 0);
    host_event_set(g_gfxBlitLockEvent);
}

void Reserve()
{
    int width = g_game->width_37e1f, height = g_game->screenHeight;
    int pixels = g_game->width_37f1b * g_game->height_37f1f;

    ta_frames_reserve(g_game->width_37f1b, g_game->height_37f1f);
    if (pixels < width * height)
        pixels = width * height;
    if (s_frame == 0 || g_game->screen != s_frame || s_pixels == pixels)
        return;
    void* old = s_frame;
    s_frame = Take(pixels);
    InitSurface((Surface*)s_frame, width, height, width, (int)s_frame + kHead);
    memcpy((char*)s_frame + kHead, (char*)old + kHead, width * height);
    g_game->screen = s_frame;
    SetRestoreSurface((int)s_frame);
    SetOffscreenSurface((int)s_frame);
    GameFreeThunk(old);
}

}

// In place of AllocSurface("OFFSCREEN", ...). The frame before it was not freed.
void* __cdecl ta_screen_make(int width, int height)
{
    if (s_frame == 0 || s_pixels < width * height) {
        if (s_frame != 0)
            GameFreeThunk(s_frame);
        s_frame = Take(width * height);
    }
    InitSurface((Surface*)s_frame, width, height, width, (int)s_frame + kHead);
    return s_frame;
}

// Before a match loads, while the frames have the menus' size.
void __cdecl ta_screen_reserve(void)
{
    bool locked = Lock();
    Reserve();
    if (locked)
        Unlock();
}
