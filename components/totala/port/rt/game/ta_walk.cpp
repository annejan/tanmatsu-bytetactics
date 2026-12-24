// SPDX-License-Identifier: MIT
//
// The bits of ta_walk.h: which unit slots are in use, which features move.
// Compiled on the game side.

#include <string.h>

#include "../../interfaces/host.h"
#include "../ta_walk.h"

unsigned int ta_units_used[65536 / 32];
unsigned int ta_features_moving[TA_WALK_FEATURES / 32];
int ta_steps_left;

// Offsets of a unit's unitDefIndex and flags; 0x10000000 is a living unit,
// 0x30 a selected or selectable one.
void __cdecl ta_walk_check(const char* base, unsigned int from, unsigned int to)
{
    for (; from < to; from++) {
        const char* unit = base + from * TA_UNIT_BYTES;
        if (*(const unsigned short*)(unit + 0xa6) != 0 || (*(const unsigned int*)(unit + 0x110) & 0x10000030) != 0)
            host_fatal(0, "ta_walk", "a walk over the units left one out");
    }
}
