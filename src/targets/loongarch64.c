/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * loongarch64.c - LoongArch64 teaching subset back end.
 *
 * Encodings follow the documented LoongArch formats (2RI12, 3R, I26,
 * I16, lu12i.w, jirl) for the instruction subset used by this project.
 * See docs/ISA_SUBSETS.md for the exact table.
 */
#include "emu.h"

static int lr(const char *s) {
    if (*s == '$') s++;
    if (!strcmp(s, "zero")) return 0;
    if (!strcmp(s, "ra")) return 1;
    if (!strcmp(s, "tp")) return 2;
    if (!strcmp(s, "sp")) return 3;
    if (!strcmp(s, "fp")) return 22;
    if (s[0] == 'a' && s[1] >= '0' && s[1] <= '7' && !s[2]) return 4 + (s[1] - '0');
    if (s[0] == 't' && s[1] >= '0' && s[1] <= '8' && !s[2]) return 12 + (s[1] - '0');
    if (s[0] == 's' && s[1] >= '0' && s[1] <= '8' && !s[2]) return 23 + (s[1] - '0');
    if (s[0] == 'r') {
        char *e = NULL;
        long v = strtol(s + 1, &e, 10);
        if (e && *e == 0 && v >= 0 && v < 32) return (int)v;
    }
    return -1;
}
static long long limm(const char *s) {
    char tmp[128];
    snprintf(tmp, sizeof tmp, "%s", s);
    char *t = trim(tmp);
    if (*t == '#') t++;
    return strtoll(t, NULL, 0);
}

static uint32_t r3(uint32_t base, int rd, int rj, int rk) {
    return base | (uint32_t)rk << 10 | (uint32_t)rj << 5 | (uint32_t)rd;
}
static uint32_t ri12(uint32_t base, int rd, int rj, long long imm) {
    return base | ((uint32_t)imm & 0xfff) << 10 | (uint32_t)rj << 5 | (uint32_t)rd;
}

static void emit_li(AsmCtx *c, int rd, long long v) {
    if (v >= -2048 && v <= 2047) {
        asm_emit_u32(c, ri12(0x02C00000u, rd, 0, v));
        return;
    }
    if (v >= -2147483648LL && v <= 2147483647LL) {
        /* Build the 32-bit pattern with lu12i.w (sign-extends bit 31) and
         * an unsigned low-12 OR, which is correct for both signs. */
        uint32_t u32 = (uint32_t)v;
        uint32_t hi = (u32 >> 12) & 0xfffff;
        uint32_t lo = u32 & 0xfff;
        asm_emit_u32(c, 0x14000000u | hi << 5 | (uint32_t)rd);
        if (lo) asm_emit_u32(c, 0x03800000u | lo << 10 | (uint32_t)rd << 5 |
                                    (uint32_t)rd);
        return;
    }
    /* Full 64-bit constant, built one byte at a time in rd. */
    uint64_t u = (uint64_t)v;
    int top = 7;
    while (top > 0 && ((u >> (8 * top)) & 0xff) == 0) top--;
    asm_emit_u32(c, 0x14000000u | (((uint32_t)((u >> (8 * top)) & 0xff)) << 5) |
                        (uint32_t)rd);
    asm_emit_u32(c, 0x00450000u | (12u << 10) | (uint32_t)rd << 5 | (uint32_t)rd);
    for (int i = top - 1; i >= 0; i--) {
        unsigned by = (unsigned)((u >> (8 * i)) & 0xff);
        asm_emit_u32(c, 0x00410000u | (8u << 10) | (uint32_t)rd << 5 | (uint32_t)rd);
        asm_emit_u32(c, 0x03800000u | (by << 10) | (uint32_t)rd << 5 | (uint32_t)rd);
    }
}

static int enc(AsmCtx *c, const char *mn, char ops[][128], int nops) {
    if (!strcmp(mn, "nop")) { asm_emit_u32(c, 0x03400000u); return 0; }
    if (!strcmp(mn, "ret")) {
        asm_emit_u32(c, 0x4C000020u);
        return 0;
    }
    if (!strcmp(mn, "syscall")) {
        asm_emit_u32(c, 0x002B0000u);
        return 0;
    }
    if (!strcmp(mn, "li.d") || !strcmp(mn, "li.w")) {
        if (nops != 2) return -1;
        int rd = lr(ops[0]);
        if (rd < 0) return -1;
        emit_li(c, rd, limm(ops[1]));
        return 0;
    }
    if (!strcmp(mn, "la")) {
        if (nops != 2) return -1;
        int rd = lr(ops[0]);
        if (rd < 0) return -1;
        asm_emit_u32(c, 0x14000000u | (uint32_t)rd);
        asm_emit_u32(c, 0x02C00000u | (uint32_t)rd << 5 | (uint32_t)rd);
        asm_fix(c, FIX_ABS_INSN, trim(ops[1]), 0, 8);
        return 0;
    }
    if (!strcmp(mn, "slli.d") || !strcmp(mn, "srli.d") ||
        !strcmp(mn, "srai.d")) {
        if (nops != 3) return -1;
        int rd = lr(ops[0]), rj = lr(ops[1]);
        long long sh = limm(ops[2]);
        if (rd < 0 || rj < 0 || sh < 0 || sh > 63) return -1;
        uint32_t base = !strcmp(mn, "slli.d") ? 0x00410000u
                        : !strcmp(mn, "srli.d") ? 0x00450000u : 0x00490000u;
        asm_emit_u32(c, base | ((uint32_t)sh & 63) << 10 |
                            (uint32_t)rj << 5 | (uint32_t)rd);
        return 0;
    }
    if (!strcmp(mn, "move")) {
        if (nops != 2) return -1;
        int rd = lr(ops[0]), rj = lr(ops[1]);
        if (rd < 0 || rj < 0) return -1;
        asm_emit_u32(c, r3(0x00150000u, rd, rj, 0));
        return 0;
    }
    if (!strcmp(mn, "neg") || !strcmp(mn, "neg.d")) {
        if (nops != 2) return -1;
        int rd = lr(ops[0]), rj = lr(ops[1]);
        if (rd < 0 || rj < 0) return -1;
        asm_emit_u32(c, r3(0x00118000u, rd, 0, rj));
        return 0;
    }
    if (!strcmp(mn, "b")) {
        if (nops != 1) return -1;
        asm_emit_u32(c, 0x50000000u);
        asm_fix(c, FIX_BRANCH, trim(ops[0]), 0, 4);
        return 0;
    }
    if (!strcmp(mn, "bl")) {
        if (nops != 1) return -1;
        asm_emit_u32(c, 0x54000000u);
        asm_fix(c, FIX_BRANCH, trim(ops[0]), 0, 4);
        return 0;
    }
    if (!strcmp(mn, "beq") || !strcmp(mn, "bne") || !strcmp(mn, "blt") ||
        !strcmp(mn, "bge") || !strcmp(mn, "bltu") || !strcmp(mn, "bgeu")) {
        if (nops != 3) return -1;
        int rj = lr(ops[0]), rd = lr(ops[1]);
        if (rj < 0 || rd < 0) return -1;
        uint32_t base = !strcmp(mn, "beq") ? 0x58000000u
                        : !strcmp(mn, "bne") ? 0x5C000000u
                        : !strcmp(mn, "blt") ? 0x60000000u
                        : !strcmp(mn, "bge") ? 0x64000000u
                        : !strcmp(mn, "bltu") ? 0x68000000u : 0x6C000000u;
        asm_emit_u32(c, base | (uint32_t)rj << 5 | (uint32_t)rd);
        asm_fix(c, FIX_BRANCH, trim(ops[2]), 0, 4);
        return 0;
    }
    if (!strcmp(mn, "j") || !strcmp(mn, "call")) {
        if (nops != 1) return -1;
        asm_emit_u32(c, !strcmp(mn, "call") ? 0x54000000u : 0x50000000u);
        asm_fix(c, FIX_BRANCH, trim(ops[0]), 0, 4);
        return 0;
    }
    if (!strcmp(mn, "beqz") || !strcmp(mn, "bnez")) {
        if (nops != 2) return -1;
        int rj = lr(ops[0]);
        if (rj < 0) return -1;
        asm_emit_u32(c, (!strcmp(mn, "beqz") ? 0x58000000u : 0x5C000000u) |
                            (uint32_t)rj << 5);
        asm_fix(c, FIX_BRANCH, trim(ops[1]), 0, 4);
        return 0;
    }
    if (!strcmp(mn, "bgt") || !strcmp(mn, "ble") || !strcmp(mn, "bgtu") ||
        !strcmp(mn, "bleu")) {
        if (nops != 3) return -1;
        int rj = lr(ops[1]), rd = lr(ops[0]);
        if (rj < 0 || rd < 0) return -1;
        uint32_t base = (!strcmp(mn, "bgt") || !strcmp(mn, "bgtu"))
                            ? 0x60000000u : 0x64000000u;
        if (!strcmp(mn, "bgtu") || !strcmp(mn, "bleu")) base += 0x08000000u;
        asm_emit_u32(c, base | (uint32_t)rj << 5 | (uint32_t)rd);
        asm_fix(c, FIX_BRANCH, trim(ops[2]), 0, 4);
        return 0;
    }
    if (!strcmp(mn, "break")) {
        asm_emit_u32(c, 0x002A0000u);
        return 0;
    }
    if (!strcmp(mn, "jirl")) {
        if (nops != 3) return -1;
        int rd = lr(ops[0]), rj = lr(ops[1]);
        if (rd < 0 || rj < 0) return -1;
        asm_emit_u32(c, 0x4C000000u | ((uint32_t)limm(ops[2]) & 0xffff) << 10 |
                            (uint32_t)rj << 5 | (uint32_t)rd);
        return 0;
    }
    if (!strcmp(mn, "lu12i.w")) {
        if (nops != 2) return -1;
        int rd = lr(ops[0]);
        if (rd < 0) return -1;
        asm_emit_u32(c, 0x14000000u | ((uint32_t)limm(ops[1]) & 0xfffff) << 5 |
                            (uint32_t)rd);
        return 0;
    }
    if (!strcmp(mn, "addi.d") || !strcmp(mn, "addi.w") || !strcmp(mn, "ori") ||
        !strcmp(mn, "xori") || !strcmp(mn, "andi")) {
        if (nops != 3) return -1;
        int rd = lr(ops[0]), rj = lr(ops[1]);
        if (rd < 0 || rj < 0) return -1;
        uint32_t base = !strcmp(mn, "addi.d") ? 0x02C00000u
                        : !strcmp(mn, "addi.w") ? 0x02800000u
                        : !strcmp(mn, "ori") ? 0x03800000u
                        : !strcmp(mn, "xori") ? 0x03C00000u : 0x03400000u;
        long long imm = limm(ops[2]);
        int signed_alu = !strcmp(mn, "addi.d") || !strcmp(mn, "addi.w");
        if (signed_alu ? (imm < -2048 || imm > 2047)
                       : (imm < 0 || imm > 4095)) return -1;
        asm_emit_u32(c, ri12(base, rd, rj, imm));
        return 0;
    }
    if (!strcmp(mn, "ld.d") || !strcmp(mn, "ld.w") || !strcmp(mn, "ld.wu") ||
        !strcmp(mn, "ld.h") || !strcmp(mn, "ld.hu") || !strcmp(mn, "ld.b") ||
        !strcmp(mn, "ld.bu") || !strcmp(mn, "st.d") || !strcmp(mn, "st.w") ||
        !strcmp(mn, "st.h") || !strcmp(mn, "st.b")) {
        if (nops != 3) return -1;
        int rd = lr(ops[0]), rj = lr(ops[1]);
        if (rd < 0 || rj < 0) return -1;
        uint32_t base = !strcmp(mn, "ld.d") ? 0x28C00000u
                        : !strcmp(mn, "ld.w") ? 0x28800000u
                        : !strcmp(mn, "ld.wu") ? 0x2A800000u
                        : !strcmp(mn, "ld.h") ? 0x28400000u
                        : !strcmp(mn, "ld.hu") ? 0x2A400000u
                        : !strcmp(mn, "ld.b") ? 0x28000000u
                        : !strcmp(mn, "ld.bu") ? 0x2A000000u
                        : !strcmp(mn, "st.d") ? 0x29C00000u
                        : !strcmp(mn, "st.w") ? 0x29800000u
                        : !strcmp(mn, "st.h") ? 0x29400000u : 0x29000000u;
        long long disp = limm(ops[2]);
        if (disp < -2048 || disp > 2047) return -1;
        asm_emit_u32(c, ri12(base, rd, rj, disp));
        return 0;
    }
    static const struct { const char *n; uint32_t base; } alu[] = {
        {"add.d", 0x00108000u}, {"sub.d", 0x00118000u}, {"add.w", 0x00100000u},
        {"sub.w", 0x00110000u}, {"slt", 0x00120000u},   {"sltu", 0x00128000u},
        {"and", 0x00148000u},   {"or", 0x00150000u},    {"xor", 0x00158000u},
        {"sll.d", 0x00188000u}, {"srl.d", 0x00190000u}, {"sra.d", 0x00198000u},
        {"sll.w", 0x00170000u}, {"srl.w", 0x00178000u}, {"sra.w", 0x00180000u},
        {"mul.d", 0x001D8000u}, {"mul.w", 0x001C0000u},
        {"mulh.w", 0x001C8000u}, {"mulh.wu", 0x001D0000u},
        {"mulh.d", 0x001E0000u}, {"mulh.du", 0x001E8000u},
        {"div.w", 0x00200000u}, {"mod.w", 0x00208000u},
        {"div.wu", 0x00210000u}, {"mod.wu", 0x00218000u},
        {"div.d", 0x00220000u}, {"mod.d", 0x00228000u},
        {"div.du", 0x00230000u}, {"mod.du", 0x00238000u},
    };
    for (size_t i = 0; i < sizeof alu / sizeof alu[0]; i++) {
        if (strcmp(mn, alu[i].n)) continue;
        if (nops != 3) return -1;
        int rd = lr(ops[0]), rj = lr(ops[1]), rk = lr(ops[2]);
        if (rd < 0 || rj < 0 || rk < 0) return -1;
        asm_emit_u32(c, r3(alu[i].base, rd, rj, rk));
        return 0;
    }
    if (!strcmp(mn, "ext.w.b") || !strcmp(mn, "ext.w.h")) {
        if (nops != 2) return -1;
        int rd = lr(ops[0]), rj = lr(ops[1]);
        if (rd < 0 || rj < 0) return -1;
        uint32_t base = !strcmp(mn, "ext.w.b") ? 0x00005C00u : 0x00005800u;
        asm_emit_u32(c, base | (uint32_t)rj << 5 | (uint32_t)rd);
        return 0;
    }
    if (!strcmp(mn, "slli.w") || !strcmp(mn, "srli.w") ||
        !strcmp(mn, "srai.w")) {
        if (nops != 3) return -1;
        int rd = lr(ops[0]), rj = lr(ops[1]);
        long long sh = limm(ops[2]);
        if (rd < 0 || rj < 0 || sh < 0 || sh > 31) return -1;
        uint32_t base = !strcmp(mn, "slli.w") ? 0x00408000u
                        : !strcmp(mn, "srli.w") ? 0x00448000u : 0x00488000u;
        asm_emit_u32(c, base | ((uint32_t)sh & 31) << 10 |
                            (uint32_t)rj << 5 | (uint32_t)rd);
        return 0;
    }
    fprintf(stderr, "%s:%d: unknown instruction '%s'\n", c->file, c->line, mn);
    return -1;
}

/* ------------------------------------------------------------------ */
static void patch_abs(unsigned char *p, int size, int64_t v) {
    (void)size;
    uint32_t w0 = get_u32(p), w1 = get_u32(p + 4);
    uint32_t hi = (uint32_t)((v + 0x800) >> 12) & 0xfffff;
    uint32_t lo = (uint32_t)v & 0xfff;
    w0 = (w0 & 0xFE00001Fu) | hi << 5;
    w1 = (w1 & ~(0xfffu << 10)) | lo << 10;
    put_u32(p, w0);
    put_u32(p + 4, w1);
}

static int patch_branch(unsigned char *p, int size, int64_t S, int64_t P) {
    (void)size;
    uint32_t w = get_u32(p);
    int64_t off = S - P;
    uint32_t top = w & 0xFC000000u;
    if (top == 0x50000000u || top == 0x54000000u) {   /* B / BL, imm26 */
        if ((off & 3) || off < -(1LL << 27) || off > (1LL << 27) - 4) return 0;
        w = (w & 0xFC000000u) | ((uint32_t)(off >> 2) & 0x3ffffffu);
    } else if (top == 0x58000000u || top == 0x5C000000u ||
               top == 0x60000000u || top == 0x64000000u ||
               top == 0x68000000u || top == 0x6C000000u) { /* Bxx, imm16 */
        if ((off & 3) || off < -(1LL << 17) || off > (1LL << 17) - 4) return 0;
        w = (w & 0xFC0003FFu) | (((uint32_t)(off >> 2) & 0xffff) << 10);
    }
    put_u32(p, w);
    return 1;
}

/* ------------------------------------------------------------------ */
static int emu(Cpu *c) {
    while (!c->halted) {
        if (++c->steps > 50000000LL) {
            fprintf(stderr, "[emu] instruction limit reached\n");
            c->halted = 1; c->exit_code = 124; return 1;
        }
        uint64_t pc0 = c->pc;
        uint32_t w = mem_rd32(c, c->pc);
        if (c->halted) return 1;
        c->pc += 4;
        uint64_t *x = c->x;
        int rd = w & 31, rj = (w >> 5) & 31, rk = (w >> 10) & 31;
        if (w == 0x002A0000u) {
            c->halted = 1;
            c->exit_code = 0;
        } else if (w == 0x002B0000u) {
            int64_t r = emu_syscall(c, (int64_t)x[11], (int64_t)x[4], (int64_t)x[5],
                                    (int64_t)x[6], (int64_t)x[7], (int64_t)x[8],
                                    (int64_t)x[9]);
            x[4] = (uint64_t)r;
        } else if ((w & 0xFFFF8000u) == 0x00108000u) {
            if (rd) x[rd] = x[rj] + x[rk];
        } else if ((w & 0xFFFF8000u) == 0x00118000u) {
            if (rd) x[rd] = x[rj] - x[rk];
        } else if ((w & 0xFFFF8000u) == 0x00100000u) {
            if (rd) x[rd] = (uint64_t)(int64_t)(int32_t)((uint32_t)x[rj] + (uint32_t)x[rk]);
        } else if ((w & 0xFFFF8000u) == 0x00110000u) {
            if (rd) x[rd] = (uint64_t)(int64_t)(int32_t)((uint32_t)x[rj] - (uint32_t)x[rk]);
        } else if ((w & 0xFFFF8000u) == 0x00120000u) {
            if (rd) x[rd] = (int64_t)x[rj] < (int64_t)x[rk] ? 1 : 0;
        } else if ((w & 0xFFFF8000u) == 0x00128000u) {
            if (rd) x[rd] = x[rj] < x[rk] ? 1 : 0;
        } else if ((w & 0xFFFF8000u) == 0x00148000u) {
            if (rd) x[rd] = x[rj] & x[rk];
        } else if ((w & 0xFFFF8000u) == 0x00150000u) {
            if (rd) x[rd] = x[rj] | x[rk];
        } else if ((w & 0xFFFF8000u) == 0x00158000u) {
            if (rd) x[rd] = x[rj] ^ x[rk];
        } else if ((w & 0xFFFF8000u) == 0x00188000u) {
            if (rd) x[rd] = x[rj] << (x[rk] & 63);
        } else if ((w & 0xFFFF8000u) == 0x00190000u) {
            if (rd) x[rd] = x[rj] >> (x[rk] & 63);
        } else if ((w & 0xFFFF8000u) == 0x00198000u) {
            if (rd) x[rd] = (uint64_t)((int64_t)x[rj] >> (x[rk] & 63));
        } else if ((w & 0xFFFF8000u) == 0x00170000u) {
            if (rd) x[rd] = (uint64_t)(int64_t)(int32_t)((uint32_t)x[rj] << (x[rk] & 31));
        } else if ((w & 0xFFFF8000u) == 0x00178000u) {
            if (rd) x[rd] = (uint64_t)(int64_t)(int32_t)((uint32_t)x[rj] >> (x[rk] & 31));
        } else if ((w & 0xFFFF8000u) == 0x00180000u) {
            if (rd) x[rd] = (uint64_t)(int64_t)((int32_t)x[rj] >> (x[rk] & 31));
        } else if ((w & 0xFFFF8000u) == 0x001D8000u) {
            if (rd) x[rd] = x[rj] * x[rk];
        } else if ((w & 0xFFFF8000u) == 0x001C0000u) {
            if (rd) x[rd] = (uint64_t)(int64_t)(int32_t)((uint32_t)x[rj] * (uint32_t)x[rk]);
        } else if ((w & 0xFFFF8000u) == 0x001C8000u) {
            int64_t p = (int64_t)(int32_t)x[rj] * (int64_t)(int32_t)x[rk];
            if (rd) x[rd] = (uint64_t)(int64_t)(int32_t)(p >> 32);
        } else if ((w & 0xFFFF8000u) == 0x001D0000u) {
            uint64_t p = (uint64_t)(uint32_t)x[rj] * (uint32_t)x[rk];
            if (rd) x[rd] = (uint64_t)(int64_t)(int32_t)(p >> 32);
        } else if ((w & 0xFFFF8000u) == 0x001E0000u) {
            __int128 p = (__int128)(int64_t)x[rj] * (int64_t)x[rk];
            if (rd) x[rd] = (uint64_t)(int64_t)(p >> 64);
        } else if ((w & 0xFFFF8000u) == 0x001E8000u) {
            unsigned __int128 p = (unsigned __int128)x[rj] * x[rk];
            if (rd) x[rd] = (uint64_t)(p >> 64);
        } else if ((w & 0xFFFF8000u) == 0x00200000u) {
            int32_t b = (int32_t)x[rk];
            if (!b) { c->halted = 1; c->exit_code = 136; return 1; }
            if (rd) x[rd] = (uint64_t)(int64_t)((int32_t)x[rj] / b);
        } else if ((w & 0xFFFF8000u) == 0x00208000u) {
            int32_t b = (int32_t)x[rk];
            if (!b) { c->halted = 1; c->exit_code = 136; return 1; }
            if (rd) x[rd] = (uint64_t)(int64_t)((int32_t)x[rj] % b);
        } else if ((w & 0xFFFF8000u) == 0x00210000u) {
            uint32_t b = (uint32_t)x[rk];
            if (!b) { c->halted = 1; c->exit_code = 136; return 1; }
            if (rd) x[rd] = (uint64_t)(int64_t)(int32_t)((uint32_t)x[rj] / b);
        } else if ((w & 0xFFFF8000u) == 0x00218000u) {
            uint32_t b = (uint32_t)x[rk];
            if (!b) { c->halted = 1; c->exit_code = 136; return 1; }
            if (rd) x[rd] = (uint64_t)(int64_t)(int32_t)((uint32_t)x[rj] % b);
        } else if ((w & 0xFFFF8000u) == 0x00220000u) {
            if (!x[rk]) { c->halted = 1; c->exit_code = 136; return 1; }
            if (rd) x[rd] = (uint64_t)((int64_t)x[rj] / (int64_t)x[rk]);
        } else if ((w & 0xFFFF8000u) == 0x00228000u) {
            if (!x[rk]) { c->halted = 1; c->exit_code = 136; return 1; }
            if (rd) x[rd] = (uint64_t)((int64_t)x[rj] % (int64_t)x[rk]);
        } else if ((w & 0xFFFF8000u) == 0x00230000u) {
            if (!x[rk]) { c->halted = 1; c->exit_code = 136; return 1; }
            if (rd) x[rd] = x[rj] / x[rk];
        } else if ((w & 0xFFFF8000u) == 0x00238000u) {
            if (!x[rk]) { c->halted = 1; c->exit_code = 136; return 1; }
            if (rd) x[rd] = x[rj] % x[rk];
        } else if ((w & 0xFFFF0000u) == 0x00410000u) {
            unsigned sh = (w >> 10) & 63;
            if (rd) x[rd] = x[rj] << sh;
        } else if ((w & 0xFFFF0000u) == 0x00450000u) {
            unsigned sh = (w >> 10) & 63;
            if (rd) x[rd] = x[rj] >> sh;
        } else if ((w & 0xFFFF0000u) == 0x00490000u) {
            unsigned sh = (w >> 10) & 63;
            if (rd) x[rd] = (uint64_t)((int64_t)x[rj] >> sh);
        } else if ((w & 0xFFFF8000u) == 0x00408000u) {
            unsigned sh = (w >> 10) & 31;
            if (rd) x[rd] = (uint64_t)(int64_t)(int32_t)((uint32_t)x[rj] << sh);
        } else if ((w & 0xFFFF8000u) == 0x00448000u) {
            unsigned sh = (w >> 10) & 31;
            if (rd) x[rd] = (uint64_t)(int64_t)(int32_t)((uint32_t)x[rj] >> sh);
        } else if ((w & 0xFFFF8000u) == 0x00488000u) {
            unsigned sh = (w >> 10) & 31;
            if (rd) x[rd] = (uint64_t)(int64_t)((int32_t)x[rj] >> sh);
        } else if ((w & 0xFFFFFC00u) == 0x00005C00u) {
            if (rd) x[rd] = (uint64_t)(int64_t)(int8_t)x[rj];
        } else if ((w & 0xFFFFFC00u) == 0x00005800u) {
            if (rd) x[rd] = (uint64_t)(int64_t)(int16_t)x[rj];
        } else if ((w & 0xFC000000u) == 0x50000000u ||
                   (w & 0xFC000000u) == 0x54000000u) {
            int64_t off = sext(w & 0x3ffffffu, 26) * 4;
            if ((w & 0xFC000000u) == 0x54000000u) x[1] = pc0 + 4;
            c->pc = pc0 + (uint64_t)off;
        } else if ((w & 0xFC000000u) == 0x58000000u ||
                   (w & 0xFC000000u) == 0x5C000000u ||
                   (w & 0xFC000000u) == 0x60000000u ||
                   (w & 0xFC000000u) == 0x64000000u ||
                   (w & 0xFC000000u) == 0x68000000u ||
                   (w & 0xFC000000u) == 0x6C000000u) {
            int64_t off = sext((w >> 10) & 0xffffu, 16) * 4;
            uint64_t a = x[rj], b = x[rd];
            uint32_t top = w & 0xFC000000u;
            int take = 0;
            if (top == 0x58000000u) take = a == b;
            else if (top == 0x5C000000u) take = a != b;
            else if (top == 0x60000000u) take = (int64_t)a < (int64_t)b;
            else if (top == 0x64000000u) take = (int64_t)a >= (int64_t)b;
            else if (top == 0x68000000u) take = a < b;
            else take = a >= b;
            if (take) c->pc = pc0 + (uint64_t)off;
        } else if ((w & 0xFE000000u) == 0x4C000000u) {
            int64_t off = sext((w >> 10) & 0xffffu, 16) * 4;
            uint64_t target = x[rj] + (uint64_t)off;
            if (rd) x[rd] = pc0 + 4;
            c->pc = target;
        } else if ((w & 0xFE000000u) == 0x14000000u) {
            uint32_t imm20 = (w >> 5) & 0xfffff;
            if (rd) x[rd] = (uint64_t)(int64_t)(int32_t)(imm20 << 12);
        } else if ((w >> 22) == 0x0B || (w >> 22) == 0x0A ||
                   (w >> 22) == 0x0E || (w >> 22) == 0x0F ||
                   (w >> 22) == 0x0D) {
            int op = w >> 22;
            int64_t imm = sext((w >> 10) & 0xfff, 12);
            uint64_t r = 0;
            if (op == 0x0B) r = x[rj] + (uint64_t)imm;
            else if (op == 0x0A) r = (uint64_t)(int64_t)(int32_t)((uint32_t)x[rj] + (uint32_t)imm);
            else if (op == 0x0E) r = x[rj] | (uint64_t)((w >> 10) & 0xfff);
            else if (op == 0x0F) r = x[rj] ^ (uint64_t)((w >> 10) & 0xfff);
            else r = x[rj] & (uint64_t)((w >> 10) & 0xfff);
            if (rd) x[rd] = r;
        } else if ((w >> 22) >= 0x0A0 && (w >> 22) <= 0x0AA) {
            int op = w >> 22;
            uint64_t addr = x[rj] + (uint64_t)sext((w >> 10) & 0xfff, 12);
            if (op == 0x0A0) { if (rd) x[rd] = (uint64_t)(int64_t)(int8_t)mem_rd8(c, addr); }
            else if (op == 0x0A1) { if (rd) x[rd] = (uint64_t)(int64_t)(int16_t)mem_rd16(c, addr); }
            else if (op == 0x0A2) { if (rd) x[rd] = (uint64_t)(int64_t)(int32_t)mem_rd32(c, addr); }
            else if (op == 0x0A3) { if (rd) x[rd] = mem_rd64(c, addr); }
            else if (op == 0x0A4) mem_wr8(c, addr, (uint8_t)x[rd]);
            else if (op == 0x0A5) mem_wr16(c, addr, (uint16_t)x[rd]);
            else if (op == 0x0A6) mem_wr32(c, addr, (uint32_t)x[rd]);
            else if (op == 0x0A7) mem_wr64(c, addr, x[rd]);
            else if (op == 0x0A8) { if (rd) x[rd] = mem_rd8(c, addr); }
            else if (op == 0x0A9) { if (rd) x[rd] = mem_rd16(c, addr); }
            else if (op == 0x0AA) { if (rd) x[rd] = (uint64_t)(uint32_t)mem_rd32(c, addr); }
            if (c->halted) return 1;
        } else {
            fprintf(stderr, "[emu] loongarch64: unknown instruction 0x%08x at 0x%"
                    PRIx64 "\n", w, pc0);
            c->halted = 1; c->exit_code = 125; return 1;
        }
        x[0] = 0;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
static int disasm(const unsigned char *p, int len, char *out, size_t outsz) {
    if (len < 4) return 0;
    uint32_t w = get_u32(p);
    int rd = w & 31, rj = (w >> 5) & 31, rk = (w >> 10) & 31;
    if (w == 0x002B0000u) { snprintf(out, outsz, "syscall 0"); return 4; }
    if ((w & 0xFC000000u) == 0x50000000u) { snprintf(out, outsz, "b ."); return 4; }
    if ((w & 0xFC000000u) == 0x54000000u) { snprintf(out, outsz, "bl ."); return 4; }
    static const struct { uint32_t base; const char *n; } d3[] = {
        {0x00108000u, "add.d"}, {0x00118000u, "sub.d"},
        {0x00100000u, "add.w"}, {0x00110000u, "sub.w"},
        {0x00120000u, "slt"}, {0x00128000u, "sltu"},
        {0x00148000u, "and"}, {0x00150000u, "or"}, {0x00158000u, "xor"},
        {0x00188000u, "sll.d"}, {0x00190000u, "srl.d"}, {0x00198000u, "sra.d"},
        {0x00170000u, "sll.w"}, {0x00178000u, "srl.w"}, {0x00180000u, "sra.w"},
        {0x001D8000u, "mul.d"}, {0x001C0000u, "mul.w"},
        {0x001C8000u, "mulh.w"}, {0x001D0000u, "mulh.wu"},
        {0x001E0000u, "mulh.d"}, {0x001E8000u, "mulh.du"},
        {0x00200000u, "div.w"}, {0x00208000u, "mod.w"},
        {0x00210000u, "div.wu"}, {0x00218000u, "mod.wu"},
        {0x00220000u, "div.d"}, {0x00228000u, "mod.d"},
        {0x00230000u, "div.du"}, {0x00238000u, "mod.du"},
    };
    for (size_t i = 0; i < sizeof d3 / sizeof d3[0]; i++) {
        if ((w & 0xFFFF8000u) == d3[i].base) {
            snprintf(out, outsz, "%s r%d, r%d, r%d", d3[i].n, rd, rj, rk);
            return 4;
        }
    }
    static const struct { int op; const char *n; } dl[] = {
        {0x0A0, "ld.b"}, {0x0A1, "ld.h"}, {0x0A2, "ld.w"}, {0x0A3, "ld.d"},
        {0x0A4, "st.b"}, {0x0A5, "st.h"}, {0x0A6, "st.w"}, {0x0A7, "st.d"},
        {0x0A8, "ld.bu"}, {0x0A9, "ld.hu"}, {0x0AA, "ld.wu"},
    };
    int lop = (int)(w >> 22);
    for (size_t i = 0; i < sizeof dl / sizeof dl[0]; i++) {
        if (lop == dl[i].op) {
            snprintf(out, outsz, "%s r%d, r%d, %d", dl[i].n, rd, rj,
                     (int)sext((w >> 10) & 0xfff, 12));
            return 4;
        }
    }
    if ((w & 0xFFFF0000u) == 0x00410000u ||
        (w & 0xFFFF0000u) == 0x00450000u ||
        (w & 0xFFFF0000u) == 0x00490000u) {
        const char *n = (w & 0xFFFF0000u) == 0x00410000u ? "slli.d"
                        : (w & 0xFFFF0000u) == 0x00450000u ? "srli.d" : "srai.d";
        snprintf(out, outsz, "%s r%d, r%d, %u", n, rd, rj, (unsigned)((w >> 10) & 63));
        return 4;
    }
    if ((w & 0xFFFF8000u) == 0x00408000u ||
        (w & 0xFFFF8000u) == 0x00448000u ||
        (w & 0xFFFF8000u) == 0x00488000u) {
        const char *n = (w & 0xFFFF8000u) == 0x00408000u ? "slli.w"
                        : (w & 0xFFFF8000u) == 0x00448000u ? "srli.w" : "srai.w";
        snprintf(out, outsz, "%s r%d, r%d, %u", n, rd, rj, (unsigned)((w >> 10) & 31));
        return 4;
    }
    if ((w & 0xFFFFFC00u) == 0x00005C00u) {
        snprintf(out, outsz, "ext.w.b r%d, r%d", rd, rj);
        return 4;
    }
    if ((w & 0xFFFFFC00u) == 0x00005800u) {
        snprintf(out, outsz, "ext.w.h r%d, r%d", rd, rj);
        return 4;
    }
    if ((w >> 22) == 0x0B) {
        snprintf(out, outsz, "addi.d r%d, r%d, %d", rd, rj,
                 (int)sext((w >> 10) & 0xfff, 12));
        return 4;
    }
    snprintf(out, outsz, ".word 0x%08x", w);
    return 4;
}

const Target tgt_loongarch64 = {
    .id = ARCH_LOONGARCH64,
    .name = "loongarch64",
    .triple = "loongarch64-linux-myos",
    .emach = 258,
    .load_base = 0x400000,
    .sys_read = 63,
    .sys_write = 64,
    .sys_open = 56,
    .sys_close = 57,
    .sys_lseek = 62,
    .sys_brk = 214,
    .sys_getpid = 172,
    .sys_mmap = 222,
    .sys_munmap = 215,
    .sys_fstat = 80,
    .open_at = 1,
    .sys_exit = 93,
    .local_base = 24,
    .encode = enc,
    .patch_abs = patch_abs,
    .patch_branch = patch_branch,
    .run = emu,
    .disasm = disasm,
};
