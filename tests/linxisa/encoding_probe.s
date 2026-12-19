// SPDX-License-Identifier: BSD-3-Clause
// encoding_probe.s - one official LinxISA v0.58 instruction per family.
// The opcode fields are checked against the published catalog by
// scripts/linxisa-completeness.sh.
.text
.global _start
_start:
    add a0, a1, ->a2
    addi a0, 1, ->a2
    addiw a0, 1, ->a2
    ldi.u [sp, 0], ->a2
    sdi.u a2, [sp, 0]
    acrc 1
    ebreak 0
