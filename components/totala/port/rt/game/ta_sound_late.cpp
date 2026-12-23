// SPDX-License-Identifier: LicenseRef-TotalAnnihilation-Derived
//
// Sound effects that load at their first play.
//
// The game loads every sound of ALLSOUND.TDF when the program starts and the
// sounds of the weapons when a match loads. With the edits in
// tools/host/overlay.py its table holds handles from ta_sound_get() instead.
// ta_sound_use() turns a handle into the sample set and reads the file at the
// first call. A file that cannot be read is tried once, as before.
//
// On the badge the heap is small. When it runs low, a sound that is not
// loaded stays silent this time, and the sounds that do not play are freed:
// the memory is for the models and scripts of units, which the game cannot do
// without.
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
extern "C" unsigned int __cdecl tacrt_heap_free(void); // crt/src/tacrt_alloc.c
extern "C" int __cdecl host_sound_buffer_status(void* buffer);

namespace {

// What the models and scripts of later units, pictures and saved games may
// still need. As much as ta_room.cpp keeps for one more unit.
const unsigned int kHeapToKeep = 1536u << 10;

struct Entry {
    Entry* next;
    void** set; // null until the first play
    bool tried;
    char path[1];
};

Entry* s_first;

bool Plays(void** set)
{
    for (int i = 0; i < 4; i++)
        if (set[i] != nullptr && host_sound_buffer_status(set[i]) > 0)
            return true;
    return false;
}

void FreeSilentSounds()
{
    for (Entry* e = s_first; e != nullptr; e = e->next) {
        if (e->set == nullptr || Plays(e->set))
            continue;
        ((Sound*)g_game->sound)->ReleaseSampleSet(e->set);
        e->set = nullptr;
        e->tried = false;
    }
}

}

// Frees the sounds that do not play. They load again at their next play.
void __cdecl ta_sound_free_silent(void)
{
    FreeSilentSounds();
}

void* __cdecl ta_sound_get(const char* path)
{
    Entry* e = (Entry*)GameAlloc(sizeof(Entry) + strlen(path));
    e->set = nullptr;
    e->tried = false;
    strcpy(e->path, path);
    e->next = s_first;
    s_first = e;
    return e;
}

void** __cdecl ta_sound_use(void* handle)
{
    Entry* e = (Entry*)handle;
    if (e == nullptr)
        return nullptr;
    if (!e->tried) {
        if (tacrt_heap_free() < kHeapToKeep) {
            FreeSilentSounds();
            return nullptr;
        }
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
    for (Entry** at = &s_first; *at != nullptr; at = &(*at)->next) {
        if (*at == e) {
            *at = e->next;
            break;
        }
    }
    ((Sound*)g_game->sound)->ReleaseSampleSet(e->set);
    GameFreeThunk(e);
}
