// SPDX-License-Identifier: BSD-3-Clause
// runtime.s - minimal libmyc for the loongarch64 simulator.
.text

.global my_exit
my_exit:
    ld.d $a0, sp, 0
    li.d $a7, 93
    syscall 0

.global puts
puts:
    addi.d sp, sp, -16
    st.d ra, sp, 8
    st.d fp, sp, 0
    addi.d fp, sp, 16
    addi.d sp, sp, -16
    ld.d $t0, fp, 0
    st.d $t0, fp, -24
    move $t1, $t0
.Lputs_loop:
    ld.b $t2, $t1, 0
    beq $t2, zero, .Lputs_done
    addi.d $t1, $t1, 1
    b .Lputs_loop
.Lputs_done:
    sub.d $a2, $t1, $t0
    ld.d $a1, fp, -24
    li.d $a0, 1
    li.d $a7, 64
    syscall 0
    la $a1, nl
    li.d $a2, 1
    li.d $a0, 1
    li.d $a7, 64
    syscall 0
    li.d $a0, 0
    addi.d sp, fp, -16
    ld.d ra, sp, 8
    ld.d fp, sp, 0
    addi.d sp, sp, 16
    ret

.global putchar
putchar:
    addi.d sp, sp, -16
    st.d ra, sp, 8
    st.d fp, sp, 0
    addi.d fp, sp, 16
    addi.d sp, sp, -16
    ld.d $t0, fp, 0
    st.b $t0, fp, -24
    addi.d $a1, fp, -24
    li.d $a0, 1
    li.d $a2, 1
    li.d $a7, 64
    syscall 0
    li.d $a0, 0
    addi.d sp, fp, -16
    ld.d ra, sp, 8
    ld.d fp, sp, 0
    addi.d sp, sp, 16
    ret

.global strlen
strlen:
    ld.d $a0, sp, 0
    move $a1, $a0
.Lstrlen_loop:
    ld.b $a2, $a1, 0
    beq $a2, zero, .Lstrlen_done
    addi.d $a1, $a1, 1
    b .Lstrlen_loop
.Lstrlen_done:
    sub.d $a0, $a1, $a0
    ret

.global my_write
my_write:
    addi.d sp, sp, -16
    st.d ra, sp, 8
    st.d fp, sp, 0
    addi.d fp, sp, 16
    ld.d $a0, fp, 16
    ld.d $a1, fp, 8
    ld.d $a2, fp, 0
    li.d $a7, 64
    syscall 0
    addi.d sp, fp, -16
    ld.d ra, sp, 8
    ld.d fp, sp, 0
    addi.d sp, sp, 16
    ret

.rodata
nl:
    .byte 10,0

.text

.global my_read
my_read:
    addi.d sp, sp, -16
    st.d ra, sp, 8
    st.d fp, sp, 0
    addi.d fp, sp, 16
    ld.d $a0, fp, 16
    ld.d $a1, fp, 8
    ld.d $a2, fp, 0
    li.d $a7, 63
    syscall 0
    addi.d sp, fp, -16
    ld.d ra, sp, 8
    ld.d fp, sp, 0
    addi.d sp, sp, 16
    ret

.global my_open
my_open:
    addi.d sp, sp, -16
    st.d ra, sp, 8
    st.d fp, sp, 0
    addi.d fp, sp, 16
    ld.d $a1, fp, 16
    ld.d $a2, fp, 8
    ld.d $a3, fp, 0
    li.d $a0, -100
    li.d $a7, 56
    syscall 0
    addi.d sp, fp, -16
    ld.d ra, sp, 8
    ld.d fp, sp, 0
    addi.d sp, sp, 16
    ret

.global my_close
my_close:
    addi.d sp, sp, -16
    st.d ra, sp, 8
    st.d fp, sp, 0
    addi.d fp, sp, 16
    ld.d $a0, fp, 0
    li.d $a7, 57
    syscall 0
    addi.d sp, fp, -16
    ld.d ra, sp, 8
    ld.d fp, sp, 0
    addi.d sp, sp, 16
    ret

.global my_lseek
my_lseek:
    addi.d sp, sp, -16
    st.d ra, sp, 8
    st.d fp, sp, 0
    addi.d fp, sp, 16
    ld.d $a0, fp, 16
    ld.d $a1, fp, 8
    ld.d $a2, fp, 0
    li.d $a7, 62
    syscall 0
    addi.d sp, fp, -16
    ld.d ra, sp, 8
    ld.d fp, sp, 0
    addi.d sp, sp, 16
    ret

.global my_brk
my_brk:
    addi.d sp, sp, -16
    st.d ra, sp, 8
    st.d fp, sp, 0
    addi.d fp, sp, 16
    ld.d $a0, fp, 0
    li.d $a7, 214
    syscall 0
    addi.d sp, fp, -16
    ld.d ra, sp, 8
    ld.d fp, sp, 0
    addi.d sp, sp, 16
    ret

.global my_fstat
my_fstat:
    addi.d sp, sp, -16
    st.d ra, sp, 8
    st.d fp, sp, 0
    addi.d fp, sp, 16
    ld.d $a0, fp, 8
    ld.d $a1, fp, 0
    li.d $a7, 80
    syscall 0
    addi.d sp, fp, -16
    ld.d ra, sp, 8
    ld.d fp, sp, 0
    addi.d sp, sp, 16
    ret

.global my_mmap
my_mmap:
    addi.d sp, sp, -16
    st.d ra, sp, 8
    st.d fp, sp, 0
    addi.d fp, sp, 16
    ld.d $a0, fp, 40
    ld.d $a1, fp, 32
    ld.d $a2, fp, 24
    ld.d $a3, fp, 16
    ld.d $a4, fp, 8
    ld.d $a5, fp, 0
    li.d $a7, 222
    syscall 0
    addi.d sp, fp, -16
    ld.d ra, sp, 8
    ld.d fp, sp, 0
    addi.d sp, sp, 16
    ret

.global my_munmap
my_munmap:
    addi.d sp, sp, -16
    st.d ra, sp, 8
    st.d fp, sp, 0
    addi.d fp, sp, 16
    ld.d $a0, fp, 8
    ld.d $a1, fp, 0
    li.d $a7, 215
    syscall 0
    addi.d sp, fp, -16
    ld.d ra, sp, 8
    ld.d fp, sp, 0
    addi.d sp, sp, 16
    ret
