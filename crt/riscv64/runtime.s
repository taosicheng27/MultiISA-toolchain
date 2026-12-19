// SPDX-License-Identifier: BSD-3-Clause
// runtime.s - minimal libmyc for the riscv64 simulator.
.text

.global my_exit
my_exit:
    ld a0, 0(sp)
    li a7, 93
    ecall

.global puts
puts:
    addi sp, sp, -16
    sd ra, 8(sp)
    sd s0, 0(sp)
    addi s0, sp, 16
    addi sp, sp, -16
    ld t0, 0(s0)
    sd t0, -24(s0)
    mv t1, t0
.Lputs_loop:
    lb t2, 0(t1)
    beq t2, zero, .Lputs_done
    addi t1, t1, 1
    j .Lputs_loop
.Lputs_done:
    sub a2, t1, t0
    ld a1, -24(s0)
    li a0, 1
    li a7, 64
    ecall
    la a1, nl
    li a2, 1
    li a0, 1
    li a7, 64
    ecall
    li a0, 0
    addi sp, s0, -16
    ld ra, 8(sp)
    ld s0, 0(sp)
    addi sp, sp, 16
    ret

.global putchar
putchar:
    addi sp, sp, -16
    sd ra, 8(sp)
    sd s0, 0(sp)
    addi s0, sp, 16
    addi sp, sp, -16
    ld t0, 0(s0)
    sb t0, -24(s0)
    addi a1, s0, -24
    li a0, 1
    li a2, 1
    li a7, 64
    ecall
    li a0, 0
    addi sp, s0, -16
    ld ra, 8(sp)
    ld s0, 0(sp)
    addi sp, sp, 16
    ret

.global strlen
strlen:
    ld a0, 0(sp)
    mv a1, a0
.Lstrlen_loop:
    lb a2, 0(a1)
    beq a2, zero, .Lstrlen_done
    addi a1, a1, 1
    j .Lstrlen_loop
.Lstrlen_done:
    sub a0, a1, a0
    ret

.global my_write
my_write:
    addi sp, sp, -16
    sd ra, 8(sp)
    sd s0, 0(sp)
    addi s0, sp, 16
    ld a0, 16(s0)
    ld a1, 8(s0)
    ld a2, 0(s0)
    li a7, 64
    ecall
    addi sp, s0, -16
    ld ra, 8(sp)
    ld s0, 0(sp)
    addi sp, sp, 16
    ret

.rodata
nl:
    .byte 10,0

.text

.global my_read
my_read:
    addi sp, sp, -16
    sd ra, 8(sp)
    sd s0, 0(sp)
    addi s0, sp, 16
    ld a0, 16(s0)
    ld a1, 8(s0)
    ld a2, 0(s0)
    li a7, 63
    ecall
    addi sp, s0, -16
    ld ra, 8(sp)
    ld s0, 0(sp)
    addi sp, sp, 16
    ret

.global my_open
my_open:
    addi sp, sp, -16
    sd ra, 8(sp)
    sd s0, 0(sp)
    addi s0, sp, 16
    ld a1, 16(s0)
    ld a2, 8(s0)
    ld a3, 0(s0)
    li a0, -100
    li a7, 56
    ecall
    addi sp, s0, -16
    ld ra, 8(sp)
    ld s0, 0(sp)
    addi sp, sp, 16
    ret

.global my_close
my_close:
    addi sp, sp, -16
    sd ra, 8(sp)
    sd s0, 0(sp)
    addi s0, sp, 16
    ld a0, 0(s0)
    li a7, 57
    ecall
    addi sp, s0, -16
    ld ra, 8(sp)
    ld s0, 0(sp)
    addi sp, sp, 16
    ret

.global my_lseek
my_lseek:
    addi sp, sp, -16
    sd ra, 8(sp)
    sd s0, 0(sp)
    addi s0, sp, 16
    ld a0, 16(s0)
    ld a1, 8(s0)
    ld a2, 0(s0)
    li a7, 62
    ecall
    addi sp, s0, -16
    ld ra, 8(sp)
    ld s0, 0(sp)
    addi sp, sp, 16
    ret

.global my_brk
my_brk:
    addi sp, sp, -16
    sd ra, 8(sp)
    sd s0, 0(sp)
    addi s0, sp, 16
    ld a0, 0(s0)
    li a7, 214
    ecall
    addi sp, s0, -16
    ld ra, 8(sp)
    ld s0, 0(sp)
    addi sp, sp, 16
    ret

.global my_fstat
my_fstat:
    addi sp, sp, -16
    sd ra, 8(sp)
    sd s0, 0(sp)
    addi s0, sp, 16
    ld a0, 8(s0)
    ld a1, 0(s0)
    li a7, 80
    ecall
    addi sp, s0, -16
    ld ra, 8(sp)
    ld s0, 0(sp)
    addi sp, sp, 16
    ret

.global my_mmap
my_mmap:
    addi sp, sp, -16
    sd ra, 8(sp)
    sd s0, 0(sp)
    addi s0, sp, 16
    ld a0, 40(s0)
    ld a1, 32(s0)
    ld a2, 24(s0)
    ld a3, 16(s0)
    ld a4, 8(s0)
    ld a5, 0(s0)
    li a7, 222
    ecall
    addi sp, s0, -16
    ld ra, 8(sp)
    ld s0, 0(sp)
    addi sp, sp, 16
    ret

.global my_munmap
my_munmap:
    addi sp, sp, -16
    sd ra, 8(sp)
    sd s0, 0(sp)
    addi s0, sp, 16
    ld a0, 8(s0)
    ld a1, 0(s0)
    li a7, 215
    ecall
    addi sp, s0, -16
    ld ra, 8(sp)
    ld s0, 0(sp)
    addi sp, sp, 16
    ret
