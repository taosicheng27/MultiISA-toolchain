// SPDX-License-Identifier: BSD-3-Clause
// loongarch64_ext.s - extended LoongArch64 base-integer coverage test.
// Exits with $a0 = $s0 (number of checks reached); 0 = success.
.text
.global _start
_start:
    li.d $s0, 0

    // 64-bit ALU
    li.d $t0, 7
    li.d $t1, 3
    add.d $t2, $t0, $t1
    addi.d $s0, $s0, 1
    li.d $t3, 10
    bne $t2, $t3, fail
    sub.d $t2, $t0, $t1
    addi.d $s0, $s0, 1
    li.d $t3, 4
    bne $t2, $t3, fail
    mul.d $t2, $t0, $t1
    addi.d $s0, $s0, 1
    li.d $t3, 21
    bne $t2, $t3, fail
    div.d $t2, $t0, $t1
    addi.d $s0, $s0, 1
    li.d $t3, 2
    bne $t2, $t3, fail
    mod.d $t2, $t0, $t1
    addi.d $s0, $s0, 1
    li.d $t3, 1
    bne $t2, $t3, fail
    and $t2, $t0, $t1
    addi.d $s0, $s0, 1
    li.d $t3, 3
    bne $t2, $t3, fail
    or $t2, $t0, $t1
    addi.d $s0, $s0, 1
    li.d $t3, 7
    bne $t2, $t3, fail
    xor $t2, $t0, $t1
    addi.d $s0, $s0, 1
    li.d $t3, 4
    bne $t2, $t3, fail
    slt $t2, $t1, $t0
    addi.d $s0, $s0, 1
    li.d $t3, 1
    bne $t2, $t3, fail
    sltu $t2, $t0, $t1
    addi.d $s0, $s0, 1
    bne $t2, zero, fail
    sll.d $t2, $t1, $t0
    addi.d $s0, $s0, 1
    li.d $t3, 384
    bne $t2, $t3, fail
    srl.d $t2, $t2, $t1
    addi.d $s0, $s0, 1
    li.d $t3, 48
    bne $t2, $t3, fail

    // 32-bit ALU
    li.d $t0, 2147483647
    addi.d $t1, zero, 1
    add.w $t2, $t0, $t1
    addi.d $s0, $s0, 1
    li.d $t3, -2147483648
    bne $t2, $t3, fail
    li.d $t0, 20
    li.d $t1, 3
    div.w $t2, $t0, $t1
    addi.d $s0, $s0, 1
    li.d $t3, 6
    bne $t2, $t3, fail
    mod.w $t2, $t0, $t1
    addi.d $s0, $s0, 1
    li.d $t3, 2
    bne $t2, $t3, fail
    mul.w $t2, $t0, $t1
    addi.d $s0, $s0, 1
    li.d $t3, 60
    bne $t2, $t3, fail
    sub.w $t2, $t0, $t1
    addi.d $s0, $s0, 1
    li.d $t3, 17
    bne $t2, $t3, fail
    sll.w $t2, $t1, $t0
    addi.d $s0, $s0, 1
    li.d $t3, 3145728
    bne $t2, $t3, fail
    srl.w $t2, $t2, $t1
    addi.d $s0, $s0, 1
    li.d $t3, 393216
    bne $t2, $t3, fail

    // immediate and pseudo forms
    li.d $t0, 5
    addi.w $t2, $t0, 3
    addi.d $s0, $s0, 1
    li.d $t3, 8
    bne $t2, $t3, fail
    li.d $t0, 6
    ori $t2, $t0, 8
    addi.d $s0, $s0, 1
    li.d $t3, 14
    bne $t2, $t3, fail
    andi $t2, $t0, 4
    addi.d $s0, $s0, 1
    li.d $t3, 4
    bne $t2, $t3, fail
    xori $t2, $t0, 1
    addi.d $s0, $s0, 1
    li.d $t3, 7
    bne $t2, $t3, fail
    lu12i.w $t2, 1
    addi.d $s0, $s0, 1
    li.d $t3, 4096
    bne $t2, $t3, fail
    li.d $t0, 5
    neg $t2, $t0
    addi.d $s0, $s0, 1
    li.d $t3, -5
    bne $t2, $t3, fail
    nop

    // explicit branches
    li.d $t0, 5
    li.d $t1, 3
    beq $t0, $t0, beq_ok
    j fail
beq_ok:
    blt $t1, $t0, blt_ok
    j fail
blt_ok:
    bge $t0, $t1, bge_ok
    j fail
bge_ok:
    bltu $t1, $t0, bltu_ok
    j fail
bltu_ok:
    bgeu $t0, $t1, bgeu_ok
    j fail
bgeu_ok:
    b pg_ok
    j fail
pg_ok:

    // loads / stores
    la $t0, data
    ld.b $t2, $t0, 0
    addi.d $s0, $s0, 1
    li.d $t3, -2
    bne $t2, $t3, fail
    ld.bu $t2, $t0, 0
    addi.d $s0, $s0, 1
    li.d $t3, 254
    bne $t2, $t3, fail
    ld.w $t2, $t0, 4
    addi.d $s0, $s0, 1
    li.d $t3, -3
    bne $t2, $t3, fail
    li.d $t3, 52
    st.b $t3, $t0, 1
    ld.bu $t2, $t0, 1
    addi.d $s0, $s0, 1
    bne $t2, $t3, fail
    li.d $t3, 305419896
    st.d $t3, $t0, 8
    ld.d $t2, $t0, 8
    addi.d $s0, $s0, 1
    bne $t2, $t3, fail

    // extended loads/stores and width ops
    addi.d sp, sp, -64
    li.d $t0, 0x123456789abc
    st.d $t0, sp, 0
    ld.h $t2, sp, 0
    addi.d $s0, $s0, 1
    li.d $t3, 0x9abc
    slli.d $t3, $t3, 48
    srai.d $t3, $t3, 48
    bne $t2, $t3, fail
    ld.hu $t2, sp, 0
    addi.d $s0, $s0, 1
    li.d $t3, 0x9abc
    bne $t2, $t3, fail
    ld.wu $t2, sp, 0
    addi.d $s0, $s0, 1
    li.d $t3, 0x56789abc
    bne $t2, $t3, fail
    ld.w $t2, sp, 0
    addi.d $s0, $s0, 1
    li.d $t3, 0x56789abc
    slli.d $t3, $t3, 32
    srai.d $t3, $t3, 32
    bne $t2, $t3, fail
    li.d $t1, 0x0000beef
    st.h $t1, sp, 8
    ld.hu $t2, sp, 8
    addi.d $s0, $s0, 1
    li.d $t3, 0xbeef
    bne $t2, $t3, fail
    li.d $t1, 0x89abcdef
    st.w $t1, sp, 12
    ld.wu $t2, sp, 12
    addi.d $s0, $s0, 1
    li.d $t3, 0x89abcdef
    bne $t2, $t3, fail
    addi.d sp, sp, 64

    // 32-bit shifts and unsigned division
    li.d $t0, -16
    li.d $t1, 2
    sra.w $t2, $t0, $t1
    addi.d $s0, $s0, 1
    li.d $t3, -4
    bne $t2, $t3, fail
    slli.w $t2, $t0, 2
    addi.d $s0, $s0, 1
    li.d $t3, -64
    bne $t2, $t3, fail
    srli.w $t2, $t0, 28
    addi.d $s0, $s0, 1
    li.d $t3, 15
    bne $t2, $t3, fail
    srai.w $t2, $t0, 2
    addi.d $s0, $s0, 1
    li.d $t3, -4
    bne $t2, $t3, fail
    li.d $t0, 0xffffffff
    li.d $t1, 2
    div.wu $t2, $t0, $t1
    addi.d $s0, $s0, 1
    li.d $t3, 0x7fffffff
    bne $t2, $t3, fail
    li.d $t1, 10
    mod.wu $t2, $t0, $t1
    addi.d $s0, $s0, 1
    li.d $t3, 5
    bne $t2, $t3, fail

    // high multiply and sign extension
    li.d $t0, 0x40000000
    li.d $t1, 4
    mulh.w $t2, $t0, $t1
    addi.d $s0, $s0, 1
    li.d $t3, 1
    bne $t2, $t3, fail
    mulh.wu $t2, $t0, $t1
    addi.d $s0, $s0, 1
    bne $t2, $t3, fail
    li.d $t0, 0x4000000000000000
    li.d $t1, 4
    mulh.d $t2, $t0, $t1
    addi.d $s0, $s0, 1
    bne $t2, $t3, fail
    mulh.du $t2, $t0, $t1
    addi.d $s0, $s0, 1
    bne $t2, $t3, fail
    li.d $t0, 0x180
    ext.w.b $t2, $t0
    addi.d $s0, $s0, 1
    li.d $t3, -128
    bne $t2, $t3, fail
    li.d $t0, 0x18000
    ext.w.h $t2, $t0
    addi.d $s0, $s0, 1
    li.d $t3, -32768
    bne $t2, $t3, fail

    // branch pseudos
    li.d $t0, 5
    li.d $t1, 3
    bgt $t0, $t1, gt_ok
    j fail
gt_ok:
    ble $t1, $t0, le_ok
    j fail
le_ok:
    bgtu $t0, $t1, gtu_ok
    j fail
gtu_ok:
    bleu $t1, $t0, leu_ok
    j fail
leu_ok:
    li.d $t2, 0
    beqz $t2, beqz_ok
    j fail
beqz_ok:
    bnez $t0, bnez_ok
    j fail
bnez_ok:

    // call / ret / j
    bl func
    addi.d $s0, $s0, 1
    li.d $t3, 42
    bne $a1, $t3, fail
    j after_j
    j fail
after_j:
    break

fail:
    move $a0, $s0
    li.d $a7, 93
    syscall 0

ok:
    li.d $a0, 0
    li.d $a7, 93
    syscall 0
    break

func:
    li.d $a1, 42
    ret

.data
.align 8
data:
    .byte 254
    .byte 0
    .align 4
    .word -3
    .align 8
    .quad 0
