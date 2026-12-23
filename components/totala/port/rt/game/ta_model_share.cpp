// SPDX-License-Identifier: LicenseRef-TotalAnnihilation-Derived
//
// Models that load at their first use, one copy of each.
//
// The game loads the model of every unit type and of every feature (wrecks,
// heaps) when a match starts, and the same file again for each feature that
// names it. With the edits in tools/host/overlay.py its tables hold a handle
// from ta_model_get() instead. ta_model_use() turns a handle into the model
// and loads the file at the first call. The last ta_model_put() frees it.
// A model stays loaded until then: live objects point into it.
//
// The handles are made on the loading thread, before the match runs; models
// are used on the main thread after that. Nothing here is locked.
// Compiled on the game side.

#include <string.h>

#include "util/engine_services.h"

void* __stdcall LoadObject3d(const char* name);
void* __cdecl GameAlloc(unsigned int size);

namespace {

struct Entry {
    Entry* next;
    void* model; // null until the first use
    int users;
    char name[1];
};

Entry* s_first;

}

void* __cdecl ta_model_get(const char* name)
{
    for (Entry* e = s_first; e != nullptr; e = e->next) {
        if (_stricmp(e->name, name) == 0) {
            e->users++;
            return e;
        }
    }
    Entry* e = (Entry*)GameAlloc(sizeof(Entry) + strlen(name));
    strcpy(e->name, name);
    e->model = nullptr;
    e->users = 1;
    e->next = s_first;
    s_first = e;
    return e;
}

void* __cdecl ta_model_use(void* handle)
{
    Entry* e = (Entry*)handle;
    if (e != nullptr && e->model == nullptr)
        e->model = LoadObject3d(e->name);
    return e != nullptr ? e->model : nullptr;
}

void __cdecl ta_model_put(void* handle)
{
    for (Entry** at = &s_first; *at != nullptr; at = &(*at)->next) {
        Entry* e = *at;
        if (e != handle)
            continue;
        if (--e->users > 0)
            return;
        *at = e->next;
        if (e->model != nullptr)
            GameFreeThunk(e->model);
        GameFreeThunk(e);
        return;
    }
}
