// SPDX-License-Identifier: BSD-3-Clause
// Scrt1.s - process entry for x86-64 static executables (glibc style).
// Kernel/emulator stack: [argc][argv...][NULL][envp...].
// _start only marshals argc/argv/envp and calls __libc_start_main, which
// runs _init(), main(), _fini() in libmyc.  envp is published as __environ.
.text
.global _start
_start:
    mov rax, [rsp]              // argc
    lea rcx, [rsp+8]            // argv
    mov rdx, rax
    shl rdx, 3
    add rdx, rcx
    add rdx, 8                  // envp = argv + argc*8 + 8
    push rax
    push rcx
    push rdx
    call __libc_start_main
    add rsp, 24
    push rax
    call my_exit
    mov rdi, 127
    mov rax, 60
    syscall
