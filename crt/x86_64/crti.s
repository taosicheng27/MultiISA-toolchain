// SPDX-License-Identifier: BSD-3-Clause
// crti.s - _init/_fini prologue fragments (linked before application ctors).
.section .init
.global _init
_init:
    push rbp
    mov rbp, rsp

.section .fini
.global _fini
_fini:
    push rbp
    mov rbp, rsp
