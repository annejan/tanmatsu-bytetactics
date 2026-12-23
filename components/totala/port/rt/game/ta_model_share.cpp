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
// ta_model_use() returns null when the file cannot be read. CreateUnit and
// PlaceFeature ask for the model first (ta_room.cpp) and then make nothing, so
// every object that exists has its model. The game's LoadObject3d ends the
// program instead.
//
// The handles are made on the loading thread, before the match runs; models
// are used on the main thread after that. Nothing here is locked.
// Compiled on the game side.

#include <stdio.h>
#include <string.h>

#include "../../interfaces/host.h"
#include "util/engine_services.h"

void* __cdecl GameAlloc(unsigned int size);

namespace {

struct Entry {
    Entry* next;
    void* model; // null until the first use
    int users;
    char name[1];
};

Entry* s_first;

// The game's LoadObject3d, without the end of the program.
void* Load(const char* name)
{
    char path[256];
    BuildDataPath(path, "objects3d", name, "3DO");
    Object3do* model = (Object3do*)Load3do(path);
    if (model == nullptr) {
        char line[300];
        sprintf(line, "model: cannot read %s\n", path);
        host_log(line);
        return nullptr;
    }
    MirrorObject(model);
    BindModelTextures(model, name);
    return model;
}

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
        e->model = Load(e->name);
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
