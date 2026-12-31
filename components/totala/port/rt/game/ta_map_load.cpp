// SPDX-License-Identifier: LicenseRef-TotalAnnihilation-Derived
//
// Loads a map file (.TNT) without holding its tile pictures twice.
//
// The game reads the whole map file into one block, copies the pictures of
// its 32x32 tiles into a second block (TILE SET), and then frees the first.
// The pictures are most of the file. ta_map_load() reads them straight into
// the TILE SET block, which it allocates first, and returns the rest of the
// file in one block. The section offsets in that block's header are changed
// to match, so LoadTntMap() reads it as before. ta_map_tiles() then gives the
// TILE SET block to the caller (edits in tools/host/overlay.py).
//
// On the badge the simulation block has one fixed size (state/block.h, with
// the edits for TA_BADGE=1) and the TILE SET is allocated in it: a small map
// leaves much of the block free, and the heap need not have a hole of up to
// some megabytes. A large map with few tiles and a small map with many fit in
// the same block.
//
// ta_map_fits_units() tells from the header of a map file whether a match on the
// map has room in memory. The menu asks it before a match starts.
//
// Used on the loading thread and by the menu, never at the same time.
// Compiled on the game side.

#include <stdio.h>
#include <string.h>

#include "files/files_api.h"
#include "state/block.h"
#include "util/engine_services.h"
#pragma pack(push, 1)
#include "game/game.h"
#pragma pack(pop)
#include "../interfaces/host.h"
#include "../interfaces/seams.h"
#include "../link/globals.h"

void __stdcall LoadFeatureFileList();
void __cdecl FreeFeatureFileList();
TdfFile* __stdcall FindFeatureFile(const char* name);
void* __cdecl GameAlloc(unsigned int size);
extern "C" unsigned int __cdecl tacrt_heap_free(void);

namespace {

// The words of the header, as LoadTntMap() reads them.
enum { VERSION, WIDTH, HEIGHT, TILE_MAP, CELLS, TILES, TILE_COUNT, FEATURE_COUNT, FEATURES, SEA,
       RADAR_2000 = 10, RADAR_1020 = 14, HEADER_WORDS = 16 };

const int kTileBytes = 32 * 32;
const int kReadBytes = 65536; // one block of an archive

// The badge build: a simulation block that cannot grow.
const bool kFixedBlock = kSimBlockCeilingBytes == kSimBlockBytes;

// What a match needs in the block, measured with SimHighWater() on the PC:
// 2.4 MB, 22.5 bytes per map cell, 4.9 KB per unit on the map.
const unsigned int kMatchBytes = 2500000;
const unsigned int kBytesPerTwoCells = 46;
const unsigned int kBytesPerUnit = 5000;
const unsigned int kTooLarge = 0xffffffff;
const unsigned int kNotRead = 0xfffffffe;

const unsigned int kLeastLimit = 100; // units a player, in kMatchBytes and at the least in a skirmish
const unsigned int kTableBytes = 10 * (280 + 12);
const unsigned int kLimitStep = 10;
// Above the least limit, room for the wrecks and what ta_room.cpp keeps free.
const unsigned int kSpareUnits = 60;

// The heap: what a match takes without the pictures of its features, and what
// a battle with many kinds of units and sounds takes later.
const unsigned int kMatchHeap = 3700u << 10;
const unsigned int kBattleHeap = 2500u << 10;
// Free in the heap when the player starts a skirmish: 10.9 MB on the badge.
const unsigned int kMenuHeap = 10800u << 10;
// All of these at 640x480. A larger picture takes more for each of its pixels
// above that: four frames, and 2.6 bytes in the cache of the units' pictures
// (InitUnitPictureCache()). 507 KB at 800x480.
const int kMenuPixels = 640 * 480;
const int kManyFeatures = 75; // kinds; a map with fewer never had too many pictures

struct FeatureName {
    int index;
    char name[128];
};

unsigned char* s_tiles;
unsigned int s_wanted = kLeastLimit; // the unit limit of the settings

// Reads bytes in small steps, so that the progress bar moves.
void ReadPart(FileHandle* file, unsigned char* to, int bytes, int* done, int size)
{
    while (bytes > 0) {
        int n = bytes < kReadBytes ? bytes : kReadBytes;
        HAPI_readfromfile(file, to, n);
        to += n;
        bytes -= n;
        *done += n;
        g_game->loadProgress = size >= 100 ? *done / (size / 100) * 9 / 10 : 90;
    }
}

// The bytes a match on this map takes in the block, without its units.
unsigned int BlockNeeded(const char* path)
{
    int head[HEADER_WORDS];
    FileHandle* file = path != nullptr ? HAPI_OpenFileRead(path) : nullptr;
    if (file == nullptr)
        return kNotRead;
    memset(head, 0, sizeof head);
    int got = HAPI_readfromfile(file, head, sizeof head);
    HAPI_CloseFile(file);
    if (got < (int)sizeof head)
        return kNotRead;
    if (head[WIDTH] <= 0 || head[HEIGHT] <= 0 || head[WIDTH] > 0x4000 || head[HEIGHT] > 0x4000
        || (unsigned int)head[TILE_COUNT] > 0x10000)
        return kTooLarge;
    unsigned int cells = (unsigned int)(head[WIDTH] * head[HEIGHT]);
    if (cells > 0x1000000)
        return kTooLarge;
    return kMatchBytes + (cells / 2 + 1) * kBytesPerTwoCells + (unsigned int)head[TILE_COUNT] * kTileBytes;
}

// The bytes of the picture files of the features on a map. A map with city
// buildings has up to 20 MB of them; the other maps have 4 MB at most.
unsigned int FeaturePictures(const char* path)
{
    int head[HEADER_WORDS];
    FileHandle* file = HAPI_OpenFileRead(path);
    if (file == nullptr)
        return 0;
    memset(head, 0, sizeof head);
    HAPI_readfromfile(file, head, sizeof head);
    int count = head[FEATURE_COUNT];
    if (count <= kManyFeatures || count > 0x1000) {
        HAPI_CloseFile(file);
        return 0;
    }
    FeatureName* names = (FeatureName*)GameAlloc(count * sizeof(FeatureName));
    memset(names, 0, count * sizeof(FeatureName));
    HAPI_SeekFile(file, head[FEATURES]);
    HAPI_readfromfile(file, names, count * sizeof(FeatureName));
    HAPI_CloseFile(file);

    unsigned int bytes = 0;
    LoadFeatureFileList();
    for (int i = 0; i < count; i++) {
        // The name of the feature makes place for the name of its pictures.
        char gaf[sizeof names->name];
        names[i].name[sizeof names->name - 1] = 0;
        TdfFile* found = FindFeatureFile(names[i].name);
        gaf[0] = 0;
        if (found != nullptr)
            found->GetString(gaf, "filename", sizeof gaf, "");
        strcpy(names[i].name, gaf);
        bool counted = gaf[0] == 0;
        for (int k = 0; k < i && !counted; k++)
            counted = _stricmp(names[k].name, gaf) == 0;
        if (counted)
            continue;
        char full[256];
        BuildDataPath(full, "anims", gaf, "GAF");
        bytes += HAPI_FileLengthByName(full);
    }
    FreeFeatureFileList();
    GameFreeThunk(names);
    return bytes;
}

// What the picture of a match takes more than the menus'.
unsigned int LargerPicture()
{
    int more = g_game->width_37f1b * g_game->height_37f1f - kMenuPixels;
    return more > 0 ? (unsigned int)more * 33 / 5 : 0;
}

void MoveOffset(int* head, int word, int from, int by)
{
    if (head[word] >= from)
        head[word] -= by;
}

}

void* __cdecl ta_map_load(const char* path)
{
    FileHandle* file = HAPI_OpenFileRead(path);
    if (file == nullptr)
        FatalError(path);
    if (kFixedBlock && BlockNeeded(path) > kSimBlockBytes - 100 * kBytesPerUnit)
        FatalError("This map is too large for the memory of this device.");
    int size = HAPI_FileLength(file);
    int head[HEADER_WORDS];
    memset(head, 0, sizeof head);
    HAPI_readfromfile(file, head, sizeof head);

    int from = head[TILES];
    int bytes = head[TILE_COUNT] * kTileBytes;
    // A file that is not a map, or whose sections do not fit in it, is read
    // whole; LoadTntMap() reports an unknown version.
    if ((head[VERSION] != 0x1020 && head[VERSION] != 0x2000) || head[TILE_COUNT] < 0 || head[TILE_COUNT] > 0x10000
        || from < (int)sizeof head || from > size)
        from = size, bytes = 0;
    int inFile = bytes < size - from ? bytes : size - from;

    unsigned int* set = (unsigned int*)(kFixedBlock ? SimAllocTagged("TILE SET", bytes + 8)
                                                    : GameAllocIgnoreTag("TILE SET", bytes + 8));
    unsigned char* rest = (unsigned char*)GameAllocIgnoreTag(path, size - inFile);
    s_tiles = (unsigned char*)set;
    set[0] = bytes / kTileBytes;

    int done = 0;
    HAPI_SeekFile(file, 0);
    ReadPart(file, rest, from, &done, size);
    ReadPart(file, s_tiles + 8, inFile, &done, size);
    memset(s_tiles + 8 + inFile, 0, bytes - inFile);
    ReadPart(file, rest + from, size - from - inFile, &done, size);
    HAPI_CloseFile(file);

    if (inFile != 0) {
        int* h = (int*)rest;
        MoveOffset(h, TILE_MAP, from + inFile, inFile);
        MoveOffset(h, CELLS, from + inFile, inFile);
        MoveOffset(h, FEATURES, from + inFile, inFile);
        MoveOffset(h, h[VERSION] == 0x1020 ? RADAR_1020 : RADAR_2000, from + inFile, inFile);
    }
    return rest;
}

void* __cdecl ta_map_tiles(void)
{
    void* set = s_tiles;
    s_tiles = nullptr;
    return set;
}

// The room for units when the match takes `needed` bytes without them. Above
// the least limit the tables of the units are larger too: 280 bytes for each
// unit of ten players, and 12 more.
static bool Fits(unsigned int needed, unsigned int limit, unsigned int units)
{
    if (needed >= kNotRead)
        return false;
    if (limit > kLeastLimit)
        needed += (limit - kLeastLimit) * kTableBytes;
    return needed <= kSimBlockBytes && units * kBytesPerUnit <= kSimBlockBytes - needed;
}

// 1 when the heap has room for the pictures of the features on this map.
static bool PicturesFit(const char* path)
{
    unsigned int pictures = FeaturePictures(path);
    return pictures == 0 || pictures + LargerPicture() + kMatchHeap + kBattleHeap <= tacrt_heap_free();
}

// 1 when there is room for a match on this map with this many units: in the
// block, and in the heap for the pictures of the map. Two missions of Battle
// Tactics have too many pictures (Krocark Firebase Complex and Black Box).
int __cdecl ta_map_fits_units(const char* path, unsigned int units)
{
    if (!kFixedBlock)
        return 1;
    // ta_map_load() asks for the room of 100 units.
    if (units < 100)
        units = 100;
    unsigned int limit = g_seams.mission->GetGameType() == 1 ? g_game->maxUnitsSetting : g_game->maxUnits_37eec;
    return Fits(BlockNeeded(path), limit, units) && PicturesFit(path);
}

// 1 when a skirmish of two players can fit on this map, -1 when the map could
// not be read. For the list of maps
// (ta_map_list.cpp), which is kept on the card: so it does not look at the
// memory that is free at this moment.
int __cdecl ta_map_listed_fits(const char* path)
{
    if (!kFixedBlock)
        return 1;
    unsigned int needed = BlockNeeded(path);
    if (needed == kNotRead)
        return -1;
    return Fits(needed, kLeastLimit, 2 * kLeastLimit)
           && FeaturePictures(path) + kMatchHeap + kBattleHeap <= kMenuHeap;
}

// The game calls this once, when it has read the settings.
void __cdecl ta_unit_limit_wanted(int limit)
{
    s_wanted = limit;
}

// 1 when a skirmish on this map has room for 100 units of every player and for
// the pictures of the map. Then it also sets the unit limit of the match: as
// many as there is room for when every player has them all, up to the limit of
// the settings. The menu asks this when the player starts a skirmish. A saved game brings its own limit.
int __cdecl ta_skirmish_fits(const char* path)
{
    if (!kFixedBlock)
        return 1;
    unsigned int limit = s_wanted < kLeastLimit ? s_wanted : kLeastLimit;
    unsigned int needed = BlockNeeded(path);
    if (!Fits(needed, limit, kLeastLimit * g_game->numPlayers))
        return 0;
    if (!PicturesFit(path))
        return 0;
    while (limit + kLimitStep <= s_wanted
           && Fits(needed, limit + kLimitStep, (limit + kLimitStep) * g_game->numPlayers + kSpareUnits))
        limit += kLimitStep;
    g_game->maxUnits_37eec = (unsigned short)limit;
    char line[80];
    sprintf(line, "room: up to %u units for each of %d players\n", limit, (int)g_game->numPlayers);
    host_log(line);
    return 1;
}
