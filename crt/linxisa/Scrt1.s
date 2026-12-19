// SPDX-License-Identifier: BSD-3-Clause
// Scrt1.s - process entry for LinxISA v0.58 static executables.
// Initial stack: [argc][argv...][NULL][envp...].
// _start marshals argc/argv/envp and calls __libc_start_main, which runs
// _init(), main(), _fini() from libmyc.  envp is published as __environ.
.text
.global _start
_start:
    ldi.u [sp, 0], ->a0         // argc
    addi sp, 8, ->a1            // argv
    slli a0, 3, ->a2
    add a1, a2, ->a2
    addi a2, 8, ->a2            // envp = argv + argc*8 + 8
    subi sp, 8, ->sp
    sdi.u a0, [sp, 0]
    subi sp, 8, ->sp
    sdi.u a1, [sp, 0]
    subi sp, 8, ->sp
    sdi.u a2, [sp, 0]
    jal ra, __libc_start_main
    addi sp, 24, ->sp
    subi sp, 8, ->sp
    sdi.u a0, [sp, 0]
    jal ra, my_exit
    li a0, 127
    li a7, 93
    acrc 1
