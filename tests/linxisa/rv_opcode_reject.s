// SPDX-License-Identifier: BSD-3-Clause
// rv_opcode_reject.s - raw RISC-V major opcodes placed in a LinxISA text
// section must be rejected by the v0.58 simulator.
// 0x00000033 = RISC-V add, 0x00000013 = RISC-V addi.
.text
.global _start
_start:
    .word 0x00000033
    .word 0x00000013
    li a0, 0
    li a7, 93
    acrc 1
