/* SPDX-License-Identifier: MIT */
/*
 * Which slots of a table are in use, as one bit each.
 *
 * The game keeps room for the most units of ten players, 280 bytes each, and
 * walks over all of it many times a tick to find the few that exist. On the
 * badge each unused slot is a cache miss: build 2 lost 2.2 ms a tick in
 * RecordRadarUnits() alone. These walks visit the same units in the same order.
 *
 * A slot is in use while its unitDefIndex is not 0. The overlay
 * (tools/host/overlay.py) marks it at the three places that write that field.
 * A walk that looks for a flag of living units may use this too, because a
 * unit that goes loses those flags with its number. The bits are not part of
 * the simulation block: the fork's harness must not swap blocks in a match.
 *
 * TA_CHECK_WALK=1 (gen_build.py) stops the program when a walk leaves out a
 * unit.
 */
#ifndef TA_WALK_H
#define TA_WALK_H

enum { TA_UNIT_BYTES = 0x118, TA_WALK_FEATURES = 4096 };
extern unsigned int ta_units_used[65536 / 32];
extern unsigned int ta_features_moving[TA_WALK_FEATURES / 32];
/* Steps of the simulation that follow before the next picture. */
extern int ta_steps_left;
void __cdecl ta_walk_check(const char* base, unsigned int from, unsigned int to);

static inline void ta_bit_put(unsigned int* bits, unsigned int n, int on)
{
    unsigned int bit = 1u << (n & 31);
    bits[n >> 5] = on ? bits[n >> 5] | bit : bits[n >> 5] & ~bit;
}

static inline void ta_unit_mark(const void* units, const void* unit, int on)
{
    ta_bit_put(ta_units_used, ((unsigned int)unit - (unsigned int)units) / TA_UNIT_BYTES, on);
}

/* The first unit in use from u on, or one after last. */
template <class U> static inline U* ta_unit_from(U* u, const void* last, const void* units)
{
    if (u == 0 || (const char*)u > (const char*)last)
        return u;
    unsigned int from = ((unsigned int)u - (unsigned int)units) / TA_UNIT_BYTES;
    unsigned int end = ((unsigned int)last - (unsigned int)units) / TA_UNIT_BYTES;
    unsigned int word = from >> 5, bits = ta_units_used[word] >> (from & 31) << (from & 31);
    while (bits == 0 && word < end >> 5)
        bits = ta_units_used[++word];
    unsigned int found = bits == 0 ? end + 1 : (word << 5) + (unsigned int)__builtin_ctz(bits);
    if (found > end)
        found = end + 1;
#ifdef TA_CHECK_WALK
    ta_walk_check((const char*)units, from, found);
#endif
    return (U*)((char*)units + found * TA_UNIT_BYTES);
}

static inline void ta_feature_moves_put(unsigned int n, int on)
{
    if (n < TA_WALK_FEATURES)
        ta_bit_put(ta_features_moving, n, on);
}

static inline int ta_feature_moves(unsigned int n)
{
    return n >= TA_WALK_FEATURES || (ta_features_moving[n >> 5] >> (n & 31) & 1);
}

#define TA_UNIT_MARK(u, on) ta_unit_mark(g_game->units.get(), (u), (on))
#define TA_UNIT_FROM(u, last) ta_unit_from((u), (last), g_game->units.get())

#endif
