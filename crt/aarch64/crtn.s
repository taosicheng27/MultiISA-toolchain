// SPDX-License-Identifier: BSD-3-Clause
// crtn.s - _init/_fini epilogue fragments (linked after application code).
.section .init
    ldp x29, x30, [sp, #0]
    add sp, sp, #16
    ret

.section .fini
    ldp x29, x30, [sp, #0]
    add sp, sp, #16
    ret
