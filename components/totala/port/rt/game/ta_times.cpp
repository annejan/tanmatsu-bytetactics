// SPDX-License-Identifier: MIT
//
// Where the time of a match goes, every 10 seconds in the log. The game has
// marks between its parts for its "profile bars"; the overlay sends each of
// them here too. The clock has milliseconds, but the parts follow each other
// without a gap, so the sums over thousands of marks are right.
// Compiled on the game side.

#include <stdio.h>
#include <string.h>

#include "../../interfaces/host.h"

namespace {

const unsigned int kPeriod = 10000;

// The first nine are the numbers of the game's own marks.
enum { NETWORK, UNITS, PLAYERS, DRAW_REST, DRAW_UNITS, DRAW_FOG, EFFECTS, WEAPONS, OTHER, HAND_OVER, PARTS };

unsigned int s_part[PARTS], s_last, s_start, s_pictures;
int s_ticks;

} // namespace

// The time since the last mark belongs to `part`.
extern "C" void __cdecl ta_time_mark(int part, unsigned int now)
{
    if (part < 0 || part >= PARTS)
        return;
    s_part[part] += now - s_last;
    s_last = now;
    if (part == HAND_OVER)
        s_pictures++;
}

// After the steps of a picture.
extern "C" void __cdecl ta_time_report(int ticks, int units)
{
    unsigned int length = s_last - s_start;
    if (length < kPeriod)
        return;
    // A new match or a stay in a menu: nothing to tell.
    if (ticks > s_ticks && length < 2 * kPeriod) {
        char line[320];
        sprintf(line,
                "time: %u ms: %d steps, %u pictures, %d units; ms: units %u, weapons %u, players %u, effects %u, "
                "network %u; map and panels %u, things %u, fog %u, hand-over %u; the rest and waits %u\n",
                length, ticks - s_ticks, s_pictures, units, s_part[UNITS], s_part[WEAPONS], s_part[PLAYERS],
                s_part[EFFECTS], s_part[NETWORK], s_part[DRAW_REST], s_part[DRAW_UNITS], s_part[DRAW_FOG],
                s_part[HAND_OVER], s_part[OTHER]);
        host_log(line);
    }
    memset(s_part, 0, sizeof(s_part));
    s_start = s_last;
    s_pictures = 0;
    s_ticks = ticks;
}
