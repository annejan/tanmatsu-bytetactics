// SPDX-License-Identifier: LicenseRef-TotalAnnihilation-Derived
// Lines and texture spans, in C. Each routine gives the same bytes as the
// original's x86 routine, its odd behaviour included.

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "ta_blit.h"

// 32-bit arithmetic that wraps, as the x86 registers do.
static inline int32_t wrap_add(int32_t a, int32_t b) { return (int32_t)((uint32_t)a + (uint32_t)b); }
static inline int32_t wrap_sub(int32_t a, int32_t b) { return (int32_t)((uint32_t)a - (uint32_t)b); }

// a * b / c with a 64-bit product, rounded toward zero, low 32 bits.
static int32_t mul_div(int32_t a, int32_t b, int32_t c)
{
    return (int32_t)(uint32_t)(uint64_t)((int64_t)a * b / c);
}

static inline uint8_t* pixel_at(const ta_surface* s, int32_t stride, int32_t x, int32_t y)
{
    return (uint8_t*)s->pixels + (int32_t)((uint32_t)y * (uint32_t)stride + (uint32_t)x);
}

// The two comparisons differ from a single unsigned one only when limit < 0.
static inline int inside(int32_t v, int32_t limit)
{
    return v < limit && (uint32_t)v < (uint32_t)limit;
}

// Moves *a into 0..limit-1 along the line, and *b with it.
// da and db are the line's extents in the directions of a and b.
// Returns 1 when *a was past the far edge.
static int clip_end(int32_t* a, int32_t* b, int32_t limit, int32_t da, int32_t db)
{
    if (*a < 0) {
        *b = wrap_add(*b, mul_div(wrap_sub(0, *a), db, da));
        *a = 0;
        return 0;
    }
    if (*a >= limit) {
        // -(a - limit + 1)
        *b = wrap_add(*b, mul_div(wrap_sub(wrap_sub(limit, *a), 1), db, da));
        *a = wrap_sub(limit, 1);
        return 1;
    }
    return 0;
}

// False when the extent from a to b has no part in 0..limit-1.
static inline int crosses(int32_t a, int32_t b, int32_t d, int32_t limit)
{
    return d < 0 ? (a >= 0 && b < limit) : (a < limit && b >= 0);
}

// Clips the line to the surface; the coordinates change. Returns 0 when
// nothing is left. The extents are taken once per pass and the order of the
// four steps matters: both decide how the result is rounded.
static int IsLineVisible(const ta_surface* s, int32_t* x0, int32_t* y0, int32_t* x1, int32_t* y1)
{
    const int32_t w = s->width;
    const int32_t h = s->height;
    int result = 1;

    while (!(inside(*x0, w) && inside(*x1, w) && inside(*y0, h) && inside(*y1, h))) {
        const int32_t dx = wrap_sub(*x1, *x0);
        const int32_t dy = wrap_sub(*y1, *y0);
        if (!crosses(*x0, *x1, dx, w) || !crosses(*y0, *y1, dy, h))
            return 0;
        // A zero extent passes "crosses" only inside the surface, so the
        // divisor is never zero here.
        clip_end(x0, y0, w, dx, dy);
        clip_end(y0, x0, h, dy, dx);
        clip_end(x1, y1, w, dx, dy);
        result += clip_end(y1, x1, h, dy, dx);
    }
    return result;
}

void BlitLine(void* dst, int x0, int y0, int x1, int y1, int color)
{
    const ta_surface* s = dst;
    const uint8_t c = (uint8_t)color;
    int32_t ax = x0, ay = y0, bx = x1, by = y1;

    if (!IsLineVisible(s, &ax, &ay, &bx, &by))
        return;

    int32_t rowstep = s->pitch;
    int32_t dx = wrap_sub(bx, ax);
    int32_t dy = wrap_sub(by, ay);

    if (dx == 0) {
        uint8_t* p = pixel_at(s, rowstep, ax, dy < 0 ? by : ay);
        uint32_t n = (dy < 0 ? 0u - (uint32_t)dy : (uint32_t)dy) + 1;
        do {
            *p = c;
            p += rowstep;
        } while (--n);
        return;
    }
    if (dx < 0) {
        dx = wrap_sub(0, dx);
        dy = wrap_sub(0, dy);
        ax = bx;
        ay = by;
    }
    uint8_t* p = pixel_at(s, rowstep, ax, ay);
    if (dy == 0) {
        memset(p, c, (size_t)(uint32_t)dx + 1);
        return;
    }
    if (dy < 0) {
        dy = wrap_sub(0, dy);
        rowstep = wrap_sub(0, rowstep);
    }

    const int xmajor = dy <= dx;
    const uint32_t major = (uint32_t)(xmajor ? dx : dy);
    const uint32_t up = 2u * (uint32_t)(xmajor ? dy : dx);
    const uint32_t down = up - 2u * major;
    uint32_t d = up - major;
    uint32_t n = major + 1;

    if (xmajor) {
        do {
            *p++ = c;
            if ((int32_t)d < 0) {
                d += up;
            } else {
                d += down;
                p += rowstep;
            }
        } while (--n);
    } else {
        do {
            *p = c;
            p += rowstep;
            if ((int32_t)d < 0) {
                d += up;
            } else {
                d += down;
                p++;
            }
        } while (--n);
    }
}

// Does not clip. Three defects of the original are kept: a vertical line
// starts at y * width (not pitch), and the two diagonal walks move wrongly in
// x (see below).
void BlitLineRemapped(void* dst, int x0, int y0, int x1, int y1, int color, unsigned char* table)
{
    const ta_surface* s = dst;
    const uint8_t* tbl = table + (int32_t)((uint32_t)color << 8);
    int32_t ax = x0, ay = y0;
    int32_t rowstep = s->pitch;
    int32_t dx = wrap_sub(x1, x0);
    int32_t dy = wrap_sub(y1, y0);

    if (dx == 0) {
        uint8_t* p = pixel_at(s, s->width, x0, y1 < y0 ? y1 : y0);
        uint32_t n = (y1 < y0 ? 0u - (uint32_t)dy : (uint32_t)dy) + 1;
        do {
            *p = tbl[*p];
            p += rowstep;
        } while (--n);
        return;
    }
    if (dx < 0) {
        dx = wrap_sub(0, dx);
        dy = wrap_sub(0, dy);
        ax = x1;
        ay = y1;
    }
    uint8_t* p = pixel_at(s, rowstep, ax, ay);
    if (dy == 0) {
        uint32_t n = (uint32_t)dx + 1;
        do {
            *p = tbl[*p];
            p++;
        } while (--n);
        return;
    }
    if (dy < 0) {
        dy = wrap_sub(0, dy);
        rowstep = wrap_sub(0, rowstep);
    }

    const int xmajor = dy <= dx;
    const uint32_t major = (uint32_t)(xmajor ? dx : dy);
    const uint32_t up = 2u * (uint32_t)(xmajor ? dy : dx);
    const uint32_t down = up - 2u * major;
    uint32_t d = up - major;
    uint32_t n = major + 1;

    if (xmajor) {
        // x never moves: one pixel goes through the table once per step until
        // the row changes. Only its last value is stored.
        do {
            uint8_t v = *p;
            int32_t step = 0;
            do {
                v = tbl[v];
                if ((int32_t)d < 0) {
                    d += up;
                } else {
                    d += down;
                    step = 1;
                }
            } while (--n && !step);
            *p = v;
            if (step)
                p += rowstep;
        } while (n);
    } else {
        // x moves left where BlitLine keeps it, and stays where BlitLine
        // moves right.
        do {
            *p = tbl[*p];
            p += rowstep;
            if ((int32_t)d < 0) {
                d += up;
                p--;
            } else {
                d += down;
            }
        } while (--n);
    }
}

// The texel is src[(v >> 16) * 2^bits + (u >> 16)], u and v in 16.16, and the
// sum wraps in 32 bits. v is kept shifted by bits, so that one mask per pixel
// is enough.
static inline __attribute__((always_inline)) void span(uint8_t* dest, const uint8_t* src, int width, int u0, int v0,
                                                       int du, int dv, unsigned bits)
{
    const uint32_t mask = 0xffffffffu << (16 + bits);
    const uint32_t ustep = (uint32_t)du;
    const uint32_t vstep = (uint32_t)dv << bits;
    uint32_t u = (uint32_t)u0;
    uint32_t v = (uint32_t)v0 << bits;

    // The original does not stop on a negative width; no caller gives one.
    if (width <= 0)
        return;
    const uint8_t* const end = dest + width;
    do {
        *dest++ = src[((v & mask) + u) >> 16];
        u += ustep;
        v += vstep;
    } while (dest != end);
}

void BlitSpan128(unsigned char* dest, unsigned char* src, int width, int u, int v, int du, int dv)
{
    span(dest, src, width, u, v, du, dv, 7);
}

void BlitSpan64(unsigned char* dest, unsigned char* src, int width, int u, int v, int du, int dv)
{
    span(dest, src, width, u, v, du, dv, 6);
}

void BlitSpan32(unsigned char* dest, unsigned char* src, int width, int u, int v, int du, int dv)
{
    span(dest, src, width, u, v, du, dv, 5);
}

void BlitSpan16(unsigned char* dest, unsigned char* src, int width, int u, int v, int du, int dv)
{
    span(dest, src, width, u, v, du, dv, 4);
}
