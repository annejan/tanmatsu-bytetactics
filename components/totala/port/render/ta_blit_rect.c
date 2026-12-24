/* SPDX-License-Identifier: LicenseRef-TotalAnnihilation-Derived */
/*
 * Rectangles: copy, keyed copy, table look-ups through a mask, fill.
 *
 * The assembly counts its loops down and tests at the end. A size of zero
 * or less there runs through all of memory (or does nothing), so a call
 * that returns in the original never has one, except where noted. These
 * versions draw nothing for such sizes.
 *
 * Address arithmetic wraps at 32 bits, as on x86; it is done on integers to
 * keep it defined in C.
 */
#include "ta_blit.h"

#include <stdbool.h>
#include <string.h>

/* For reading four pixels at an aligned address. */
typedef uint32_t __attribute__((may_alias)) pixel4;

static inline uint8_t *advance(const uint8_t *p, uint32_t bytes)
{
    return (uint8_t *)((uintptr_t)p + bytes);
}

static inline uint8_t *pixel_at(const ta_surface *s, int32_t x, int32_t y)
{
    return advance(s->pixels, (uint32_t)y * (uint32_t)s->pitch + (uint32_t)x);
}

static inline int32_t sub32(int32_t a, int32_t b)
{
    return (int32_t)((uint32_t)a - (uint32_t)b);
}

static inline int32_t extent(int32_t first, int32_t last)
{
    return (int32_t)((uint32_t)last - (uint32_t)first + 1u);
}

/* ---- Opaque copies ---- */

/*
 * Copies n bytes upwards in units of 1, 2 or 4 bytes; n is a multiple of
 * unit. The unit shows only when d lies less than n bytes above s: then the
 * copy reads bytes that it has written.
 */
static void copy_run(uint8_t *d, const uint8_t *s, size_t n, size_t unit)
{
    uintptr_t up = (uintptr_t)d - (uintptr_t)s;
    uintptr_t down = (uintptr_t)s - (uintptr_t)d;

    if (up >= n && down >= n) {
        memcpy(d, s, n);
    } else if (up == 0 || up >= n) {
        memmove(d, s, n);
    } else {
        for (; n != 0; n -= unit, d += unit, s += unit) {
            uint8_t t[4];
            for (size_t i = 0; i < unit; i++) t[i] = s[i];
            for (size_t i = 0; i < unit; i++) d[i] = t[i];
        }
    }
}

static void copy_rows(uint8_t *d, int32_t d_pitch, const uint8_t *s, int32_t s_pitch, int32_t w, int32_t h,
                      size_t unit)
{
    if (w <= 0 || h <= 0) return;
    if (d_pitch == w && s_pitch == w) {
        copy_run(d, s, (size_t)w * (size_t)h, unit);
        return;
    }
    for (;;) {
        copy_run(d, s, (size_t)w, unit);
        if (--h == 0) break;
        d = advance(d, (uint32_t)d_pitch);
        s = advance(s, (uint32_t)s_pitch);
    }
}

/* ---- Copies through a mask: pixels equal to the key are left out ---- */

enum mask_op {
    MASK_COPY,   /* d = s */
    MASK_BLEND,  /* d = table[s][d] */
    MASK_REMAP,  /* d = table[d] */
    MASK_SHADOW, /* d = table[s - 0x4f][d] */
};

static inline __attribute__((always_inline)) void mask_pixel(enum mask_op op, uint8_t *d, const uint8_t *s,
                                                             uint32_t key, uintptr_t table)
{
    uint32_t v = *s;

    if (v == key) return;
    switch (op) {
        case MASK_COPY: *d = (uint8_t)v; break;
        case MASK_REMAP: *d = *(const uint8_t *)(table + *d); break;
        case MASK_BLEND:
        case MASK_SHADOW: *d = *(const uint8_t *)(table + (v << 8) + *d); break;
    }
}

/*
 * Pixels go strictly from left to right, one at a time, so that overlapping
 * surfaces come out as in the original. Four source pixels that all equal
 * the key are passed over with one read; no pixel is written in between, so
 * that is safe with overlap too.
 */
static inline __attribute__((always_inline)) void mask_rows(enum mask_op op, uint8_t *d, int32_t d_pitch,
                                                            const uint8_t *s, int32_t s_pitch, int32_t w,
                                                            int32_t h, int key_arg, const uint8_t *table_arg)
{
    const uint32_t key = (uint8_t)key_arg;
    const uint32_t key4 = key * 0x01010101u;
    uintptr_t table = (uintptr_t)table_arg;

    if (w <= 0 || h <= 0) return;
    /* Source pixels below 0x4f read before the table, as in the original. */
    if (op == MASK_SHADOW) table -= 0x4f * 256u;

    for (;;) {
        uint8_t *dp = d;
        const uint8_t *sp = s;
        int32_t n = w;

        for (; n != 0 && ((uintptr_t)sp & 3) != 0; n--) mask_pixel(op, dp++, sp++, key, table);
        for (; n >= 4; n -= 4, dp += 4, sp += 4) {
            const pixel4 *four = __builtin_assume_aligned(sp, 4);
            if (*four == key4) continue;
            if (op == MASK_REMAP) {
                /* No pixel of the four is the key: the source needs no more
                 * looks, unless the pixels written are these four themselves. */
                uint32_t other = *four ^ key4;
                if (((other - 0x01010101u) & ~other & 0x80808080u) == 0
                    && (uint32_t)(dp - sp) + 3u > 6u) {
                    const uint8_t *map = (const uint8_t *)table;
                    dp[0] = map[dp[0]];
                    dp[1] = map[dp[1]];
                    dp[2] = map[dp[2]];
                    dp[3] = map[dp[3]];
                    continue;
                }
            }
            mask_pixel(op, dp, sp, key, table);
            mask_pixel(op, dp + 1, sp + 1, key, table);
            mask_pixel(op, dp + 2, sp + 2, key, table);
            mask_pixel(op, dp + 3, sp + 3, key, table);
        }
        for (; n != 0; n--) mask_pixel(op, dp++, sp++, key, table);

        if (--h == 0) break;
        d = advance(d, (uint32_t)d_pitch);
        s = advance(s, (uint32_t)s_pitch);
    }
}

/* ---- Whole surfaces, clipped to both ---- */

struct span2d {
    uint8_t *d;
    const uint8_t *s;
    int32_t w;
    int32_t h;
};

/* False when nothing of src falls inside dst. */
static bool clip_surface(const ta_surface *dst, const ta_surface *src, int32_t x, int32_t y, struct span2d *out)
{
    if (dst->width <= x || dst->height <= y) return false;
    if (sub32(0, x) >= src->width || sub32(0, y) >= src->height) return false;

    int32_t dw = dst->width;
    int32_t dh = dst->height;
    int32_t sw = src->width;
    int32_t sh = src->height;
    int32_t dx = 0, dy = 0, sx = 0, sy = 0;

    if (x >= 0) {
        dw = sub32(dw, x);
        dx = x;
    } else {
        sx = sub32(0, x);
        sw = sub32(sw, sx);
    }
    if (y >= 0) {
        dh = sub32(dh, y);
        dy = y;
    } else {
        sy = sub32(0, y);
        sh = sub32(sh, sy);
    }
    out->d = pixel_at(dst, dx, dy);
    out->s = pixel_at(src, sx, sy);
    out->w = sw > dw ? dw : sw;
    out->h = sh > dh ? dh : sh;
    return true;
}

void BlitSurface(void *dst, void *src, int x, int y)
{
    const ta_surface *ds = dst;
    const ta_surface *ss = src;
    struct span2d c;

    if (!clip_surface(ds, ss, x, y, &c)) return;
    /* The first row's address decides for all rows. */
    size_t unit = (((uintptr_t)c.d & 3) == 0 && (c.w & 3) == 0) ? 4 : 1;
    copy_rows(c.d, ds->pitch, c.s, ss->pitch, c.w, c.h, unit);
}

void BlitSurfaceKeyed(void *dst, void *src, int x, int y, int key)
{
    const ta_surface *ds = dst;
    const ta_surface *ss = src;
    struct span2d c;

    if (!clip_surface(ds, ss, x, y, &c)) return;
    mask_rows(MASK_COPY, c.d, ds->pitch, c.s, ss->pitch, c.w, c.h, key, NULL);
}

/* ---- Rectangles, not clipped ---- */

void BlitRect(void *dst, void *src, void *srcRect, void *dstPos)
{
    const ta_surface *ds = dst;
    const ta_surface *ss = src;
    const ta_rect *r = srcRect;
    const ta_point *p = dstPos;
    int32_t w = extent(r->left, r->right);
    int32_t h = extent(r->top, r->bottom);
    size_t unit = (w & 1) ? 1 : (w & 2) ? 2 : 4;

    copy_rows(pixel_at(ds, p->x, p->y), ds->pitch, pixel_at(ss, r->left, r->top), ss->pitch, w, h, unit);
}

static inline __attribute__((always_inline)) void mask_rect(enum mask_op op, const ta_surface *ds,
                                                            const ta_surface *ss, const ta_rect *r,
                                                            const ta_point *p, int key, const uint8_t *table)
{
    mask_rows(op, pixel_at(ds, p->x, p->y), ds->pitch, pixel_at(ss, r->left, r->top), ss->pitch,
              extent(r->left, r->right), extent(r->top, r->bottom), key, table);
}

void BlitRectKeyed(void *dst, void *src, void *srcRect, void *dstPos, int key)
{
    mask_rect(MASK_COPY, dst, src, srcRect, dstPos, key, NULL);
}

void BlitRectBlended(void *dst, void *src, void *srcRect, void *dstPos, int key, unsigned char *table)
{
    mask_rect(MASK_BLEND, dst, src, srcRect, dstPos, key, table);
}

void BlitRectRemapDest(void *dst, void *src, void *srcRect, void *dstPos, int key, unsigned char *table)
{
    mask_rect(MASK_REMAP, dst, src, srcRect, dstPos, key, table);
}

void BlitRectShadow(void *dst, void *src, void *srcRect, void *dstPos, int key, unsigned char *table)
{
    mask_rect(MASK_SHADOW, dst, src, srcRect, dstPos, key, table);
}

void BlitTile32x32(void *dst, int x, int y, unsigned char *tile)
{
    const ta_surface *ds = dst;

    copy_rows(pixel_at(ds, x, y), ds->pitch, tile, 32, 32, 32, 4);
}

/* ---- In place ---- */

/* Rows from top to bottom. The original draws one row when bottom is above
 * top. */
static inline int32_t rows_at_least_one(const ta_rect *r)
{
    int32_t h = extent(r->top, r->bottom);
    return h < 1 ? 1 : h;
}

void FillSolidRect(void *s, void *rect, int color)
{
    const ta_surface *sf = s;
    const ta_rect *r = rect;
    int32_t w = extent(r->left, r->right);
    int32_t h = rows_at_least_one(r);
    uint8_t *p = pixel_at(sf, r->left, r->top);

    if (w <= 0) return;
    if (sf->pitch == w) {
        memset(p, (uint8_t)color, (size_t)w * (size_t)h);
        return;
    }
    for (;;) {
        memset(p, (uint8_t)color, (size_t)w);
        if (--h == 0) break;
        p = advance(p, (uint32_t)sf->pitch);
    }
}

void RemapRect(unsigned char *pixels, int pitch, int w, int h, unsigned char *table)
{
    const uint8_t *t = table;
    uint8_t *row = pixels;

    if (w <= 0 || h <= 0) return;
    for (;;) {
        uint8_t *p = row;
        int32_t n = w;

        for (; n >= 4; n -= 4, p += 4) {
            p[0] = t[p[0]];
            p[1] = t[p[1]];
            p[2] = t[p[2]];
            p[3] = t[p[3]];
        }
        for (; n != 0; n--, p++) *p = t[*p];
        if (--h == 0) break;
        row = advance(row, (uint32_t)pitch);
    }
}

/*
 * This one does not read the game's Surface: it expects a 16-bit pitch at
 * +0 and the pixels at +4. The only code that calls it is itself never
 * called. With a real Surface it would write to the address in height, here
 * as in the original.
 */
void XorRect(void *s, void *rect, int value)
{
    const ta_rect *r = rect;
    uint16_t pitch;
    uint32_t base;
    int32_t w = extent(r->left, r->right);
    int32_t h = rows_at_least_one(r);

    memcpy(&pitch, s, sizeof pitch);
    memcpy(&base, (const uint8_t *)s + 4, sizeof base);
    if (w <= 0) return;

    /* A 16-bit multiply: the upper half of top stays in the offset. */
    uint32_t top = (uint32_t)r->top;
    uint32_t offset = (top & 0xffff0000u) | (((top & 0xffffu) * pitch) & 0xffffu);
    uint8_t *row = (uint8_t *)(uintptr_t)(base + offset + (uint32_t)r->left);

    for (;;) {
        for (int32_t i = 0; i < w; i++) row[i] ^= (uint8_t)value;
        if (--h == 0) break;
        row = advance(row, pitch);
    }
}
