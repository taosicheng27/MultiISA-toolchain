// SPDX-License-Identifier: BSD-3-Clause
// crtbeginS.s - compiler/ABI support data for a static executable.
.data
.global __dso_handle
.align 8
__dso_handle:
    .quad 0
.global __TMC_END__
__TMC_END__:
    .quad 0
