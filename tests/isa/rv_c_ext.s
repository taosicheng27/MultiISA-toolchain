// SPDX-License-Identifier: BSD-3-Clause
// rv_c_ext.s - RISC-V C (compressed) integer extension coverage test.
// Runs on riscv64-linux-myos.
.text
.global _start
_start:
    c.li s0, 0
    c.nop

    // immediate forms
    c.li a1, 1
    c.addi a1, 2
    c.addi s0, 1
    li t0, 3
    bne a1, t0, fail
    c.li a1, 1
    c.addiw a1, 2
    c.addi s0, 1
    bne a1, t0, fail
    c.lui a1, 1
    c.addi s0, 1
    li t0, 4096
    bne a1, t0, fail

    // stack adjustments
    c.addi16sp sp, -16
    c.addi16sp sp, 16
    c.addi4spn a1, sp, 16
    c.addi s0, 1
    addi t0, sp, 16
    bne a1, t0, fail

    // shifts and logic
    c.li a1, 8
    c.srli a1, 2
    c.addi s0, 1
    li t0, 2
    bne a1, t0, fail
    c.li a1, -8
    c.srai a1, 1
    c.addi s0, 1
    li t0, -4
    bne a1, t0, fail
    c.li a1, 6
    c.andi a1, 4
    c.addi s0, 1
    li t0, 4
    bne a1, t0, fail
    c.li a1, 3
    c.slli a1, 4
    c.addi s0, 1
    li t0, 48
    bne a1, t0, fail

    // register-register forms
    c.li a0, 7
    c.li a1, 3
    c.sub a0, a1
    c.addi s0, 1
    li t0, 4
    bne a0, t0, fail
    c.li a0, 7
    c.xor a0, a1
    c.addi s0, 1
    li t0, 4
    bne a0, t0, fail
    c.li a0, 7
    c.or a0, a1
    c.addi s0, 1
    li t0, 7
    bne a0, t0, fail
    c.li a0, 7
    c.and a0, a1
    c.addi s0, 1
    li t0, 3
    bne a0, t0, fail
    c.li a0, 7
    c.subw a0, a1
    c.addi s0, 1
    li t0, 4
    bne a0, t0, fail
    c.li a0, 7
    c.addw a0, a1
    c.addi s0, 1
    li t0, 10
    bne a0, t0, fail

    // memory forms
    la a0, data
    c.li a1, 5
    c.sw a1, 0(a0)
    c.lw a2, 0(a0)
    c.addi s0, 1
    bne a2, a1, fail
    c.li a1, 6
    c.sd a1, 8(a0)
    c.ld a2, 8(a0)
    c.addi s0, 1
    bne a2, a1, fail
    c.li a1, 7
    c.swsp a1, 0(sp)
    c.lwsp a2, 0(sp)
    c.addi s0, 1
    bne a2, a1, fail
    c.li a1, 8
    c.sdsp a1, 8(sp)
    c.ldsp a2, 8(sp)
    c.addi s0, 1
    bne a2, a1, fail

    // C branches and jumps
    c.li a1, 0
    c.bnez a1, fail
    c.beqz a1, beqz_ok
    c.j fail
beqz_ok:
    c.li a1, 1
    c.beqz a1, fail
    c.bnez a1, bnez_ok
    c.j fail
bnez_ok:
    c.j j_ok
    c.j fail
j_ok:

    // c.mv / c.add / c.jr / c.jalr
    c.li a1, 11
    c.mv a2, a1
    c.addi s0, 1
    bne a2, a1, fail
    c.li a3, 4
    c.add a2, a3
    c.addi s0, 1
    li t0, 15
    bne a2, t0, fail
    la t0, c_func
    c.jalr t0
    c.addi s0, 1
    li t0, 42
    bne a1, t0, fail
    c.j after_c_func
c_func:
    c.li a1, 21
    c.add a1, a1
    c.jr ra
after_c_func:

    c.j exit_ok

fail:
    mv a0, s0
    li a7, 93
    ecall
    c.ebreak

exit_ok:
    c.li a0, 0
    li a7, 93
    ecall
    c.ebreak

.data
.align 8
data:
    .quad 0
    .quad 0
