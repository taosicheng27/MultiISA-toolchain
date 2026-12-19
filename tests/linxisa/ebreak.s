// SPDX-License-Identifier: BSD-3-Clause
// ebreak.s - the official EBREAK encoding halts the model with status 0.
.text
.global _start
_start:
    ebreak 0
