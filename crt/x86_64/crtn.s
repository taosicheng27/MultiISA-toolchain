// SPDX-License-Identifier: BSD-3-Clause
// crtn.s - _init/_fini epilogue fragments (linked after application code).
.section .init
    pop rbp
    ret

.section .fini
    pop rbp
    ret
