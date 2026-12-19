// SPDX-License-Identifier: BSD-3-Clause
// crti.s - _init/_fini prologue fragments (linked before application ctors).
.section .init
.global _init
_init:
    subi sp, 16, ->sp
    sdi.u ra, [sp, 8]
    sdi.u s0, [sp, 0]
    addi sp, 16, ->s0

.section .fini
.global _fini
_fini:
    subi sp, 16, ->sp
    sdi.u ra, [sp, 8]
    sdi.u s0, [sp, 0]
    addi sp, 16, ->s0
