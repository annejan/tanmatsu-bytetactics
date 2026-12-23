// SPDX-License-Identifier: LicenseRef-TotalAnnihilation-Derived
//
// Unit scripts (.COB) that load at their first use.
//
// The game loads the script of every unit type when a match starts. With the
// edits in tools/host/overlay.py UnitDef::data holds a handle from
// ta_script_get() instead, and null for a type that has no script file, as
// before. ta_script_use() turns a handle into the script and loads the file
// at the first call, when the first unit of the type is made. The script stays
// loaded until ta_script_put(): the scripts of live units point into it.
//
// The handles and the first units are made on the loading thread, the later
// units on the main thread after that thread has ended. Nothing here is locked.
// Compiled on the game side.

#include <string.h>

#include "files/files_api.h"
#include "util/engine_services.h"

void* __cdecl GameAlloc(unsigned int size);

namespace {

struct Entry {
    CobScriptHeader* script; // null until the first use
    char path[1];
};

}

void* __cdecl ta_script_use(void* handle)
{
    Entry* e = (Entry*)handle;
    if (e != nullptr && e->script == nullptr)
        e->script = LoadCobScript(e->path);
    return e != nullptr ? e->script : nullptr;
}

void __cdecl ta_script_put(void* handle)
{
    Entry* e = (Entry*)handle;
    if (e == nullptr)
        return;
    FreeCobScript(e->script);
    GameFreeThunk(e);
}

// `old` is the type's handle when its script is read again (the "reload"
// console command). A script in use is then loaded at once, as before.
void* __cdecl ta_script_get(void* old, const char* path)
{
    Entry* e = nullptr;
    if (HAPI_FileLengthByName(path) > 0) {
        e = (Entry*)GameAlloc(sizeof(Entry) + strlen(path));
        e->script = nullptr;
        strcpy(e->path, path);
    }
    int used = old != nullptr && ((Entry*)old)->script != nullptr;
    ta_script_put(old);
    if (used)
        ta_script_use(e);
    return e;
}
