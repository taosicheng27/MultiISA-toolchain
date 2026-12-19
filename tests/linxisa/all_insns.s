// SPDX-License-Identifier: BSD-3-Clause
// all_insns.s - executable coverage for the official LinxISA v0.58
// scalar subset implemented by this toolchain.
//
// Every mnemonic below is encoded with the official v0.58 formats
// (opcodes/lx_32.opc).  The program exits 0 on success and 1 at the
// first failed check.  See docs/LINXISA_COMPLETENESS.md.
.text
.global _start
_start:
    // ---- LUI / ADDI / SUBI / logical immediates ----
    lui 1, ->a3
    li a4, 4096
    bne a3, a4, fail
    li a3, 5
    addi a3, 7, ->a4
    li a5, 12
    bne a4, a5, fail
    subi a4, 2, ->a4
    li a5, 10
    bne a4, a5, fail
    li a4, 0x0f0
    andi a4, 0x0ff, ->a5
    li a6, 0x0f0
    bne a5, a6, fail
    ori a4, 0x00f, ->a5
    li a6, 0x0ff
    bne a5, a6, fail
    xori a5, -1, ->a5
    li a6, -256
    bne a5, a6, fail

    // ---- shifts, immediate ----
    li a3, 1
    slli a3, 4, ->a4
    li a5, 16
    bne a4, a5, fail
    srli a4, 2, ->a5
    li a6, 4
    bne a5, a6, fail
    li a3, -8
    srai a3, 1, ->a4
    li a5, -4
    bne a4, a5, fail

    // ---- register ALU ----
    li a3, 7
    li a4, 3
    add a3, a4, ->a5
    li a6, 10
    bne a5, a6, fail
    sub a5, a4, ->a6
    li a3, 7
    bne a6, a3, fail
    li a3, 0x0f0
    li a4, 0x00f
    and a3, a4, ->a5
    bnez a5, fail
    or a3, a4, ->a5
    li a6, 0x0ff
    bne a5, a6, fail
    xor a3, a4, ->a5
    li a6, 0x0ff
    bne a5, a6, fail
    li a3, 1
    li a4, 5
    sll a3, a4, ->a5
    li a6, 32
    bne a5, a6, fail
    srl a5, a4, ->a6
    li a3, 1
    bne a6, a3, fail
    li a3, -32
    sra a3, a4, ->a4
    li a5, -1
    bne a4, a5, fail

    // ---- multiply / divide / remainder ----
    li a3, 6
    li a4, 7
    mul a3, a4, ->a5
    li a6, 42
    bne a5, a6, fail
    mulu a3, a4, ->a5
    bne a5, a6, fail
    li a3, 42
    li a4, 6
    div a3, a4, ->a5
    li a6, 7
    bne a5, a6, fail
    divu a3, a4, ->a5
    bne a5, a6, fail
    li a4, 5
    rem a3, a4, ->a5
    li a6, 2
    bne a5, a6, fail
    remu a3, a4, ->a5
    bne a5, a6, fail

    // ---- comparisons (boolean results) ----
    li a3, 5
    li a4, 7
    cmp.lt a3, a4, ->a5
    li a6, 1
    bne a5, a6, fail
    cmp.ge a3, a4, ->a5
    bnez a5, fail
    cmp.eq a3, a3, ->a5
    bne a5, a6, fail
    cmp.ne a3, a4, ->a5
    bne a5, a6, fail
    cmp.ltu a3, a4, ->a5
    bne a5, a6, fail
    cmp.geu a3, a4, ->a5
    bnez a5, fail
    cmp.lti a3, 6, ->a5
    bne a5, a6, fail
    cmp.eqi a3, 5, ->a5
    bne a5, a6, fail
    cmp.nei a3, 4, ->a5
    bne a5, a6, fail
    cmp.gei a3, 5, ->a5
    bne a5, a6, fail
    cmp.ltui a3, 6, ->a5
    bne a5, a6, fail
    cmp.geui a3, 5, ->a5
    bne a5, a6, fail

    // ---- memory: unscaled + byte ----
    subi sp, 32, ->sp
    sdi.u a3, [sp, 8]
    ldi.u [sp, 8], ->a4
    bne a3, a4, fail
    sbi a3, [sp, 0]
    lbui [sp, 0], ->a5
    li a6, 5
    bne a5, a6, fail
    li a3, -1
    sbi a3, [sp, 1]
    lbi [sp, 1], ->a4
    bne a4, a3, fail
    lbui [sp, 1], ->a4
    li a6, 255
    bne a4, a6, fail
    // register-offset store/load (index = zero)
    li a3, 0x123
    sd a3, [sp, 16]
    ld [sp, 16], ->a4
    bne a3, a4, fail
    addi sp, 32, ->sp

    // ---- conditional branches ----
    li a3, 3
    li a4, 3
    beq a3, a4, .Lbr1
    j fail
.Lbr1:
    bne a3, a4, fail
    li a4, 9
    blt a3, a4, .Lbr2
    j fail
.Lbr2:
    bge a3, a4, fail
    bltu a3, a4, .Lbr3
    j fail
.Lbr3:
    bgeu a4, a3, .Lbr4
    j fail
.Lbr4:
    beqz zero, .Lbr5
    j fail
.Lbr5:
    bnez a3, .Lbr6
    j fail
.Lbr6:

    // ---- SETC + BSTART.STD COND ----
    setc.eqi a3, 3
    bstart.std cond, .Lsetc1
    j fail
.Lsetc1:
    setc.nei a3, 3
    bstart.std cond, fail

    // ---- call / return via SETRET + BSTART.STD CALL/RET ----
    li a3, 11
    li a4, 31
    jal ra, addfn
    li a5, 42
    bne a3, a5, fail

    // ---- success ----
    li a0, 0
    li a7, 93
    acrc 1

fail:
    li a0, 1
    li a7, 93
    acrc 1

addfn:
    add a3, a4, ->a3
    ret
