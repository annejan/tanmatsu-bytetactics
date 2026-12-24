/* SPDX-License-Identifier: MIT */
/*
 * Runs the badge's game library on the PC.
 *
 * The game code is the real RISC-V code of build/ta_game/libta_game.a, run by
 * a small RV32IMFC interpreter. The native side is the PC build's own (SDL2,
 * the C runtime). This program is 32-bit x86, so both sides see the same
 * memory at the same addresses, and a call from the game into the native side
 * only has to move its arguments (run.sh generates the stubs and the table).
 *
 * It checks the library: the code, the repaired names, the tables, the calls
 * across the border. It does not check the badge's native side, its memory or
 * its speed. Every 5 seconds and at the end it prints instructions and stack
 * per thread. TA_RV_PROFILE names a file for a profile: address, thousands of
 * instructions, cycles waited, calls, and the cycles waited for the code itself
 * (profile.py adds the function names).
 *
 * TA_RV_CACHE=1 adds a model of the badge's caches and estimates the cycles
 * the processor waits: most of what a big match costs is cache misses and not
 * instructions. TA_RV_IRAM names a file with the symbols of the functions that
 * the badge has in internal RAM. TA_RV_FROM_MS: start counting that long after
 * the start, for example when the battle has begun. The model knows
 * memcpy, memset and the like, and takes a new picture as a flush; it knows
 * nothing else of the native side, of the other core or of the prefetcher.
 * TA_RV_CALLS names one function: the profile's last number then counts the
 * calls to it, by the address of the caller.
 */
#include <elf.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include "rvrun.h"

enum {
    ILLEGAL, LUI, AUIPC, JAL, JALR, BEQ, BNE, BLT, BGE, BLTU, BGEU, LB, LH, LW, LBU, LHU, SB, SH, SW,
    ADDI, SLTI, SLTIU, XORI, ORI, ANDI, SLLI, SRLI, SRAI, ADD, SUB, SLL, SLT, SLTU, XOR, SRL, SRA, OR, AND,
    MUL, MULH, MULHSU, MULHU, DIV, DIVU, REM, REMU, FENCE, ECALL, EBREAK, CSR,
    FLW, FSW, FADD, FSUB, FMUL, FDIV, FSQRT, FSGNJ, FSGNJN, FSGNJX, FMIN, FMAX, FCVTWS, FCVTWUS, FMVXW,
    FEQ, FLT, FLE, FCLASS, FCVTSW, FCVTSWU, FMVWX, FUSED
};

typedef struct { uint8_t op, rd, rs1, rs2, size, rm; int32_t imm; } insn;

typedef struct cpu {
    uint32_t x[32], pc;
    union { float f; uint32_t u; } f[32];
    uint64_t count, loads, stores, calls;
    uint32_t stack_top, stack_low, stack_size;
    struct cpu *next;
    int number;
} cpu;

#define STOP 0xfffffff0u

static uint32_t text_lo, text_hi, init_table;
static uint32_t game_entry, global_pointer;
static insn *cache;
static uint32_t *samples;     /* one per 1024 instructions, by address */
static uint32_t *stalls;      /* cycles waited, by address (TA_RV_CACHE) */
static uint32_t *fetches;     /* the part of stalls that is for the code itself */
static uint32_t *entered;     /* calls, by address */
static uint8_t *internal;     /* 1: the badge has this instruction in internal RAM */
static int model, counting = 1;
static uint32_t watched;      /* TA_RV_CALLS */
static cpu *cpus;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static __thread cpu *me;

static void die(cpu *c, const char *why)
{
    fprintf(stderr, "rvrun: %s at pc %08x, ra %08x, sp %08x, a0 %08x (riscv32-esp-elf-addr2line -f -e image.elf)\n",
            why, c->pc, c->x[1], c->x[2], c->x[10]);
    /* Return addresses that are still on the stack, newest first. */
    for (uint32_t *p = (uint32_t *)c->x[2]; (uint32_t)p < c->stack_top && (uint32_t)p < c->x[2] + 4096; p++)
        if (*p >= text_lo && *p < text_hi)
            fprintf(stderr, " %08x", *p);
    fprintf(stderr, "\n");
    abort();
}

/* ---- the caches of the ESP32-P4 ---- */

/* L1: 16 KB of code (4 ways) and 64 KB of data (2 ways), lines of 64 bytes.
 * L2: 256 KB (8 ways), lines of 128 bytes. PSRAM_MISS is measured: build 2
 * walked 3,200 unused unit slots a tick in 2.2 ms. FLASH_MISS is arithmetic:
 * 128 bytes at 80 MHz on four lines. */
enum { L2_HIT = 12, PSRAM_MISS = 230, FLASH_MISS = 1200 };
typedef struct { uint32_t sets, ways, shift, *tag; } level;
static uint32_t tags_code[64 * 4], tags_data[512 * 2], tags_l2[256 * 8];
static level l1_code = { 64, 4, 6, tags_code }, l1_data = { 512, 2, 6, tags_data }, l2 = { 256, 8, 7, tags_l2 };

/* 1 if the line was there; it is the newest of its set after this. */
static int touch(level *l, uint32_t address)
{
    uint32_t line = address >> l->shift, *t = l->tag + (line & (l->sets - 1)) * l->ways, i;

    for (i = 0; i < l->ways - 1 && t[i] != line; i++)
        ;
    int hit = t[i] == line;
    for (; i > 0; i--)
        t[i] = t[i - 1];
    t[0] = line;
    return hit;
}

static uint32_t load_end;     /* the end of the constants, which are in flash */

static uint32_t wait_for(level *first, uint32_t address)
{
    if (touch(first, address))
        return 0;
    if (touch(&l2, address))
        return L2_HIT;
    return address >= 0x60000000 && address < load_end ? FLASH_MISS : PSRAM_MISS;
}

static uint32_t touch_range(uint32_t address, uint32_t size)
{
    uint32_t cycles = 0;

    for (uint32_t a = address & ~63u; size != 0 && a < address + size; a += 64)
        cycles += wait_for(&l1_data, a);
    return cycles;
}

static uint32_t native_wait(const char *name, const uint32_t *x)
{
    if (strcmp(name, "memcpy") == 0 || strcmp(name, "memmove") == 0 || strcmp(name, "memcmp") == 0)
        return touch_range(x[11], x[12]) + touch_range(x[10], x[12]);
    if (strcmp(name, "memset") == 0)
        return touch_range(x[10], x[12]);
    if (strcmp(name, "host_frame_unlock") == 0) {
        memset(tags_data, 0, sizeof tags_data);
        memset(tags_l2, 0, sizeof tags_l2);
    }
    return 0;
}

static int32_t bits(uint32_t v, int hi, int lo) { return (v >> lo) & ((1u << (hi - lo + 1)) - 1); }
static int32_t sx(uint32_t v, int n) { return (int32_t)(v << (32 - n)) >> (32 - n); }

static insn decode32(uint32_t w)
{
    insn i = { ILLEGAL, bits(w, 11, 7), bits(w, 19, 15), bits(w, 24, 20), 4, bits(w, 14, 12), 0 };
    int f3 = i.rm, f7 = w >> 25;
    int32_t imm_i = (int32_t)w >> 20, imm_s = ((int32_t)w >> 25 << 5) | bits(w, 11, 7);
    static const uint8_t branch[8] = { BEQ, BNE, 0, 0, BLT, BGE, BLTU, BGEU };
    static const uint8_t load[8] = { LB, LH, LW, 0, LBU, LHU, 0, 0 };
    static const uint8_t store[8] = { SB, SH, SW };
    static const uint8_t alu[8] = { ADD, SLL, SLT, SLTU, XOR, SRL, OR, AND };
    static const uint8_t alui[8] = { ADDI, SLLI, SLTI, SLTIU, XORI, SRLI, ORI, ANDI };
    static const uint8_t muldiv[8] = { MUL, MULH, MULHSU, MULHU, DIV, DIVU, REM, REMU };

    switch (w & 0x7f) {
    case 0x37: i.op = LUI; i.imm = w & 0xfffff000; break;
    case 0x17: i.op = AUIPC; i.imm = w & 0xfffff000; break;
    case 0x6f:
        i.op = JAL;
        i.imm = sx(bits(w, 31, 31) << 20 | bits(w, 19, 12) << 12 | bits(w, 20, 20) << 11 | bits(w, 30, 21) << 1, 21);
        break;
    case 0x67: i.op = JALR; i.imm = imm_i; break;
    case 0x63:
        i.op = branch[f3];
        i.imm = sx(bits(w, 31, 31) << 12 | bits(w, 7, 7) << 11 | bits(w, 30, 25) << 5 | bits(w, 11, 8) << 1, 13);
        break;
    case 0x03: i.op = load[f3]; i.imm = imm_i; break;
    case 0x23: i.op = store[f3]; i.imm = imm_s; break;
    case 0x13:
        i.op = alui[f3]; i.imm = imm_i;
        if (f3 == 1 || f3 == 5) {
            i.imm = i.rs2;
            if (f3 == 5 && f7 == 0x20) i.op = SRAI;
            else if (f7 != 0) i.op = ILLEGAL;
        }
        break;
    case 0x33:
        if (f7 == 1) i.op = muldiv[f3];
        else if (f7 == 0) i.op = alu[f3];
        else if (f7 == 0x20 && f3 == 0) i.op = SUB;
        else if (f7 == 0x20 && f3 == 5) i.op = SRA;
        break;
    case 0x0f: i.op = FENCE; break;
    case 0x73: i.op = w == 0x73 ? ECALL : w == 0x100073 ? EBREAK : f3 != 0 ? CSR : ILLEGAL; break;
    case 0x07: if (f3 == 2) { i.op = FLW; i.imm = imm_i; } break;
    case 0x27: if (f3 == 2) { i.op = FSW; i.imm = imm_s; } break;
    case 0x43: case 0x47: case 0x4b: case 0x4f: i.op = FUSED; break;
    case 0x53:
        switch (f7) {
        case 0x00: i.op = FADD; break;
        case 0x04: i.op = FSUB; break;
        case 0x08: i.op = FMUL; break;
        case 0x0c: i.op = FDIV; break;
        case 0x2c: i.op = FSQRT; break;
        case 0x10: i.op = f3 == 0 ? FSGNJ : f3 == 1 ? FSGNJN : FSGNJX; break;
        case 0x14: i.op = f3 == 0 ? FMIN : FMAX; break;
        case 0x60: i.op = i.rs2 == 0 ? FCVTWS : FCVTWUS; break;
        case 0x70: i.op = f3 == 0 ? FMVXW : FCLASS; break;
        case 0x50: i.op = f3 == 2 ? FEQ : f3 == 1 ? FLT : FLE; break;
        case 0x68: i.op = i.rs2 == 0 ? FCVTSW : FCVTSWU; break;
        case 0x78: i.op = FMVWX; break;
        }
        break;
    }
    return i;
}

static insn make(int op, int rd, int rs1, int rs2, int32_t imm)
{
    insn i = { op, rd, rs1, rs2, 2, 0, imm };
    return i;
}

static insn decode16(uint32_t w)
{
    int rd = bits(w, 11, 7), rs2 = bits(w, 6, 2), a = 8 + bits(w, 9, 7), b = 8 + bits(w, 4, 2);
    int32_t imm6 = sx(bits(w, 12, 12) << 5 | bits(w, 6, 2), 6);
    int32_t lw = bits(w, 5, 5) << 6 | bits(w, 12, 10) << 3 | bits(w, 6, 6) << 2;
    int32_t lwsp = bits(w, 3, 2) << 6 | bits(w, 12, 12) << 5 | bits(w, 6, 4) << 2;
    int32_t swsp = bits(w, 8, 7) << 6 | bits(w, 12, 9) << 2;
    int32_t j = sx(bits(w, 12, 12) << 11 | bits(w, 8, 8) << 10 | bits(w, 10, 9) << 8 | bits(w, 6, 6) << 7 |
                   bits(w, 7, 7) << 6 | bits(w, 2, 2) << 5 | bits(w, 11, 11) << 4 | bits(w, 5, 3) << 1, 12);
    int32_t br = sx(bits(w, 12, 12) << 8 | bits(w, 6, 5) << 6 | bits(w, 2, 2) << 5 | bits(w, 11, 10) << 3 |
                    bits(w, 4, 3) << 1, 9);

    switch ((w & 3) << 3 | bits(w, 15, 13)) {
    case 0x00:
        if ((w & 0xffff) == 0) break;
        return make(ADDI, b, 2, 0, bits(w, 10, 7) << 6 | bits(w, 12, 11) << 4 | bits(w, 5, 5) << 3 | bits(w, 6, 6) << 2);
    case 0x02: return make(LW, b, a, 0, lw);
    case 0x03: return make(FLW, b, a, 0, lw);
    case 0x06: return make(SW, 0, a, b, lw);
    case 0x07: return make(FSW, 0, a, b, lw);
    case 0x08: return make(ADDI, rd, rd, 0, imm6);
    case 0x09: return make(JAL, 1, 0, 0, j);
    case 0x0a: return make(ADDI, rd, 0, 0, imm6);
    case 0x0b:
        if (rd == 2)
            return make(ADDI, 2, 2, 0, sx(bits(w, 12, 12) << 9 | bits(w, 4, 3) << 7 | bits(w, 5, 5) << 6 |
                                          bits(w, 2, 2) << 5 | bits(w, 6, 6) << 4, 10));
        return make(LUI, rd, 0, 0, imm6 << 12);
    case 0x0c:
        switch (bits(w, 11, 10)) {
        case 0: return make(SRLI, a, a, 0, bits(w, 6, 2));
        case 1: return make(SRAI, a, a, 0, bits(w, 6, 2));
        case 2: return make(ANDI, a, a, 0, imm6);
        default: {
            static const uint8_t op[4] = { SUB, XOR, OR, AND };
            if (bits(w, 12, 12)) break;
            return make(op[bits(w, 6, 5)], a, a, b, 0);
        }
        }
        break;
    case 0x0d: return make(JAL, 0, 0, 0, j);
    case 0x0e: return make(BEQ, 0, a, 0, br);
    case 0x0f: return make(BNE, 0, a, 0, br);
    case 0x10: return make(SLLI, rd, rd, 0, rs2);
    case 0x12: return make(LW, rd, 2, 0, lwsp);
    case 0x13: return make(FLW, rd, 2, 0, lwsp);
    case 0x14:
        if (!bits(w, 12, 12)) return rs2 ? make(ADD, rd, 0, rs2, 0) : make(JALR, 0, rd, 0, 0);
        if (rs2) return make(ADD, rd, rd, rs2, 0);
        return rd ? make(JALR, 1, rd, 0, 0) : make(EBREAK, 0, 0, 0, 0);
    case 0x16: return make(SW, 0, 2, rs2, swsp);
    case 0x17: return make(FSW, 0, 2, rs2, swsp);
    }
    return make(ILLEGAL, 0, 0, 0, 0);
}

static double rounded(float v, int rm)
{
    switch (rm) {
    case 1: return trunc(v);
    case 2: return floor(v);
    case 3: return ceil(v);
    case 4: return round(v);
    default: return nearbyint(v);   /* 0, and 7 with the mode register at 0 */
    }
}

static float quiet(float v)
{
    if (v != v) { uint32_t u = 0x7fc00000; memcpy(&v, &u, 4); }
    return v;
}

static uint32_t classify(uint32_t u)
{
    uint32_t e = u >> 23 & 255, m = u & 0x7fffff, s = u >> 31;
    if (e == 255) return m ? (m >> 22 ? 1u << 9 : 1u << 8) : s ? 1u : 1u << 7;
    if (e == 0) return m ? (s ? 1u << 2 : 1u << 5) : (s ? 1u << 3 : 1u << 4);
    return s ? 1u << 1 : 1u << 6;
}

static void native_call(cpu *c);

static void run(cpu *c)
{
    uint32_t *x = c->x, pc = c->pc;
    uint64_t count = 0, loads = 0, stores = 0;
    uint32_t tick = (uint32_t)c->count, fetched = 0;

#define A x[i->rs1]
#define B x[i->rs2]
#define FA c->f[i->rs1].f
#define FB c->f[i->rs2].f
#define SET(v) do { uint32_t v_ = (uint32_t)(v); if (i->rd) x[i->rd] = v_; } while (0)
#define FSET(v) c->f[i->rd].f = quiet(v)
#define AT(type) (*(type __attribute__((aligned(1))) *)(A + i->imm))
#define CALLED(from) do { if (watched == 0) entered[(pc - text_lo) >> 1]++; \
                          else if (pc == watched) entered[((from) - text_lo) >> 1]++; } while (0)
#define JUMP(cond) if (cond) { pc += i->imm; continue; } break
    typedef uint32_t u32a __attribute__((aligned(1)));
    typedef uint16_t u16a __attribute__((aligned(1)));
    typedef int16_t s16a __attribute__((aligned(1)));

    while (pc != STOP) {
        if (pc < text_lo || pc >= text_hi || (pc & 1)) { c->pc = pc; die(c, "jump outside the code"); }
        insn *i = &cache[(pc - text_lo) >> 1];
        if (i->size == 0) {
            uint32_t w = *(u32a *)pc;
            *i = (w & 3) == 3 ? decode32(w) : decode16(w & 0xffff);
        }
        count++;
        if ((++tick & 1023) == 0 && counting)
            samples[(pc - text_lo) >> 1]++;
        if (model && counting) {
            uint32_t at = (pc - text_lo) >> 1, cycles = 0;
            if (pc >> 6 != fetched) {
                fetched = pc >> 6;
                if (!internal[at])
                    cycles = wait_for(&l1_code, pc);
                fetches[at] += cycles;
            }
            if ((i->op >= LB && i->op <= SW) || i->op == FLW || i->op == FSW)
                cycles += wait_for(&l1_data, A + i->imm);
            else if (i->op == DIV || i->op == DIVU || i->op == REM || i->op == REMU || i->op == FDIV || i->op == FSQRT)
                cycles += 10;
            stalls[at] += cycles;
        }
        switch (i->op) {
        case LUI: SET(i->imm); break;
        case AUIPC: SET(pc + i->imm); break;
        case JAL:
            SET(pc + i->size);
            pc += i->imm;
            if (i->rd == 1 && counting) CALLED(pc - i->imm);
            continue;
        case JALR: {
            uint32_t to = (A + i->imm) & ~1u;
            SET(pc + i->size);
            uint32_t from = pc;
            pc = to;
            if (i->rd == 1 && counting && pc >= text_lo && pc < text_hi) CALLED(from);
            continue;
        }
        case BEQ: JUMP(A == B);
        case BNE: JUMP(A != B);
        case BLT: JUMP((int32_t)A < (int32_t)B);
        case BGE: JUMP((int32_t)A >= (int32_t)B);
        case BLTU: JUMP(A < B);
        case BGEU: JUMP(A >= B);
        case LB: loads++; SET(*(int8_t *)(A + i->imm)); break;
        case LBU: loads++; SET(*(uint8_t *)(A + i->imm)); break;
        case LH: loads++; SET(*(s16a *)(A + i->imm)); break;
        case LHU: loads++; SET(*(u16a *)(A + i->imm)); break;
        case LW: loads++; SET(*(u32a *)(A + i->imm)); break;
        case SB: stores++; *(uint8_t *)(A + i->imm) = B; break;
        case SH: stores++; *(u16a *)(A + i->imm) = B; break;
        case SW: stores++; *(u32a *)(A + i->imm) = B; break;
        case ADDI:
            SET(A + i->imm);
            if (i->rd == 2 && x[2] < c->stack_low) {
                c->stack_low = x[2];
                if (x[2] < c->stack_top - c->stack_size + 4096) { c->pc = pc; die(c, "stack overflow"); }
            }
            break;
        case SLTI: SET((int32_t)A < i->imm); break;
        case SLTIU: SET(A < (uint32_t)i->imm); break;
        case XORI: SET(A ^ i->imm); break;
        case ORI: SET(A | i->imm); break;
        case ANDI: SET(A & i->imm); break;
        case SLLI: SET(A << i->imm); break;
        case SRLI: SET(A >> i->imm); break;
        case SRAI: SET((int32_t)A >> i->imm); break;
        case ADD: SET(A + B); break;
        case SUB: SET(A - B); break;
        case SLL: SET(A << (B & 31)); break;
        case SLT: SET((int32_t)A < (int32_t)B); break;
        case SLTU: SET(A < B); break;
        case XOR: SET(A ^ B); break;
        case SRL: SET(A >> (B & 31)); break;
        case SRA: SET((int32_t)A >> (B & 31)); break;
        case OR: SET(A | B); break;
        case AND: SET(A & B); break;
        case MUL: SET(A * B); break;
        case MULH: SET((int64_t)(int32_t)A * (int32_t)B >> 32); break;
        case MULHSU: SET((int64_t)(int32_t)A * (uint64_t)B >> 32); break;
        case MULHU: SET((uint64_t)A * B >> 32); break;
        case DIV: SET(B == 0 ? ~0u : B == ~0u ? 0u - A : (uint32_t)((int32_t)A / (int32_t)B)); break;
        case DIVU: SET(B == 0 ? ~0u : A / B); break;
        case REM: SET(B == 0 ? A : B == ~0u ? 0 : (uint32_t)((int32_t)A % (int32_t)B)); break;
        case REMU: SET(B == 0 ? A : A % B); break;
        case FENCE: __sync_synchronize(); break;
        case ECALL:
            c->pc = pc;
            c->calls++;
            c->count += count, c->loads += loads, c->stores += stores;
            count = loads = stores = 0;
            if (model && counting)
                stalls[(pc - text_lo) >> 1] += native_wait(natives[x[5]].name, x);
            native_call(c);
            break;
        /* libgcc reads the rounding mode, always 0, and sets sticky flags. */
        case CSR: SET(0); break;
        case EBREAK: c->pc = pc; die(c, "breakpoint"); break;
        case FLW: loads++; c->f[i->rd].u = *(u32a *)(A + i->imm); break;
        case FSW: stores++; *(u32a *)(A + i->imm) = c->f[i->rs2].u; break;
        case FADD: FSET(FA + FB); break;
        case FSUB: FSET(FA - FB); break;
        case FMUL: FSET(FA * FB); break;
        case FDIV: FSET(FA / FB); break;
        case FSQRT: FSET(sqrtf(FA)); break;
        case FSGNJ: c->f[i->rd].u = (c->f[i->rs1].u & 0x7fffffff) | (c->f[i->rs2].u & 0x80000000); break;
        case FSGNJN: c->f[i->rd].u = (c->f[i->rs1].u & 0x7fffffff) | (~c->f[i->rs2].u & 0x80000000); break;
        case FSGNJX: c->f[i->rd].u = c->f[i->rs1].u ^ (c->f[i->rs2].u & 0x80000000); break;
        case FMIN: FSET(fminf(FA, FB)); break;
        case FMAX: FSET(fmaxf(FA, FB)); break;
        case FCVTWS: {
            double v = rounded(FA, i->rm);
            SET(v != v || v >= 2147483647.0 ? 0x7fffffff : v <= -2147483648.0 ? 0x80000000u : (uint32_t)(int32_t)v);
            break;
        }
        case FCVTWUS: {
            double v = rounded(FA, i->rm);
            SET(v != v || v >= 4294967295.0 ? 0xffffffffu : v <= 0 ? 0 : (uint32_t)v);
            break;
        }
        case FMVXW: SET(c->f[i->rs1].u); break;
        case FMVWX: c->f[i->rd].u = A; break;
        case FEQ: SET(FA == FB); break;
        case FLT: SET(FA < FB); break;
        case FLE: SET(FA <= FB); break;
        case FCLASS: SET(classify(c->f[i->rs1].u)); break;
        case FCVTSW: c->f[i->rd].f = (float)(int32_t)A; break;
        case FCVTSWU: c->f[i->rd].f = (float)A; break;
        case FUSED: c->pc = pc; die(c, "fused multiply-add: the game must be built without them"); break;
        default: c->pc = pc; die(c, "illegal instruction"); break;
        }
        pc += i->size;
    }
    c->pc = pc;
    c->count += count;
    c->loads += loads;
    c->stores += stores;
}

static cpu *new_cpu(uint32_t stack)
{
    cpu *c = calloc(1, sizeof *c);
    char *low = mmap(NULL, stack, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

    if (c == NULL || low == MAP_FAILED)
        abort();
    memset(low, 0xa5, stack);   /* new stack is not zero on the badge either */
    c->stack_size = stack;
    c->stack_top = c->stack_low = (uint32_t)low + stack;
    c->x[2] = c->stack_top - 16;
    c->x[3] = global_pointer;
    pthread_mutex_lock(&lock);
    c->next = cpus;
    c->number = cpus ? cpus->number + 1 : 0;
    cpus = c;
    pthread_mutex_unlock(&lock);
    return c;
}

/* Calls game code from native code, on the calling thread. */
static uint32_t call(uint32_t entry, uint32_t a, uint32_t b)
{
    cpu *c = me, saved;

    if (c == NULL)
        c = me = new_cpu(1 << 20);
    saved = *c;
    c->x[10] = a;
    c->x[11] = b;
    c->x[1] = STOP;
    c->x[2] = (c->x[2] - 64) & ~15u;
    c->pc = entry;
    run(c);
    uint32_t result = c->x[10];
    memcpy(c->x, saved.x, sizeof c->x);
    memcpy(c->f, saved.f, sizeof c->f);
    c->pc = saved.pc;
    return result;
}

/* ---- calls out of the game ---- */

static uint32_t argument(cpu *c, int n)
{
    return n < 8 ? c->x[10 + n] : ((uint32_t *)c->x[2])[n - 8];
}

/* Variable arguments as x86 has them. next: the RISC-V word to read. */
static void variable(cpu *c, const uint32_t *list, int next, const char *format, uint32_t *out)
{
#define WORD(n) (list != NULL ? list[n] : argument(c, n))
    for (const char *p = format; *p; p++) {
        if (*p != '%')
            continue;
        p++;
        while (*p && strchr("-+ #0123456789.*hlLwI", *p)) {
            if (*p == '*')
                *out++ = WORD(next), next++;
            p++;
        }
        if (*p == '\0')
            break;
        if (*p == '%')
            continue;
        if (strchr("eEfgG", *p)) {
            if (list != NULL)
                next += (uint32_t)&list[next] >> 2 & 1;   /* 8-byte aligned in memory */
            else
                next += next & 1;                         /* an even register pair */
            *out++ = WORD(next), next++;
        }
        *out++ = WORD(next), next++;
    }
}

struct start { uint32_t entry, param; };

static void thread_entry(void *arg)
{
    struct start s = *(struct start *)arg;

    free(arg);
    call(s.entry, s.param, 0);
}

static __thread uint32_t compare_entry;
static int compare(const void *a, const void *b) { return (int)call(compare_entry, (uint32_t)a, (uint32_t)b); }

static uint32_t exit_entries[64];
static int exit_count;
static void run_exit_entry(void) { call(exit_entries[--exit_count], 0, 0); }

typedef long long (*any)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t,
                         uint32_t, uint32_t, uint32_t);

static void native_call(cpu *c)
{
    const struct native *n = &natives[c->x[5]];
    uint32_t v[80] = { 0 };
    long long result;

    switch (n->kind) {
    case 'v': {     /* printf style: `fixed` arguments, the last of them the format */
        int fixed = n->fixed;
        for (int i = 0; i < fixed; i++)
            v[i] = argument(c, i);
        variable(c, NULL, fixed, (const char *)v[fixed - 1], v + fixed);
        struct words { uint32_t w[80]; } w;
        memcpy(&w, v, sizeof w);
        result = ((long long (*)(struct words))n->entry)(w);
        break;
    }
    case 'l': {     /* vsnprintf: size, format and a list */
        uint32_t list[80] = { 0 };
        variable(c, (const uint32_t *)c->x[13], 0, (const char *)c->x[12], list);
        result = ((any)n->entry)(c->x[10], c->x[11], c->x[12], (uint32_t)list, 0, 0, 0, 0, 0, 0, 0, 0);
        break;
    }
    case 'd': {     /* returns double */
        double d = ((double (*)(uint32_t, uint32_t, uint32_t, uint32_t))n->entry)(c->x[10], c->x[11], c->x[12], c->x[13]);
        memcpy(&result, &d, 8);
        break;
    }
    case 'p':       /* host_sound_buffer_place: two floats */
        result = ((int (*)(uint32_t, uint32_t, float, float))n->entry)(c->x[10], c->x[11], c->f[10].f, c->f[11].f);
        break;
    case 't': {     /* host_thread_start */
        struct start *s = malloc(sizeof *s);
        s->entry = c->x[10];
        s->param = c->x[12];
        result = ((int (*)(void (*)(void *), uint32_t, void *))n->entry)(thread_entry, c->x[11], s);
        break;
    }
    case 'q': {     /* qsort */
        uint32_t outer = compare_entry;
        compare_entry = c->x[13];
        qsort((void *)c->x[10], c->x[11], c->x[12], compare);
        compare_entry = outer;
        result = 0;
        break;
    }
    case 'x':       /* atexit */
        if (exit_count == 64)
            die(c, "too many exit handlers");
        exit_entries[exit_count++] = c->x[10];
        result = ((int (*)(void (*)(void)))n->entry)(run_exit_entry);
        break;
    case '0':       /* takes a function that is not called here */
        result = 0;
        break;
    default:
        for (int i = 0; i < 12; i++)
            v[i] = argument(c, i);
        result = ((any)n->entry)(v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9], v[10], v[11]);
    }
    /* Whatever a native function may change, it changes. */
    for (int r = 5; r < 32; r++)
        if (r < 8 || (r >= 10 && r < 18) || r >= 28)
            c->x[r] = 0xdead0000u + r;
    c->x[10] = (uint32_t)result;
    c->x[11] = (uint32_t)(result >> 32);
}

/* ---- start and end ---- */

static void load(const char *path)
{
    int fd = open(path, O_RDONLY);
    off_t size = lseek(fd, 0, SEEK_END);
    char *file = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0);
    Elf32_Ehdr *h = (Elf32_Ehdr *)file;

    if (fd < 0 || file == MAP_FAILED || h->e_machine != 243) {
        fprintf(stderr, "rvrun: cannot load %s\n", path);
        exit(1);
    }
    Elf32_Phdr *p = (Elf32_Phdr *)(file + h->e_phoff);
    for (int i = 0; i < h->e_phnum; i++) {
        if (p[i].p_type != PT_LOAD || p[i].p_memsz == 0)
            continue;
        uint32_t lo = p[i].p_vaddr & ~4095u, hi = (p[i].p_vaddr + p[i].p_memsz + 4095) & ~4095u;
        if (mmap((void *)lo, hi - lo, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0)
            != (void *)lo) {
            fprintf(stderr, "rvrun: address %08x is taken\n", lo);
            exit(1);
        }
        memcpy((void *)p[i].p_vaddr, file + p[i].p_offset, p[i].p_filesz);
        /* Constants are in flash on the badge: a write to them must fail here. */
        if (!(p[i].p_flags & PF_W)) {
            mprotect((void *)lo, hi - lo, PROT_READ);
            if (hi > load_end)
                load_end = hi;
        }
        if (p[i].p_flags & PF_X) {
            text_lo = p[i].p_vaddr;
            text_hi = text_lo + p[i].p_filesz;
        }
    }
    cache = calloc((text_hi - text_lo) / 2 + 1, sizeof *cache);
    samples = calloc((text_hi - text_lo) / 2 + 1, sizeof *samples);
    stalls = calloc((text_hi - text_lo) / 2 + 1, sizeof *stalls);
    fetches = calloc((text_hi - text_lo) / 2 + 1, sizeof *fetches);
    entered = calloc((text_hi - text_lo) / 2 + 1, sizeof *entered);
    internal = calloc((text_hi - text_lo) / 2 + 1, 1);
    model = getenv("TA_RV_CACHE") != NULL;
    static char listed[65536];
    const char *list = getenv("TA_RV_IRAM");
    FILE *names_file = list != NULL ? fopen(list, "r") : NULL;
    if (names_file != NULL) {
        listed[0] = '\n';
        fread(listed + 1, 1, sizeof listed - 2, names_file);
        fclose(names_file);
    }
    Elf32_Shdr *s = (Elf32_Shdr *)(file + h->e_shoff);
    for (int i = 0; i < h->e_shnum; i++) {
        if (s[i].sh_type != SHT_SYMTAB)
            continue;
        Elf32_Sym *sym = (Elf32_Sym *)(file + s[i].sh_offset);
        const char *names = file + s[s[i].sh_link].sh_offset;
        for (unsigned k = 0; k < s[i].sh_size / sizeof *sym; k++) {
            char wanted[512];
            snprintf(wanted, sizeof wanted, "\n%s\n", names + sym[k].st_name);
            if (names_file != NULL && ELF32_ST_TYPE(sym[k].st_info) == STT_FUNC && strstr(listed, wanted) != NULL)
                memset(internal + (sym[k].st_value - text_lo) / 2, 1, sym[k].st_size / 2);
            if (getenv("TA_RV_CALLS") != NULL && strcmp(names + sym[k].st_name, getenv("TA_RV_CALLS")) == 0)
                watched = sym[k].st_value;
            if (strcmp(names + sym[k].st_name, "ta_game_init_table") == 0)
                init_table = sym[k].st_value;
            if (strcmp(names + sym[k].st_name, "ta_game_entry") == 0)
                game_entry = sym[k].st_value;
            if (strcmp(names + sym[k].st_name, "__global_pointer$") == 0)
                global_pointer = sym[k].st_value;
        }
    }
}

static void report(void)
{
    for (cpu *c = cpus; c != NULL; c = c->next)
        fprintf(stderr, "rvrun: thread %d: %llu million instructions (%llu loads, %llu stores), %llu calls out, "
                "%u bytes of stack\n", c->number, c->count / 1000000, c->loads / 1000000, c->stores / 1000000,
                c->calls, c->stack_top - c->stack_low);
    fflush(stderr);
}

static void *report_often(void *arg)
{
    (void)arg;
    for (;;) {
        sleep(5);
        report();
    }
    return NULL;
}

static void *start_counting(void *arg)
{
    int ms = *(int *)arg;
    struct timespec t = { ms / 1000, ms % 1000 * 1000000 };

    nanosleep(&t, NULL);
    counting = 1;
    return NULL;
}

/* The PC's main() finds an empty table, and then calls this. */
void (*const ta_game_init_table[])(void) = { NULL };

int ta_game_entry(char *command_line)
{
    const char *image = getenv("TA_RV_IMAGE");

    load(image != NULL ? image : "image.elf");
    if (init_table == 0 || game_entry == 0) {
        fprintf(stderr, "rvrun: the image has no ta_game_entry or ta_game_init_table\n");
        exit(1);
    }
    static int from;
    from = getenv("TA_RV_FROM_MS") != NULL ? atoi(getenv("TA_RV_FROM_MS")) : 0;
    pthread_t reporter;
    if (from > 0) {
        counting = 0;
        pthread_create(&reporter, NULL, start_counting, &from);
    }
    pthread_create(&reporter, NULL, report_often, NULL);
    for (uint32_t *f = (uint32_t *)init_table; *f != 0; f++)
        call(*f, 0, 0);
    return (int)call(game_entry, (uint32_t)command_line, 0);
}

void __real__exit(int code) __attribute__((noreturn));
void __wrap__exit(int code)
{
    const char *profile = getenv("TA_RV_PROFILE");
    FILE *f = profile != NULL ? fopen(profile, "w") : NULL;

    report();
    if (f != NULL) {
        for (uint32_t i = 0; i < (text_hi - text_lo) / 2; i++)
            if (samples[i] != 0 || stalls[i] != 0 || entered[i] != 0)
                fprintf(f, "%08x %u %u %u %u\n", text_lo + 2 * i, samples[i], stalls[i], entered[i], fetches[i]);
        fclose(f);
    }
    __real__exit(code);
}
