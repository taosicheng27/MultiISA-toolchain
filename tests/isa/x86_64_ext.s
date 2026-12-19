// SPDX-License-Identifier: BSD-3-Clause
// x86_64_ext.s - extended integer/memory/control coverage test.
// Exits with r12 = number of checks reached (0 = success).
.text
.global _start
_start:
    mov r12, 0

    // inc / dec
    mov rax, 5
    inc rax
    inc r12
    cmp rax, 6
    jne fail
    dec rax
    inc r12
    cmp rax, 5
    jne fail

    // plain ALU register forms and lea
    mov rax, 7
    mov rcx, 3
    add rax, rcx
    inc r12
    cmp rax, 10
    jne fail
    sub rax, rcx
    inc r12
    cmp rax, 7
    jne fail
    and rax, rcx
    inc r12
    cmp rax, 3
    jne fail
    or rax, rcx
    inc r12
    cmp rax, 3
    jne fail
    xor rax, rcx
    inc r12
    cmp rax, 0
    jne fail
    lea rdx, [rax]
    inc r12
    cmp rdx, rax
    jne fail

    // shifts with immediates
    mov rax, -8
    sar rax, 1
    inc r12
    cmp rax, -4
    jne fail
    mov rax, 3
    shl rax, 4
    inc r12
    cmp rax, 48
    jne fail
    shr rax, 2
    inc r12
    cmp rax, 12
    jne fail

    // one-operand mul / div / idiv / imul
    mov rax, 5
    mov rcx, 6
    mul rcx
    inc r12
    cmp rax, 30
    jne fail
    inc r12
    cmp rdx, 0
    jne fail
    mov rdx, 0
    mov rax, 20
    mov rcx, 3
    div rcx
    inc r12
    cmp rax, 6
    jne fail
    inc r12
    cmp rdx, 2
    jne fail
    mov rax, -7
    cqo
    mov rcx, 3
    idiv rcx
    inc r12
    cmp rax, -2
    jne fail
    inc r12
    cmp rdx, -1
    jne fail
    mov rax, -3
    mov rcx, 5
    imul rcx
    inc r12
    cmp rax, -15
    jne fail

    // rotates
    mov rax, -9223372036854775807
    rol rax, 1
    inc r12
    mov rcx, 3
    cmp rax, rcx
    jne fail
    ror rax, 1
    inc r12
    mov rcx, -9223372036854775807
    cmp rax, rcx
    jne fail

    // all condition-code forms (flags from cmp 1,1: Z=1 C=0 S=0 O=0)
    mov rax, 1
    cmp rax, 1
    sete dl
    movzx rdx, dl
    inc r12
    cmp rdx, 1
    jne fail
    setne dl
    movzx rdx, dl
    inc r12
    cmp rdx, 0
    jne fail
    setae dl
    movzx rdx, dl
    inc r12
    cmp rdx, 1
    jne fail
    setbe dl
    movzx rdx, dl
    inc r12
    cmp rdx, 1
    jne fail
    seta dl
    movzx rdx, dl
    inc r12
    cmp rdx, 0
    jne fail
    sets dl
    movzx rdx, dl
    inc r12
    cmp rdx, 0
    jne fail
    setns dl
    movzx rdx, dl
    inc r12
    cmp rdx, 1
    jne fail
    setl dl
    movzx rdx, dl
    inc r12
    cmp rdx, 0
    jne fail
    setge dl
    movzx rdx, dl
    inc r12
    cmp rdx, 1
    jne fail
    setle dl
    movzx rdx, dl
    inc r12
    cmp rdx, 1
    jne fail
    setg dl
    movzx rdx, dl
    inc r12
    cmp rdx, 0
    jne fail
    mov rcx, 9
    cmovg rax, rcx
    inc r12
    cmp rax, 1
    jne fail

    // adc / sbb with carry
    clc
    mov rax, 5
    mov rcx, 7
    adc rax, rcx
    inc r12
    cmp rax, 12
    jne fail
    stc
    mov rax, 5
    mov rcx, 7
    adc rax, rcx
    inc r12
    cmp rax, 13
    jne fail
    stc
    mov rax, 10
    mov rcx, 3
    sbb rax, rcx
    inc r12
    cmp rax, 6
    jne fail

    // cmov / xchg / bswap / bsf / bsr
    mov rax, 1
    mov rcx, 2
    cmp rax, rcx
    cmovl rax, rcx
    inc r12
    cmp rax, 2
    jne fail
    mov rax, 11
    mov rcx, 22
    xchg rax, rcx
    inc r12
    cmp rax, 22
    jne fail
    inc r12
    cmp rcx, 11
    jne fail
    mov rax, 0x0102030405060708
    bswap rax
    mov rcx, 0x0807060504030201
    inc r12
    cmp rax, rcx
    jne fail
    mov rcx, 0x100
    bsf rax, rcx
    inc r12
    cmp rax, 8
    jne fail
    bsr rax, rcx
    inc r12
    cmp rax, 8
    jne fail

    // word/dword extension loads
    mov rcx, data
    movsxd rax, dword [rcx]
    inc r12
    cmp rax, -2
    jne fail
    movzx rax, word [rcx+4]
    inc r12
    cmp rax, 65534
    jne fail
    movsx rax, word [rcx+4]
    inc r12
    cmp rax, -2
    jne fail

    // test with immediate
    mov rax, 6
    inc r12
    test rax, 2
    je fail
    inc r12
    test rax, 1
    jne fail

    // push immediate / mov memory, immediate
    push 7
    pop rcx
    inc r12
    cmp rcx, 7
    jne fail
    mov rcx, scratch
    mov [rcx], 1234
    mov rax, [rcx]
    inc r12
    cmp rax, 1234
    jne fail

    // call/ret/jmp
    call fx
    inc r12
    cmp rdx, 55
    jne fail
    jmp jmp_ok
    jmp fail
jmp_ok:

    // carry flag helpers
    inc r12
    stc
    cmc
    jc fail
    inc r12
    stc
    jnc fail
    inc r12
    clc
    jc fail

    // extended bitops and atomic exchanges: imul3 / shld / shrd / bt family / xadd / cmpxchg / rcl
    mov rax, 7
    imul rax, rax, 5
    inc r12
    cmp rax, 35
    jne fail
    mov rbx, 1
    imul rbx, rax, 2
    inc r12
    cmp rbx, 70
    jne fail

    mov rax, 1
    mov rcx, 2
    shld rax, rcx, 2
    inc r12
    cmp rax, 4
    jne fail
    shrd rax, rcx, 2
    inc r12
    mov rbx, 1
    mov rcx, 1
    shl rcx, 63
    or rbx, rcx
    cmp rax, rbx
    jne fail

    mov rax, 8
    bt rax, 3
    inc r12
    jnc fail
    bt rax, 2
    inc r12
    jc fail
    bts rax, 0
    inc r12
    cmp rax, 9
    jne fail
    btr rax, 3
    inc r12
    cmp rax, 1
    jne fail
    btc rax, 0
    inc r12
    cmp rax, 0
    jne fail
    mov rax, 2
    mov rcx, 1
    bt rax, rcx
    inc r12
    jnc fail

    mov rax, 5
    mov rcx, 7
    xadd rax, rcx
    inc r12
    cmp rax, 12
    jne fail
    cmp rcx, 5
    jne fail
    mov rax, 5
    mov rcx, 9
    cmpxchg rax, rcx
    jne fail
    inc r12
    cmp rax, 9
    jne fail

    clc
    mov rax, 1
    rcl rax, 1
    inc r12
    cmp rax, 2
    jne fail
    rcr rax, 1
    inc r12
    cmp rax, 1
    jne fail
    mov rcx, 1
    rcl rax, cl
    inc r12
    cmp rax, 2
    jne fail

    mov rdi, 0
    mov rax, 60
    syscall

fail:
    mov rdi, r12
    mov rax, 60
    syscall

    int3
    hlt

fx:
    mov rdx, 55
    ret

.data
.align 8
data:
    .word -2
    .short -2
    .align 8
scratch:
    .quad 0
