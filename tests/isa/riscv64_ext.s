// SPDX-License-Identifier: BSD-3-Clause
// riscv64_ext.s - extended RV64IM + Zicsr + A coverage test.
// Runs on riscv64-linux-myos; exits 0 on success, 1 on the first failed check.
// It is linked without crt (defines _start, uses the exit syscall).

.global _start
_start:
    // ---- I-type ALU / shifts ----
    li t0, 7
    slti t2, t0, 8
    addi a0, a0, 1
    beq t2, zero, fail
    sltiu t2, t0, 8
    addi a0, a0, 1
    beq t2, zero, fail
    li t0, -8
    srai t2, t0, 1
    li t3, -4
    addi a0, a0, 1
    bne t2, t3, fail
    li t1, 3
    slli t2, t1, 4
    li t3, 48
    addi a0, a0, 1
    bne t2, t3, fail
    srli t2, t2, 2
    li t3, 12
    addi a0, a0, 1
    bne t2, t3, fail

    // ---- RV64I 32-bit ops ----
    li t0, -1
    addiw t1, t0, 1
    addi a0, a0, 1
    bne t1, zero, fail
    li t0, -1
    sext.w t1, t0
    li t2, -1
    addi a0, a0, 1
    bne t1, t2, fail
    li t0, -1
    zext.w t1, t0
    li t2, -1
    slli t2, t2, 32
    srli t2, t2, 32
    addi a0, a0, 1
    bne t1, t2, fail
    li t0, -8
    sraiw t1, t0, 1
    li t2, -4
    addi a0, a0, 1
    bne t1, t2, fail
    li t0, 1
    slliw t1, t0, 31
    li t2, -1
    slli t2, t2, 31
    addi a0, a0, 1
    bne t1, t2, fail
    li t0, -8
    srliw t1, t0, 1
    li t2, 2147483644
    addi a0, a0, 1
    bne t1, t2, fail
    li t0, 0
    not t1, t0
    li t2, -1
    addi a0, a0, 1
    bne t1, t2, fail

    // ---- M extension ----
    li t0, -8
    li t1, 3
    mulh t2, t0, t1
    li t3, -1
    addi a0, a0, 1
    bne t2, t3, fail
    mulhsu t2, t0, t1
    addi a0, a0, 1
    bne t2, t3, fail
    mulhu t2, t0, t1
    li t3, 2
    addi a0, a0, 1
    bne t2, t3, fail
    li t0, -7
    li t1, 3
    div t2, t0, t1
    li t3, -2
    addi a0, a0, 1
    bne t2, t3, fail
    rem t2, t0, t1
    li t3, -1
    addi a0, a0, 1
    bne t2, t3, fail
    li t0, 20
    divu t2, t0, t1
    li t3, 6
    addi a0, a0, 1
    bne t2, t3, fail
    remu t2, t0, t1
    li t3, 2
    addi a0, a0, 1
    bne t2, t3, fail
    li t0, 0
    li t1, 0
    div t2, t0, t1
    li t3, -1
    addi a0, a0, 1
    bne t2, t3, fail
    rem t2, t0, t1
    addi a0, a0, 1
    bne t2, zero, fail

    // ---- branches and pseudos ----
    li t0, 5
    li t1, 3
    bgt t0, t1, gt_ok
    j fail
gt_ok:
    ble t1, t0, le_ok
    j fail
le_ok:
    bgtu t0, t1, gtu_ok
    j fail
gtu_ok:
    bleu t1, t0, leu_ok
    j fail
leu_ok:

    // ---- data loads/stores ----
    la t0, vals
    lh t1, 0(t0)
    li t2, -2
    addi a0, a0, 1
    bne t1, t2, fail
    lhu t1, 0(t0)
    li t2, 65534
    addi a0, a0, 1
    bne t1, t2, fail
    lw t1, 4(t0)
    li t2, -3
    addi a0, a0, 1
    bne t1, t2, fail
    lwu t1, 4(t0)
    li t2, -3
    slli t2, t2, 32
    srli t2, t2, 32
    addi a0, a0, 1
    bne t1, t2, fail
    li t1, 4660
    sh t1, 2(t0)
    lh t1, 2(t0)
    li t2, 4660
    addi a0, a0, 1
    bne t1, t2, fail
    li t1, 305419896           // 0x12345678
    sw t1, 8(t0)
    lw t2, 8(t0)
    addi a0, a0, 1
    bne t2, t1, fail
    lwu t2, 8(t0)
    addi a0, a0, 1
    bne t2, t1, fail
    sd t1, 16(t0)
    ld t2, 16(t0)
    addi a0, a0, 1
    bne t1, t2, fail

    // ---- base ALU register forms ----
    li t0, 7
    li t1, 3
    add t2, t0, t1
    addi a0, a0, 1
    li t3, 10
    bne t2, t3, fail
    sub t2, t0, t1
    addi a0, a0, 1
    li t3, 4
    bne t2, t3, fail
    and t2, t0, t1
    addi a0, a0, 1
    li t3, 3
    bne t2, t3, fail
    or t2, t0, t1
    addi a0, a0, 1
    li t3, 7
    bne t2, t3, fail
    xor t2, t0, t1
    addi a0, a0, 1
    li t3, 4
    bne t2, t3, fail
    sll t2, t1, t0
    addi a0, a0, 1
    li t3, 384
    bne t2, t3, fail
    srl t2, t2, t1
    addi a0, a0, 1
    li t3, 48
    bne t2, t3, fail
    slt t2, t1, t0
    addi a0, a0, 1
    li t3, 1
    bne t2, t3, fail
    sltu t2, t0, t1
    addi a0, a0, 1
    bne t2, zero, fail
    mul t2, t0, t1
    addi a0, a0, 1
    li t3, 21
    bne t2, t3, fail
    li t0, 6
    ori t2, t0, 8
    addi a0, a0, 1
    li t3, 14
    bne t2, t3, fail
    andi t2, t0, 4
    addi a0, a0, 1
    li t3, 4
    bne t2, t3, fail
    lui t2, 1
    addi a0, a0, 1
    li t3, 4096
    bne t2, t3, fail

    // explicit branch conditions
    li t0, 5
    li t1, 3
    blt t1, t0, blt_ok
    j fail
blt_ok:
    bge t0, t1, bge_ok
    j fail
bge_ok:
    bltu t1, t0, bltu_ok
    j fail
bltu_ok:
    bgeu t0, t1, bgeu_ok
    j fail
bgeu_ok:

    // ---- Zicsr ----
    li t0, 291
    csrrw t1, 1984, t0
    csrrs t2, 1984, zero
    li t3, 291
    addi a0, a0, 1
    bne t2, t3, fail
    csrrwi t3, 1985, 5
    csrrsi t4, 1985, 2
    li t5, 5
    addi a0, a0, 1
    bne t4, t5, fail
    csrrci t6, 1985, 1
    csrrs s1, 1985, zero
    li t5, 6
    addi a0, a0, 1
    bne s1, t5, fail
    rdcycle s2
    rdtime s3
    rdinstret s4

    // ---- A extension (doubleword) ----
    la t0, atomd
    lr.d t1, (t0)
    li t2, 200
    sc.d t3, t2, (t0)
    addi a0, a0, 1
    bne t3, zero, fail
    ld t4, 0(t0)
    li t5, 200
    addi a0, a0, 1
    bne t4, t5, fail
    amoadd.d t1, t2, (t0)
    li t3, 200
    addi a0, a0, 1
    bne t1, t3, fail
    ld t4, 0(t0)
    li t5, 400
    addi a0, a0, 1
    bne t4, t5, fail
    li t3, 500
    amoswap.d t1, t3, (t0)
    ld t4, 0(t0)
    addi a0, a0, 1
    bne t4, t3, fail
    li t3, 255
    amoand.d t1, t3, (t0)
    ld t4, 0(t0)
    li t5, 244
    addi a0, a0, 1
    bne t4, t5, fail
    li t3, 1
    amoor.d t1, t3, (t0)
    ld t4, 0(t0)
    li t5, 245
    addi a0, a0, 1
    bne t4, t5, fail
    li t3, 255
    amoxor.d t1, t3, (t0)
    ld t4, 0(t0)
    li t5, 10
    addi a0, a0, 1
    bne t4, t5, fail
    li t3, 3
    amomin.d t1, t3, (t0)
    ld t4, 0(t0)
    li t5, 3
    addi a0, a0, 1
    bne t4, t5, fail
    li t3, 9
    amomax.d t1, t3, (t0)
    ld t4, 0(t0)
    li t5, 9
    addi a0, a0, 1
    bne t4, t5, fail
    li t3, -1
    amominu.d t1, t3, (t0)
    ld t4, 0(t0)
    li t5, 9
    addi a0, a0, 1
    bne t4, t5, fail
    li t3, -2
    amomaxu.d t1, t3, (t0)
    ld t4, 0(t0)
    li t5, -2
    addi a0, a0, 1
    bne t4, t5, fail

    // ---- A extension (word) ----
    la t0, atomw
    lr.w t1, (t0)
    li t2, 77
    sc.w t3, t2, (t0)
    addi a0, a0, 1
    bne t3, zero, fail
    lw t4, 0(t0)
    li t5, 77
    addi a0, a0, 1
    bne t4, t5, fail
    li t3, 1
    amoadd.w t1, t3, (t0)
    lw t4, 0(t0)
    li t5, 78
    addi a0, a0, 1
    bne t4, t5, fail

    // ---- calls / jr / auipc / fence ----
    call func
    li t0, 42
    addi a0, a0, 1
    bne a1, t0, fail
    la t0, jr_target
    jr t0
    j fail
jr_target:
    auipc t0, 0
    fence
    fence.i

    tail exit_ok

func:
    li a1, 42
    ret

fail:
    li a7, 93
    ecall
    ebreak

exit_ok:
    li a0, 0
    li a7, 93
    ecall
    ebreak

.data
.align 8
vals:
    .short -2
    .short 0
    .word -3
    .word 0
    .align 8
    .quad 0
.align 8
atomd:
    .quad 100
atomw:
    .word 50
    .word 0
