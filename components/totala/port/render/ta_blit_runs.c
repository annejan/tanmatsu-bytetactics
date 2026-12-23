// SPDX-License-Identifier: LicenseRef-TotalAnnihilation-Derived
// Drawing of run-length coded sprites and of the 1-bit font.
//
// A sprite row is a 16-bit little-endian length and that many bytes of runs.
// The low bits of a run's first byte give its kind:
//   bit 0 set          skip (b >> 1) pixels
//   bit 1 set          (b >> 2) + 1 pixels of the colour in the next byte
//   both clear         (b >> 2) + 1 pixels, one byte each
// The length only finds the next row. Inside a row, decoding stops when the
// visible width is used up, as in the original.
#include <stdint.h>
#include <string.h>

#include "ta_blit.h"

#define ALWAYS_INLINE static inline __attribute__((always_inline))

// Below this many pixels a loop is used: most runs are too short for a call.
#define CALL_MIN 16

// Keeps the compiler from turning a short loop back into memcpy or memset.
#define KEEP_LOOP() __asm__ volatile("")

enum run_op {
    OP_COPY,  // value
    OP_MAP,   // table[value]
    OP_BLEND, // table[value * 256 + destination]
};

ALWAYS_INLINE unsigned rd16(const uint8_t *p)
{
    return p[0] | (unsigned)p[1] << 8;
}

ALWAYS_INLINE uint8_t *offset_ptr(void *base, uint32_t offset)
{
    return (uint8_t *)((uintptr_t)base + (uintptr_t)(intptr_t)(int32_t)offset);
}

ALWAYS_INLINE void put_repeat(uint8_t *d, unsigned value, int n, uintptr_t table, enum run_op op)
{
    if (op == OP_BLEND) {
        const uint8_t *map = (const uint8_t *)(table + (value << 8));
        for (; n >= 4; n -= 4, d += 4) {
            d[0] = map[d[0]];
            d[1] = map[d[1]];
            d[2] = map[d[2]];
            d[3] = map[d[3]];
        }
        for (; n > 0; n--, d++)
            *d = map[*d];
        return;
    }
    if (op == OP_MAP)
        value = ((const uint8_t *)table)[value];
    if (n >= CALL_MIN) {
        memset(d, (int)value, (size_t)n);
        return;
    }
    for (; n > 0; n--) {
        *d++ = (uint8_t)value;
        KEEP_LOOP();
    }
}

ALWAYS_INLINE uint8_t literal(unsigned value, unsigned dest, uintptr_t table, enum run_op op)
{
    return *(const uint8_t *)(op == OP_BLEND ? table + (value << 8) + dest : table + value);
}

ALWAYS_INLINE void put_literal(uint8_t *d, const uint8_t *s, int n, uintptr_t table, enum run_op op)
{
    if (op == OP_COPY) {
        if (n >= CALL_MIN) {
            memcpy(d, s, (size_t)n);
            return;
        }
        for (; n > 0; n--) {
            *d++ = *s++;
            KEEP_LOOP();
        }
        return;
    }
    for (; n >= 4; n -= 4, d += 4, s += 4) {
        d[0] = literal(s[0], op == OP_BLEND ? d[0] : 0, table, op);
        d[1] = literal(s[1], op == OP_BLEND ? d[1] : 0, table, op);
        d[2] = literal(s[2], op == OP_BLEND ? d[2] : 0, table, op);
        d[3] = literal(s[3], op == OP_BLEND ? d[3] : 0, table, op);
    }
    for (; n > 0; n--, d++, s++)
        *d = literal(*s, op == OP_BLEND ? *d : 0, table, op);
}

ALWAYS_INLINE void draw_row(uint8_t *d, const uint8_t *s, int skip, int left, uintptr_t table,
                            enum run_op op)
{
    // Pass the pixels left of the visible part. A run that crosses the edge
    // is drawn from its first visible pixel.
    while (skip > 0) {
        unsigned b = *s++;
        if (b & 1) {
            skip -= (int)(b >> 1);
            if (skip < 0) {
                d -= skip;
                left += skip;
            }
            continue;
        }
        int count = (int)(b >> 2) + 1;
        int seen = count - skip;
        skip -= count;
        if (b & 2) {
            unsigned value = *s++;
            if (seen > 0) {
                put_repeat(d, value, seen < left ? seen : left, table, op);
                d += seen;
                left -= seen;
            }
        } else {
            s += count;
            if (seen > 0) {
                put_literal(d, s - seen, seen < left ? seen : left, table, op);
                d += seen;
                left -= seen;
            }
        }
    }

    while (left > 0) {
        unsigned b = *s++;
        if (b & 1) {
            d += b >> 1;
            left -= (int)(b >> 1);
            continue;
        }
        int count = (int)(b >> 2) + 1;
        int n = count < left ? count : left;
        if (b & 2) {
            put_repeat(d, *s++, n, table, op);
        } else {
            put_literal(d, s, n, table, op);
            s += count;
        }
        d += count;
        left -= count;
    }
}

ALWAYS_INLINE void draw_runs(unsigned char *pixels, int pitch, const ta_rect *to, const void *runs,
                             const ta_rect *from, uintptr_t table, enum run_op op)
{
    if (from->bottom < from->top)
        return;
    int32_t rows = (int32_t)((uint32_t)from->bottom - (uint32_t)from->top);
    int32_t width = (int32_t)((uint32_t)from->right - (uint32_t)from->left + 1u);
    if (rows < 0 || width <= 0)
        return;

    const int skip = from->left;
    const uint8_t *row = runs;
    for (uint32_t n = (uint32_t)from->top; n != 0; n--)
        row += 2 + rd16(row);

    uint8_t *d = offset_ptr(pixels, (uint32_t)to->top * (uint32_t)pitch + (uint32_t)to->left);
    for (;;) {
        unsigned length = rd16(row);
        row += 2;
        if (length != 0)
            draw_row(d, row, skip, width, table, op);
        if (rows-- == 0)
            return;
        row += length;
        d = offset_ptr(d, (uint32_t)pitch);
    }
}

void BlitCompressed(unsigned char *pixels, int pitch, void *drect, void *runs, void *srect)
{
    draw_runs(pixels, pitch, drect, runs, srect, 0, OP_COPY);
}

void BlitCompressedLit(unsigned char *pixels, int pitch, void *drect, void *runs, void *srect,
                       unsigned char *table)
{
    draw_runs(pixels, pitch, drect, runs, srect, (uintptr_t)table, OP_MAP);
}

static __attribute__((noinline)) void draw_blended(unsigned char *pixels, int pitch, const ta_rect *to,
                                                   const void *runs, const ta_rect *from,
                                                   uintptr_t table)
{
    draw_runs(pixels, pitch, to, runs, from, table, OP_BLEND);
}

void BlitCompressedBlended(unsigned char *pixels, int pitch, void *drect, void *runs, void *srect,
                           unsigned char *table)
{
    draw_blended(pixels, pitch, drect, runs, srect, (uintptr_t)table);
}

// The table's first row belongs to value 0x4f. A lower value reads before the
// table, as in the original.
void BlitCompressedShadow(unsigned char *pixels, int pitch, void *drect, void *runs, void *srect,
                          unsigned char *table)
{
    draw_blended(pixels, pitch, drect, runs, srect, (uintptr_t)table - 0x4f00u);
}

// Font: height, unused byte, signed rows above y, first character, then 16-bit
// glyph offsets from the start of the font (0: no glyph). Glyph: width, then
// width * height bits, high bit first, with no padding between rows.
// c1 is the colour of a set bit, c2 of a clear bit; c3 is never written.
void BlitText(unsigned char *pixels, int pitch, void *font, unsigned char *text, int x, int y, int c1,
              int c2, int c3)
{
    const uint8_t *f = font;
    const unsigned height = f[0];
    const uint32_t rise = (uint32_t)(int32_t)(int8_t)f[2];
    const unsigned first = f[3];
    const uint8_t set = (uint8_t)c1;
    const uint8_t clear = (uint8_t)c2;
    const int draw_set = set != (uint8_t)c3;
    const int draw_clear = clear != (uint8_t)c3;
    uint8_t *pen = offset_ptr(pixels, ((uint32_t)y - rise) * (uint32_t)pitch + (uint32_t)x);

    for (;; text++) {
        unsigned ch = *text;
        if (ch == 0 || ch == '\n')
            return;
        if (ch < first)
            continue;
        unsigned offset = rd16(f + 4 + 2 * (ch - first));
        if (offset == 0)
            continue;

        const uint8_t *g = f + offset;
        const unsigned width = *g++;
        // The original counts a row in 8 bits and tests at the end: 0 is 256.
        const unsigned columns = width != 0 ? width : 256;
        unsigned bits = 0;
        unsigned have = 0;
        uint8_t *line = pen;
        for (unsigned row = height; row != 0; row--) {
            uint8_t *d = line;
            unsigned n = columns;
            while (n != 0) {
                if (have == 0) {
                    bits = *g++;
                    have = 8;
                }
                unsigned take = have < n ? have : n;
                have -= take;
                n -= take;
                if (!draw_clear && (bits & 0xff) == 0) {
                    d += take;
                    continue;
                }
                for (; take != 0; take--, d++, bits <<= 1) {
                    if (bits & 0x80) {
                        if (draw_set)
                            *d = set;
                    } else if (draw_clear) {
                        *d = clear;
                    }
                }
            }
            line = offset_ptr(d, (uint32_t)pitch - width);
        }
        pen += width;
    }
}
