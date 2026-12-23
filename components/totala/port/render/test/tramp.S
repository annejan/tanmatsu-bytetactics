/* SPDX-License-Identifier: LicenseRef-TotalAnnihilation-Derived */
/* void tramp(void *fn, const uint32_t *args, int count)
   Calls fn with a cdecl argument list. Every register holds a known value at
   the call; tramp_regs gets ebx, esi, edi, ebp, esp and the flags after it. */
    .text
    .globl tramp
    .type tramp, @function
tramp:
    pushl %ebp
    movl  %esp, %ebp
    pushl %ebx
    pushl %esi
    pushl %edi
    movl  8(%ebp), %eax
    movl  %eax, t_fn
    movl  12(%ebp), %esi
    movl  16(%ebp), %ecx
    leal  0(,%ecx,4), %eax
    subl  %eax, %esp
    movl  %esp, %edi
    cld
    rep movsl
    movl  %ebp, t_ebp
    movl  %esp, tramp_want_esp
    movl  $0xB1B2B3B4, %ebx
    movl  $0x51525354, %esi
    movl  $0xD1D2D3D4, %edi
    movl  $0xE1E2E3E4, %ebp
    movl  $0xA5A6A7A8, %eax
    movl  $0xC5C6C7C8, %ecx
    movl  $0x95969798, %edx
    call  *t_fn
    movl  %ebx, tramp_regs
    movl  %esi, tramp_regs+4
    movl  %edi, tramp_regs+8
    movl  %ebp, tramp_regs+12
    movl  %esp, tramp_regs+16
    movl  tramp_want_esp, %esp
    pushfl
    popl  tramp_regs+20
    cld
    movl  t_ebp, %ebp
    leal  -12(%ebp), %esp
    popl  %edi
    popl  %esi
    popl  %ebx
    popl  %ebp
    ret
    .size tramp, .-tramp

/* A callee that breaks ebx: the wrong-stub check uses it. */
    .globl clobber_ebx
clobber_ebx:
    movl  $0, %ebx
    ret

    .bss
    .align 4
t_fn:  .zero 4
t_ebp: .zero 4
    .globl tramp_want_esp
tramp_want_esp: .zero 4
    .globl tramp_regs
tramp_regs: .zero 24
    .section .note.GNU-stack,"",@progbits
