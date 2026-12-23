/* SPDX-License-Identifier: LicenseRef-TotalAnnihilation-Derived */
/* Differential test: the original drawing assembly against the C versions.

   Both run on the same memory, one after the other, so pointers and their
   alignment are equal. Every block has unmapped pages on both sides, and the
   routines see their inputs through a read-only view. A case where the
   assembly itself faults or does not end has no defined result: it is counted
   as "undefined" and not compared. */
#include <errno.h>
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <ucontext.h>
#include <unistd.h>

#include "harness.h"

#define GUARD (4u << 20)

Area area[AREAS] = {
    [DST] = {"dst", 0, 0, 32768},       [DSTBIG] = {"dst-big", 0, 0, 409600},
    [SRC] = {"src", 0, 0, 409600},      [TABLE] = {"table", 0, 0, 3 * 65536},
    [TEXT] = {"text", 0, 0, 4096},      [SDST] = {"dst-surface", 0, 0, 4096},
    [SSRC] = {"src-surface", 0, 0, 4096}, [SRECT] = {"rect", 0, 0, 4096},
    [SPOINT] = {"point", 0, 0, 4096},
};

extern void tramp(void *fn, const uint32_t *args, int count);
extern void clobber_ebx(void);
extern uint32_t tramp_regs[6], tramp_want_esp;

/* ---- random numbers (splitmix64) ---- */

static uint64_t rng;
static uint32_t extra_seed; /* BLIT_SEED; 0 gives the standard cases */

void rng_seed(uint32_t r, uint32_t index)
{
    rng = 0x7a11aULL * 0x9e3779b97f4a7c15ULL + ((uint64_t)(r + 1) << 40) + index * 0x1000193ULL;
    rng += extra_seed * 0xd1342543de82ef95ULL;
    rnd();
}

uint32_t rnd(void)
{
    uint64_t z = (rng += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return (uint32_t)(z >> 32);
}

int below(int n) { return (int)(((uint64_t)rnd() * (uint32_t)n) >> 32); }
int between(int lo, int hi) { return lo + below(hi - lo + 1); }
int chance(int percent) { return below(100) < percent; }

/* ---- memory ---- */

static uint8_t *pool, *before, *after_ref;
#define POOL (1u << 20)

static void die(const char *what)
{
    perror(what);
    exit(3);
}

static void map_areas(void)
{
    for (int i = 0; i < AREAS; i++) {
        Area *m = &area[i];
        int fd = memfd_create(m->name, 0);
        if (fd < 0 || ftruncate(fd, m->size)) die("memfd");
        uint8_t *hole = mmap(0, m->size + 2 * GUARD, PROT_NONE,
                             MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (hole == MAP_FAILED) die("mmap");
        int out = i == DST || i == DSTBIG;
        m->p = mmap(hole + GUARD, m->size, out ? PROT_READ | PROT_WRITE : PROT_READ,
                    MAP_SHARED | MAP_FIXED, fd, 0);
        m->rw = out ? m->p : mmap(0, m->size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (m->p == MAP_FAILED || m->rw == MAP_FAILED) die("mmap");
        close(fd);
    }
    pool = malloc(POOL);
    before = malloc(area[DSTBIG].size);
    after_ref = malloc(area[DSTBIG].size);
    if (!pool || !before || !after_ref) die("malloc");
    rng = 1;
    for (uint32_t i = 0; i < POOL; i += 4) {
        uint32_t v = rnd();
        memcpy(pool + i, &v, 4);
    }
    memcpy(area[TABLE].rw, pool + 5, area[TABLE].size);
    memcpy(area[SRC].rw, pool + 7, area[SRC].size);
}

uint8_t *writable(int id, const void *p)
{
    return area[id].rw + ((const uint8_t *)p - area[id].p);
}

void fresh_dst(Case *c, int big)
{
    Area *d = &area[big ? DSTBIG : DST];
    c->big = big;
    memcpy(d->p, pool + rnd() % (POOL - d->size), d->size);
}

void note(Case *c, int kind, const char *name, const void *p, int len, int stride)
{
    if (c->items < (int)(sizeof c->item / sizeof c->item[0]))
        c->item[c->items++] = (Item){kind, name, p, len, stride};
}

void arg(Case *c, uint32_t v) { c->a[c->n++] = v; }

/* ---- guarded call ---- */

enum { RAN, FAULT, HANG };

static sigjmp_buf escape;
static volatile sig_atomic_t in_call, ticks;
static int hang_ticks = 60;
static struct { int sig; uintptr_t at, pc; } fault;

static void on_fault(int sig, siginfo_t *si, void *uc)
{
    if (!in_call) {
        signal(sig, SIG_DFL);
        return;
    }
    fault.sig = sig;
    fault.at = (uintptr_t)si->si_addr;
    fault.pc = (uintptr_t)((ucontext_t *)uc)->uc_mcontext.gregs[REG_EIP];
    in_call = 0;
    siglongjmp(escape, FAULT);
}

static void on_tick(int sig, siginfo_t *si, void *uc)
{
    (void)si;
    if (!in_call || ++ticks < hang_ticks) return;
    fault.sig = sig;
    fault.at = 0;
    fault.pc = (uintptr_t)((ucontext_t *)uc)->uc_mcontext.gregs[REG_EIP];
    in_call = 0;
    siglongjmp(escape, HANG);
}

static void start_timer(void)
{
    /* CPU time, so a busy machine cannot make a hang. */
    struct itimerval t = {{0, 10000}, {0, 10000}};
    setitimer(ITIMER_VIRTUAL, &t, 0);
}

static void catch_faults(void)
{
    static uint8_t alt[65536];
    stack_t ss = {.ss_sp = alt, .ss_size = sizeof alt};
    sigaltstack(&ss, 0);
    struct sigaction sa = {.sa_sigaction = on_fault,
                           .sa_flags = SA_SIGINFO | SA_NODEFER | SA_ONSTACK};
    int sigs[] = {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGTRAP};
    for (unsigned i = 0; i < sizeof sigs / sizeof sigs[0]; i++) sigaction(sigs[i], &sa, 0);
    sa.sa_sigaction = on_tick;
    sigaction(SIGVTALRM, &sa, 0);
    start_timer();
}

/* Faults added after a correct call, for the check that the test sees them:
   draw nothing, one wrong pixel, one stray byte, read after or before a block,
   write an input structure, lose ebx, do not end. */
enum { W_NONE, W_NOTHING, W_VALUE, W_STRAY, W_OVERREAD, W_UNDERREAD, W_INPUT, W_REGISTER, W_HANG, W_COUNT };
static int wrong;
static int first_changed;

static void wrong_stub(Case *c)
{
    Area *d = &area[c->big ? DSTBIG : DST];
    static volatile uint8_t sink;
    switch (wrong) {
    case W_VALUE:
        if (first_changed >= 0) d->p[first_changed] ^= 0x10;
        break;
    case W_STRAY: d->p[first_changed == 0 ? d->size - 1 : 0] ^= 1; break;
    case W_OVERREAD: sink = area[SRC].p[area[SRC].size]; break;
    case W_UNDERREAD: sink = d->p[-1]; break;
    case W_INPUT: ((volatile uint8_t *)area[SDST].p)[area[SDST].size - 1] = 0; break;
    case W_HANG: for (;;) sink++;
    }
    (void)sink;
}

static int call(void *fn, Case *c, int with_wrong)
{
    int how = sigsetjmp(escape, 0);
    if (how) return how;
    ticks = 0;
    in_call = 1;
    if (!with_wrong || wrong != W_NOTHING) tramp(fn, c->a, c->n);
    if (with_wrong && wrong == W_REGISTER) tramp((void *)clobber_ebx, c->a, 0);
    else if (with_wrong && wrong) wrong_stub(c);
    in_call = 0;
    return RAN;
}

/* 0 when the callee kept the cdecl rules. */
static const char *register_error(void)
{
    if (tramp_regs[0] != 0xB1B2B3B4) return "ebx";
    if (tramp_regs[1] != 0x51525354) return "esi";
    if (tramp_regs[2] != 0xD1D2D3D4) return "edi";
    if (tramp_regs[3] != 0xE1E2E3E4) return "ebp";
    if (tramp_regs[4] != tramp_want_esp) return "esp";
    if (tramp_regs[5] & 0x400) return "the direction flag";
    return 0;
}

/* ---- report ---- */

static void print_place(FILE *f, uintptr_t at)
{
    for (int i = 0; i < AREAS; i++) {
        Area *m = &area[i];
        uintptr_t lo = (uintptr_t)m->p, hi = lo + m->size;
        if (at >= lo - GUARD && at < hi + GUARD) {
            if (at < lo) fprintf(f, "%s start - %u", m->name, (unsigned)(lo - at));
            else if (at >= hi) fprintf(f, "%s end + %u", m->name, (unsigned)(at - hi));
            else fprintf(f, "%s + %u", m->name, (unsigned)(at - lo));
            return;
        }
    }
    fprintf(f, "%#x", (unsigned)at);
}

static void print_bytes(FILE *f, const uint8_t *p, int len, int stride, int limit)
{
    if (stride <= 0) stride = 32;
    for (int i = 0; i < len && i < limit; i++)
        fprintf(f, "%s%02x", i % stride ? " " : i ? "\n      " : "      ", p[i]);
    if (len > limit) fprintf(f, " ... %d bytes, all in the dump file", len);
    fputc('\n', f);
}

static void print_case(FILE *f, Case *c, int limit)
{
    fprintf(f, "    class: %s (%s)\n    arguments:", c->what, c->cls ? "beyond the game" : "game");
    for (int i = 0; i < c->n; i++) fprintf(f, " %d=0x%x", (int)c->a[i], (unsigned)c->a[i]);
    fputc('\n', f);
    for (int i = 0; i < c->items; i++) {
        Item *t = &c->item[i];
        fprintf(f, "    %s", t->name);
        if (t->kind == ITEM_INT) {
            fprintf(f, " = %d\n", t->len);
            continue;
        }
        fprintf(f, " at %p (", t->p);
        print_place(f, (uintptr_t)t->p);
        fprintf(f, "): ");
        const int32_t *v = t->p;
        if (t->kind == ITEM_SURF) {
            const Surf *s = t->p;
            fprintf(f, "width %d height %d pitch %d pixels %p (", s->w, s->h, s->pitch, (void *)s->px);
            print_place(f, (uintptr_t)s->px);
            fprintf(f, ")\n");
        } else if (t->kind == ITEM_RECT) {
            fprintf(f, "left %d top %d right %d bottom %d\n", v[0], v[1], v[2], v[3]);
        } else if (t->kind == ITEM_POINT) {
            fprintf(f, "x %d y %d\n", v[0], v[1]);
        } else {
            fprintf(f, "%d bytes\n", t->len);
            print_bytes(f, t->p, t->len, t->stride, limit);
        }
    }
}

static void print_xy(FILE *f, Case *c, int off)
{
    Area *d = &area[c->big ? DSTBIG : DST];
    fprintf(f, "byte %d", off);
    if (!c->origin || !c->origin_pitch) return;
    int rel = off - (int)(c->origin - d->p), p = abs(c->origin_pitch);
    int row = rel >= 0 ? rel / p : -((-rel + p - 1) / p);
    fprintf(f, " (x %d, y %d from the first pixel)", rel - row * p, c->origin_pitch < 0 ? -row : row);
}

static void print_differences(FILE *f, Case *c, int limit)
{
    Area *d = &area[c->big ? DSTBIG : DST];
    int count = 0;
    for (uint32_t i = 0; i < d->size; i++)
        if (d->p[i] != after_ref[i] && count++ < limit) {
            fprintf(f, "      ");
            print_xy(f, c, (int)i);
            fprintf(f, ": before %02x, assembly %02x, C %02x\n", before[i], after_ref[i], d->p[i]);
        }
    fprintf(f, "    %d bytes differ\n", count);
}

typedef struct {
    int cases, drew, undefined, differ;
} Count;

typedef struct {
    Count by_class[2];
    int ref_error;
} Result;

/* Run one case. 0 same, 1 different, 2 undefined. `show`: 0 quiet, 1 the first
   difference in full, 2 always. */
static int run_case(Routine *r, uint32_t index, void *other, Result *res, int show)
{
    static Case c;
    memset(&c, 0, sizeof c);
    c.what = "";
    rng_seed((uint32_t)(r - routine), index);
    r->gen(&c, index);
    Area *d = &area[c.big ? DSTBIG : DST];
    /* The generator may have put a source inside the destination. */
    memcpy(before, d->p, d->size);

    Count *n = &res->by_class[c.cls];
    n->cases++;
    int keep = hang_ticks;
    if (hang_ticks > 6) hang_ticks = 6;
    int how = call(r->ref, &c, 0);
    hang_ticks = keep;
    if (how != RAN) {
        n->undefined++;
        if (show == 2) {
            printf("  %s case %u: the assembly %s\n", r->name, index, how == HANG ? "does not end" : "faults");
            print_case(stdout, &c, 1 << 30);
        }
        return 2;
    }
    const char *bad = register_error();
    if (bad) {
        printf("  HARNESS ERROR: the assembly of %s lost %s in case %u\n", r->name, bad, index);
        res->ref_error++;
    }
    memcpy(after_ref, d->p, d->size);
    int drew = memcmp(after_ref, before, d->size) != 0;
    n->drew += drew;
    if (wrong) {
        first_changed = -1;
        for (uint32_t i = 0; drew && i < d->size; i++)
            if (after_ref[i] != before[i]) {
                first_changed = (int)i;
                break;
            }
    }
    memcpy(d->p, before, d->size);
    how = call(other, &c, 1);
    bad = how == RAN ? register_error() : 0;
    int differ = how != RAN || bad || memcmp(d->p, after_ref, d->size) != 0;
    n->differ += differ;
    if (!show || (show == 1 && !differ)) return differ;

    char path[80];
    snprintf(path, sizeof path, "fail_%s_%u.txt", r->name, index);
    FILE *out[2] = {stdout, fopen(path, "w")};
    for (int k = 0; k < 2; k++) {
        FILE *f = out[k];
        if (!f) continue;
        fprintf(f, "  %s case %u: %s\n", r->name, index, differ ? "DIFFERENT" : "same");
        if (how == HANG) fprintf(f, "    the C version does not end (pc %#x)\n", (unsigned)fault.pc);
        if (how == FAULT) {
            fprintf(f, "    the C version stopped with signal %d (%s) at pc %#x, address ", fault.sig,
                    strsignal(fault.sig), (unsigned)fault.pc);
            print_place(f, fault.at);
            fputc('\n', f);
        }
        if (bad) fprintf(f, "    the C version did not keep %s\n", bad);
        print_case(f, &c, k ? 1 << 30 : 96);
        print_differences(f, &c, k ? 1 << 30 : 6);
        if (k) {
            fprintf(f, "    destination before:\n");
            print_bytes(f, before, (int)d->size, 64, 1 << 30);
            fclose(f);
        } else {
            printf("    dump: %s\n", path);
        }
    }
    return differ;
}

/* ---- modes ---- */

static Routine *find(const char *name)
{
    for (int i = 0; i < ROUTINES; i++)
        if (!strcmp(routine[i].name, name)) return &routine[i];
    fprintf(stderr, "no routine %s\n", name);
    exit(3);
}

static void head(void)
{
    printf("%-22s | %-38s | %-38s\n", "", "inputs the game can give", "inputs beyond the game");
    printf("%-22s | %8s %8s %9s %10s | %8s %8s %9s %10s\n", "routine", "cases", "drew", "undefined",
           "DIFFERENT", "cases", "drew", "undefined", "DIFFERENT");
}

static int test(Routine *r, void *other, uint32_t cases)
{
    if (!other) {
        printf("%-22s | no C version linked\n", r->name);
        return 1;
    }
    Result res;
    memset(&res, 0, sizeof res);
    int first[2] = {-1, -1};
    for (uint32_t i = 0; i < cases; i++) {
        Count was[2] = {res.by_class[0], res.by_class[1]};
        if (run_case(r, i, other, &res, 0) == 1) {
            int k = res.by_class[1].differ != was[1].differ;
            if (first[k] < 0) first[k] = (int)i;
            /* A hang costs half a second: do not collect hundreds. */
            if (fault.sig == SIGVTALRM && res.by_class[k].differ >= 5) break;
        }
        fault.sig = 0;
    }
    printf("%-22s", r->name);
    for (int k = 0; k < 2; k++) {
        Count *n = &res.by_class[k];
        printf(" | %8d %8d %9d %10d", n->cases, n->drew, n->undefined, n->differ);
    }
    printf("\n");
    Result scratch;
    memset(&scratch, 0, sizeof scratch);
    for (int k = 0; k < 2; k++)
        if (first[k] >= 0) run_case(r, (uint32_t)first[k], other, &scratch, 1);
    if (res.ref_error) return 1;
    return res.by_class[0].differ ? 1 : res.by_class[1].differ ? 2 : 0;
}

/* Each wrong stub must be reported for each routine. */
static int check_wrong(Routine *r, uint32_t cases)
{
    int missed = 0;
    printf("%-22s", r->name);
    for (wrong = W_NOTHING; wrong < W_COUNT; wrong++) {
        Result res;
        memset(&res, 0, sizeof res);
        int seen = 0, ran = 0;
        hang_ticks = 3;
        for (uint32_t i = 0; i < (wrong == W_HANG ? 3 : cases); i++) {
            int k = run_case(r, i, r->ref, &res, 0);
            ran += k != 2;
            seen += k == 1;
        }
        int drew = res.by_class[0].drew + res.by_class[1].drew;
        int want = wrong == W_NOTHING || wrong == W_VALUE ? drew : ran;
        printf(" %d/%d", seen, want);
        missed += seen != want || !want;
    }
    wrong = 0;
    printf(missed ? "  NOT SEEN\n" : "\n");
    return missed != 0;
}

#define MUTANT(owner, off, byte, says) extern char mut_##owner[];
#include "mutants.h"
#undef MUTANT
static const struct { const char *owner; char *base; uint32_t off; uint8_t byte; const char *says; } mutant[] = {
#define MUTANT(owner, off, byte, says) {#owner, mut_##owner, off, byte, says},
#include "mutants.h"
#undef MUTANT
};

static int check_mutants(Routine *r, uint32_t cases)
{
    int tried = 0, seen = 0;
    char list[16384] = "";
    for (unsigned m = 0; m < sizeof mutant / sizeof mutant[0]; m++) {
        const char *owner = mutant[m].owner;
        int clip = !strcmp(owner, "IsLineVisible") && !strcmp(r->name, "BlitLine");
        if (strcmp(owner, r->name) && !clip) continue;
        tried++;
        fflush(stdout);
        pid_t pid = fork();
        if (pid == 0) {
            alarm(20);
            start_timer();
            hang_ticks = 4;
            char *at = mutant[m].base + mutant[m].off;
            uintptr_t page = (uintptr_t)at & ~4095u;
            if (mprotect((void *)page, 8192, PROT_READ | PROT_WRITE | PROT_EXEC)) _exit(9);
            *at = (char)mutant[m].byte;
            Result res;
            memset(&res, 0, sizeof res);
            for (uint32_t i = 0; i < cases; i++)
                if (run_case(r, i, r->mut, &res, 0) == 1) _exit(1);
            _exit(0);
        }
        int st;
        while (waitpid(pid, &st, 0) < 0 && errno == EINTR) { }
        if (WIFEXITED(st) && WEXITSTATUS(st) == 9) die("mprotect in the mutant");
        if (WIFEXITED(st) && WEXITSTATUS(st) == 0) {
            size_t len = strlen(list);
            snprintf(list + len, sizeof list - len, "    not seen: %s + %#x: %s\n", owner,
                     (unsigned)mutant[m].off, mutant[m].says);
        } else {
            seen++;
        }
    }
    printf("%-22s %3d changes, %3d seen\n%s", r->name, tried, seen, list);
    return 0;
}

int main(int argc, char **argv)
{
    const char *mode = argc > 1 ? argv[1] : "";
    setvbuf(stdout, 0, _IOLBF, 0);
    if (getenv("BLIT_SEED")) extra_seed = (uint32_t)strtoul(getenv("BLIT_SEED"), 0, 0);
    map_areas();
    catch_faults();
    if (!strcmp(mode, "head")) {
        head();
        return 0;
    }
    if (!strcmp(mode, "list")) {
        for (int i = 0; i < ROUTINES; i++) printf("%s\n", routine[i].name);
        return 0;
    }
    if (!strcmp(mode, "speed")) {
        speed();
        return 0;
    }
    if (argc < 3) {
        fprintf(stderr, "use: blit_test head | list | speed | "
                        "(test | self | demo | wrong | mutants) ROUTINE [cases] | case ROUTINE INDEX\n");
        return 3;
    }
    Routine *r = find(argv[2]);
    uint32_t cases = argc > 3 ? (uint32_t)atoi(argv[3]) : r->cases;
    if (!strcmp(mode, "test")) return test(r, r->c, cases);
    if (!strcmp(mode, "self")) return test(r, r->ref, cases);
    if (!strcmp(mode, "demo")) {
        /* How a report looks: a stub that draws one wrong pixel. */
        wrong = W_VALUE;
        return test(r, r->ref, cases);
    }
    if (!strcmp(mode, "wrong")) return check_wrong(r, argc > 3 ? cases : 300);
    if (!strcmp(mode, "mutants")) return check_mutants(r, cases);
    if (!strcmp(mode, "case")) {
        Result res;
        memset(&res, 0, sizeof res);
        return run_case(r, cases, r->c ? r->c : r->ref, &res, 2);
    }
    fprintf(stderr, "unknown mode %s\n", mode);
    return 3;
}
