// SPDX-License-Identifier: LicenseRef-TotalAnnihilation-Derived
//
// The part of a pass map around something that moved or changed.
//
// The value of a square is the least of the cells under the footprint, and 3
// becomes 1 when a cell of the edge around it is not 3. The original asks all
// those cells again for each square: 25 for a footprint of 3 by 3. Here each
// cell is asked once. A cell outside the map, or in its last row or column,
// has 0, which gives the same as the original's tests of the whole footprint.
//
// TA_CHECK_WALK=1 (gen_build.py) compares each square with the original way.
// Compiled on the game side.

#include "../../interfaces/host.h"
#include "../../interfaces/ref.h"
#pragma pack(push, 1)
#include "util/vec3.h"
struct Point;
#include "map/cell.h"
#include "network/player.h"
#include "units/unit_def.h"
#include "map/feature.h"
#include "units/unit.h"
#include "game/game.h"
#pragma pack(pop)
#include "map/pass_map.h"
#include "map/terrain.h"
#include "../../link/globals.h"

namespace {

// Does what stands on the cell block it?
inline int Blocked(const Cell* cell, int width, const Feature* features, int featureCount)
{
    unsigned feature = cell->feature;
    if (feature == 0xffff)
        return 0;
    if (feature == 0xfffe) {            // a part of a larger one: ask its corner
        feature = (cell - (cell->offsetY * width + cell->offsetX))->feature;
        if (feature >= 0xfffb)
            return 0;
        return (features[feature].flags >> 6) & 1;
    }
    if (feature >= 0xfffb || (int)feature >= featureCount)
        return 1;
    return (features[feature].flags >> 6) & 1;
}

}

// Squares left..right-1 by top..bottom-1. 0: too large, use the original way.
int ta_pass_cells(PassMap* map, int left, int top, int right, int bottom)
{
    enum { MOST = 640 };
    unsigned char cells[MOST];
    const int w = map->footprintX, h = map->footprintZ;
    const int across = right - left + w + 1, down = bottom - top + h + 1;

    if (w < 1 || h < 1 || across > MOST || down > MOST || across * down > MOST)
        return 0;

    // The same questions as in the original's FootprintValue(), for one cell.
    const int width = g_game->width, height = g_game->height, featureCount = g_game->featureCount;
    const Feature* const features = g_game->features;
    const Unit* const units = g_game->units;
    const int sea = g_game->seaLevel;
    const int lowest = sea - map->maxWaterDepth, highest = sea - map->minWaterDepth;
    const int slope = map->maxSlope, bad = map->badSlope, slope_wet = map->maxWaterSlope, bad_wet = map->badWaterSlope;
    const unsigned stamp = map->lastTick;
    unsigned char* to = cells;
    for (int y = top - 1; y < top - 1 + down; y++) {
        const Cell* cell = g_game->cells + (y * width + left - 1);
        for (int x = left - 1; x < left - 1 + across; x++, cell++) {
            unsigned int v = 0;
            if (x >= 0 && y >= 0 && x + 1 < width && y + 1 < height
                && !(cell->feature != 0xffff && Blocked(cell, width, features, featureCount))) {
                const UnitPassMapView* unit = cell->unit != 0 ? (const UnitPassMapView*)&units[cell->unit] : nullptr;
                const int low = cell->low, high = cell->high;
                if ((unit == nullptr || (unit->unit && unit->unit->lastTick >= stamp)) && low >= lowest && high <= highest) {
                    const int step = (high - low) & 0xff;
                    if (low < sea)
                        v = step <= bad_wet ? 3 : step <= slope_wet;
                    else
                        v = step <= bad ? 3 : step <= slope;
                }
            }
            *to++ = (unsigned char)v;
        }
    }

    for (int y = top; y < bottom; y++) {
        for (int x = left; x < right; x++) {
            // The footprint with its edge, from the corner up and to the left.
            const unsigned char* row = cells + (y - top) * across + (x - left);
            unsigned int v = 3;
            for (int j = 1; j <= h && v != 0; j++)
                for (int i = 1; i <= w; i++)
                    v &= row[j * across + i];       /* 0, 1 or 3: & gives the least */
            if (v == 3) {
                unsigned int edge = 3;
                for (int i = 0; i < w + 2; i++)
                    edge &= row[i] & row[(h + 1) * across + i];
                for (int j = 1; j <= h; j++)
                    edge &= row[j * across] & row[j * across + w + 1];
                if (edge != 3)
                    v = 1;
            }
#ifdef TA_CHECK_WALK
            if (v != GetPassMapFootprintValueWithEdgeStrips(map, x, y))
                host_fatal(0, "ta_pass_cells", "a square of a pass map differs");
#endif
            unsigned int* p = &map->cells[(y >> 4) * map->width + x];
            const int shift = (y & 0xf) * 2;
            *p = (*p & ~(3u << shift)) | (v << shift);
        }
    }
    return 1;
}
