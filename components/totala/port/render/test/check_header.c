/* SPDX-License-Identifier: LicenseRef-TotalAnnihilation-Derived */
/* Compile only: ta_blit.h has the agreed names, prototypes and layouts. */
#include <stddef.h>

#include "ta_blit.h"

typedef unsigned char U8;

void BlitSurface(void *, void *, int, int);
void BlitSurfaceKeyed(void *, void *, int, int, int);
void BlitRect(void *, void *, void *, void *);
void BlitRectKeyed(void *, void *, void *, void *, int);
void BlitTile32x32(void *, int, int, U8 *);
void BlitRectBlended(void *, void *, void *, void *, int, U8 *);
void BlitRectRemapDest(void *, void *, void *, void *, int, U8 *);
void BlitCompressedBlended(U8 *, int, void *, void *, void *, U8 *);
void BlitCompressedShadow(U8 *, int, void *, void *, void *, U8 *);
void BlitRectShadow(void *, void *, void *, void *, int, U8 *);
void BlitCompressedLit(U8 *, int, void *, void *, void *, U8 *);
void BlitCompressed(U8 *, int, void *, void *, void *);
void BlitLine(void *, int, int, int, int, int);
void BlitLineRemapped(void *, int, int, int, int, int, U8 *);
void FillSolidRect(void *, void *, int);
void XorRect(void *, void *, int);
void RemapRect(U8 *, int, int, int, U8 *);
void BlitText(U8 *, int, void *, U8 *, int, int, int, int, int);
void BlitSpan128(U8 *, U8 *, int, int, int, int, int);
void BlitSpan64(U8 *, U8 *, int, int, int, int, int);
void BlitSpan32(U8 *, U8 *, int, int, int, int, int);
void BlitSpan16(U8 *, U8 *, int, int, int, int, int);

_Static_assert(sizeof(ta_surface) == 0x30, "ta_surface is 0x30 bytes");
_Static_assert(offsetof(ta_surface, width) == 0 && offsetof(ta_surface, height) == 4 &&
               offsetof(ta_surface, pitch) == 8 && offsetof(ta_surface, pixels) == 12, "ta_surface");
_Static_assert(sizeof(ta_rect) == 16 && offsetof(ta_rect, left) == 0 && offsetof(ta_rect, top) == 4 &&
               offsetof(ta_rect, right) == 8 && offsetof(ta_rect, bottom) == 12, "ta_rect");
_Static_assert(sizeof(ta_point) == 8 && offsetof(ta_point, x) == 0 && offsetof(ta_point, y) == 4, "ta_point");
