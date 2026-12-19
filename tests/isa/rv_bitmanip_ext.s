// SPDX-License-Identifier: BSD-3-Clause
// rv_bitmanip_ext.s - RISC-V Zba/Zbb/Zbs/Zicond coverage test.
// Runs on riscv64-linux-myos.
// a0 counts checks; on failure exit code = index of the failing check.
.text
.global _start
_start:
    li a0, 0
    li t0, 0xff
    li t1, 0x0f
    andn t2, t0, t1
    addi a0, a0, 1
    li t3, 0xf0
    bne t2, t3, fail
    orn t2, t0, t1
    addi a0, a0, 1
    li t3, -1
    bne t2, t3, fail
    xnor t2, t0, t1
    addi a0, a0, 1
    li t3, -241
    bne t2, t3, fail

    li t0, -5
    li t1, 3
    min t2, t0, t1
    addi a0, a0, 1
    li t3, -5
    bne t2, t3, fail
    minu t2, t0, t1
    addi a0, a0, 1
    li t3, 3
    bne t2, t3, fail
    max t2, t0, t1
    addi a0, a0, 1
    li t3, 3
    bne t2, t3, fail
    maxu t2, t0, t1
    addi a0, a0, 1
    li t3, -5
    bne t2, t3, fail

    li t0, 1
    li t1, 4
    rol t2, t0, t1
    addi a0, a0, 1
    li t3, 16
    bne t2, t3, fail
    ror t2, t2, t1
    addi a0, a0, 1
    bne t2, t0, fail
    rori t2, t0, 1
    addi a0, a0, 1
    li t3, -1
    slli t3, t3, 63
    bne t2, t3, fail

    li t0, 0x100
    clz t2, t0
    addi a0, a0, 1
    li t3, 55
    bne t2, t3, fail
    ctz t2, t0
    addi a0, a0, 1
    li t3, 8
    bne t2, t3, fail
    cpop t2, t0
    addi a0, a0, 1
    li t3, 1
    bne t2, t3, fail

    li t0, 0x80
    sext.b t2, t0
    addi a0, a0, 1
    li t3, -128
    bne t2, t3, fail
    li t0, 0x8000
    sext.h t2, t0
    addi a0, a0, 1
    li t3, -32768
    bne t2, t3, fail
    li t0, -1
    zext.h t2, t0
    addi a0, a0, 1
    li t3, 65535
    bne t2, t3, fail
    zext.w t2, t0
    addi a0, a0, 1
    li t3, -1
    slli t3, t3, 32
    srli t3, t3, 32
    bne t2, t3, fail

    li t0, 0x0102
    orc.b t2, t0
    addi a0, a0, 1
    li t3, 0xffff
    bne t2, t3, fail
    li t0, 0x11223344
    rev8 t1, t0
    rev8 t2, t1
    addi a0, a0, 1
    bne t2, t0, fail

    li t0, 32
    li t1, 5
    bclr t2, t0, t1
    addi a0, a0, 1
    bne t2, zero, fail
    binv t2, zero, t1
    addi a0, a0, 1
    li t3, 32
    bne t2, t3, fail
    bext t2, t3, t1
    addi a0, a0, 1
    li t3, 1
    bne t2, t3, fail
    bset t2, zero, t1
    addi a0, a0, 1
    li t3, 32
    bne t2, t3, fail
    bclri t2, t3, 5
    addi a0, a0, 1
    bne t2, zero, fail
    binvi t2, zero, 5
    addi a0, a0, 1
    li t3, 32
    bne t2, t3, fail
    bexti t2, t3, 5
    addi a0, a0, 1
    li t3, 1
    bne t2, t3, fail
    bseti t2, zero, 5
    addi a0, a0, 1
    li t3, 32
    bne t2, t3, fail

    li t0, 3
    li t1, 4
    sh1add t2, t0, t1
    addi a0, a0, 1
    li t3, 10
    bne t2, t3, fail
    sh2add t2, t0, t1
    addi a0, a0, 1
    li t3, 16
    bne t2, t3, fail
    sh3add t2, t0, t1
    addi a0, a0, 1
    li t3, 28
    bne t2, t3, fail

    li t0, 1
    li t1, -1
    add.uw t2, t0, t1
    addi a0, a0, 1
    li t3, 1
    slli t3, t3, 32
    bne t2, t3, fail
    li t0, -1
    slli.uw t2, t0, 1
    addi a0, a0, 1
    li t3, -1
    slli t3, t3, 32
    srli t3, t3, 32
    slli t3, t3, 1
    bne t2, t3, fail

    li t0, 7
    li t1, 0
    czero.eqz t2, t0, t1
    addi a0, a0, 1
    bne t2, zero, fail
    czero.nez t2, t0, t1
    addi a0, a0, 1
    bne t2, t0, fail
    li t1, 1
    czero.eqz t2, t0, t1
    addi a0, a0, 1
    bne t2, t0, fail
    czero.nez t2, t0, t1
    addi a0, a0, 1
    bne t2, zero, fail

    li a0, 0
    j exit
fail:
    // a0 already holds the failing check index
exit:
    li a7, 93
    ecall
