// SPDX-License-Identifier: BSD-3-Clause
// runtime.s - minimal libmyc for x86-64 Linux-like syscalls.
.text

.global my_exit
my_exit:
    mov rdi, [rsp+8]
    mov rax, 60
    syscall

.global puts
puts:
    push rbp
    mov rbp, rsp
    sub rsp, 16
    mov rax, [rbp+16]
    mov [rbp-8], rax
    mov rcx, rax
.Lputs_loop:
    movsx rax, byte [rcx]
    test rax, rax
    je .Lputs_done
    add rcx, 1
    jmp .Lputs_loop
.Lputs_done:
    mov rdx, rcx
    sub rdx, [rbp-8]
    mov rsi, [rbp-8]
    mov rdi, 1
    mov rax, 1
    syscall
    mov rsi, nl
    mov rdx, 1
    mov rdi, 1
    mov rax, 1
    syscall
    mov rax, 0
    leave
    ret

.global putchar
putchar:
    push rbp
    mov rbp, rsp
    sub rsp, 16
    mov rax, [rbp+16]
    mov [rbp-8], al
    lea rsi, [rbp-8]
    mov rdi, 1
    mov rdx, 1
    mov rax, 1
    syscall
    leave
    ret

.global strlen
strlen:
    mov rax, [rsp+8]
    mov rcx, rax
.Lstrlen_loop:
    movsx rdx, byte [rcx]
    test rdx, rdx
    je .Lstrlen_done
    add rcx, 1
    jmp .Lstrlen_loop
.Lstrlen_done:
    sub rcx, rax
    mov rax, rcx
    ret

.global my_write
my_write:
    push rbp
    mov rbp, rsp
    mov rdi, [rbp+32]
    mov rsi, [rbp+24]
    mov rdx, [rbp+16]
    mov rax, 1
    syscall
    leave
    ret

.rodata
nl:
    .byte 10,0

.text

.global my_read
my_read:
    push rbp
    mov rbp, rsp
    mov rdi, [rbp+32]
    mov rsi, [rbp+24]
    mov rdx, [rbp+16]
    xor rax, rax
    syscall
    leave
    ret

.global my_open
my_open:
    push rbp
    mov rbp, rsp
    mov rdi, [rbp+32]
    mov rsi, [rbp+24]
    mov rdx, [rbp+16]
    mov rax, 2
    syscall
    leave
    ret

.global my_close
my_close:
    push rbp
    mov rbp, rsp
    mov rdi, [rbp+16]
    mov rax, 3
    syscall
    leave
    ret

.global my_lseek
my_lseek:
    push rbp
    mov rbp, rsp
    mov rdi, [rbp+32]
    mov rsi, [rbp+24]
    mov rdx, [rbp+16]
    mov rax, 8
    syscall
    leave
    ret

.global my_brk
my_brk:
    push rbp
    mov rbp, rsp
    mov rdi, [rbp+16]
    mov rax, 12
    syscall
    leave
    ret

.global my_fstat
my_fstat:
    push rbp
    mov rbp, rsp
    mov rdi, [rbp+24]
    mov rsi, [rbp+16]
    mov rax, 5
    syscall
    leave
    ret

.global my_mmap
my_mmap:
    push rbp
    mov rbp, rsp
    mov rdi, [rbp+56]
    mov rsi, [rbp+48]
    mov rdx, [rbp+40]
    mov r10, [rbp+32]
    mov r8, [rbp+24]
    mov r9, [rbp+16]
    mov rax, 9
    syscall
    leave
    ret

.global my_munmap
my_munmap:
    push rbp
    mov rbp, rsp
    mov rdi, [rbp+24]
    mov rsi, [rbp+16]
    mov rax, 11
    syscall
    leave
    ret
