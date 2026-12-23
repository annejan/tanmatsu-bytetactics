// SPDX-License-Identifier: MIT
//
// Sound effects that load at their first play.
//
// The game loads every sound of ALLSOUND.TDF when the program starts and the
// sounds of the weapons when a match loads. With the edits in
// tools/host/overlay.py its table holds handles from ta_sound_get() instead.
// ta_sound_use() turns a handle into the sample set and reads the file at the
// first call. A file that cannot be read is tried once, as before.
//
// Effects play on the main thread, outside the simulation's step: a match
// queues them as events and plays them when the frame is drawn. Speech was
// read from its file at each play already. Nothing here is locked.
// Compiled on the game side.

#include <string.h>

#include "sound/sound.h"
#pragma pack(push, 1)
#include "game/game.h"
#pragma pack(pop)
#include "link/globals.h"
#include "util/engine_services.h"

void* __cdecl GameAlloc(unsigned int size);

namespace {

struct Entry {
    void** set; // null until the first play
    bool tried;
    char path[1];
};

}

void* __cdecl ta_sound_get(const char* path)
{
    Entry* e = (Entry*)GameAlloc(sizeof(Entry) + strlen(path));
    e->set = nullptr;
    e->tried = false;
    strcpy(e->path, path);
    return e;
}

void** __cdecl ta_sound_use(void* handle)
{
    Entry* e = (Entry*)handle;
    if (e == nullptr)
        return nullptr;
    if (!e->tried) {
        e->tried = true;
        e->set = (void**)((Sound*)g_game->sound)->LoadSample(e->path);
    }
    return e->set;
}

void __cdecl ta_sound_put(void* handle)
{
    Entry* e = (Entry*)handle;
    if (e == nullptr)
        return;
    ((Sound*)g_game->sound)->ReleaseSampleSet(e->set);
    GameFreeThunk(e);
}
