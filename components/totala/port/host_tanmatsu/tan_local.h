/* SPDX-License-Identifier: MIT */
/*
 * Calls between tan_video.c, tan_ppa.c, tan_input.c and tan_audio.c, and the pieces of
 * plain arithmetic that test/test_tan.c checks on the PC.
 */
#ifndef TAN_LOCAL_H
#define TAN_LOCAL_H

#include <stddef.h>
#include <stdint.h>

/* The panel, as it lies in memory: 800 rows of 480 pixels. */
#define TAN_PANEL_WIDTH 480
#define TAN_PANEL_HEIGHT 800

/* ---- tan_input.c --------------------------------------------------------- */

/* Starts the task that turns the keyboard and a USB mouse into the game's events. */
void tan_input_start(void);
/* Ends that task. Safe to call twice, and from the task itself. */
void tan_input_stop(void);
/* The game's pump ran: a short press of Shift, Ctrl or Alt is held until the game has seen it. */
void tan_input_pumped(void);
/* Returns when a key, a mouse button or the power button goes down. The game does not get that press. */
void tan_input_wait_key(void);

/* ---- The picture on the panel -------------------------------------------- */

/* Where a picture sits: shown_width by shown_height pixels, from row `row` and column `column` of the panel. */
struct tan_place {
    int width;
    int height;
    int shown_width;
    int shown_height;
    int row;
    int column;
};

/* Centres a picture. A picture larger than the panel is made smaller, in its own shape. */
static inline void tan_place_for(struct tan_place *p, int width, int height)
{
    p->width = width;
    p->height = height;
    p->shown_width = width;
    p->shown_height = height;
    if (width > TAN_PANEL_HEIGHT || height > TAN_PANEL_WIDTH) {
        if (width * TAN_PANEL_WIDTH > height * TAN_PANEL_HEIGHT) {
            p->shown_width = TAN_PANEL_HEIGHT;
            p->shown_height = height * TAN_PANEL_HEIGHT / width;
        } else {
            p->shown_height = TAN_PANEL_WIDTH;
            p->shown_width = width * TAN_PANEL_WIDTH / height;
        }
    }
    p->row = (TAN_PANEL_HEIGHT - p->shown_width) / 2;
    /* Even, so that two pixels go out in one store. */
    p->column = ((TAN_PANEL_WIDTH - p->shown_height) / 2) & ~1;
}

/* 1 when tan_convert() can take the picture. */
static inline int tan_place_direct(const struct tan_place *p)
{
    return p->shown_width == p->width && p->shown_height == p->height && (p->width & 3) == 0 && (p->height & 1) == 0;
}

/*
 * Colours and rotates the columns x0 to x1 - 1 and the rows y0 to y1 - 1 of
 * an 8-bit picture into the panel's memory. The panel is turned by 270
 * degrees: column x of the picture is row x of the panel, from the bottom of
 * the picture to its top. x0 and x1 are multiples of 4, y0 and y1 are even,
 * and the picture is aligned to 4 bytes.
 *
 * Four panel rows are written side by side, each from left to right, so the
 * writes are four streams. The reads go up the picture, 4 bytes a row: 480
 * cache lines of 64 bytes hold the next 15 groups of columns too.
 */
static inline __attribute__((always_inline)) void tan_convert_inline(uint16_t *panel, const uint8_t *picture,
                                                                     const struct tan_place *p, const uint16_t *colours,
                                                                     int x0, int y0, int x1, int y1)
{
    typedef uint32_t __attribute__((may_alias)) word;
    const int stride = p->width;
    int x, y;

    for (x = x0; x < x1; x += 4) {
        word *d0 = (word *)(void *)(panel + (size_t)(p->row + x) * TAN_PANEL_WIDTH + p->column + p->height - y1);
        word *d1 = d0 + TAN_PANEL_WIDTH / 2;
        word *d2 = d1 + TAN_PANEL_WIDTH / 2;
        word *d3 = d2 + TAN_PANEL_WIDTH / 2;
        const uint8_t *s = picture + (size_t)(y1 - 1) * (size_t)stride + x;

        for (y = y1; y > y0; y -= 2) {
            uint32_t a = *(const word *)(const void *)s;
            uint32_t b = *(const word *)(const void *)(s - stride);

            *d0++ = colours[a & 0xff] | (uint32_t)colours[b & 0xff] << 16;
            *d1++ = colours[(a >> 8) & 0xff] | (uint32_t)colours[(b >> 8) & 0xff] << 16;
            *d2++ = colours[(a >> 16) & 0xff] | (uint32_t)colours[(b >> 16) & 0xff] << 16;
            *d3++ = colours[a >> 24] | (uint32_t)colours[b >> 24] << 16;
            s -= 2 * stride;
        }
    }
}

/*
 * The same turn and colours for one strip of the panel: TAN_STRIP columns of
 * the picture, from column x, over its whole height. The strip has
 * TAN_STRIP rows of TAN_PANEL_WIDTH pixels, without gaps, so it is one block
 * in the panel's memory and a DMA can put it there. Only for a picture as
 * high as the panel is wide. x and the width are multiples of TAN_STRIP.
 * For tan_bench.c: the game had this way until build 4, and it was slower.
 *
 * All 16 pixels of a row of the picture are read together: a cache line of
 * the picture is needed 4 times (64 bytes) and not 16 times.
 */
#define TAN_STRIP 16
#define TAN_STRIP_PIXELS (TAN_STRIP * TAN_PANEL_WIDTH)
#define TAN_STRIP_BYTES (TAN_STRIP_PIXELS * 2)

static inline __attribute__((always_inline)) void tan_strip_four(uint16_t *d, uint32_t four, const uint16_t *colours)
{
    /* d is in the third of the four rows: the offsets then fit in one instruction. */
    d[-2 * TAN_PANEL_WIDTH] = colours[four & 0xff];
    d[-TAN_PANEL_WIDTH] = colours[(four >> 8) & 0xff];
    d[0] = colours[(four >> 16) & 0xff];
    d[TAN_PANEL_WIDTH] = colours[four >> 24];
}

static inline __attribute__((always_inline)) void tan_strip_inline(uint16_t *strip, const uint8_t *picture, int stride,
                                                                   const uint16_t *colours, int x)
{
    typedef uint32_t __attribute__((may_alias)) word;
    const uint8_t *s = picture + (size_t)(TAN_PANEL_WIDTH - 1) * (size_t)stride + x;
    uint16_t *d0 = strip + 2 * TAN_PANEL_WIDTH;
    uint16_t *d1 = strip + 6 * TAN_PANEL_WIDTH;
    uint16_t *d2 = strip + 10 * TAN_PANEL_WIDTH;
    uint16_t *d3 = strip + 14 * TAN_PANEL_WIDTH;
    int left;

    for (left = TAN_PANEL_WIDTH; left > 0; left--) {
        const word *four = (const word *)(const void *)s;

        tan_strip_four(d0++, four[0], colours);
        tan_strip_four(d1++, four[1], colours);
        tan_strip_four(d2++, four[2], colours);
        tan_strip_four(d3++, four[3], colours);
        s -= stride;
    }
}

/*
 * Turns 8-bit pixels without colouring them: four columns of the picture from
 * column x, the rows y0 to y1 - 1, to four rows of `out` without gaps between
 * them, from the bottom of the picture to its top. The PPA can colour an
 * 8-bit picture but not turn it. x and y1 - y0 are multiples of 4.
 */
static inline __attribute__((always_inline)) void tan_turn_four_inline(uint8_t *out, const uint8_t *picture, int stride,
                                                                       int x, int y0, int y1)
{
    typedef uint32_t __attribute__((may_alias)) word;
    word *d0 = (word *)(void *)out;
    word *d1 = d0 + (y1 - y0) / 4;
    word *d2 = d1 + (y1 - y0) / 4;
    word *d3 = d2 + (y1 - y0) / 4;
    const uint8_t *s = picture + (size_t)(y1 - 1) * (size_t)stride + x;
    int left;

    for (left = y1 - y0; left > 0; left -= 4) {
        uint32_t a = *(const word *)(const void *)s;
        uint32_t b = *(const word *)(const void *)(s - stride);
        uint32_t c = *(const word *)(const void *)(s - 2 * stride);
        uint32_t d = *(const word *)(const void *)(s - 3 * stride);
        uint32_t ab02 = (a & 0x00ff00ff) | (b & 0x00ff00ff) << 8;
        uint32_t ab13 = (a >> 8 & 0x00ff00ff) | (b & 0xff00ff00);
        uint32_t cd02 = (c & 0x00ff00ff) | (d & 0x00ff00ff) << 8;
        uint32_t cd13 = (c >> 8 & 0x00ff00ff) | (d & 0xff00ff00);

        *d0++ = (ab02 & 0xffff) | cd02 << 16;
        *d1++ = (ab13 & 0xffff) | cd13 << 16;
        *d2++ = ab02 >> 16 | (cd02 & 0xffff0000);
        *d3++ = ab13 >> 16 | (cd13 & 0xffff0000);
        s -= 4 * stride;
    }
}

/*
 * 1 when the picture can go out in strips: it is as high as the panel is
 * wide. Its first row on the panel is even, so a strip starts on a cache line:
 * two rows are 1920 bytes, 15 lines of 128.
 */
static inline int tan_place_strips(const struct tan_place *p)
{
    return tan_place_direct(p) && p->height == TAN_PANEL_WIDTH && (p->row & 1) == 0;
}

/*
 * A change of at most this many rows is not worth strips: the CPU writes those
 * pixels into the panel's memory by itself. By the benchmark the CPU needs 34
 * ns for a pixel and the strips 21, so a row of 32 columns saves about 0.4 us,
 * and about 2 us when the other core is busy. What a job costs besides its
 * pixels is not measured for strips of 32. With 28 us both ways are even at
 * about 70 rows. With what a job of the old strips by DMA cost, 80 us and busy
 * 290, that is at about 200 rows and busy 145. So this is a guess.
 */
#define TAN_FEW_ROWS 64

/* The whole picture, of any size: takes the nearest pixel. Slow, for sizes that the game is not offered. */
static inline void tan_convert_any(uint16_t *panel, const uint8_t *picture, const struct tan_place *p,
                                   const uint16_t *colours)
{
    int x, y;

    for (x = 0; x < p->shown_width; x++) {
        uint16_t *d = panel + (size_t)(p->row + x) * TAN_PANEL_WIDTH + p->column;
        const uint8_t *s = picture + x * p->width / p->shown_width;

        for (y = p->shown_height - 1; y >= 0; y--) {
            *d++ = colours[s[(size_t)(y * p->height / p->shown_height) * (size_t)p->width]];
        }
    }
}

/* A colour 0xAARRGGBB as RGB565. */
static inline uint16_t tan_rgb565(uint32_t c)
{
    return (uint16_t)((c >> 8 & 0xf800) | (c >> 5 & 0x07e0) | (c >> 3 & 0x001f));
}

/* ---- tan_video.c, for tan_bench.c ---------------------------------------- */

/* The first converter above, in internal RAM: the one that the scan-out uses. */
void tan_convert(uint16_t *panel, const uint8_t *picture, const struct tan_place *p, const uint16_t *colours, int x0,
                 int y0, int x1, int y1);

/* ---- tan_ppa.c ----------------------------------------------------------- */

/*
 * The CPU turns the picture, the PPA colours it into the panel's memory. For
 * one task. The PPA's interrupt can be on the other core. One picture at a
 * time:
 *
 *   tan_ppa_colours(), tan_ppa_draw(), tan_ppa_wait()
 */

/* Takes the memory and the PPA. Returns 0 when one of them is not there. */
int tan_ppa_open(void);
/* Gives both back. Not after TAN_PPA_SILENT: it does nothing then. */
void tan_ppa_close(void);
/* The colours of the next pictures, 256 of 0xAARRGGBB. Cheap when they are the same as before. */
void tan_ppa_colours(const uint32_t *colours);
/*
 * Starts a part of a picture that tan_place_strips() accepts. x0 and x1 are
 * multiples of 4. More rows than y0 to y1 - 1 can be written, from the same
 * picture. The picture is not read any more when this returns, but the PPA
 * still writes. No write of the CPU may wait in the cache for these rows of
 * the panel's memory.
 */
void tan_ppa_draw(uint16_t *panel, const uint8_t *picture, const struct tan_place *p, int x0, int y0, int x1, int y1);

enum tan_ppa_result {
    TAN_PPA_DONE,
    TAN_PPA_REFUSED,    /* The picture is not complete. Nothing is written any more, and all is given back. */
    TAN_PPA_SILENT      /* No answer in time. The PPA can still write into this panel buffer, so do not use it again. */
};

struct tan_ppa_times {
    int64_t turn_us;
    int64_t start_us;   /* to hand the jobs to the driver, with its work on the cache */
    int64_t wait_us;
};

/* Waits for the end of the picture. After any answer but TAN_PPA_DONE the PPA is not used again. */
enum tan_ppa_result tan_ppa_wait(struct tan_ppa_times *times);

/* ---- tan_float.c --------------------------------------------------------- */

/* A float load or store: x[base] + offset is the address, f[reg] the value. */
struct tan_float_op {
    int store;
    int reg;
    int base;
    int32_t offset;
    int length;     /* of the instruction, 2 or 4 bytes */
};

/* Reads an instruction. Returns 0 when it is not FLW, FSW or one of their four short forms. */
static inline __attribute__((always_inline)) int tan_float_decode(uint32_t insn, struct tan_float_op *op)
{
    const uint32_t c = insn & 0xffff;

    if ((insn & 0x707f) == 0x2007) {
        /* flw */
        op->store = 0;
        op->reg = (int)(insn >> 7 & 31);
        op->base = (int)(insn >> 15 & 31);
        op->offset = (int32_t)insn >> 20;
        op->length = 4;
        return 1;
    }
    if ((insn & 0x707f) == 0x2027) {
        /* fsw */
        op->store = 1;
        op->reg = (int)(insn >> 20 & 31);
        op->base = (int)(insn >> 15 & 31);
        op->offset = ((int32_t)insn >> 25) * 32 + (int32_t)(insn >> 7 & 31);
        op->length = 4;
        return 1;
    }
    op->length = 2;
    op->store = (int)(c >> 15 & 1);
    if ((c & 0x6003) == 0x6000) {
        /* c.flw, c.fsw */
        op->reg = (int)(c >> 2 & 7) + 8;
        op->base = (int)(c >> 7 & 7) + 8;
        op->offset = (int32_t)((c >> 10 & 7) << 3 | (c >> 6 & 1) << 2 | (c >> 5 & 1) << 6);
        return 1;
    }
    if ((c & 0x6003) == 0x6002) {
        /* c.flwsp, c.fswsp */
        op->base = 2;
        if (op->store) {
            op->reg = (int)(c >> 2 & 31);
            op->offset = (int32_t)((c >> 9 & 15) << 2 | (c >> 7 & 3) << 6);
        } else {
            op->reg = (int)(c >> 7 & 31);
            op->offset = (int32_t)((c >> 12 & 1) << 5 | (c >> 4 & 7) << 2 | (c >> 2 & 3) << 6);
        }
        return 1;
    }
    return 0;
}

/* ---- The pointer --------------------------------------------------------- */

/* Speeds in pixels a second. A tap moves a few pixels; the full speed comes after TAN_POINTER_RAMP seconds. */
#define TAN_POINTER_SLOW 60.0f
#define TAN_POINTER_FAST 700.0f
#define TAN_POINTER_RAMP 0.8f

struct tan_pointer {
    float x;
    float y;
    float held;     /* seconds since the first arrow went down; 0 when none is */
};

static inline float tan_clamp(float v, float top)
{
    return v < 0.0f ? 0.0f : v > top ? top : v;
}

static inline void tan_pointer_move(struct tan_pointer *p, float dx, float dy, int width, int height)
{
    /* The last pixel is reachable from both sides and stays: there the game scrolls the map. */
    p->x = tan_clamp(p->x + dx, (float)width - 0.5f);
    p->y = tan_clamp(p->y + dy, (float)height - 0.5f);
}

/* Moves the pointer for `seconds` with the arrows held as dx and dy (-1, 0 or 1 each). */
static inline void tan_pointer_step(struct tan_pointer *p, int dx, int dy, float seconds, int width, int height)
{
    float t, step;

    if (dx == 0 && dy == 0) {
        p->held = 0.0f;
        return;
    }
    if (seconds > 0.05f) {
        seconds = 0.05f;
    }
    t = p->held / TAN_POINTER_RAMP;
    t = t > 1.0f ? 1.0f : t;
    step = (TAN_POINTER_SLOW + (TAN_POINTER_FAST - TAN_POINTER_SLOW) * t * t) * seconds;
    if (p->held == 0.0f && step < 1.0f) {
        /* The shortest tap moves one pixel. */
        step = 1.0f;
    } else if (dx != 0 && dy != 0) {
        step *= 0.7071f;
    }
    p->held += seconds > 0.0f ? seconds : 0.001f;
    tan_pointer_move(p, (float)dx * step, (float)dy * step, width, height);
}

#endif
