/* SPDX-License-Identifier: LicenseRef-TotalAnnihilation-Derived */
/* Inputs for each routine, made from the assembly and reports/assembly.md. */
#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include "harness.h"

#define PTR(p) ((uint32_t)(uintptr_t)(p))

enum { ANY, MIDDLE, AT_END, AT_START };

/* A garbage upper part: the routines use only the low byte of colours. */
static uint32_t byte_arg(int v) { return chance(50) ? (uint32_t)v : (rnd() << 8) | (uint32_t)v; }

/* Room for `len` bytes, often against an unmapped page. */
static uint8_t *place(int id, int len, int where)
{
    Area *m = &area[id];
    int size = (int)m->size;
    if (len < 0) len = 0;
    if (len > size) len = size;
    if (where == ANY) where = chance(50) ? MIDDLE : chance(60) ? AT_END : AT_START;
    if (where == AT_END) return m->p + size - len;
    if (where == AT_START) return m->p;
    int edge = size / 4;
    if (len + 2 * edge > size) edge = (size - len) / 2;
    return m->p + edge + below(size - len - 2 * edge + 1);
}

static Surf *put_surface(Case *c, int id, const char *name, int w, int h, int pitch, uint8_t *px)
{
    Surf *s = (Surf *)(area[id].p + area[id].size - sizeof(Surf));
    Surf *out = (Surf *)writable(id, s);
    *out = (Surf){.w = w, .h = h, .pitch = pitch, .px = px, .z = (int)rnd(), .key = below(256),
                  .x = (int16_t)between(-9, 9), .y = (int16_t)between(-9, 9),
                  .clip = {between(-2, 9), between(-2, 9), between(0, 60), between(0, 60)},
                  .flags = rnd()};
    note(c, ITEM_SURF, name, s, 0, 0);
    if (id == SDST) {
        c->origin = px;
        c->origin_pitch = pitch;
    }
    return s;
}

static int span_of(int w, int h, int pitch) { return h > 0 && w > 0 ? (h - 1) * abs(pitch) + w : 0; }

/* A surface with its pixels in area `id`. */
static Surf *surface(Case *c, int sid, int id, int w, int h, int pitch, int where)
{
    uint8_t *px = place(id, span_of(w, h, pitch), where);
    if (pitch < 0 && h > 0) px += (h - 1) * -pitch;
    return put_surface(c, sid, sid == SDST ? "dst" : "src", w, h, pitch, px);
}

static int some_pitch(int w)
{
    if (w < 1) w = 1;
    return chance(30) ? w : chance(50) ? w + below(4) : w + below(24);
}

static int some_size(int max)
{
    return chance(45) ? between(1, 8) : between(1, max);
}

static uint32_t rect_arg(Case *c, const char *name, int l, int t, int r, int b)
{
    int32_t *p = (int32_t *)(area[SRECT].p + area[SRECT].size - 16);
    int32_t *o = (int32_t *)writable(SRECT, p);
    o[0] = l, o[1] = t, o[2] = r, o[3] = b;
    note(c, ITEM_RECT, name, p, 0, 0);
    return PTR(p);
}

/* bytes = 8: a Point; 16: a Rect of which only the corner counts. */
static uint32_t point_arg(Case *c, int x, int y, int bytes)
{
    int32_t *p = (int32_t *)(area[SPOINT].p + area[SPOINT].size - bytes);
    int32_t *o = (int32_t *)writable(SPOINT, p);
    o[0] = x, o[1] = y;
    if (bytes == 16) o[2] = (int)rnd(), o[3] = (int)rnd();
    note(c, bytes == 8 ? ITEM_POINT : ITEM_RECT, "position", p, 0, 0);
    return PTR(p);
}

/* 256 x 256 table with random bytes, or one 256-byte row of it. */
static uint32_t table_arg(Case *c, int size, int where)
{
    uint8_t *p = place(TABLE, size, where);
    note(c, ITEM_BYTES, "table", p, size, 16);
    return PTR(p);
}

enum { P_RANDOM, P_FEW, P_SHADOW };

static uint8_t some_pixel(int mode, int key)
{
    if (mode == P_FEW) return (uint8_t)(chance(45) ? key : key + between(-2, 2));
    if (mode == P_SHADOW) return (uint8_t)between(0x4f, 0xff);
    return (uint8_t)rnd();
}

static void paint(uint8_t *px, int w, int h, int pitch, int mode, int key)
{
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) px[y * pitch + x] = some_pixel(mode, key);
}

/* ---- whole surfaces ---- */

static int edge_position(int src, int dst)
{
    static const int far[] = {INT_MIN, INT_MIN + 1, INT_MAX, INT_MAX - 1, -100000, 100000, -32768, 32767};
    int near[] = {0, -1, 1, -src, -src + 1, -src - 1, dst, dst - 1, dst + 1, dst - src, dst - src + 1};
    int k = below(100);
    if (k < 3) return far[below(8)];
    if (k < 40) return near[below(11)];
    return between(-src - 1, dst + 1);
}

static void whole(Case *c, uint32_t index, int keyed)
{
    int big = index % 256 == 255;
    int key = below(256), mode = keyed ? (chance(75) ? P_FEW : P_RANDOM) : P_RANDOM;
    fresh_dst(c, big);
    int dw = big ? 640 : some_size(64), dh = big ? 480 : some_size(48);
    int sw = big && chance(50) ? 640 : some_size(80), sh = big ? between(200, 480) : some_size(60);
    int dp = some_pitch(dw), sp = some_pitch(sw), where = ANY;
    int x = edge_position(sw, dw), y = edge_position(sh, dh);
    c->what = "random surfaces and positions";
    if (abs(x / 2) > 5000 || abs(y / 2) > 5000) {
        c->cls = CLASS_BEYOND;
        c->what = "position far outside, up to the limits of int";
    }
    int k = below(100);
    if (k < 3 && !keyed) {
        c->cls = CLASS_BEYOND;
        c->what = "source of width 0";
        sw = 0;
        x = between(1, dw);
    } else if (k < 5 && !keyed) {
        c->cls = CLASS_BEYOND;
        c->what = "destination of width 0";
        dw = 0;
        x = -between(1, sw);
    } else if (k < 8) {
        c->cls = CLASS_BEYOND;
        c->what = "negative pitch";
        if (chance(70)) dp = -dp;
        if (chance(70)) sp = -sp;
    } else if (k >= 20 && k < 23) {
        /* Sizes of 0 or less that the clip test turns away. */
        c->cls = CLASS_BEYOND;
        c->what = "empty or negative surface, nothing to draw";
        switch (below(4)) {
        case 0: sh = -below(5), y = -below(9) + (sh < 0 ? -sh : 0); break;
        case 1: sw = -below(5), x = -below(9) + (sw < 0 ? -sw : 0); break;
        case 2: dh = -below(5), y = dh + below(9); break;
        default: dw = -below(5), x = dw + below(9);
        }
    }
    Surf *d = surface(c, SDST, c->big ? DSTBIG : DST, dw, dh, dp, where), *s;
    if (k >= 8 && k < 20) {
        /* Source and destination share memory. */
        c->cls = CLASS_BEYOND;
        c->what = "overlapping source and destination";
        int shift = chance(70) ? between(-9, 9) : between(-3, 3) * dp + between(-5, 5);
        s = put_surface(c, SSRC, "src (inside dst)", sw, sh, chance(80) ? abs(dp) : sp, d->px + shift);
        x = chance(50) ? 0 : x;
        y = chance(50) ? 0 : y;
    } else {
        s = surface(c, SSRC, SRC, sw, sh, sp, where);
        if (keyed || !big) paint(writable(SRC, s->px), sw, sh, sp, mode, key);
        if (sp > 0) note(c, ITEM_BYTES, "src pixels", s->px, span_of(sw, sh, sp), sp);
    }
    arg(c, PTR(d));
    arg(c, PTR(s));
    arg(c, (uint32_t)x);
    arg(c, (uint32_t)y);
    if (keyed) arg(c, byte_arg(key));
}

static void gen_surface(Case *c, uint32_t i) { whole(c, i, 0); }
static void gen_surface_keyed(Case *c, uint32_t i) { whole(c, i, 1); }

/* ---- rectangles of a surface ---- */

enum { R_COPY, R_KEYED, R_BLEND, R_REMAP, R_SHADOW };

static void part(Case *c, uint32_t index, int op)
{
    int big = index % 256 == 255;
    int key = below(256);
    fresh_dst(c, big);
    int w = big ? between(300, 640) : chance(60) ? between(1, 20) : between(1, 64);
    int h = big ? between(100, 400) : chance(70) ? between(1, 6) : between(1, 32);
    int l = below(12), t = below(8), x = below(12), y = below(8);
    int sw = l + w + below(5), sh = t + h + below(4);
    int dw = x + w + below(5), dh = y + h + below(4);
    if (big) l = t = x = y = 0, sw = dw = 640, sh = dh = 480;
    int dp = some_pitch(dw), sp = some_pitch(sw);
    if (big) dp = sp = 640;
    c->what = "rectangle inside both surfaces";
    int k = below(100);
    if (k < 4 && op == R_COPY) {
        c->cls = CLASS_BEYOND;
        c->what = "width 0";
        w = 0;
    } else if (k < 8) {
        c->cls = CLASS_BEYOND;
        c->what = "negative pitch";
        if (chance(70)) dp = -dp;
        if (chance(70)) sp = -sp;
    } else if (k < 11 && !big) {
        c->cls = CLASS_BEYOND;
        c->what = "rectangle outside the surfaces";
        l -= below(20), t -= below(12), x -= below(20), y -= below(12);
    }
    Surf *d = surface(c, SDST, c->big ? DSTBIG : DST, dw, dh, dp, ANY), *s;
    if (k >= 11 && k < 23) {
        c->cls = CLASS_BEYOND;
        c->what = "overlapping source and destination";
        int shift = chance(70) ? between(-9, 9) : between(-3, 3) * dp + between(-5, 5);
        s = put_surface(c, SSRC, "src (inside dst)", sw, sh, chance(80) ? dp : sp, d->px + shift);
        if (chance(60)) x = l, y = t;
        if (op != R_COPY) paint(d->px, dw, dh, dp, P_FEW, key);
    } else {
        int mode = op == R_COPY ? P_RANDOM : op == R_SHADOW && chance(50) ? P_SHADOW
                 : chance(65) ? P_FEW : P_RANDOM;
        s = surface(c, SSRC, SRC, sw, sh, sp, ANY);
        if (!big) paint(writable(SRC, s->px), sw, sh, sp, mode, key);
        if (sp > 0) note(c, ITEM_BYTES, "src pixels", s->px, span_of(sw, sh, sp), sp);
    }
    arg(c, PTR(d));
    arg(c, PTR(s));
    arg(c, rect_arg(c, "source rectangle", l, t, l + w - 1, t + h - 1));
    arg(c, point_arg(c, x, y, 8));
    if (op != R_COPY) arg(c, byte_arg(key));
    if (op == R_BLEND) arg(c, table_arg(c, 65536, ANY));
    if (op == R_REMAP) arg(c, table_arg(c, 256, ANY));
    if (op == R_SHADOW) arg(c, table_arg(c, 65536, chance(80) ? MIDDLE : ANY));
}

static void gen_rect(Case *c, uint32_t i) { part(c, i, R_COPY); }
static void gen_rect_keyed(Case *c, uint32_t i) { part(c, i, R_KEYED); }
static void gen_rect_blended(Case *c, uint32_t i) { part(c, i, R_BLEND); }
static void gen_rect_remap(Case *c, uint32_t i) { part(c, i, R_REMAP); }
static void gen_rect_shadow(Case *c, uint32_t i) { part(c, i, R_SHADOW); }

static void gen_tile(Case *c, uint32_t index)
{
    (void)index;
    fresh_dst(c, 0);
    int dw = between(32, 100), dh = between(32, 70);
    int x = below(dw - 31), y = below(dh - 31), pitch = some_pitch(dw);
    c->what = "tile inside the surface";
    int k = below(100), where = ANY;
    if (k < 5) {
        c->cls = CLASS_BEYOND;
        c->what = "tile partly outside the surface";
        x -= below(20), y -= below(20);
        where = MIDDLE;
    }
    Surf *d = surface(c, SDST, DST, dw, dh, pitch, where);
    uint8_t *tile;
    if (k >= 5 && k < 15) {
        c->cls = CLASS_BEYOND;
        c->what = "tile inside the destination";
        tile = d->px + y * pitch + x + between(-9, 9);
    } else {
        tile = place(SRC, 1024, ANY);
        uint8_t *w = writable(SRC, tile);
        for (int i = 0; i < 1024; i++) w[i] = (uint8_t)rnd();
        note(c, ITEM_BYTES, "tile", tile, 1024, 32);
    }
    arg(c, PTR(d));
    arg(c, (uint32_t)x);
    arg(c, (uint32_t)y);
    arg(c, PTR(tile));
}

/* ---- run-length frames ---- */

/* Scan of the installed game, 2026-12-23: all 93,172 compressed frames have
   rows of exactly the frame width, and no font has a glyph of width 0. Both
   inputs stay here as "beyond the game". */

/* One row of `w` pixels. `cover`: 0 stop early, 1 exactly w, 2 last run may be
   longer than the row. */
static int encode_row(uint8_t *out, int w, int mode, int cover)
{
    int n = 2, left = w, style = below(4);
    if (cover == 0) left = below(w);
    while (left > 0) {
        int kind = style == 3 ? below(3) : chance(70) ? style : below(3);
        int most = kind == 0 ? 127 : 64;
        int count = chance(8) ? most : chance(60) ? between(1, 6) : between(1, 30);
        if (count > left && !(cover == 2 && chance(50))) count = left;
        if (count > most) count = most;
        if (chance(6)) out[n++] = 1;             /* skip of 0 pixels */
        if (kind == 0) {
            out[n++] = (uint8_t)(count << 1 | 1);
        } else if (kind == 1) {
            out[n++] = (uint8_t)((count - 1) << 2 | 2);
            out[n++] = some_pixel(mode, 0x70);
        } else {
            out[n++] = (uint8_t)((count - 1) << 2);
            for (int i = 0; i < count; i++) out[n++] = some_pixel(mode, 0x70);
        }
        left -= count;
    }
    if (chance(5))                               /* bytes that belong to no run */
        for (int i = between(1, 5); i > 0; i--) out[n++] = (uint8_t)rnd();
    if (chance(1) && chance(20))                 /* a length above 32767 */
        for (int i = 33000; i > 0; i--) out[n++] = (uint8_t)i;
    out[0] = (uint8_t)(n - 2);
    out[1] = (uint8_t)((n - 2) >> 8);
    return n;
}

enum { C_COPY, C_LIT, C_BLEND, C_SHADOW };

static void frame(Case *c, uint32_t index, int op, int fixed)
{
    static uint8_t data[400000];
    int big = !fixed && index % 32 == 31;
    fresh_dst(c, big);
    int w = fixed ? fixed : big ? between(150, 640) : chance(40) ? between(1, 10) : chance(80) ? between(1, 60) : between(1, 150);
    int h = fixed ? fixed : chance(50) ? between(1, 5) : between(1, 20);
    int mode = op == C_SHADOW && chance(50) ? P_SHADOW : chance(30) ? P_FEW : P_RANDOM;
    int cover = chance(70) ? 1 : 2, bytes = 0;
    int l = 0, t = 0, r = w - 1, b = h - 1, slack = 2;
    int k = fixed ? 99 : below(100);
    c->what = "valid frame";
    if (k < 4) {
        c->cls = CLASS_BEYOND;
        c->what = "rows that end before the frame width";
        cover = 0;
    }
    for (int y = 0; y < h; y++) {
        if (chance(6)) data[bytes] = data[bytes + 1] = 0, bytes += 2;
        else bytes += encode_row(data + bytes, w, mode, cover);
    }
    /* The assembly reads the length of one row after the last. */
    if (fixed || chance(35)) { /* whole frame */ }
    else {
        l = below(w), r = between(l, w - 1);
        t = below(h), b = between(t, h - 1);
        if (chance(30)) l = 0;
        if (chance(30)) r = w - 1;
        c->what = c->cls ? c->what : "valid frame, clipped";
    }
    if (k >= 4 && k < 7) {
        c->cls = CLASS_BEYOND;
        c->what = "empty or inverted source rectangle";
        if (chance(50)) r = l - between(1, 9);
        else b = t - between(1, 9);
    } else if (k == 7) {
        c->cls = CLASS_BEYOND;
        c->what = "source rectangle left of the frame";
        l = -between(1, 9);
        r = between(l, w - 1 + l);
    }
    uint8_t *runs = place(SRC, bytes + slack, fixed ? MIDDLE : ANY);
    memcpy(writable(SRC, runs), data, (size_t)bytes);
    int vw = r - l + 1, vh = b - t + 1;
    if (vw < 1) vw = 1;
    if (vh < 1) vh = 1;
    int x = below(16), y = below(8), pitch = some_pitch(x + vw + below(9));
    if (k == 8) {
        c->cls = CLASS_BEYOND;
        c->what = "position outside the surface";
        x -= 20, y -= 9;
    }
    uint8_t *px = place(big ? DSTBIG : DST, span_of(x + vw, y + vh, pitch), k == 8 || fixed ? MIDDLE : ANY);
    if (k == 9) {
        c->cls = CLASS_BEYOND;
        c->what = "negative pitch";
        px += (y + vh - 1) * pitch;
        pitch = -pitch;
    }
    c->origin = px;
    c->origin_pitch = pitch;
    note(c, ITEM_BYTES, "frame data", runs, bytes, 32);
    note(c, ITEM_INT, "frame width", 0, w, 0);
    note(c, ITEM_INT, "frame height", 0, h, 0);
    arg(c, PTR(px));
    arg(c, (uint32_t)pitch);
    arg(c, point_arg(c, x, y, 16));
    arg(c, PTR(runs));
    arg(c, rect_arg(c, "source rectangle", l, t, r, b));
    if (op == C_LIT) arg(c, table_arg(c, 256, fixed ? MIDDLE : ANY));
    if (op == C_BLEND) arg(c, table_arg(c, 65536, fixed ? MIDDLE : ANY));
    if (op == C_SHADOW) arg(c, table_arg(c, 65536, fixed || chance(80) ? MIDDLE : ANY));
}

static void gen_compressed(Case *c, uint32_t i) { frame(c, i, C_COPY, 0); }
static void gen_lit(Case *c, uint32_t i) { frame(c, i, C_LIT, 0); }
static void gen_blended(Case *c, uint32_t i) { frame(c, i, C_BLEND, 0); }
static void gen_shadow(Case *c, uint32_t i) { frame(c, i, C_SHADOW, 0); }

/* ---- lines ---- */

static int line_end(int size, int reach)
{
    static const int far[] = {INT_MIN, INT_MIN + 1, INT_MAX, INT_MAX - 1, -0x40000000, 0x40000000, -65536, 65536};
    int near[] = {-1, 0, 1, size - 2, size - 1, size, size + 1};
    switch (reach) {
    case 0: return below(size);
    case 1: return near[below(7)];
    case 2: return between(-size - 2, 2 * size + 2);
    case 3: return between(-1000, 1000 + size);
    case 4: return between(-32768, 32767);
    case 5: return between(-0x20000000, 0x20000000);
    default: return chance(50) ? far[below(8)] : below(size);
    }
}

static void gen_line(Case *c, uint32_t index)
{
    int v[4], w, h, pitch;
    if (index < 11 * 10 * 11 * 10) {
        /* Every line on and around a 5 x 4 surface. */
        fresh_dst(c, 0);
        w = 5, h = 4, pitch = 7;
        v[0] = (int)(index % 11) - 3, v[1] = (int)(index / 11 % 10) - 3;
        v[2] = (int)(index / 110 % 11) - 3, v[3] = (int)(index / 1210) - 3;
        c->what = "all lines around a 5 x 4 surface";
    } else {
        int big = index % 128 == 127, k = below(100);
        fresh_dst(c, big);
        w = big ? 640 : some_size(64), h = big ? 480 : some_size(48);
        pitch = some_pitch(w);
        int reach = k < 25 ? 0 : k < 40 ? 1 : k < 70 ? 2 : k < 82 ? 3 : k < 94 ? 4 : k < 97 ? 5 : 6;
        c->what = reach > 4 ? "end points near the limits of int" : "random line";
        c->cls = reach > 4 ? CLASS_BEYOND : CLASS_GAME;
        v[0] = line_end(w, reach), v[1] = line_end(h, reach);
        v[2] = line_end(w, reach), v[3] = line_end(h, reach);
        if (chance(10)) v[2] = v[0];
        if (chance(10)) v[3] = v[1];
        if (chance(10)) v[2] = v[0] + (chance(50) ? v[3] - v[1] : v[1] - v[3]);
        if (chance(2)) {
            c->cls = CLASS_BEYOND;
            c->what = "negative pitch";
            pitch = -pitch;
        }
        if (index % 1024 == 5) {
            c->cls = CLASS_BEYOND;
            c->what = "surface of width or height 0";
            if (chance(50)) w = 0; else h = 0;
        }
    }
    Surf *d = surface(c, SDST, c->big ? DSTBIG : DST, w, h, pitch, ANY);
    arg(c, PTR(d));
    for (int i = 0; i < 4; i++) arg(c, (uint32_t)v[i]);
    arg(c, byte_arg(below(256)));
}

static void gen_line_remap(Case *c, uint32_t index)
{
    int big = index % 256 == 255;
    fresh_dst(c, big);
    int w = big ? 640 : some_size(64), h = big ? 300 : some_size(48);
    int x0 = below(w), y0 = below(h), x1 = below(w), y1 = below(h), where = ANY;
    int pitch = some_pitch(w), row = below(256), k = below(100);
    c->what = "horizontal or vertical line";
    if (k < 35) y1 = y0;
    else if (k < 70) x1 = x0;
    else if (k < 95) {
        /* DrawBlendedLine is the only way to get here and nothing calls it. */
        c->cls = CLASS_BEYOND;
        c->what = "diagonal line";
        if (chance(80)) where = MIDDLE;
        if (chance(20)) x1 = x0 + (chance(50) ? y1 - y0 : y0 - y1);
    } else {
        c->cls = CLASS_BEYOND;
        c->what = "table row outside 0 .. 255";
        row = chance(50) ? -between(1, 40) : between(256, 300);
        y1 = y0;
    }
    if (x0 == x1 && y0 != y1 && pitch != w) c->what = "vertical line, pitch is not the width";
    Surf *d = surface(c, SDST, c->big ? DSTBIG : DST, w, h, pitch, where);
    arg(c, PTR(d));
    arg(c, (uint32_t)x0);
    arg(c, (uint32_t)y0);
    arg(c, (uint32_t)x1);
    arg(c, (uint32_t)y1);
    arg(c, (uint32_t)row);
    arg(c, table_arg(c, 65536, k >= 95 ? MIDDLE : ANY));
}

/* ---- fills ---- */

static void gen_fill(Case *c, uint32_t index)
{
    int big = index % 256 == 255, k = below(100);
    fresh_dst(c, big);
    int w = big ? 640 : some_size(64), h = big ? 480 : some_size(40), pitch = some_pitch(w);
    int l = below(w), r = between(l, w - 1), t = below(h), b = between(t, h - 1);
    if (chance(20)) l = 0;
    if (chance(20)) r = w - 1;
    c->what = "rectangle inside the surface";
    if (k < 6) {
        c->cls = CLASS_BEYOND;
        c->what = "width 0";
        r = l - 1;
    } else if (k < 14) {
        c->cls = CLASS_BEYOND;
        c->what = "height 0 or less";
        b = t - between(1, 9);
    } else if (k < 18) {
        c->cls = CLASS_BEYOND;
        c->what = "negative pitch";
        pitch = -pitch;
    } else if (k < 22 && !big) {
        c->cls = CLASS_BEYOND;
        c->what = "rectangle outside the surface";
        l -= 9, t -= 7, r -= 3;
        if (r < l) r = l;
    }
    Surf *d = surface(c, SDST, c->big ? DSTBIG : DST, w, h, pitch, ANY);
    arg(c, PTR(d));
    arg(c, rect_arg(c, "rectangle", l, t, r, b));
    arg(c, byte_arg(below(256)));
}

static void gen_xor(Case *c, uint32_t index)
{
    (void)index;
    fresh_dst(c, 0);
    int w = some_size(64), h = some_size(40), pitch = some_pitch(w);
    int l = below(w), r = between(l, w - 1), t = below(h), b = between(t, h - 1);
    c->cls = CLASS_BEYOND;
    c->what = "never called by the game";
    if (chance(10)) b = t - between(1, 5), c->what = "never called by the game; height 0 or less";
    /* This routine reads another surface layout: 16-bit pitch, then pixels. */
    uint8_t *px = place(DST, span_of(w, h, pitch), ANY);
    uint32_t *s = (uint32_t *)(area[SDST].p + area[SDST].size - 8);
    uint32_t *o = (uint32_t *)writable(SDST, s);
    /* The row offset is the upper half of top and the low half of top * pitch. */
    int base = 0;
    if (chance(40)) {
        int far = chance(50) ? between(-300000, 300000) : between(-3000, 3000);
        uint32_t top = (uint32_t)(t + far);
        base = t * pitch - (int)((top & 0xffff0000u) + (top * (uint32_t)pitch & 0xffff));
        t += far, b += far;
    }
    o[0] = (rnd() << 16) | (uint32_t)pitch;
    o[1] = PTR(px) + (uint32_t)base;
    c->origin = px;
    c->origin_pitch = pitch;
    note(c, ITEM_BYTES, "surface (u16 pitch, u16, pixels)", s, 8, 8);
    arg(c, PTR(s));
    arg(c, rect_arg(c, "rectangle", l, t, r, b));
    arg(c, byte_arg(below(256)));
}

static void gen_remap(Case *c, uint32_t index)
{
    int big = index % 256 == 255;
    fresh_dst(c, big);
    int w = big ? 640 : chance(60) ? between(1, 20) : between(1, 90);
    int h = big ? 400 : some_size(40), pitch = some_pitch(w);
    c->what = "random rectangle";
    uint8_t *px = place(c->big ? DSTBIG : DST, span_of(w, h, pitch), ANY);
    if (chance(4)) {
        c->cls = CLASS_BEYOND;
        c->what = "negative pitch";
        px += (h - 1) * pitch;
        pitch = -pitch;
    }
    c->origin = px;
    c->origin_pitch = pitch;
    arg(c, PTR(px));
    arg(c, (uint32_t)pitch);
    arg(c, (uint32_t)w);
    arg(c, (uint32_t)h);
    arg(c, table_arg(c, 256, ANY));
}

/* ---- text ---- */

static void text(Case *c, int fixed)
{
    static uint8_t font[40000];
    int big = !fixed && chance(8);              /* glyphs up to 255 wide */
    fresh_dst(c, big);
    int height = fixed ? 11 : big ? between(1, 48) : chance(10) ? 1 : between(1, 16);
    int first = fixed || chance(50) ? 32 : chance(50) ? 0 : between(1, 200);
    int drop = fixed ? 0 : big ? between(-128, 127) : chance(60) ? 0 : between(-6, 9), many = 256 - first;
    int zero_width = !fixed && chance(4), glyphs = fixed ? 26 : between(1, 12);
    int used[32], width[32], end = 4 + 2 * many;
    c->what = zero_width ? "font with a glyph of width 0" : "random font and text";
    c->cls = zero_width ? CLASS_BEYOND : CLASS_GAME;
    font[0] = (uint8_t)height, font[1] = (uint8_t)rnd(), font[2] = (uint8_t)drop, font[3] = (uint8_t)first;
    memset(font + 4, 0, (size_t)(2 * many));
    if (glyphs > many) glyphs = many;
    if (!fixed) end += below(3);
    for (int i = 0; i < glyphs; i++) {
        used[i] = fixed ? 'a' + i : first + below(many);
        width[i] = zero_width && chance(40) ? 0 : fixed ? 7 : big ? between(1, 255) : between(1, 20);
        int bits = (width[i] ? width[i] : 256) * height, bytes = (bits + 7) / 8;
        font[4 + 2 * (used[i] - first)] = (uint8_t)end;
        font[5 + 2 * (used[i] - first)] = (uint8_t)(end >> 8);
        font[end++] = (uint8_t)width[i];
        for (int k = 0; k < bytes; k++) font[end++] = (uint8_t)rnd();
    }
    char line[64];
    int len = fixed ? 20 : below(12), total = 0;
    for (int i = 0; i < len; i++) {
        int g = below(glyphs);
        if (!fixed && chance(12)) {
            /* A character without a glyph, or below the first one. */
            line[i] = (char)(chance(50) ? between(1, 255) : first ? between(1, first) : 1);
        } else {
            line[i] = (char)used[g];
        }
        if (line[i] == 0) line[i] = 1;
        total += big ? 255 : 20;
    }
    line[len] = chance(20) ? 0x0a : 0;
    uint8_t *f = place(SRC, end, fixed ? MIDDLE : ANY);
    memcpy(writable(SRC, f), font, (size_t)end);
    uint8_t *s = place(TEXT, len + 1, AT_END);
    memcpy(writable(TEXT, s), line, (size_t)len + 1);
    int w = total + between(1, 40), h = height + between(1, 30), pitch = some_pitch(w);
    int x = below(w - total), y = below(h - height);
    if (fixed) pitch = 640;
    if (big) y += drop;                         /* the drawing itself stays inside */
    uint8_t *px = place(big ? DSTBIG : DST, span_of(w, h, pitch), fixed || chance(60) ? MIDDLE : ANY);
    c->origin = px;
    c->origin_pitch = pitch;
    int on = below(256), off = below(256), key = chance(60) ? off : chance(40) ? on : below(256);
    note(c, ITEM_BYTES, "font", f, end, 32);
    note(c, ITEM_BYTES, "text", s, len + 1, 32);
    arg(c, PTR(px));
    arg(c, (uint32_t)pitch);
    arg(c, PTR(f));
    arg(c, PTR(s));
    arg(c, (uint32_t)x);
    arg(c, (uint32_t)y);
    arg(c, byte_arg(on));
    arg(c, byte_arg(off));
    arg(c, byte_arg(key));
}

static void gen_text(Case *c, uint32_t i) { (void)i; text(c, 0); }

/* ---- texture spans ---- */

static void span(Case *c, uint32_t index, int n)
{
    fresh_dst(c, 0);
    int width = chance(5) ? 0 : chance(60) ? between(1, 12) : chance(90) ? between(1, 200) : between(600, 1024);
    uint32_t u, v, du, dv;
    uint8_t *src;
    int k = below(100);
    if (k < 70) {
        /* A straight walk inside an n x n texture. */
        c->what = "texture coordinates inside the texture";
        int u0 = below(n << 16), v0 = below(n << 16), u1 = below(n << 16), v1 = below(n << 16);
        if (chance(15)) u1 = u0;
        if (chance(15)) v1 = v0;
        u = (uint32_t)u0, v = (uint32_t)v0;
        du = (uint32_t)((u1 - u0) / (width ? width : 1));
        dv = (uint32_t)((v1 - v0) / (width ? width : 1));
        src = place(SRC, n * n, ANY);
        note(c, ITEM_BYTES, "texture", src, n * n, n);
    } else {
        /* The index has 16 bits: at most 64 KiB can be read. */
        c->what = k < 90 ? "coordinates run out of the texture" : "any 32-bit values";
        c->cls = k < 90 ? CLASS_GAME : CLASS_BEYOND;
        u = (uint32_t)between(-(2 << 16), (n + 2) << 16), v = (uint32_t)between(-(2 << 16), (n + 2) << 16);
        du = (uint32_t)between(-(3 << 16), 3 << 16), dv = (uint32_t)between(-(3 << 16), 3 << 16);
        if (k >= 90) u = rnd(), v = rnd(), du = rnd(), dv = rnd();
        src = place(SRC, 65536, ANY);
        note(c, ITEM_BYTES, "texture", src, 65536, n);
    }
    (void)index;
    uint8_t *dst = place(DST, width, ANY);
    c->origin = dst;
    c->origin_pitch = 65536;
    arg(c, PTR(dst));
    arg(c, PTR(src));
    arg(c, (uint32_t)width);
    arg(c, u);
    arg(c, v);
    arg(c, du);
    arg(c, dv);
}

static void gen_span128(Case *c, uint32_t i) { span(c, i, 128); }
static void gen_span64(Case *c, uint32_t i) { span(c, i, 64); }
static void gen_span32(Case *c, uint32_t i) { span(c, i, 32); }
static void gen_span16(Case *c, uint32_t i) { span(c, i, 16); }

/* ---- the list ---- */

#define LIST(X) \
    X(BlitCompressed, gen_compressed, 24000) \
    X(BlitCompressedBlended, gen_blended, 24000) \
    X(BlitCompressedLit, gen_lit, 24000) \
    X(BlitCompressedShadow, gen_shadow, 24000) \
    X(BlitLine, gen_line, 40000) \
    X(BlitLineRemapped, gen_line_remap, 24000) \
    X(BlitRect, gen_rect, 24000) \
    X(BlitRectBlended, gen_rect_blended, 24000) \
    X(BlitRectKeyed, gen_rect_keyed, 24000) \
    X(BlitRectRemapDest, gen_rect_remap, 24000) \
    X(BlitRectShadow, gen_rect_shadow, 24000) \
    X(BlitSpan128, gen_span128, 16000) \
    X(BlitSpan16, gen_span16, 16000) \
    X(BlitSpan32, gen_span32, 16000) \
    X(BlitSpan64, gen_span64, 16000) \
    X(BlitSurface, gen_surface, 24000) \
    X(BlitSurfaceKeyed, gen_surface_keyed, 24000) \
    X(BlitText, gen_text, 24000) \
    X(BlitTile32x32, gen_tile, 16000) \
    X(FillSolidRect, gen_fill, 24000) \
    X(RemapRect, gen_remap, 24000) \
    X(XorRect, gen_xor, 16000)

/* Weak: the program links before the C versions exist. */
#define X(name, gen, cases) \
    extern char asm_##name[], mut_##name[]; \
    extern char name[] __attribute__((weak));
LIST(X)
#undef X

Routine routine[ROUTINES] = {
#define X(name, gen, cases) {#name, gen, cases, asm_##name, name, mut_##name},
    LIST(X)
#undef X
};

/* ---- typical calls for the speed mode ---- */

int speed_case(int i, Case *c, const char **who, const char **label)
{
    static const struct { const char *who, *label; int w, h; } list[] = {
        {"BlitSurface", "640x480", 640, 480},        {"BlitSurface", "24x24", 24, 24},
        {"BlitSurfaceKeyed", "64x64", 64, 64},       {"BlitRect", "100x60", 100, 60},
        {"BlitRectKeyed", "64x64", 64, 64},          {"BlitRectBlended", "64x64", 64, 64},
        {"BlitRectRemapDest", "64x64", 64, 64},      {"BlitRectShadow", "64x64", 64, 64},
        {"BlitTile32x32", "tile", 32, 32},           {"BlitCompressed", "48x48 frame", 48, 48},
        {"BlitCompressedBlended", "48x48 frame", 48, 48}, {"BlitCompressedLit", "48x48 frame", 48, 48},
        {"BlitCompressedShadow", "48x48 frame", 48, 48},  {"BlitLine", "100x40 slope", 100, 40},
        {"BlitLine", "100 across", 100, 0},          {"BlitLine", "100 down", 0, 100},
        {"BlitLineRemapped", "100 across", 100, 0},  {"BlitLineRemapped", "100 down", 0, 100},
        {"FillSolidRect", "200x20", 200, 20},        {"FillSolidRect", "11x3", 11, 3},
        {"RemapRect", "100x20", 100, 20},            {"BlitText", "20 characters", 0, 0},
        {"BlitSpan128", "40 pixels", 40, 0},         {"BlitSpan64", "40 pixels", 40, 0},
        {"BlitSpan32", "40 pixels", 40, 0},          {"BlitSpan16", "40 pixels", 40, 0},
        {"XorRect", "100x20", 100, 20},
    };
    if (i >= (int)(sizeof list / sizeof list[0])) return 0;
    const char *n = *who = list[i].who;
    int w = list[i].w, h = list[i].h;
    *label = list[i].label;
    memset(c, 0, sizeof *c);
    c->what = "";
    rng_seed(100, (uint32_t)i);
    if (!strcmp(n, "BlitCompressed")) { frame(c, 0, C_COPY, w); return 1; }
    if (!strcmp(n, "BlitCompressedLit")) { frame(c, 0, C_LIT, w); return 1; }
    if (!strcmp(n, "BlitCompressedBlended")) { frame(c, 0, C_BLEND, w); return 1; }
    if (!strcmp(n, "BlitCompressedShadow")) { frame(c, 0, C_SHADOW, w); return 1; }
    if (!strcmp(n, "BlitText")) { text(c, 1); return 1; }
    fresh_dst(c, 1);
    uint8_t *dpx = area[DSTBIG].p + 4096;
    if (!strncmp(n, "BlitSpan", 8)) {
        int size = atoi(n + 8);
        uint32_t v[] = {PTR(dpx), PTR(area[SRC].p + 4096), (uint32_t)w, 3000, 5000,
                        (uint32_t)((size - 1) << 16) / 40, (uint32_t)((size - 1) << 15) / 40};
        for (int k = 0; k < 7; k++) arg(c, v[k]);
        return 1;
    }
    if (!strcmp(n, "RemapRect")) {
        uint32_t v[] = {PTR(dpx), 640, (uint32_t)w, (uint32_t)h, PTR(area[TABLE].p + 65536)};
        for (int k = 0; k < 5; k++) arg(c, v[k]);
        return 1;
    }
    Surf *d = put_surface(c, SDST, "dst", 640, 480, 640, dpx);
    arg(c, PTR(d));
    if (!strncmp(n, "BlitLine", 8)) {
        uint32_t v[] = {30, 20, (uint32_t)(30 + w), (uint32_t)(20 + h), 7, PTR(area[TABLE].p + 65536)};
        for (int k = 0; k < 6; k++) arg(c, v[k]);
        return 1;
    }
    if (!strcmp(n, "FillSolidRect") || !strcmp(n, "XorRect")) {
        if (n[0] == 'X') {
            uint32_t *o = (uint32_t *)writable(SDST, d);
            o[0] = 640, o[1] = PTR(dpx);
        }
        arg(c, rect_arg(c, "rectangle", 8, 9, 8 + w - 1, 9 + h - 1));
        arg(c, 9);
        return 1;
    }
    if (!strcmp(n, "BlitTile32x32")) {
        uint32_t v[] = {32, 32, PTR(area[SRC].p + 4096)};
        for (int k = 0; k < 3; k++) arg(c, v[k]);
        return 1;
    }
    uint8_t *spx = area[SRC].p + 4096;
    paint(writable(SRC, spx), w, h, w, w == 640 ? P_RANDOM : P_FEW, 0x70);
    arg(c, PTR(put_surface(c, SSRC, "src", w, h, w, spx)));
    if (!strncmp(n, "BlitSurface", 11)) {
        arg(c, w == 640 ? 0 : 50);
        arg(c, w == 640 ? 0 : 40);
        arg(c, 0x70);
        return 1;
    }
    arg(c, rect_arg(c, "source rectangle", 0, 0, w - 1, h - 1));
    arg(c, point_arg(c, 33, 22, 8));
    arg(c, 0x70);
    arg(c, PTR(area[TABLE].p + 65536));
    return 1;
}
