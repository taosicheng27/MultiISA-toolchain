// SPDX-License-Identifier: BSD-3-Clause
// runtime.s - minimal libmyc runtime for LinxISA v0.58 scalar profile.
// Register names follow registers/gpr_reg5.json (zero/sp/a0-a7/ra/s0-s8).
.text

.global my_exit
my_exit:
    ldi.u [sp, 0], ->a0
    li a7, 93
    acrc 1
    ebreak 0

.global puts
puts:
    subi sp, 16, ->sp
    sdi.u ra, [sp, 8]
    sdi.u s0, [sp, 0]
    addi sp, 16, ->s0
    subi sp, 16, ->sp
    ldi.u [s0, 0], ->x0
    sdi.u x0, [s0, -24]
    addi x0, 0, ->x1
.Lputs_loop:
    lbui [x1, 0], ->x2
    beq x2, zero, .Lputs_done
    addi x1, 1, ->x1
    j .Lputs_loop
.Lputs_done:
    sub x1, x0, ->a2
    ldi.u [s0, -24], ->a1
    li a0, 1
    li a7, 64
    acrc 1
    la a1, nl
    li a2, 1
    li a0, 1
    li a7, 64
    acrc 1
    li a0, 0
    subi s0, 16, ->sp
    ldi.u [sp, 8], ->ra
    ldi.u [sp, 0], ->s0
    addi sp, 16, ->sp
    ret

.global putchar
putchar:
    subi sp, 16, ->sp
    sdi.u ra, [sp, 8]
    sdi.u s0, [sp, 0]
    addi sp, 16, ->s0
    subi sp, 16, ->sp
    ldi.u [s0, 0], ->x0
    sbi x0, [s0, -24]
    subi s0, 24, ->a1
    li a0, 1
    li a2, 1
    li a7, 64
    acrc 1
    li a0, 0
    subi s0, 16, ->sp
    ldi.u [sp, 8], ->ra
    ldi.u [sp, 0], ->s0
    addi sp, 16, ->sp
    ret

.global strlen
strlen:
    ldi.u [sp, 0], ->a0
    addi a0, 0, ->a1
.Lstrlen_loop:
    lbui [a1, 0], ->a2
    beq a2, zero, .Lstrlen_done
    addi a1, 1, ->a1
    j .Lstrlen_loop
.Lstrlen_done:
    sub a1, a0, ->a0
    ret

.global my_write
my_write:
    subi sp, 16, ->sp
    sdi.u ra, [sp, 8]
    sdi.u s0, [sp, 0]
    addi sp, 16, ->s0
    ldi.u [s0, 16], ->a0
    ldi.u [s0, 8], ->a1
    ldi.u [s0, 0], ->a2
    li a7, 64
    acrc 1
    subi s0, 16, ->sp
    ldi.u [sp, 8], ->ra
    ldi.u [sp, 0], ->s0
    addi sp, 16, ->sp
    ret

.rodata
nl:
    .byte 10,0

.text

.global my_read
my_read:
    subi sp, 16, ->sp
    sdi.u ra, [sp, 8]
    sdi.u s0, [sp, 0]
    addi sp, 16, ->s0
    ldi.u [s0, 16], ->a0
    ldi.u [s0, 8], ->a1
    ldi.u [s0, 0], ->a2
    li a7, 63
    acrc 1
    subi s0, 16, ->sp
    ldi.u [sp, 8], ->ra
    ldi.u [sp, 0], ->s0
    addi sp, 16, ->sp
    ret

.global my_open
my_open:
    subi sp, 16, ->sp
    sdi.u ra, [sp, 8]
    sdi.u s0, [sp, 0]
    addi sp, 16, ->s0
    ldi.u [s0, 16], ->a1
    ldi.u [s0, 8], ->a2
    ldi.u [s0, 0], ->a3
    li a0, -100
    li a7, 56
    acrc 1
    subi s0, 16, ->sp
    ldi.u [sp, 8], ->ra
    ldi.u [sp, 0], ->s0
    addi sp, 16, ->sp
    ret

.global my_close
my_close:
    subi sp, 16, ->sp
    sdi.u ra, [sp, 8]
    sdi.u s0, [sp, 0]
    addi sp, 16, ->s0
    ldi.u [s0, 0], ->a0
    li a7, 57
    acrc 1
    subi s0, 16, ->sp
    ldi.u [sp, 8], ->ra
    ldi.u [sp, 0], ->s0
    addi sp, 16, ->sp
    ret

.global my_lseek
my_lseek:
    subi sp, 16, ->sp
    sdi.u ra, [sp, 8]
    sdi.u s0, [sp, 0]
    addi sp, 16, ->s0
    ldi.u [s0, 16], ->a0
    ldi.u [s0, 8], ->a1
    ldi.u [s0, 0], ->a2
    li a7, 62
    acrc 1
    subi s0, 16, ->sp
    ldi.u [sp, 8], ->ra
    ldi.u [sp, 0], ->s0
    addi sp, 16, ->sp
    ret

.global my_brk
my_brk:
    subi sp, 16, ->sp
    sdi.u ra, [sp, 8]
    sdi.u s0, [sp, 0]
    addi sp, 16, ->s0
    ldi.u [s0, 0], ->a0
    li a7, 214
    acrc 1
    subi s0, 16, ->sp
    ldi.u [sp, 8], ->ra
    ldi.u [sp, 0], ->s0
    addi sp, 16, ->sp
    ret

.global my_fstat
my_fstat:
    subi sp, 16, ->sp
    sdi.u ra, [sp, 8]
    sdi.u s0, [sp, 0]
    addi sp, 16, ->s0
    ldi.u [s0, 8], ->a0
    ldi.u [s0, 0], ->a1
    li a7, 80
    acrc 1
    subi s0, 16, ->sp
    ldi.u [sp, 8], ->ra
    ldi.u [sp, 0], ->s0
    addi sp, 16, ->sp
    ret

.global my_mmap
my_mmap:
    subi sp, 16, ->sp
    sdi.u ra, [sp, 8]
    sdi.u s0, [sp, 0]
    addi sp, 16, ->s0
    ldi.u [s0, 40], ->a0
    ldi.u [s0, 32], ->a1
    ldi.u [s0, 24], ->a2
    ldi.u [s0, 16], ->a3
    ldi.u [s0, 8], ->a4
    ldi.u [s0, 0], ->a5
    li a7, 222
    acrc 1
    subi s0, 16, ->sp
    ldi.u [sp, 8], ->ra
    ldi.u [sp, 0], ->s0
    addi sp, 16, ->sp
    ret

.global my_munmap
my_munmap:
    subi sp, 16, ->sp
    sdi.u ra, [sp, 8]
    sdi.u s0, [sp, 0]
    addi sp, 16, ->s0
    ldi.u [s0, 8], ->a0
    ldi.u [s0, 0], ->a1
    li a7, 215
    acrc 1
    subi s0, 16, ->sp
    ldi.u [sp, 8], ->ra
    ldi.u [sp, 0], ->s0
    addi sp, 16, ->sp
    ret
