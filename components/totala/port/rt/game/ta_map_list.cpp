// SPDX-License-Identifier: LicenseRef-TotalAnnihilation-Derived
//
// The list of skirmish maps, made once and kept on the card.
//
// The game makes this list once in a run: it reads and parses the .ota file of
// every map, and keeps those with a schema for a skirmish. The original data
// has 275 of these files, 12.6 MB unpacked, and 98% of that belongs to the maps
// of the campaigns. On the badge the menu stood still for 17 seconds.
//
// With the edits in tools/host/overlay.py LoadMapList() asks here for each file
// name. The names that belong in the list are in maplist.txt, in the folder of
// the settings, with a key made of the names of all map files, of the names and
// sizes of the archives, and of the sizes of map files outside an archive. When
// the key differs, the list is made again:
//
//   - a file without the word "network" cannot have a schema for a skirmish
//     (Mission::SelectSchema()), so it is not parsed;
//   - a map that cannot fit in the badge's memory with two players is left out
//     (ta_map_listed_fits() in ta_map_load.cpp). ta_skirmish_fits() still
//     decides when the match starts, with the players there are then.
//
// The list is not kept when a file could not be read: the next start tries again.
//
// Used by the menus only, on the main thread. Compiled on the game side.

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "files/files_api.h"
#include "util/engine_services.h"
#pragma pack(push, 1)
#include "game/game.h"
#pragma pack(pop)
#include "../interfaces/host.h"
#include "../interfaces/seams.h"
#include "../link/globals.h"

void* __cdecl GameAlloc(unsigned int size);
void* __cdecl GameReallocTagged(void* p, const char* name, unsigned int size);
unsigned int __cdecl ta_archives_key(void); // files/hpi.cpp, added by overlay.py
int __cdecl ta_map_listed_fits(const char* path); // ta_map_load.cpp

namespace {

const char kFile[] = "maplist.txt";
const char kTitle[] = "Total Annihilation, skirmish maps";
const int kVersion = 1; // higher when another rule decides what is in the list
const int kFirstPart = 65536;
const int kMostBytes = 1 << 20; // of maplist.txt

unsigned int s_key;
unsigned int s_start;
char* s_names; // of the list, each ended by a zero
int s_bytes;
int s_count;
bool s_known; // s_names came from the card
int s_looked;
bool s_doubt; // a file could not be read

void Hash(const char* text)
{
    for (; *text != 0; text++)
        s_key = (s_key ^ (unsigned char)tolower((unsigned char)*text)) * 16777619u;
    s_key = (s_key ^ 0xffu) * 16777619u;
}

// The size of a map file, when it is outside an archive.
void HashLoose(const char* name, const char* ending)
{
    char base[256], path[256];
    strcpy(base, name);
    StripExtension(base);
    BuildDataPath(path, "Maps", base, ending);
    void* file = host_file_open_read(path);
    if (file == nullptr)
        return;
    s_key = (s_key ^ (unsigned int)host_file_size(file)) * 16777619u;
    host_file_close(file);
}

void Forget()
{
    if (s_names != nullptr)
        GameFreeThunk(s_names);
    s_names = nullptr;
    s_bytes = 0;
    s_count = 0;
}

void Title(char* line)
{
    sprintf(line, "%s, version %d, key %08x\n", kTitle, kVersion, s_key);
}

// Reads maplist.txt. False when it is not there, is of other files or is not whole.
bool Read()
{
    char title[100], end[40];
    void* file = host_file_open_read(kFile);
    if (file == nullptr)
        return false;
    int size = host_file_size(file);
    char* text = size > 0 && size < kMostBytes ? (char*)GameAlloc(size + 1) : nullptr;
    bool good = text != nullptr && host_file_read(file, text, size) == (unsigned int)size;
    host_file_close(file);
    Title(title);
    good = good && (unsigned int)size > strlen(title) && memcmp(text, title, strlen(title)) == 0;
    if (good) {
        text[size] = 0;
        for (char* p = text; *p != 0; p++) {
            if (*p == '\n') {
                *p = 0;
                s_count++;
            }
        }
        // The first line is the title and the last one counts the others.
        s_count -= 2;
        sprintf(end, "end, %d maps", s_count);
        int at = size - 1 - (int)strlen(end);
        good = s_count >= 0 && at > 0 && strcmp(text + at, end) == 0;
        if (good) {
            s_bytes = at - (int)strlen(title);
            s_names = (char*)GameAlloc(s_bytes + 1);
            memcpy(s_names, text + strlen(title), s_bytes);
        }
    }
    if (text != nullptr)
        GameFreeThunk(text);
    if (!good)
        s_count = 0;
    return good;
}

void Write()
{
    char line[100];
    void* file = host_file_create(kFile, 0);
    if (file == nullptr)
        return;
    Title(line);
    host_file_write(file, line, strlen(line));
    for (int at = 0; at < s_bytes; at += strlen(s_names + at) + 1) {
        host_file_write(file, s_names + at, strlen(s_names + at));
        host_file_write(file, "\n", 1);
    }
    sprintf(line, "end, %d maps\n", s_count);
    host_file_write(file, line, strlen(line));
    host_file_close(file);
}

bool HasWord(const char* text, int size, const char* word)
{
    int length = (int)strlen(word);
    for (int i = 0; i + length <= size; i++) {
        int k = 0;
        while (k < length && tolower((unsigned char)text[i + k]) == word[k])
            k++;
        if (k == length)
            return true;
    }
    return false;
}

// 1 when the file has the word that names a schema for a skirmish.
bool MayBeSkirmish(const char* path)
{
    FileHandle* file = HAPI_OpenFileRead(path);
    if (file == nullptr) {
        s_doubt = true;
        return false;
    }
    // In pieces, each with the end of the one before it.
    const int kKeep = 8;
    int left = HAPI_FileLength(file);
    int piece = left < kFirstPart ? left : kFirstPart;
    char* text = (char*)GameAlloc(piece + kKeep);
    bool found = false;
    int kept = 0;
    while (left > 0 && !found) {
        int n = left < piece ? left : piece;
        int got = HAPI_readfromfile(file, text + kept, n);
        if (got <= 0) {
            s_doubt = true;
            break;
        }
        found = HasWord(text, kept + got, "network");
        int all = kept + got;
        kept = all < kKeep ? all : kKeep;
        memmove(text, text + all - kept, kept);
        left -= got;
    }
    HAPI_CloseFile(file);
    GameFreeThunk(text);
    return found;
}

}

void __cdecl ta_maps_begin(void)
{
    Forget();
    s_start = host_time_ms();
    s_key = 2166136261u ^ ta_archives_key();
    s_looked = 0;
    s_doubt = false;
}

// The name of each map file, before ta_maps_open().
void __cdecl ta_maps_name(const char* name)
{
    Hash(name);
    HashLoose(name, "OTA");
    HashLoose(name, "TNT");
    s_looked++;
}

void __cdecl ta_maps_open(void)
{
    s_known = Read();
}

// 1 when the map belongs in the list. `path` is its .ota file.
int __cdecl ta_maps_has(const char* name, const char* path)
{
    if (s_known) {
        for (int at = 0; at < s_bytes; at += strlen(s_names + at) + 1)
            if (_stricmp(s_names + at, name) == 0)
                return 1;
        return 0;
    }
    if (!MayBeSkirmish(path))
        return 0;
    TdfFile parser;
    if (parser.LoadFile(path) == 0 || g_seams.mission->SelectSchema(3, &parser, 0) == 0)
        return 0;
    char base[256], tnt[256];
    strcpy(base, name);
    StripExtension(base);
    BuildDataPath(tnt, "Maps", base, "TNT");
    FileHandle* file = HAPI_OpenFileRead(tnt);
    if (file == nullptr) {
        s_doubt = true;
        return 0;
    }
    HAPI_CloseFile(file);
    if (!ta_map_listed_fits(tnt))
        return 0;
    int length = (int)strlen(name) + 1;
    s_names = (char*)GameReallocTagged(s_names, "MAP LIST", s_bytes + length);
    strcpy(s_names + s_bytes, name);
    s_bytes += length;
    s_count++;
    return 1;
}

// `whole`: every file was looked at.
void __cdecl ta_maps_end(int whole)
{
    if (!s_known && whole && !s_doubt)
        Write();
    char line[120];
    sprintf(line, "maps: %d of %d files are skirmish maps that fit, %s, %u ms\n", s_count, s_looked,
            s_known ? "from maplist.txt" : s_doubt ? "looked at each, some not readable" : "looked at each", host_time_ms() - s_start);
    host_log(line);
    Forget();
}
