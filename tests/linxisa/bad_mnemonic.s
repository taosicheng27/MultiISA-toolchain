// SPDX-License-Identifier: BSD-3-Clause
// bad_mnemonic.s - must be rejected by the LinxISA assembler.
.text
.global _start
_start:
    definitely_not_a_linxisa_instruction a0, a1, ->a2
