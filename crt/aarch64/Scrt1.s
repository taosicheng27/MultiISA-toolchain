// SPDX-License-Identifier: BSD-3-Clause
// Scrt1.s - process entry for aarch64 static executables (glibc style).
// Initial stack: [argc][argv...][NULL][envp...].
// _start marshals argc/argv/envp and calls __libc_start_main, which runs
// _init(), main(), _fini() from libmyc.  envp is published as __environ.
.text
.global _start
_start:
    ldr x9, [sp]                // argc
    add x10, sp, #8             // argv
    lsl x11, x9, #3
    add x11, x10, x11
    add x11, x11, #8            // envp = argv + argc*8 + 8
    sub sp, sp, #8
    str x9, [sp, #0]
    sub sp, sp, #8
    str x10, [sp, #0]
    sub sp, sp, #8
    str x11, [sp, #0]
    bl __libc_start_main
    add sp, sp, #24
    sub sp, sp, #8
    str x0, [sp, #0]
    bl my_exit
    mov x0, #127
    mov x8, #93
    svc #0
