// SPDX-License-Identifier: BSD-3-Clause
// crti.s - _init/_fini prologue fragments (linked before application ctors).
.section .init
.global _init
_init:
    addi.d sp, sp, -16
    st.d ra, sp, 8
    st.d fp, sp, 0
    addi.d fp, sp, 16

.section .fini
.global _fini
_fini:
    addi.d sp, sp, -16
    st.d ra, sp, 8
    st.d fp, sp, 0
    addi.d fp, sp, 16
