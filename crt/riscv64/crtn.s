// SPDX-License-Identifier: BSD-3-Clause
// crtn.s - _init/_fini epilogue fragments (linked after application code).
.section .init
    ld ra, 8(sp)
    ld s0, 0(sp)
    addi sp, sp, 16
    ret

.section .fini
    ld ra, 8(sp)
    ld s0, 0(sp)
    addi sp, sp, 16
    ret
