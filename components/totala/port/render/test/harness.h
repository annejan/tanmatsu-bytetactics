/* SPDX-License-Identifier: LicenseRef-TotalAnnihilation-Derived */
/* Shared parts of the differential test of the drawing routines. */
#ifndef BLIT_TEST_HARNESS_H
#define BLIT_TEST_HARNESS_H

#include <stdint.h>

/* The surface layout of the original, kept apart from ta_blit.h on purpose. */
typedef struct {
    int32_t w, h, pitch;
    uint8_t *px;
    int32_t z, key;
    int16_t x, y;
    int32_t clip[4];
    uint32_t flags;
} Surf;

/* A block of memory with PROT_NONE pages on both sides. `rw` is a second,
   writable view for the test itself when the routines may only read. */
typedef struct {
    const char *name;
    uint8_t *p, *rw;
    uint32_t size;
} Area;

enum { DST, DSTBIG, SRC, TABLE, TEXT, SDST, SSRC, SRECT, SPOINT, AREAS };
extern Area area[AREAS];

enum { CLASS_GAME, CLASS_BEYOND };
enum { ITEM_SURF, ITEM_RECT, ITEM_POINT, ITEM_BYTES, ITEM_INT };

typedef struct {
    int kind;
    const char *name;
    const void *p;
    int len, stride;
} Item;

typedef struct {
    uint32_t a[9];
    int n;
    int cls;
    const char *what;       /* input class, for the report */
    int big;                /* destination is DSTBIG */
    int origin_pitch;       /* to print differences as x, y */
    uint8_t *origin;
    Item item[12];
    int items;
} Case;

typedef struct {
    const char *name;
    void (*gen)(Case *c, uint32_t index);
    uint32_t cases;
    void *ref, *c, *mut;
} Routine;

#define ROUTINES 22
extern Routine routine[ROUTINES];

/* Random numbers: the state depends on the routine and the case index only. */
void rng_seed(uint32_t routine_index, uint32_t index);
uint32_t rnd(void);
int below(int n);           /* 0 .. n - 1 */
int between(int lo, int hi);
int chance(int percent);

uint8_t *writable(int id, const void *p);
void note(Case *c, int kind, const char *name, const void *p, int len, int stride);
void arg(Case *c, uint32_t v);

void fresh_dst(Case *c, int big);

/* Typical calls for the speed mode; returns 0 after the last one. */
int speed_case(int i, Case *c, const char **routine_name, const char **label);
void speed(void);

#endif
