// SPDX-License-Identifier: BSD-3-Clause
// aarch64_ext.s - extended A64 integer/memory/control coverage test.
// Exits with x19 = number of checks reached (0 = success).
.text
.global _start
_start:
    mov x19, 0

    // movn / movz / movk
    movz x0, 0x1234, lsl 16
    movk x0, 0x5678
    mov x1, 0x12345678
    add x19, x19, 1
    cmp x0, x1
    b.ne fail
    movn x0, 0
    mov x1, -1
    add x19, x19, 1
    cmp x0, x1
    b.ne fail

    // adds / subs / cmn and cset
    mov x0, 5
    adds x2, x0, 3
    add x19, x19, 1
    cmp x2, 8
    b.ne fail
    subs x2, x0, 5
    cset x3, eq
    add x19, x19, 1
    cmp x3, 1
    b.ne fail
    mov x1, 5
    cmn x0, x1
    cset x3, eq
    add x19, x19, 1
    cmp x3, 0
    b.ne fail

    // adc / sbc
    mov x0, 5
    mov x1, 7
    cmp x1, x0
    adc x2, x0, x1
    add x19, x19, 1
    cmp x2, 13
    b.ne fail
    cmp x0, x1
    sbc x2, x1, x0
    add x19, x19, 1
    cmp x2, 1
    b.ne fail
    cmp x1, x0
    sbc x2, x1, x0
    add x19, x19, 1
    cmp x2, 2
    b.ne fail

    // udiv / madd / mneg
    mov x0, 20
    mov x1, 3
    udiv x2, x0, x1
    add x19, x19, 1
    cmp x2, 6
    b.ne fail
    mov x0, 2
    mov x1, 3
    mov x3, 4
    madd x2, x0, x1, x3
    add x19, x19, 1
    cmp x2, 10
    b.ne fail
    mneg x2, x0, x1
    add x19, x19, 1
    cmp x2, -6
    b.ne fail

    // asr / ror
    mov x0, -8
    asr x2, x0, 1
    add x19, x19, 1
    cmp x2, -4
    b.ne fail
    mov x0, 8
    mov x1, 1
    ror x2, x0, x1
    add x19, x19, 1
    cmp x2, 4
    b.ne fail

    // sign/zero extension
    mov x0, 0xff
    sxtb x2, x0
    add x19, x19, 1
    cmp x2, -1
    b.ne fail
    mov x0, 0x1ff
    uxtb x2, x0
    add x19, x19, 1
    cmp x2, 255
    b.ne fail
    mov x0, 0xffff
    sxth x2, x0
    add x19, x19, 1
    cmp x2, -1
    b.ne fail
    mov x0, 0x80000000
    sxtw x2, x0
    add x19, x19, 1
    mov x1, -2147483648
    cmp x2, x1
    b.ne fail
    mov x0, 0x1ffff
    uxth x2, x0
    add x19, x19, 1
    mov x3, 65535
    cmp x2, x3
    b.ne fail

    // plain add/sub/mul/sdiv/msub
    mov x0, 7
    mov x1, 3
    add x2, x0, x1
    add x19, x19, 1
    cmp x2, 10
    b.ne fail
    sub x2, x0, x1
    add x19, x19, 1
    cmp x2, 4
    b.ne fail
    mul x2, x0, x1
    add x19, x19, 1
    cmp x2, 21
    b.ne fail
    mov x0, 20
    mov x1, 3
    sdiv x2, x0, x1
    add x19, x19, 1
    cmp x2, 6
    b.ne fail
    mov x3, 50
    msub x2, x0, x1, x3
    add x19, x19, 1
    cmp x2, -10
    b.ne fail

    // cbz / cbnz / bl
    mov x0, 0
    cbz x0, cbz_ok
    b fail
cbz_ok:
    mov x0, 1
    cbnz x0, cbnz_ok
    b fail
cbnz_ok:
    bl bl_func
    add x19, x19, 1
    cmp x4, 77
    b.ne fail
    b after_bl
bl_func:
    mov x4, 77
    ret
after_bl:

    // loads/stores: halfword, signed, 32-bit, unscaled
    mov x0, data
    ldrh w1, [x0]
    add x19, x19, 1
    mov x3, 65534
    cmp x1, x3
    b.ne fail
    ldrsh x1, [x0]
    add x19, x19, 1
    cmp x1, -2
    b.ne fail
    ldr w1, [x0, #4]
    add x19, x19, 1
    mov x2, 4294967293
    cmp x1, x2
    b.ne fail
    ldrsw x1, [x0, #4]
    add x19, x19, 1
    cmp x1, -3
    b.ne fail
    mov x1, 4660
    strh w1, [x0, #2]
    ldrh w2, [x0, #2]
    add x19, x19, 1
    mov x3, 4660
    cmp x2, x3
    b.ne fail
    mov x1, 0x12345678
    str w1, [x0, #8]
    ldr w2, [x0, #8]
    add x19, x19, 1
    cmp x2, x1
    b.ne fail
    stur x1, [x0, #0]
    ldur x2, [x0, #0]
    add x19, x19, 1
    cmp x2, x1
    b.ne fail
    stur x1, [x0, #-16]
    ldur x2, [x0, #-16]
    add x19, x19, 1
    cmp x2, x1
    b.ne fail

    // adr / br
    adr x0, br_target
    br x0
    b fail
br_target:

    // blr
    adr x0, blr_func
    blr x0
    add x19, x19, 1
    mov x2, 99
    cmp x1, x2
    b.ne fail
    b after_blr
blr_func:
    mov x1, 99
    ret
after_blr:

    // tbz / tbnz
    mov x0, 4
    tbz x0, 2, tb_bad
    mov x0, 0
    tbnz x0, 2, tb_bad
    tbz x0, 0, tb_good
    b tb_bad
tb_good:
    b tb_done
tb_bad:
    b fail
tb_done:

    // csel family
    mov x0, 1
    mov x1, 2
    cmp x0, x1
    csel x2, x0, x1, lt
    add x19, x19, 1
    cmp x2, 1
    b.ne fail
    cmp x0, x1
    csinc x2, x0, x1, ge
    add x19, x19, 1
    cmp x2, 3
    b.ne fail
    cmp x0, x1
    csinv x2, x0, x1, ge
    add x19, x19, 1
    mvn x3, x1
    cmp x2, x3
    b.ne fail
    cmp x0, x1
    csneg x2, x0, x1, ge
    add x19, x19, 1
    mov x3, -2
    cmp x2, x3
    b.ne fail

    // byte load/store
    mov x0, data
    mov x1, 52
    strb w1, [x0, #1]
    ldrb w2, [x0, #1]
    add x19, x19, 1
    cmp x2, 52
    b.ne fail

    // bitfield aliases
    mov x0, 0xfedc
    ubfx x2, x0, 4, 8
    add x19, x19, 1
    mov x3, 237
    cmp x2, x3
    b.ne fail
    sbfx x2, x0, 4, 8
    add x19, x19, 1
    mov x3, -19
    cmp x2, x3
    b.ne fail
    ubfm x2, x0, 4, 11
    add x19, x19, 1
    mov x3, 237
    cmp x2, x3
    b.ne fail
    sbfm x2, x0, 4, 11
    add x19, x19, 1
    mov x3, -19
    cmp x2, x3
    b.ne fail

    // cmn with negative immediate (flips to cmp #5)
    mov x0, 5
    cmn x0, #-5
    cset x3, eq
    add x19, x19, 1
    cmp x3, 1
    b.ne fail

    // ldrsb / ldrb
    mov x0, byteval
    ldrsb x1, [x0]
    add x19, x19, 1
    cmp x1, -2
    b.ne fail
    ldrb w1, [x0]
    add x19, x19, 1
    mov x3, 254
    cmp x1, x3
    b.ne fail

    // all b.cond directions
    mov x0, 1
    mov x1, 2
    cmp x0, x1
    add x19, x19, 1
    b.lt b_lt_ok
    b fail
b_lt_ok:
    cmp x0, x1
    b.gt fail
    cmp x0, x1
    b.le b_le_ok
    b fail
b_le_ok:
    cmp x0, x1
    b.ge fail
    cmp x0, x1
    b.eq fail
    cmp x0, x1
    b.ne b_ne_ok
    b fail
b_ne_ok:

    // logical immediate / extr / rev / clz / ccmp / unscaled
    mov x1, 255
    and x2, x1, #15
    add x19, x19, #1
    cmp x2, #15
    b.ne fail
    orr x3, x2, #240
    add x19, x19, #1
    cmp x3, #255
    b.ne fail
    eor x4, x3, #255
    add x19, x19, #1
    cmp x4, #0
    b.ne fail
    tst x1, #1
    add x19, x19, #1
    b.eq fail
    tst x1, #256
    add x19, x19, #1
    b.ne fail

    mov x5, 0x1200
    mov x6, 0
    extr x7, x5, x6, #8
    add x19, x19, #1
    cmp x7, #0x12
    b.ne fail

    mov x5, 0x0102
    rev16 x6, x5
    add x19, x19, #1
    cmp x6, #0x0201
    b.ne fail
    mov x5, 1
    rev32 x6, x5
    add x19, x19, #1
    mov x8, 0x01000000
    cmp x6, x8
    b.ne fail
    rev x7, x5
    rev x7, x7
    add x19, x19, #1
    cmp x7, #1
    b.ne fail
    clz x6, x5
    add x19, x19, #1
    cmp x6, #63
    b.ne fail
    rbit x6, x5
    rbit x6, x6
    add x19, x19, #1
    cmp x6, #1
    b.ne fail

    sub sp, sp, #32
    mov x5, 0x1234
    sturh w5, [sp, #8]
    ldurh w6, [sp, #8]
    add x19, x19, #1
    mov x8, 0x1234
    cmp x6, x8
    b.ne fail
    sturb w5, [sp, #4]
    ldurb w6, [sp, #4]
    add x19, x19, #1
    cmp x6, #0x34
    b.ne fail
    add sp, sp, #32

    mov x1, #5
    mov x2, #5
    cmp x1, x2
    ccmp x1, x2, #0, eq
    add x19, x19, #1
    b.ne fail
    mov x2, #6
    ccmp x1, x2, #0, ne
    add x19, x19, #1
    b.eq fail
    ccmn x1, x2, #0, ne
    add x19, x19, #1
    b.eq fail

    // barriers
    dmb sy
    dsb sy
    isb

    mov x0, 0
    b exit

fail:
    mov x0, x19
exit:
    mov x8, 93
    svc #0
    brk #0
    hlt #0

.data
.align 8
pad:
    .quad 0
    .quad 0
data:
    .short -2
    .short 0
    .word -3
    .word 0
    .align 8
    .quad 0
byteval:
    .byte 254
