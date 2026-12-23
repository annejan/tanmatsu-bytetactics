/* SPDX-License-Identifier: MIT */
/*
 * Helper functions that the compiler calls on its own for 32-bit x86 with
 * the Microsoft ABI. Visual C++'s runtime has them; the port's has these.
 *
 * 64-bit division and multiplication: arguments on the stack (a low, a
 * high, b low, b high), result in edx:eax, the helper removes the 16 bytes.
 * Each forwards to the compiler runtime's C function for the same work.
 *
 * _chkstk: eax holds a frame size of 4096 bytes or more. Visual C++'s helper
 * touches each page and lowers esp by eax. The port's stacks are mapped in
 * full, so this one only lowers esp. It may change eax only.
 */
        .text

.macro  FORWARD name, target
        .globl  \name
        .type   \name, @function
\name:
        pushl   16(%esp)
        pushl   16(%esp)
        pushl   16(%esp)
        pushl   16(%esp)
        call    \target
        addl    $16, %esp
        ret     $16
        .size   \name, . - \name
.endm

        FORWARD _alldiv, __divdi3
        FORWARD _aulldiv, __udivdi3
        FORWARD _allrem, __moddi3
        FORWARD _aullrem, __umoddi3
        FORWARD _allmul, __muldi3

        .globl  _chkstk
        .type   _chkstk, @function
_chkstk:
        pushl   %ecx                    /* 0(%esp) = ecx, 4(%esp) = return address */
        movl    %esp, %ecx
        negl    %eax
        leal    8(%ecx,%eax), %esp      /* the caller's esp minus the size */
        movl    4(%ecx), %eax           /* the return address: a push here would */
        movl    (%ecx), %ecx            /* overwrite the saved ecx when eax was 4 */
        jmp     *%eax
        .size   _chkstk, . - _chkstk

        .section .note.GNU-stack,"",@progbits
