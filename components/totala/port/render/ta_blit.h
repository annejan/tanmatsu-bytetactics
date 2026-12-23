/* SPDX-License-Identifier: LicenseRef-TotalAnnihilation-Derived */
/*
 * The game's drawing routines in C.
 *
 * They replace the x86 assembly of the game's src/graphics/blit.cpp and
 * give the same bytes for the same arguments. The behaviour is described in
 * reports/assembly.md, section 2; where the report and the assembly differ,
 * the assembly was followed.
 *
 * One byte per pixel, rows from top to bottom. All rectangles are
 * inclusive: right and bottom belong to the rectangle.
 */
#ifndef TA_BLIT_H
#define TA_BLIT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The game's struct Rect. */
typedef struct ta_rect {
    int32_t left;
    int32_t top;
    int32_t right;
    int32_t bottom;
} ta_rect;

/* The game's struct Point. A destination position may also be a ta_rect,
 * of which only left and top are read. */
typedef struct ta_point {
    int32_t x;
    int32_t y;
} ta_point;

/* The game's struct Surface. The drawing routines read only the first four
 * members; clip is for the callers. */
typedef struct ta_surface {
    int32_t width;
    int32_t height;
    int32_t pitch;
    uint8_t *pixels;
    int32_t z_priority;
    int32_t color_key;
    int16_t x;
    int16_t y;
    ta_rect clip;
    uint32_t flags;
} ta_surface;

/* The layouts are the game's, which has 32-bit pointers. */
#ifdef __cplusplus
#define TA_BLIT_ASSERT(cond, text) static_assert(cond, text)
#else
#define TA_BLIT_ASSERT(cond, text) _Static_assert(cond, text)
#endif
TA_BLIT_ASSERT(sizeof(void *) == 4, "the game has 32-bit pointers");
TA_BLIT_ASSERT(sizeof(ta_rect) == 16, "ta_rect");
TA_BLIT_ASSERT(sizeof(ta_point) == 8, "ta_point");
TA_BLIT_ASSERT(offsetof(ta_surface, pixels) == 0x0c, "ta_surface.pixels");
TA_BLIT_ASSERT(offsetof(ta_surface, clip) == 0x1c, "ta_surface.clip");
TA_BLIT_ASSERT(sizeof(ta_surface) == 0x30, "ta_surface");
#undef TA_BLIT_ASSERT

/*
 * void * stands for the game's own types:
 *   dst, src, s, surface  Surface (ta_surface)
 *   rect, srcRect, drect, srect  Rect (ta_rect)
 *   dstPos                Point (ta_point)
 *   font                  Font (bytes, see font.h of the game)
 *   runs                  the rows of a compressed GAF frame
 */

/* ta_blit_rect.c */
void BlitSurface(void *dst, void *src, int x, int y);
void BlitSurfaceKeyed(void *dst, void *src, int x, int y, int key);
void BlitRect(void *dst, void *src, void *srcRect, void *dstPos);
void BlitRectKeyed(void *dst, void *src, void *srcRect, void *dstPos, int key);
void BlitTile32x32(void *dst, int x, int y, unsigned char *tile);
void BlitRectBlended(void *dst, void *src, void *srcRect, void *dstPos, int key, unsigned char *table);
void BlitRectRemapDest(void *dst, void *src, void *srcRect, void *dstPos, int key, unsigned char *table);
void BlitRectShadow(void *dst, void *src, void *srcRect, void *dstPos, int key, unsigned char *table);
void FillSolidRect(void *s, void *rect, int color);
void RemapRect(unsigned char *pixels, int pitch, int w, int h, unsigned char *table);
void XorRect(void *s, void *rect, int value);

/* Compressed GAF frames. */
void BlitCompressed(unsigned char *pixels, int pitch, void *drect, void *runs, void *srect);
void BlitCompressedBlended(unsigned char *pixels, int pitch, void *drect, void *runs, void *srect,
                           unsigned char *table);
void BlitCompressedLit(unsigned char *pixels, int pitch, void *drect, void *runs, void *srect,
                       unsigned char *table);
void BlitCompressedShadow(unsigned char *pixels, int pitch, void *drect, void *runs, void *srect,
                          unsigned char *table);

/* Lines, text and texture spans. */
void BlitLine(void *dst, int x0, int y0, int x1, int y1, int color);
void BlitLineRemapped(void *dst, int x0, int y0, int x1, int y1, int color, unsigned char *table);
void BlitText(unsigned char *pixels, int pitch, void *font, unsigned char *text, int x, int y, int c1, int c2,
              int c3);
void BlitSpan128(unsigned char *dest, unsigned char *src, int width, int u, int v, int du, int dv);
void BlitSpan64(unsigned char *dest, unsigned char *src, int width, int u, int v, int du, int dv);
void BlitSpan32(unsigned char *dest, unsigned char *src, int width, int u, int v, int du, int dv);
void BlitSpan16(unsigned char *dest, unsigned char *src, int width, int u, int v, int du, int dv);

#ifdef __cplusplus
}
#endif

#endif
