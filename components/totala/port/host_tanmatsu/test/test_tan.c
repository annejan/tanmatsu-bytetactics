/* SPDX-License-Identifier: MIT */
/* Checks the arithmetic of tan_local.h on the PC: the picture on the panel, the pointer, and the reading of float loads and stores. */
#include "../tan_local.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_bad;

static void check(int good, const char *what)
{
    if (!good) {
        printf("BAD: %s\n", what);
        g_bad++;
    }
}

/* The panel's pixel for the picture's pixel (x, y), one at a time: the rule that tan_convert_inline() must follow. */
static size_t panel_at(const struct tan_place *p, int x, int y)
{
    return (size_t)(p->row + x) * TAN_PANEL_WIDTH + (size_t)(p->column + p->height - 1 - y);
}

static void test_convert(int width, int height)
{
    struct tan_place p;
    static uint16_t colours[256];
    /* One row more than the panel on both sides, to see writes outside it. */
    uint16_t *memory = malloc((TAN_PANEL_HEIGHT + 2) * TAN_PANEL_WIDTH * 2);
    uint16_t *want = malloc((TAN_PANEL_HEIGHT + 2) * TAN_PANEL_WIDTH * 2);
    const size_t count = (TAN_PANEL_HEIGHT + 2) * TAN_PANEL_WIDTH;
    uint8_t *picture = aligned_alloc(128, ((size_t)width * height + 127) & ~(size_t)127);
    int round, i, x, y;

    tan_place_for(&p, width, height);
    check(tan_place_direct(&p), "size is direct");
    for (i = 0; i < 256; i++) {
        colours[i] = (uint16_t)(rand() | 1);
    }
    for (i = 0; i < width * height; i++) {
        picture[i] = (uint8_t)rand();
    }
    for (round = 0; round < 40; round++) {
        int x0 = 0, y0 = 0, x1 = width, y1 = height;

        if (round > 0) {
            x0 = rand() % (width / 4) * 4;
            x1 = x0 + (1 + rand() % ((width - x0) / 4)) * 4;
            y0 = rand() % (height / 2) * 2;
            y1 = y0 + (1 + rand() % ((height - y0) / 2)) * 2;
        }
        memset(memory, 0, count * 2);
        memset(want, 0, count * 2);
        for (y = y0; y < y1; y++) {
            for (x = x0; x < x1; x++) {
                want[TAN_PANEL_WIDTH + panel_at(&p, x, y)] = colours[picture[y * width + x]];
            }
        }
        tan_convert_inline(memory + TAN_PANEL_WIDTH, picture, &p, colours, x0, y0, x1, y1);
        check(memcmp(memory, want, count * 2) == 0, "a part of the picture, turned, and nothing around it");
    }
    free(memory);
    free(want);
    free(picture);
}

/* The strips, put in their places as the DMA does, against tan_convert_inline(). */
static void test_strips(int width)
{
    const int height = TAN_PANEL_WIDTH;
    const size_t bytes = TAN_PANEL_HEIGHT * TAN_PANEL_WIDTH * 2;
    struct tan_place p;
    static uint16_t colours[256];
    uint16_t *have = malloc(bytes);
    uint16_t *want = malloc(bytes);
    uint16_t *strip = malloc(TAN_STRIP_BYTES);
    uint8_t *picture = aligned_alloc(128, (size_t)width * height);
    int round, i, x;

    tan_place_for(&p, width, height);
    check(tan_place_strips(&p), "size goes in strips");
    check((size_t)p.row * TAN_PANEL_WIDTH * 2 % 128 == 0 && TAN_STRIP_BYTES % 128 == 0, "a strip is whole cache lines");
    for (round = 0; round < 20; round++) {
        int x0 = round == 0 ? 0 : rand() % (width / TAN_STRIP) * TAN_STRIP;
        int x1 = round == 0 ? width : x0 + (1 + rand() % ((width - x0) / TAN_STRIP)) * TAN_STRIP;

        for (i = 0; i < 256; i++) {
            colours[i] = (uint16_t)rand();
        }
        for (i = 0; i < width * height; i++) {
            picture[i] = (uint8_t)rand();
        }
        memset(have, round, bytes);
        memset(want, round, bytes);
        tan_convert_inline(want, picture, &p, colours, x0, 0, x1, height);
        for (x = x0; x < x1; x += TAN_STRIP) {
            tan_strip_inline(strip, picture, width, colours, x);
            memcpy(have + (size_t)(p.row + x) * TAN_PANEL_WIDTH, strip, TAN_STRIP_BYTES);
        }
        check(memcmp(have, want, bytes) == 0, "strips are the same as the other converter");
    }
    free(have);
    free(want);
    free(strip);
    free(picture);
}

/* The 8-bit turn, coloured afterwards, against tan_convert_inline(): the whole height and parts of it. */
static void test_turn(void)
{
    enum { WIDTH = 800, HEIGHT = TAN_PANEL_WIDTH };
    struct tan_place p;
    static uint16_t colours[256];
    uint8_t *picture = aligned_alloc(128, WIDTH * HEIGHT);
    uint8_t *turned = aligned_alloc(128, WIDTH * HEIGHT);
    uint16_t *want = malloc(WIDTH * HEIGHT * 2);
    int i, round, bad = 0;

    tan_place_for(&p, WIDTH, HEIGHT);
    for (i = 0; i < 256; i++) {
        colours[i] = (uint16_t)(i * 251);
    }
    for (i = 0; i < WIDTH * HEIGHT; i++) {
        picture[i] = (uint8_t)rand();
    }
    tan_convert_inline(want, picture, &p, colours, 0, 0, WIDTH, HEIGHT);
    for (round = 0; round < 20; round++) {
        int y0 = round == 0 ? 0 : rand() % (HEIGHT / 4) * 4;
        int y1 = round == 0 ? HEIGHT : y0 + (1 + rand() % ((HEIGHT - y0) / 4)) * 4;
        int rows = y1 - y0;

        for (i = 0; i < WIDTH; i += 4) {
            tan_turn_four_inline(turned + (size_t)i * rows, picture, WIDTH, i, y0, y1);
        }
        for (i = 0; i < WIDTH * rows; i++) {
            bad += colours[turned[i]] != want[i / rows * HEIGHT + HEIGHT - y1 + i % rows];
        }
    }
    check(bad == 0, "the 8-bit picture turned");
    free(picture);
    free(turned);
    free(want);
}

static void test_any(int width, int height)
{
    struct tan_place p;
    static uint16_t colours[256];
    uint16_t *panel = calloc(TAN_PANEL_HEIGHT * TAN_PANEL_WIDTH, 2);
    uint8_t *picture = malloc((size_t)width * height);
    int i;
    size_t lit = 0, n;

    tan_place_for(&p, width, height);
    check(p.shown_width <= TAN_PANEL_HEIGHT && p.shown_height <= TAN_PANEL_WIDTH && p.row >= 0 && p.column >= 0,
          "a large picture fits");
    for (i = 0; i < 256; i++) {
        colours[i] = (uint16_t)(i + 1);
    }
    memset(picture, 7, (size_t)width * height);
    picture[0] = 9;
    tan_convert_any(panel, picture, &p, colours);
    for (n = 0; n < TAN_PANEL_HEIGHT * TAN_PANEL_WIDTH; n++) {
        lit += panel[n] != 0;
    }
    check(lit == (size_t)p.shown_width * p.shown_height, "a large picture fills its place");
    check(panel[(size_t)p.row * TAN_PANEL_WIDTH + p.column + p.shown_height - 1] == 10, "its top left corner");
    printf("%dx%d: shown as %dx%d\n", width, height, p.shown_width, p.shown_height);
    free(panel);
    free(picture);
}

static float hold(struct tan_pointer *p, int dx, int dy, float seconds, float step)
{
    float t;
    const float x = p->x, y = p->y;

    p->held = 0.0f;
    for (t = 0.0f; t < seconds - step / 2; t += step) {
        tan_pointer_step(p, dx, dy, step, 640, 480);
    }
    return dy == 0 ? p->x - x : dx == 0 ? p->y - y : (p->x - x + p->y - y) / 2;
}

static void test_pointer(void)
{
    struct tan_pointer p = { 0.0f, 0.0f, 0.0f };
    float tap, half, second, slow_ticks, across;

    tap = hold(&p, 1, 0, 0.01f, 0.01f);
    check(tap >= 1.0f && tap < 2.0f, "one tick moves one pixel");
    p.x = 0.0f;
    tap = hold(&p, 1, 0, 0.08f, 0.01f);
    check(tap >= 3.0f && tap <= 10.0f, "a tap of 80 ms moves a few pixels");
    p.x = 0.0f;
    half = hold(&p, 1, 0, 0.5f, 0.01f);
    p.x = 0.0f;
    second = hold(&p, 1, 0, 1.0f, 0.01f);
    check(second > 3.0f * half, "it gets faster");
    p.x = 0.0f;
    slow_ticks = hold(&p, 1, 0, 1.0f, 0.02f);
    check(slow_ticks > second * 0.93f && slow_ticks < second * 1.07f, "the same speed at other ticks");
    p.x = p.y = 0.0f;
    across = hold(&p, 1, 1, 1.0f, 0.01f);
    check(across > second * 0.65f && across < second * 0.76f, "diagonal is not faster");
    hold(&p, 1, 1, 5.0f, 0.01f);
    check((int)p.x == 639 && (int)p.y == 479, "it stops on the last pixel");
    hold(&p, -1, -1, 5.0f, 0.01f);
    check((int)p.x == 0 && (int)p.y == 0, "it stops on the first pixel");
    p.held = 0.0f;
    tan_pointer_step(&p, 1, 0, 3.0f, 640, 480);
    check(p.x < 10.0f, "a long pause makes no jump");
    printf("pointer: 80 ms %.1f px, 0.5 s %.0f px, 1 s %.0f px\n", (double)tap, (double)half, (double)second);
}

/* The instructions are from the RISC-V assembler. */
static void test_float(void)
{
    static const struct {
        uint32_t insn;
        struct tan_float_op want;
    } good[] = {
        { 0x186ba787, { 0, 15, 23, 390, 4 } },      /* flw fa5,390(s7) */
        { 0x18fba527, { 1, 15, 23, 394, 4 } },      /* fsw fa5,394(s7) */
        { 0xffffafa7, { 1, 31, 31, -1, 4 } },       /* fsw ft11,-1(t6) */
        { 0x8000a007, { 0, 0, 1, -2048, 4 } },      /* flw ft0,-2048(ra) */
        { 0xfdb52fa7, { 1, 27, 10, -33, 4 } },      /* fsw fs11,-33(a0) */
        { 0x63d4, { 0, 13, 15, 4, 2 } },            /* c.flw fa3,4(a5) */
        { 0xe038, { 1, 14, 8, 64, 2 } },            /* c.fsw fa4,64(s0) */
        { 0x7d64, { 0, 9, 10, 124, 2 } },           /* c.flw fs1,124(a0) */
        { 0x61b2, { 0, 3, 2, 12, 2 } },             /* c.flwsp ft3,12(sp) */
        { 0xff7e, { 1, 31, 2, 188, 2 } },           /* c.fswsp ft11,188(sp) */
        { 0x757e, { 0, 10, 2, 252, 2 } },           /* c.flwsp fa0,252(sp) */
        { 0xf04a, { 1, 18, 2, 32, 2 } },            /* c.fswsp fs2,32(sp) */
    };
    /* lw, c.sw, fadd.s, sw, c.lwsp, c.swsp, c.fld */
    static const uint32_t other[] = { 0x186ba783, 0xc35c, 0x00c5f553, 0x18fba523, 0x4532, 0xc62a, 0x2508 };
    struct tan_float_op op;
    size_t i;

    for (i = 0; i < sizeof(good) / sizeof(good[0]); i++) {
        const struct tan_float_op *w = &good[i].want;

        check(tan_float_decode(good[i].insn, &op) && op.store == w->store && op.reg == w->reg && op.base == w->base
                  && op.offset == w->offset && op.length == w->length,
              "a float load or store is read");
    }
    for (i = 0; i < sizeof(other) / sizeof(other[0]); i++) {
        check(!tan_float_decode(other[i], &op), "another instruction is left alone");
    }
}

int main(void)
{
    test_float();
    test_convert(640, 480);
    test_convert(800, 480);
    test_strips(640);
    test_strips(800);
    test_turn();
    test_any(800, 600);
    test_any(1024, 768);
    test_any(641, 479);
    check(tan_rgb565(0xFFFFFFFFu) == 0xFFFF && tan_rgb565(0x00FF0000u) == 0xF800 && tan_rgb565(0x0000FF00u) == 0x07E0
              && tan_rgb565(0x000000FFu) == 0x001F,
          "RGB565");
    test_pointer();
    printf("%s\n", g_bad == 0 ? "TAN TEST OK" : "TAN TEST FAILED");
    return g_bad != 0;
}
