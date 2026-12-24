/* SPDX-License-Identifier: MIT */
/* Compares ta_fast.h with the fork's bit-exact library: maths_test.sh. */
#include <stdio.h>
#include <stdlib.h>

#include "bx_game.h"
#include "bx_libcmt.h"
#include "internal.h"
#include "bx_tables.h"
#include "ta_fast.h"

static bx_u64 state = 88172645463325252ull;
static bx_u64 next(void)
{
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return state * 0x2545f4914f6cdd1dull;
}

/* Numbers of every size, and those next to a power of two. */
static bx_u64 mantissa(void)
{
    bx_u64 v = next();
    switch (next() & 7) {
    case 0: v = 0; break;
    case 1: v = ~(bx_u64)0 << (next() & 63); break;
    case 2: v = ~(bx_u64)0; break;
    case 3: v = (bx_u64)1 << (next() & 63); break;
    case 4: v = (bx_u64)(next() & 0xffffffffu) << 32; break;
    case 5: v &= ~(bx_u64)0 << (next() & 63); break;
    }
    return v | (bx_u64)1 << 63;
}

static int number(void)
{
    bx_u64 v = next();
    int n = (int)(v >> 32) >> (v & 31);
    return (v & 0x700) == 0 ? (int)0x80000000 : (v & 0x700) == 0x100 ? 0x7fffffff - (int)(v >> 60) : n;
}

static long slow_turns;
static void counted(short angle, int *xy)
{
    slow_turns++;
    bx_RotatePoint2D(angle, xy);
}

/* The game's RotateByAngles(). */
static void by_angles(const bx_i16 *turns, int *p)
{
    int one[2] = { p[0], p[1] }, two[2];
    bx_RotatePoint2D(turns[0], one);
    two[0] = one[1], two[1] = p[2];
    bx_RotatePoint2D(turns[2], two);
    p[1] = two[0], one[1] = two[1];
    bx_RotatePoint2D(turns[1], one);
    p[0] = one[0], p[2] = one[1];
}

int main(int argc, char **argv)
{
    long rounds = argc > 1 ? atol(argv[1]) : 20000000, quick = 0, bad = 0, angles = 0, quick_angles = 0, arcs = 0, quick_arcs = 0, lengths = 0, quick_lengths = 0;

    for (long i = 0; i < rounds && bad < 10; i++) {
        bx_u16 angle = i < 65536 ? (bx_u16)i : (bx_u16)next();
        const bx_u32 *e;
        bx_u32 mirrored = angle > 32768 ? 0x8000u : 0;
        int in[2] = { number(), number() }, want[2] = { in[0], in[1] }, got[2] = { in[0], in[1] };

        if (angle != 0) {
            e = bx_sincos_table + 5 * (mirrored ? 65536u - angle : (bx_u32)angle);
            bx_RotatePoint2D((bx_i16)angle, want);
            if (ta_rotate(in[0], in[1], e, (e[4] >> 16) ^ mirrored, got)) {
                quick++;
                if (want[0] != got[0] || want[1] != got[1]) {
                    printf("rotate %u: %d %d: %d %d, not %d %d\n", angle, in[0], in[1], got[0], got[1], want[0], want[1]);
                    bad++;
                }
            }
        }
        {   /* a piece of a model, now and then one with points that are too large */
            bx_i16 turns[3] = { (bx_i16)((next() & 3) ? next() : 0), (bx_i16)((next() & 3) ? next() : 0), (bx_i16)angle };
            int points[6], expect[6], delta[3] = { number(), number(), number() }, size = 7 + (int)(next() % 10);
            ta_turn turn[3];

            for (int j = 0; j < 6; j++)
                points[j] = expect[j] = (next() & 63) ? (int)(bx_u32)next() >> size : number();
            for (int j = 0; j < 3; j++)
                ta_turn_set(&turn[j], turns[j], bx_sincos_table);
            ta_turn_points(turn, points, 2, delta, counted);
            for (int *p = expect; p < expect + 6; p += 3) {
                by_angles(turns, p);
                for (int j = 0; j < 3; j++)
                    p[j] = (int)((bx_u32)p[j] + (bx_u32)delta[j]);
            }
            for (int j = 0; j < 6; j++) {
                if (points[j] != expect[j]) {
                    printf("piece %d %d %d: %d, not %d\n", turns[0], turns[1], turns[2], points[j], expect[j]);
                    bad++;
                }
            }
        }
        bx_ext a = { mantissa(), (int)(next() % 400) - 200 }, b = { mantissa(), (int)(next() % 400) - 200 };
        bx_ext w = bx_ext_div(a, b), g;
        g.m = ta_ext_div(a.m, b.m, &g.e);
        g.e += a.e - b.e;
        if (g.m != w.m || g.e != w.e) {
            printf("div %llx %llx: %llx %d, not %llx %d\n", a.m, b.m, g.m, g.e, w.m, w.e);
            bad++;
        }
        w = bx_ext_sqrt(a);
        g.m = ta_ext_sqrt(a.m, a.e & 1, &g.e);
        g.e += (a.e - ((a.e & 1) ? 65 : 66)) / 2 + 1;
        if (g.m != w.m || g.e != w.e) {
            printf("sqrt %llx %d: %llx %d, not %llx %d\n", a.m, a.e, g.m, g.e, w.m, w.e);
            bad++;
        }
        for (int j = 0; j < 4; j++) {
            int v[2] = { in[0], in[1] }, direction;
            if (j == 1)
                v[0] = (int)(next() % 2001) - 1000, v[1] = (int)(next() % 2001) - 1000;
            else if (j == 2)
                v[1] = (int)((bx_u32)v[0] + (bx_u32)(next() % 5) - 2);
            else if (j == 3)        /* the size of a distance on a map */
                v[0] = (int)next() >> 4, v[1] = (int)next() >> 4;
            angles++;
            if (ta_angle(v[0], v[1], &direction)) {
                quick_angles++;
                if (direction != bx_AngleOfVector(v[0], v[1])) {
                    printf("angle %d %d: %d, not %d\n", v[0], v[1], direction, bx_AngleOfVector(v[0], v[1]));
                    bad++;
                }
            }
        }
        bx_u64 bits = next() >> 1;
        if (next() & 1)
            bits = bx_bits_of((double)(bx_i64)(next() >> (next() & 63)) * ((next() & 1) ? 1.0 : 0.25));
        if (next() % 8 == 0) {      /* exact squares and their neighbours */
            double root = (double)(unsigned)(next() >> 38);
            bits = bx_bits_of(root * root) + (next() % 3) - 1;
        }
        if (i % 16 == 0) {          /* the box around a piece that others carry, turned point by point */
            bx_i16 turns[24];
            int deltas[24], points[40 * 3], got_box[6], box[6] = { 0 };
            int depth = (int)(next() % 8) + 1, count = (int)(next() % 41);

            for (int j = 0; j < 24; j++) {
                turns[j] = (bx_i16)((next() & 3) ? next() : 0);
                deltas[j] = (int)next() >> 8;
            }
            for (int j = 0; j < count * 3; j++)
                points[j] = (int)next() >> 10;
            ta_turn_box_with(turns, deltas, depth, points, count, got_box, bx_sincos_table, bx_RotatePoint2D);
            for (int n = 0; n < count; n++) {
                int *p = points + 3 * n;
                for (int d = 0; d < depth; d++) {
                    by_angles(turns + 3 * d, p);
                    for (int j = 0; j < 3; j++)
                        p[j] = (int)((unsigned)p[j] + (unsigned)deltas[3 * d + j]);
                }
                for (int j = 0; j < 3; j++) {
                    box[j] = p[j] < box[j] ? p[j] : box[j];
                    box[j + 3] = p[j] > box[j + 3] ? p[j] : box[j + 3];
                }
            }
            for (int j = 0; j < 6; j++)
                if (box[j] != got_box[j]) {
                    printf("box of %d points, %d deep: side %d is %d, not %d\n", count, depth, j, got_box[j], box[j]);
                    bad++;
                }
        }
        if (i % 8 == 0) {           /* from 0 to 1, more of them near the ends, now and then a round number */
            double c = (double)(next() >> 11) / 9007199254740992.0;
            bx_u64 got = 0, arc;

            switch (next() & 7) {
            case 0: c = (double)(next() % 1025) / 1024.0; break;
            case 1: c = c * c * c; break;
            case 2: c = 1.0 - c * c * c; break;
            case 3: c = (double)(float)c; break;
            }
            arc = bx_bits_of(bx_acos(c));
            arcs++;
            if (ta_acos(bx_bits_of(c), bx_bits_of(bx_sqrt((1.0 + c) * (1.0 - c))), &got)) {
                quick_arcs++;
                if (got != arc) {
                    printf("acos %.17g: %llx, not %llx\n", c, got, arc);
                    bad++;
                }
            }
        }
        {   /* the length of a distance: whole numbers, and doubles of about the same size */
            double p, q;
            bx_u64 got_bits, want_bits;
            if (next() & 3) {
                p = number(), q = (next() & 7) ? number() : (next() & 1) ? p : 0;
            } else {
                p = bx_from_bits(((next() % 40 + 1010) << 52) | (mantissa() >> 12));
                q = bx_from_bits(((next() % 40 + 1010) << 52) | (mantissa() >> 12) | (next() & 1) << 63);
            }
            want_bits = bx_bits_of(bx_hypot(p, q));
            got_bits = ta_hypot_bits(bx_bits_of(p) & BX_NO_SIGN, bx_bits_of(q) & BX_NO_SIGN, ta_ext_div, ta_ext_sqrt);
            lengths++;
            quick_lengths += got_bits != 0;
            if (got_bits != 0 && got_bits != want_bits) {
                printf("hypot %.17g %.17g: %llx, not %llx\n", p, q, got_bits, want_bits);
                bad++;
            }
        }
        if (bits >> 52 >= 1 && bits >> 52 < 0x7ff && bx_bits_of(bx_sqrt(bx_from_bits(bits))) != ta_sqrt_bits(bits)) {
            printf("double sqrt %llx: %llx, not %llx\n", bits, ta_sqrt_bits(bits), bx_bits_of(bx_sqrt(bx_from_bits(bits))));
            bad++;
        }
    }
    printf("%ld rounds, %.2f%% of the rotations, %.2f%% of the angles, %.1f%% of the arc cosines, %.3f%% of the lengths and about %.1f%% of the "
           "pieces' rotations on the short way: %s\n", rounds, 100.0 * quick / rounds, 100.0 * quick_angles / angles,
           100.0 * quick_arcs / arcs, 100.0 * quick_lengths / lengths, 100.0 - 100.0 * slow_turns / (rounds * 5.0),
           bad ? "DIFFERENT" : "SAME");
    return bad != 0;
}
