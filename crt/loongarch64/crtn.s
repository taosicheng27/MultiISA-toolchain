// SPDX-License-Identifier: BSD-3-Clause
// crtn.s - _init/_fini epilogue fragments (linked after application code).
.section .init
    ld.d ra, sp, 8
    ld.d fp, sp, 0
    addi.d sp, sp, 16
    ret

.section .fini
    ld.d ra, sp, 8
    ld.d fp, sp, 0
    addi.d sp, sp, 16
    ret
