// SPDX-License-Identifier: BSD-3-Clause
// crti.s - _init/_fini prologue fragments (linked before application ctors).
.section .init
.global _init
_init:
    sub sp, sp, #16
    stp x29, x30, [sp, #0]
    mov x29, sp

.section .fini
.global _fini
_fini:
    sub sp, sp, #16
    stp x29, x30, [sp, #0]
    mov x29, sp
