// SPDX-License-Identifier: BSD-3-Clause
// crtn.s - _init/_fini epilogue fragments (linked after application code).
.section .init
    ldi.u [sp, 8], ->ra
    ldi.u [sp, 0], ->s0
    addi sp, 16, ->sp
    ret

.section .fini
    ldi.u [sp, 8], ->ra
    ldi.u [sp, 0], ->s0
    addi sp, 16, ->sp
    ret
