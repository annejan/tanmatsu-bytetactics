// SPDX-License-Identifier: MIT
//
// One copy of each feature model.
//
// Many features (the wrecks and heaps that units leave) name the same small
// model file. The game loads the file again for each of them. These two
// functions stand in for its load and its free (tools/host/overlay.py): the
// first user loads a model, the last one frees it. The game does not write
// into a model per feature, only per drawing, so users can share it.
// Compiled on the game side.

#include <string.h>

#include "util/engine_services.h"

void* __stdcall LoadObject3d(const char* name);
void* __cdecl GameAlloc(unsigned int size);

namespace {

struct Shared {
    char name[60];
    void* model; // null: a free entry
    int users;
};

const int kMost = 1024;
Shared* s_table;
int s_count;
int s_live;

}

void* __cdecl ta_model_get(const char* name)
{
    if (strlen(name) >= sizeof s_table->name)
        return LoadObject3d(name);
    if (s_table == nullptr)
        s_table = (Shared*)GameAlloc(kMost * sizeof(Shared));
    Shared* empty = nullptr;
    for (int i = 0; i < s_count; i++) {
        Shared* e = &s_table[i];
        if (e->model == nullptr) {
            empty = e;
        } else if (_stricmp(e->name, name) == 0) {
            e->users++;
            return e->model;
        }
    }
    void* model = LoadObject3d(name);
    if (empty == nullptr) {
        if (s_count == kMost)
            return model;
        empty = &s_table[s_count++];
    }
    strcpy(empty->name, name);
    empty->model = model;
    empty->users = 1;
    s_live++;
    return model;
}

void __cdecl ta_model_put(void* model)
{
    for (int i = 0; i < s_count; i++) {
        Shared* e = &s_table[i];
        if (e->model != model)
            continue;
        if (--e->users > 0)
            return;
        e->model = nullptr;
        s_live--;
        break;
    }
    GameFreeThunk(model);
    if (s_live == 0 && s_table != nullptr) {
        GameFreeThunk(s_table);
        s_table = nullptr;
        s_count = 0;
    }
}
