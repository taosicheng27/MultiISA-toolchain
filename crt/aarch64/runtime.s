// SPDX-License-Identifier: BSD-3-Clause
// runtime.s - minimal libmyc for the aarch64 simulator.
.text

.global my_exit
my_exit:
    ldr x0, [sp, #0]
    mov x8, #93
    svc #0

.global puts
puts:
    sub sp, sp, #16
    stp x29, x30, [sp, #0]
    mov x29, sp
    sub sp, sp, #16
    ldr x9, [x29, #16]
    sub x11, x29, #8
    str x9, [x11, #0]
    add x10, x9, #0
.Lputs_loop:
    ldrsb x11, [x10, #0]
    cbz x11, .Lputs_done
    add x10, x10, #1
    b .Lputs_loop
.Lputs_done:
    sub x10, x10, x9
    mov x0, #1
    sub x11, x29, #8
    ldr x1, [x11, #0]
    add x2, x10, #0
    mov x8, #64
    svc #0
    mov x0, #1
    mov x1, nl
    mov x2, #1
    mov x8, #64
    svc #0
    mov x0, #0
    mov sp, x29
    ldp x29, x30, [sp, #0]
    add sp, sp, #16
    ret

.global putchar
putchar:
    sub sp, sp, #16
    stp x29, x30, [sp, #0]
    mov x29, sp
    sub sp, sp, #16
    ldr x9, [x29, #16]
    sub x11, x29, #8
    strb w9, [x11, #0]
    mov x0, #1
    add x1, x11, #0
    mov x2, #1
    mov x8, #64
    svc #0
    mov x0, #0
    mov sp, x29
    ldp x29, x30, [sp, #0]
    add sp, sp, #16
    ret

.global strlen
strlen:
    ldr x0, [sp, #0]
    add x1, x0, #0
.Lstrlen_loop:
    ldrsb x2, [x1, #0]
    cbz x2, .Lstrlen_done
    add x1, x1, #1
    b .Lstrlen_loop
.Lstrlen_done:
    sub x0, x1, x0
    ret

.global my_write
my_write:
    sub sp, sp, #16
    stp x29, x30, [sp, #0]
    mov x29, sp
    ldr x0, [x29, #32]
    ldr x1, [x29, #24]
    ldr x2, [x29, #16]
    mov x8, #64
    svc #0
    mov sp, x29
    ldp x29, x30, [sp, #0]
    add sp, sp, #16
    ret

.rodata
nl:
    .byte 10,0

.text

.global my_read
my_read:
    sub sp, sp, #16
    stp x29, x30, [sp, #0]
    mov x29, sp
    ldr x0, [x29, #32]
    ldr x1, [x29, #24]
    ldr x2, [x29, #16]
    mov x8, #63
    svc #0
    ldp x29, x30, [sp, #0]
    add sp, sp, #16
    ret

.global my_open
my_open:
    sub sp, sp, #16
    stp x29, x30, [sp, #0]
    mov x29, sp
    ldr x1, [x29, #32]
    ldr x2, [x29, #24]
    ldr x3, [x29, #16]
    mov x0, #-100
    mov x8, #56
    svc #0
    ldp x29, x30, [sp, #0]
    add sp, sp, #16
    ret

.global my_close
my_close:
    sub sp, sp, #16
    stp x29, x30, [sp, #0]
    mov x29, sp
    ldr x0, [x29, #16]
    mov x8, #57
    svc #0
    ldp x29, x30, [sp, #0]
    add sp, sp, #16
    ret

.global my_lseek
my_lseek:
    sub sp, sp, #16
    stp x29, x30, [sp, #0]
    mov x29, sp
    ldr x0, [x29, #32]
    ldr x1, [x29, #24]
    ldr x2, [x29, #16]
    mov x8, #62
    svc #0
    ldp x29, x30, [sp, #0]
    add sp, sp, #16
    ret

.global my_brk
my_brk:
    sub sp, sp, #16
    stp x29, x30, [sp, #0]
    mov x29, sp
    ldr x0, [x29, #16]
    mov x8, #214
    svc #0
    ldp x29, x30, [sp, #0]
    add sp, sp, #16
    ret

.global my_fstat
my_fstat:
    sub sp, sp, #16
    stp x29, x30, [sp, #0]
    mov x29, sp
    ldr x0, [x29, #24]
    ldr x1, [x29, #16]
    mov x8, #80
    svc #0
    ldp x29, x30, [sp, #0]
    add sp, sp, #16
    ret

.global my_mmap
my_mmap:
    sub sp, sp, #16
    stp x29, x30, [sp, #0]
    mov x29, sp
    ldr x0, [x29, #56]
    ldr x1, [x29, #48]
    ldr x2, [x29, #40]
    ldr x3, [x29, #32]
    ldr x4, [x29, #24]
    ldr x5, [x29, #16]
    mov x8, #222
    svc #0
    ldp x29, x30, [sp, #0]
    add sp, sp, #16
    ret

.global my_munmap
my_munmap:
    sub sp, sp, #16
    stp x29, x30, [sp, #0]
    mov x29, sp
    ldr x0, [x29, #24]
    ldr x1, [x29, #16]
    mov x8, #215
    svc #0
    ldp x29, x30, [sp, #0]
    add sp, sp, #16
    ret
