/* SPDX-License-Identifier: MIT */
/*
 * Float loads and stores at addresses that are not a multiple of 4.
 *
 * The game's packed structures have floats at such addresses, and the
 * compiler uses FLW and FSW for them. The processor does misaligned integer
 * loads and stores itself (measured by tanmatsu-dosbox); for the float ones
 * nobody has measured it. When it traps instead, the handler here does the
 * load or store byte by byte and the program goes on behind it. When it does
 * not trap, this file costs nothing.
 *
 * ESP-IDF's exception entry (components/riscv/vectors.S) has saved the
 * integer registers when it calls xt_unhandled_exception(), and restores them
 * when that returns. The float registers are still the interrupted code's:
 * nothing between the trap and here uses them.
 */
#include <stdint.h>

#include "esp_attr.h"
#include "esp_memory_utils.h"
#include "riscv/rvruntime-frames.h"
#include "ta_port.h"
#include "tan_local.h"
#include "tan_main.h"

/* The causes of a misaligned load and store, and of a load and store fault. */
#define CAUSE_LOAD_MISALIGNED 4
#define CAUSE_STORE_FAULT 7

static DRAM_ATTR volatile unsigned g_fixed;

#define EACH_REG(X)                                                                                                    \
    X(0) X(1) X(2) X(3) X(4) X(5) X(6) X(7) X(8) X(9) X(10) X(11) X(12) X(13) X(14) X(15) X(16) X(17) X(18) X(19)      \
    X(20) X(21) X(22) X(23) X(24) X(25) X(26) X(27) X(28) X(29) X(30) X(31)

static inline __attribute__((always_inline)) uint32_t reg_get(int reg)
{
    uint32_t v = 0;

    switch (reg) {
#define X(n) case n: __asm__ volatile("fmv.x.w %0, f" #n : "=r"(v)); break;
        EACH_REG(X)
#undef X
    }
    return v;
}

static inline __attribute__((always_inline)) void reg_set(int reg, uint32_t v)
{
    /* No clobber: the register belongs to the interrupted code, and this one uses none. */
    switch (reg) {
#define X(n) case n: __asm__ volatile("fmv.w.x f" #n ", %0" : : "r"(v)); break;
        EACH_REG(X)
#undef X
    }
}

void __real_xt_unhandled_exception(void *frame);
void __wrap_xt_unhandled_exception(void *frame);

IRAM_ATTR __attribute__((optimize("no-jump-tables", "no-tree-switch-conversion"))) void
__wrap_xt_unhandled_exception(void *frame)
{
    RvExcFrame *f = frame;
    /* mepc, then x1 to x31 in their order. */
    const uint32_t *x = (const uint32_t *)frame;

    if (f->mcause >= CAUSE_LOAD_MISALIGNED && f->mcause <= CAUSE_STORE_FAULT) {
        /* Volatile: two reads of 2 bytes, not one of 4 that may be misaligned itself. */
        const volatile uint16_t *pc = (const volatile uint16_t *)f->mepc;
        struct tan_float_op op;
        uint32_t insn = pc[0];

        if ((insn & 3) == 3)
            insn |= (uint32_t)pc[1] << 16;
        if (tan_float_decode(insn, &op)) {
            const uint32_t at = (op.base != 0 ? x[op.base] : 0) + (uint32_t)op.offset;
            volatile uint8_t *p = (volatile uint8_t *)at;

            if ((at & 3) != 0 &&
                (esp_ptr_external_ram((const void *)at) || esp_ptr_in_dram((const void *)at) ||
                 (!op.store && esp_ptr_in_drom((const void *)at)))) {
                if (op.store) {
                    const uint32_t v = reg_get(op.reg);

                    p[0] = (uint8_t)v;
                    p[1] = (uint8_t)(v >> 8);
                    p[2] = (uint8_t)(v >> 16);
                    p[3] = (uint8_t)(v >> 24);
                } else {
                    reg_set(op.reg, p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24);
                }
                f->mepc += op.length;
                g_fixed++;
                return;
            }
        }
    }
    __real_xt_unhandled_exception(frame);
}

unsigned tan_float_fixed(void)
{
    return g_fixed;
}

void tan_float_test(void)
{
    static EXT_RAM_BSS_ATTR uint8_t slow[160] __attribute__((aligned(128)));
    static DRAM_ATTR uint8_t fast[160] __attribute__((aligned(128)));
    uint8_t *const place[] = {fast, slow};
    const unsigned before = g_fixed;
    int bad = 0;

    ta_log("float: trying misaligned loads and stores");
    for (int i = 0; i < 2; i++) {
        /* The last three cross the end of a cache line. */
        static const uint8_t offsets[] = {1, 2, 3, 61, 62, 63, 125, 126, 127};

        for (unsigned k = 0; k < sizeof offsets; k++) {
            uint8_t *p = place[i] + offsets[k];
            const uint32_t want = 0x3f8a5c01u + k * 0x00010203u;
            uint32_t got;

            __asm__ volatile("fmv.w.x ft0, %1\n\tfsw ft0, 0(%2)\n\tfmv.w.x ft0, zero\n\tflw ft0, 0(%2)\n\tfmv.x.w %0, ft0"
                             : "=&r"(got) : "r"(want), "r"(p) : "ft0", "memory");
            if (got != want || p[0] != (uint8_t)want || p[1] != (uint8_t)(want >> 8) || p[2] != (uint8_t)(want >> 16) ||
                p[3] != (uint8_t)(want >> 24))
                bad++;
        }
    }
    ta_log("float: misaligned loads and stores: %s, %u of 36 by the trap handler, %d wrong",
           g_fixed == before ? "done by the processor" : "TRAP, slow", g_fixed - before, bad);
}
