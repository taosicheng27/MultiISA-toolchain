// SPDX-License-Identifier: BSD-3-Clause
// crti.s - _init/_fini prologue fragments (linked before application ctors).
.section .init
.global _init
_init:
    addi sp, sp, -16
    sd ra, 8(sp)
    sd s0, 0(sp)
    addi s0, sp, 16

.section .fini
.global _fini
_fini:
    addi sp, sp, -16
    sd ra, 8(sp)
    sd s0, 0(sp)
    addi s0, sp, 16
