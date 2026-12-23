// SPDX-License-Identifier: LicenseRef-TotalAnnihilation-Derived
//
// Feature definitions (features\*.tdf), with a few files in memory at a time.
//
// The game parses every feature file when a match loads and keeps all of
// them, about 54,000 small blocks, until the feature types are made. With the
// edits in tools/host/overlay.py ta_feature_file() reads each file once and
// keeps the names of its records, and ta_feature_find() reads a file again
// when a record of it is wanted.
//
// ResolveFeatureLinks() holds one record while it looks up at most three
// others. The files used last stay, so with four files its record stays valid.
//
// Used on the loading thread only. Compiled on the game side.

#include <string.h>

#include "util/engine_services.h"

void* __cdecl GameAlloc(unsigned int size);
void* __cdecl GameReallocTagged(void* p, const char* name, unsigned int size);

namespace {

const int kKept = 4;

struct File {
    File* next;
    char* names; // the names of its records, each ended by a zero
    unsigned int bytes;
    char path[1];
};

struct Kept {
    File* file;
    TdfFile* parsed;
};

File* s_first;
File* s_last;
Kept s_kept[kKept]; // the file used last comes first

TdfFile* Parse(const char* path)
{
    TdfFile* parsed = new TdfFile;
    if (parsed->LoadFile(path))
        return parsed;
    delete parsed;
    return nullptr;
}

void Drop(Kept* kept)
{
    delete kept->parsed;
    kept->file = nullptr;
    kept->parsed = nullptr;
}

TdfFile* Use(File* file)
{
    int at = 0;
    while (at < kKept - 1 && s_kept[at].file != file)
        at++;
    if (s_kept[at].file != file) {
        Drop(&s_kept[at]);
        s_kept[at].parsed = Parse(file->path);
        s_kept[at].file = file;
    }
    Kept used = s_kept[at];
    for (; at > 0; at--)
        s_kept[at] = s_kept[at - 1];
    s_kept[0] = used;
    return used.parsed;
}

}

void __cdecl ta_feature_file(const char* path)
{
    TdfFile* parsed = Parse(path);
    if (parsed == nullptr)
        return;
    File* file = (File*)GameAlloc(sizeof(File) + strlen(path));
    strcpy(file->path, path);
    file->next = nullptr;
    file->names = nullptr;
    file->bytes = 0;
    unsigned int room = 0;
    for (int i = 0; parsed->SelectRecordAt(i); i++) {
        const char* name = parsed->current->name;
        unsigned int bytes = (unsigned int)strlen(name) + 1;
        if (file->bytes + bytes > room) {
            room = file->bytes + bytes + 256;
            file->names = (char*)GameReallocTagged(file->names, "Feature Names", room);
        }
        memcpy(file->names + file->bytes, name, bytes);
        file->bytes += bytes;
        parsed->ResetCurrentRecord();
    }
    delete parsed;
    if (s_last != nullptr)
        s_last->next = file;
    else
        s_first = file;
    s_last = file;
}

TdfFile* __cdecl ta_feature_find(const char* name)
{
    for (File* file = s_first; file != nullptr; file = file->next) {
        for (unsigned int at = 0; at < file->bytes; at += (unsigned int)strlen(file->names + at) + 1) {
            if (_stricmp(file->names + at, name) != 0)
                continue;
            TdfFile* parsed = Use(file);
            if (parsed == nullptr)
                return nullptr;
            parsed->ResetCurrentRecord();
            return parsed->SelectRecord(name) ? parsed : nullptr;
        }
    }
    return nullptr;
}

void __cdecl ta_feature_files_free(void)
{
    for (int i = 0; i < kKept; i++)
        Drop(&s_kept[i]);
    while (s_first != nullptr) {
        File* next = s_first->next;
        GameFreeThunk(s_first->names);
        GameFreeThunk(s_first);
        s_first = next;
    }
    s_last = nullptr;
}
