// SPDX-License-Identifier: BSD-3-Clause
// Scrt1.s - process entry for riscv64 static executables (glibc style).
// Initial stack: [argc][argv...][NULL][envp...].
// _start marshals argc/argv/envp and calls __libc_start_main, which runs
// _init(), main(), _fini() from libmyc.  envp is published as __environ.
.text
.global _start
_start:
    ld a0, 0(sp)                // argc
    addi a1, sp, 8              // argv
    slli a2, a0, 3
    add a2, a1, a2
    addi a2, a2, 8              // envp = argv + argc*8 + 8
    addi sp, sp, -8
    sd a0, 0(sp)
    addi sp, sp, -8
    sd a1, 0(sp)
    addi sp, sp, -8
    sd a2, 0(sp)
    jal ra, __libc_start_main
    addi sp, sp, 24
    addi sp, sp, -8
    sd a0, 0(sp)
    jal ra, my_exit
    li a0, 127
    li a7, 93
    ecall
