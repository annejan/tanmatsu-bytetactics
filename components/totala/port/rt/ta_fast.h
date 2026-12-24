/* SPDX-License-Identifier: MIT */
/*
 * Integer versions of the bit-exact maths that a big match uses most
 * (lib/bitexact of the fork, tools/host/overlay.py). The badge has no
 * floating point unit for doubles. Results are the same bit for bit:
 * tools/host/maths_test.sh.
 */
#ifndef TA_FAST_H
#define TA_FAST_H

typedef unsigned int ta_u32;
typedef unsigned long long ta_u64;
typedef long long ta_i64;

/* A table entry in units of 2^-62, cut off. An entry is a 64-bit mantissa hi:lo
 * (top bit set, or all 0) and an exponent and sign word as in an 80-bit
 * float; its value is 1 at most. */
static __inline ta_i64 ta_fixed62(ta_u32 hi, ta_u32 lo, ta_u32 sign_exp)
{
    int down = 16383 + 1 - (int)(sign_exp & 0x7fff);
    ta_i64 v = down > 63 ? 0 : (ta_i64)((((ta_u64)hi << 32) | lo) >> down);

    return (sign_exp & 0x8000) != 0 ? -v : v;
}

/* x * v in units of 2^-30, at most 2 units too small. */
static __inline ta_i64 ta_scaled(int x, ta_i64 v)
{
    return (ta_i64)x * (int)(v >> 32) + (((ta_i64)x * (ta_i64)(ta_u32)v) >> 32);
}

/* v in units of 2^-30 rounded to an int. 0 when the original, which rounds
 * both products and their sum to doubles first, could round the other way: a
 * double of this size is wrong by less than 2^-21 after all three, so 2^-19
 * (2048 units) from a half is far enough. Also 0 near the ends of an int. */
static __inline int ta_rounded(ta_i64 v, int *out)
{
    ta_u32 part = (ta_u32)v & 0x3fffffffu;
    ta_i64 whole = (v + 0x20000000) >> 30;

    if (part - (0x20000000u - 2048) <= 4096 || whole != (int)whole || (ta_u32)whole + 16 - 0x80000000u < 32)
        return 0;
    *out = (int)whole;
    return 1;
}

/* e: sine hi, lo, cosine hi, lo, their exponents. 0: use the long way. */
static __inline int ta_rotate(int x, int y, const ta_u32 *e, ta_u32 sine_sign_exp, int *xz)
{
    ta_i64 c = ta_fixed62(e[2], e[3], e[4] & 0xffff), s = ta_fixed62(e[0], e[1], sine_sign_exp);
    int to_x, to_y;

    if (!ta_rounded(ta_scaled(x, c) - ta_scaled(y, s), &to_x) || !ta_rounded(ta_scaled(y, c) + ta_scaled(x, s), &to_y))
        return 0;
    xz[0] = to_x;
    xz[1] = to_y;
    return 1;
}

/* A rotation for many points: sine and cosine in units of 2^-30, rounded. */
typedef struct {
    int on, c, s;
    short angle;
} ta_turn;

static __inline void ta_turn_set(ta_turn *t, short angle, const ta_u32 *table)
{
    ta_u32 a = (unsigned short)angle, mirrored = a > 32768 ? 0x8000u : 0;
    const ta_u32 *e = table + 5 * (mirrored ? 65536u - a : a);

    t->angle = angle;
    t->on = angle != 0;
    if (angle == 0)
        return;
    t->c = (int)((ta_fixed62(e[2], e[3], e[4] & 0xffff) + 0x80000000ll) >> 32);
    t->s = (int)((ta_fixed62(e[0], e[1], (e[4] >> 16) ^ mirrored) + 0x80000000ll) >> 32);
}

/* Rotates one point. The sums are wrong by less than half a unit of 2^-30 for
 * each unit of x and y, so by 2^24 for the points of a model, which are below
 * 2^24. Nearer than that to a half (3% of all) and larger points go to `slow`,
 * bx_RotatePoint2D(). */
static __inline void ta_turn_point(const ta_turn *t, int *x, int *y, void (*slow)(short, int *))
{
    const ta_u32 most = 1u << 24, wrong = most + 8192;

    if ((((ta_u32)*x + most) | ((ta_u32)*y + most)) < 2 * most) {
        ta_i64 to_x = (ta_i64)*x * t->c - (ta_i64)*y * t->s, to_y = (ta_i64)*y * t->c + (ta_i64)*x * t->s;

        if (((ta_u32)to_x & 0x3fffffffu) - (0x20000000u - wrong) > 2 * wrong
            && ((ta_u32)to_y & 0x3fffffffu) - (0x20000000u - wrong) > 2 * wrong) {
            *x = (int)((to_x + 0x20000000) >> 30);
            *y = (int)((to_y + 0x20000000) >> 30);
            return;
        }
    }
    {
        int xy[2];

        xy[0] = *x;
        xy[1] = *y;
        slow(t->angle, xy);
        *x = xy[0];
        *y = xy[1];
    }
}

/* What the game's RotateByAngles() does to each of `count` points (x, y, z),
 * and then adds `delta`: around z, x and y. */
static __inline void ta_turn_points(const ta_turn turn[3], int *points, int count, const int *delta,
                                    void (*slow)(short, int *))
{
    int dx = delta[0], dy = delta[1], dz = delta[2];

    for (; count > 0; count--, points += 3) {
        int x = points[0], y = points[1], z = points[2];

        if (turn[0].on)
            ta_turn_point(&turn[0], &x, &y, slow);
        if (turn[2].on)
            ta_turn_point(&turn[2], &y, &z, slow);
        if (turn[1].on)
            ta_turn_point(&turn[1], &x, &z, slow);
        points[0] = (int)((ta_u32)x + (ta_u32)dx);
        points[1] = (int)((ta_u32)y + (ta_u32)dy);
        points[2] = (int)((ta_u32)z + (ta_u32)dz);
    }
}

/* The smallest box around (0, 0, 0) and `points` after `depth` of the game's
 * RotateByAngles(), each with the addition of its delta, first the ones of
 * angles[0..2] and deltas[0..2]. box: the least x, y and z, then the most.
 * The points themselves stay as they are. */
static __inline void ta_turn_box_with(const short *angles, const int *deltas, int depth, const int *points, int count,
                                      int *box, const ta_u32 *table, void (*slow)(short, int *))
{
    enum { DEEPEST = 8, SOME = 16 };
    ta_turn turn[DEEPEST][3];
    int some[SOME * 3], i, j, n;

    for (i = 0; i < 6; i++)
        box[i] = 0;
    for (i = 0; i < depth; i++)
        for (j = 0; j < 3; j++)
            ta_turn_set(&turn[i][j], angles[3 * i + j], table);
    for (; count > 0; count -= n) {
        n = count < SOME ? count : SOME;
        for (i = 0; i < n * 3; i++)
            some[i] = *points++;
        for (i = 0; i < depth; i++)
            ta_turn_points(turn[i], some, n, deltas + 3 * i, slow);
        for (i = 0; i < n; i++)
            for (j = 0; j < 3; j++) {
                int v = some[3 * i + j];
                if (v < box[j])
                    box[j] = v;
                if (v > box[j + 3])
                    box[j + 3] = v;
            }
    }
}

/* hi:lo / d with hi < d and the top bit of d set: two digits of 16 bits. */
static __inline ta_u32 ta_div_64_32(ta_u32 hi, ta_u32 lo, ta_u32 d, ta_u32 *rest)
{
    ta_u32 d1 = d >> 16, d0 = d & 0xffff, q1, q0, r, m;

    q1 = hi / d1;
    r = hi - q1 * d1;
    m = q1 * d0;
    r = (r << 16) | (lo >> 16);
    if (r < m) {
        q1--, r += d;
        if (r >= d && r < m)
            q1--, r += d;
    }
    r -= m;
    q0 = r / d1;
    hi = r - q0 * d1;
    m = q0 * d0;
    hi = (hi << 16) | (lo & 0xffff);
    if (hi < m) {
        q0--, hi += d;
        if (hi >= d && hi < m)
            q0--, hi += d;
    }
    *rest = hi - m;
    return (q1 << 16) | q0;
}

/* The direction of (x, z) in units of 1/65536 turn, rounded. Returns 0 for
 * "use the long way", because the angle is within 2^-16 of a half. This
 * one is wrong by less than 2^-20. The same steps as the original's: the
 * nearest sixteenth k/16 to the ratio, and a short series for the rest. */
static __inline int ta_angle(int x, int z, int *out)
{
    static const ta_i64 sixteenth[17] = {   /* atan(k / 16), 32 bits after the point */
        0ll, 2796246208089ll, 5570871696862ll, 8303242282030ll,
        10974586953444ll, 13568676889799ll, 16072256526237ll, 18475218184511ll,
        20770547670515ll, 22954091652040ll, 25024206925308ll, 26981349178536ll,
        28827648836634ll, 30566508387586ll, 32202242574514ll, 33739771931634ll,
        35184372088832ll
    };
    ta_u32 ax = x < 0 ? 0 - (ta_u32)x : (ta_u32)x, az = z < 0 ? 0 - (ta_u32)z : (ta_u32)z;
    ta_u32 n = ax > az ? az : ax, d = ax > az ? ax : az, k, rest, part;
    ta_u64 den;
    ta_i64 num, u, uu, v;
    int shift, down;

    if (d == 0)
        return 0;
    shift = __builtin_clz(d);
    n <<= shift;
    d <<= shift;
    k = ((n >> 1) + (d >> 6)) / (d >> 5);
    num = ((ta_i64)n << 4) - (ta_i64)k * d;
    den = ((ta_u64)d << 4) + (ta_u64)k * n;
    down = den >> 36 != 0 ? 5 : 4;
    /* u = num / den, 36 bits after the point; it is 1/32 at most. */
    u = ta_div_64_32((ta_u32)(num < 0 ? -num : num), 0, (ta_u32)(den >> down), &rest) >> (down - 4);
    uu = (u * u) >> 40;                         /* 32 bits after the point */
    v = 858993459 - ((uu * 613566757) >> 32);
    v = 1431655765 - ((uu * v) >> 32);
    u -= (u * ((uu * v) >> 32)) >> 32;
    u = (u * 683565276) >> 20;                  /* 32768 / pi */
    v = sixteenth[k] + (num < 0 ? -u : u);
    if (ax > az)
        v = (16384ll << 32) + (z < 0 ? v : -v);
    else if (z < 0)
        v = (32768ll << 32) - v;
    part = (ta_u32)v;
    if (part - (0x80000000u - 65536) <= 131072)
        return 0;
    k = (ta_u32)((v + 0x80000000ll) >> 32);
    *out = x < 0 ? -(int)k : (int)k;
    return 1;
}

/* One digit of 32 bits: (r * 2^32) / d for r < d, r becomes the rest. */
static __inline ta_u32 ta_div_digit(ta_u64 *r, ta_u64 d)
{
    ta_u32 d1 = (ta_u32)(d >> 32), d0 = (ta_u32)d, top = (ta_u32)(*r >> 32), next = (ta_u32)*r, q, rest;
    ta_u64 m, part;

    if (top >= d1) {        /* then top == d1, and the digit is 2^32 - 1 or a little less */
        q = 0xffffffffu;
        part = (ta_u64)next + d1;
        if (part >> 32) {
            *r = (part << 32) - ((ta_u64)q * d0);
            return q;
        }
        rest = (ta_u32)part;
    } else {
        q = ta_div_64_32(top, next, d1, &rest);
    }
    m = (ta_u64)q * d0;
    part = (ta_u64)rest << 32;
    while (part < m) {
        q--;
        part += d;
        if (part < d)       /* went past 2^64: large enough now */
            break;
    }
    *r = part - m;
    return q;
}

/* a / b for mantissas with their top bit set, rounded to nearest even at 64
 * bits. *e: what to add to the difference of the exponents. The original
 * uses the upper 53 bits of both, and so does this. */
static __inline ta_u64 ta_ext_div(ta_u64 a, ta_u64 b, int *e)
{
    ta_u64 d = b >> 11 << 11, r = a >> 11 << 11, m;
    ta_u32 high, low;

    if (r < d) {
        *e = -64;
    } else {
        *e = -63;
        r >>= 1;            /* the lowest bits are 0 */
    }
    high = ta_div_digit(&r, d);
    low = ta_div_digit(&r, d);
    m = ((ta_u64)high << 32) | low;
    if (r > d - r || (r == d - r && (m & 1))) {
        m++;
        if (m == 0) {
            m = (ta_u64)1 << 63;
            *e += 1;
        }
    }
    return m;
}

/* The root of m * 2^63 (odd) or m * 2^64, cut off to 64 bits, for m with its
 * top bit set. *rest: 0 when that is exact, 2 when the next bit would be 1, 1
 * otherwise. */
static __inline ta_u64 ta_root(ta_u64 m, int odd, int *rest_kind)
{
    ta_u64 n1 = odd ? m >> 1 : m, r, q, u, root, low, square;
    ta_u32 n0 = odd ? (ta_u32)m << 31 : 0;          /* the third word of four; the fourth is 0 */
    ta_u32 bit, s = 0, rest;
    int high;

    /* The upper half: 32 bits of root from 64. */
    r = n1;
    {
        ta_u64 done = 0;    /* s * s */
        /* 16 bits by digits, the other 16 by one division. */
        ta_u32 top = (ta_u32)(n1 >> 32), t = 0, left = top;
        for (bit = 1u << 30; bit != 0; bit >>= 2) {
            if (left >= t + bit) {
                left -= t + bit;
                t = (t >> 1) + bit;
            } else {
                t >>= 1;
            }
        }
        /* (left : next 16 bits) / 2t */
        {
            ta_u32 next = (ta_u32)n1, part = (left << 15) | (next >> 17), digit;
            digit = part / t;
            if (digit > 0xffff)
                digit = 0xffff;
            s = (t << 16) + digit;
        }
        done = (ta_u64)s * s;
        while (done > n1) {
            s--;
            done -= 2 * (ta_u64)s + 1;
        }
        r = n1 - done;
        while (r > 2 * (ta_u64)s) {
            r -= 2 * (ta_u64)s + 1;
            s++;
        }
    }
    /* The lower half: (r : n0) / 2s. */
    q = 0;
    while (r >= s) {
        r -= s;
        q += (ta_u64)1 << 32;
    }
    q |= ta_div_64_32((ta_u32)r, n0, s, &rest);
    u = rest;
    if (q & 1)
        u += s;
    q >>= 1;
    root = ((ta_u64)s << 32) + q;
    /* The rest of all, u : 0 less q * q. It can be below 0 and above 2^64. */
    square = q >> 32 ? 0 : q * q;
    low = (u << 32) - square;
    high = (int)(ta_u32)(u >> 32) - ((u << 32) < square) - (q >> 32 ? 1 : 0);
    while (high < 0) {
        ta_u64 add;
        root--;
        add = 2 * root + 1;
        high += (int)(root >> 63);
        low += add;
        high += low < add;
    }
    *rest_kind = high > 0 || low > root ? 2 : low != 0;
    return root;
}

/* That root rounded to nearest at 64 bits. A tie is not possible. *e: 1 when
 * the rounding went past 64 bits, or 0. */
static __inline ta_u64 ta_ext_sqrt(ta_u64 m, int odd, int *e)
{
    int rest;
    ta_u64 root = ta_root(m, odd, &rest);

    *e = 0;
    if (rest == 2) {
        root++;
        if (root == 0) {
            root = (ta_u64)1 << 63;
            *e = 1;
        }
    }
    return root;
}

/* The bits of the square root of a positive normal double, from its bits. */
static __inline ta_u64 ta_sqrt_bits(ta_u64 bits)
{
    int e = (int)(bits >> 52) - 1075 - 11, odd = e & 1, rest;       /* the value is m * 2^e, m of 64 bits */
    ta_u64 root = ta_root((bits | (ta_u64)1 << 52) << 11, odd, &rest), m = root >> 11;
    ta_u32 cut = (ta_u32)root & 0x7ff;

    e = (e - (odd ? 63 : 64)) / 2 + 11 + 1075;
    if (cut > 0x400 || (cut == 0x400 && (rest != 0 || (m & 1))))
        m++;                                    /* past 53 bits it adds 1 to the exponent, as it must */
    return ((ta_u64)(ta_u32)(e - 1) << 52) + m;
}

static __inline ta_u64 ta_mul_high(ta_u64 a, ta_u64 b)
{
    ta_u32 a1 = (ta_u32)(a >> 32), a0 = (ta_u32)a, b1 = (ta_u32)(b >> 32), b0 = (ta_u32)b;
    ta_u64 m = (ta_u64)a1 * b0 + (((ta_u64)a0 * b0) >> 32), n = (ta_u64)a0 * b1 + (ta_u32)m;

    return (ta_u64)a1 * b1 + (m >> 32) + (n >> 32);
}

/* hi:lo with the top bit of hi set, rounded to nearest even at 64 bits and
 * then at 53, as the original does. *e: what the second rounding adds to the
 * exponent. 0 in the rare case that the first one goes past 64 bits. */
static __inline ta_u64 ta_round_twice(ta_u64 hi, ta_u64 lo, int *e)
{
    ta_u32 cut;

    if (lo >> 63 && ((lo << 1) != 0 || (hi & 1))) {
        hi++;
        if (hi == 0)
            return 0;
    }
    cut = (ta_u32)hi & 0x7ff;
    hi >>= 11;
    if (cut > 0x400 || (cut == 0x400 && (hi & 1)))
        hi++;
    *e = (int)(hi >> 53);
    return hi >> *e;
}

/* The bits of hypot(a, b) from those of a and b without their signs. The same
 * steps as the original's, each with its roundings: the smaller one divided
 * by the larger, its square and 1, the root, times the larger. 0 for "use the
 * long way": a number that is not normal, or a result that could be. divide
 * and root: ta_ext_div() and ta_ext_sqrt(), or functions that call them. */
static __inline ta_u64 ta_hypot_bits(ta_u64 a, ta_u64 b, ta_u64 (*divide)(ta_u64, ta_u64, int *),
                                     ta_u64 (*square_root)(ta_u64, int, int *))
{
    const ta_u64 one = (ta_u64)1 << 52;
    ta_u64 big = a > b ? a : b, small = a > b ? b : a, mb, m, lo, sum, rest;
    int eb = (int)(big >> 52), es = (int)(small >> 52), e, down, unused;

    if (eb < 100 || eb > 1900 || (es == 0 && small != 0))
        return 0;
    if (small == 0 || eb - es > 34)
        return big;                     /* the square is lost in the roundings */
    mb = (big & (one - 1)) | one;
    m = divide(((small & (one - 1)) | one) << 11, mb << 11, &e);
    e += es - eb;
    m = ta_round_twice(m, 0, &unused);
    e += 11 + unused;                   /* the ratio is m * 2^e, m of 53 bits */
    /* Its square in units of 2^-63: 106 bits, down by `down`. */
    down = -63 - 2 * e;
    if (down <= 42) {                   /* the ratio is 1 */
        sum = one;
        e = 1;
    } else {
        ta_u64 square_hi = ta_mul_high(m << 11, m << 11), square_lo = (m * m) << 22;
        int up = (int)!(square_hi >> 63);

        /* The square is rounded to 64 bits first. */
        if (up) {
            square_hi = (square_hi << 1) | (square_lo >> 63);
            square_lo <<= 1;
        }
        if (square_lo >> 63 && ((square_lo << 1) != 0 || (square_hi & 1))) {
            square_hi++;
            if (square_hi == 0)
                return 0;
        }
        down -= 42 - up;                /* square_hi in units of 2^-63 is this much down */
        if (down > 63 || down < 1)
            return down < 1 ? 0 : big;
        rest = square_hi << (64 - down);
        sum = ta_round_twice(((ta_u64)1 << 63) + (square_hi >> down), rest, &e);
        if (sum == 0 || e != 0)
            return 0;
    }
    /* The root of sum * 2^(e - 52). */
    m = square_root(sum << 11, e == 0, &unused);        /* 1 to 1.42 */
    m = ta_round_twice(m, 0, &unused);
    if (unused != 0)
        return 0;
    /* Times the larger one: 1 to 1.42 times mb. */
    m <<= 11;
    mb <<= 11;
    sum = ta_mul_high(m, mb);
    lo = m * mb;
    e = 1;
    if (!(sum >> 63)) {
        sum = (sum << 1) | (lo >> 63);
        lo <<= 1;
        e = 0;
    }
    m = ta_round_twice(sum, lo, &unused);
    if (m == 0)
        return 0;
    return ((ta_u64)(ta_u32)(eb + e + unused - 1) << 52) + m;
}

/* A double from 2^-10 to 1 in units of 2^-63, or 0 for any other. */
static __inline ta_u64 ta_fixed63(ta_u64 bits)
{
    ta_u32 e = (ta_u32)(bits >> 52);

    if (e - 1013 > 1022 - 1013)
        return bits == (ta_u64)1023 << 52 ? (ta_u64)1 << 63 : 0;
    return ((bits & (((ta_u64)1 << 52) - 1)) | (ta_u64)1 << 52) << (e - 1012);
}

/* The bits of acos(x), from those of x and of s = sqrt(1 - x * x) as the
 * original rounds it: the angle of (s, x). The original has 64 good bits and
 * rounds them to 53. This one is wrong by less than 2^-60, and returns 0 for
 * "use the long way" when that is not enough to round, and for a small or
 * negative x or s. */
static __inline int ta_acos(ta_u64 x, ta_u64 s, ta_u64 *bits)
{
    static const ta_u64 sixteenth[17] = {   /* atan(k / 16), in units of 2^-63 */
        0ull, 575711906690464370ull, 1146972379345827555ull, 1709533099078648359ull,
        2259529351110384995ull, 2793619825356150682ull, 3309075367817240861ull, 3803814934736271726ull,
        4276394391812611793ull, 4725958620209168149ull, 5152169304946036686ull, 5555120266492701968ull,
        5935250132529022098ull, 6293259432514838592ull, 6630036517762420538ull, 6946594464348058400ull,
        7244019458077122842ull
    };
    const ta_u64 quarter = 14488038916154245685ull;     /* pi / 2 */
    ta_u64 a = ta_fixed63(x), b = ta_fixed63(s), n = a < b ? a : b, d = a < b ? b : a, den, rest, u, w, p;
    ta_i64 num;
    ta_u32 k, high, low, wrong;
    int up, x_smaller = a < b;

    if (n == 0 || (d >> 62) == 0)
        return 0;
    /* As in ta_angle(): the ratio n / d is tan(atan(k / 16) + atan(num / den)). */
    k = (ta_u32)(n >> 32) / (ta_u32)(d >> 37);      /* 32 n / d */
    k = (k + 1) >> 1;
    num = (ta_i64)((n << 4) - k * d);
    den = (d >> 1) + k * (n >> 5) + ((k * (n & 31)) >> 5);      /* a 32nd of it */
    if (k == 0 && !x_smaller) {
        /* Below 1.8 degrees, a gun that shoots flat: the ratio itself with all
         * its 64 bits, so that the result has as many. */
        int sh = __builtin_clz((ta_u32)(n >> 32) | 1);

        up = __builtin_clz((ta_u32)(d >> 32));
        n <<= sh;
        d <<= up;
        sh -= up;
        if (n >= d)
            n >>= 1, sh--;              /* n has 53 bits */
        high = ta_div_digit(&n, d);
        low = ta_div_digit(&n, d);
        u = ((ta_u64)high << 32) | low;                 /* in units of 2^-64-sh */
        if (sh < 3 || sh > 40)
            return 0;
        w = ta_mul_high(u >> (sh - 3), u >> (sh - 3));  /* 2^-70, as below */
        p = 2049638230412172401ull - (ta_mul_high(w, 1676976733973595601ull) >> 6);
        p = 2635249153387078802ull - (ta_mul_high(w, p) >> 6);
        p = 3689348814741910323ull - (ta_mul_high(w, p) >> 6);
        p = 6148914691236517205ull - (ta_mul_high(w, p) >> 6);
        u -= ta_mul_high(u, ta_mul_high(w, p)) >> 6;
        up = (int)!(u >> 63);
        u <<= up;
        if (((ta_u32)u & 0x7ff) - (0x400 - 16) <= 32)
            return 0;
        *bits = ((ta_u64)(ta_u32)(1021 - sh - up) << 52) + (u >> 11) + (((ta_u32)u >> 10) & 1);
        return 1;
    }
    up = __builtin_clz((ta_u32)(den >> 32));
    den <<= up;
    rest = num < 0 ? 0 - (ta_u64)num : (ta_u64)num;
    if (rest >= den || up < 1 || up > 2)
        return 0;
    high = ta_div_digit(&rest, den);
    low = ta_div_digit(&rest, den);
    u = (((ta_u64)high << 32) | low) >> (2 - up);       /* in units of 2^-67 */
    w = ta_mul_high(u, u);                              /* 2^-70 */
    p = 1676976733973595601ull;                         /* 2^64 / 11, and so on */
    p = 2049638230412172401ull - (ta_mul_high(w, p) >> 6);
    p = 2635249153387078802ull - (ta_mul_high(w, p) >> 6);
    p = 3689348814741910323ull - (ta_mul_high(w, p) >> 6);
    p = 6148914691236517205ull - (ta_mul_high(w, p) >> 6);
    u -= ta_mul_high(u, ta_mul_high(w, p)) >> 6;
    u >>= 4;
    a = num < 0 ? sixteenth[k] - u : sixteenth[k] + u;
    if (x_smaller)
        a = quarter - a;
    up = __builtin_clz((ta_u32)(a >> 32) | 1);
    if (up > 5)
        return 0;
    a <<= up;
    wrong = (8u << up) + 2;
    if (((ta_u32)a & 0x7ff) - (0x400 - wrong) <= 2 * wrong)
        return 0;
    *bits = ((ta_u64)(ta_u32)(1022 - up) << 52) + (a >> 11) + (((ta_u32)a >> 10) & 1);
    return 1;
}

#endif
