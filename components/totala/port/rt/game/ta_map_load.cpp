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
// ta_map_fits() tells from the header of a map file whether a match on the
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
#include "../link/globals.h"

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

unsigned char* s_tiles;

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
        return kTooLarge;
    memset(head, 0, sizeof head);
    int got = HAPI_readfromfile(file, head, sizeof head);
    HAPI_CloseFile(file);
    if (got < (int)sizeof head || head[WIDTH] <= 0 || head[HEIGHT] <= 0 || head[WIDTH] > 0x4000 || head[HEIGHT] > 0x4000
        || (unsigned int)head[TILE_COUNT] > 0x10000)
        return kTooLarge;
    unsigned int cells = (unsigned int)(head[WIDTH] * head[HEIGHT]);
    if (cells > 0x1000000)
        return kTooLarge;
    return kMatchBytes + (cells / 2 + 1) * kBytesPerTwoCells + (unsigned int)head[TILE_COUNT] * kTileBytes;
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

// 1 when the block has room for a match on this map in which every player
// has all the units that the settings allow.
int __cdecl ta_map_fits(const char* path)
{
    unsigned int units = (unsigned int)g_game->maxUnits_37eec * g_game->numPlayers;
    unsigned int needed = BlockNeeded(path);
    return needed <= kSimBlockBytes && units * kBytesPerUnit <= kSimBlockBytes - needed;
}
