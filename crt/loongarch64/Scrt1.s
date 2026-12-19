// SPDX-License-Identifier: BSD-3-Clause
// Scrt1.s - process entry for loongarch64 static executables (glibc style).
// Initial stack: [argc][argv...][NULL][envp...].
// _start marshals argc/argv/envp and calls __libc_start_main, which runs
// _init(), main(), _fini() from libmyc.  envp is published as __environ.
.text
.global _start
_start:
    ld.d $a0, sp, 0             // argc
    addi.d $a1, sp, 8           // argv
    slli.d $a2, $a0, 3
    add.d $a2, $a1, $a2
    addi.d $a2, $a2, 8          // envp = argv + argc*8 + 8
    addi.d sp, sp, -8
    st.d $a0, sp, 0
    addi.d sp, sp, -8
    st.d $a1, sp, 0
    addi.d sp, sp, -8
    st.d $a2, sp, 0
    bl __libc_start_main
    addi.d sp, sp, 24
    addi.d sp, sp, -8
    st.d $a0, sp, 0
    bl my_exit
    li.d $a0, 127
    li.d $a7, 93
    syscall 0
