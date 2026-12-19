/* SPDX-License-Identifier: BSD-3-Clause */
/* riscv64.c - RISC-V 64 RV64IM + Zicsr + A + C + Zba/Zbb/Zbs/Zicond back end. */
#include "emu.h"

#include <limits.h>

#define OP_ALU 0x33
#define OP_ALUI 0x13
#define OP_LOAD 0x03
#define OP_STORE 0x23
#define OP_ALUIW 0x1B
#define OP_AUIPC 0x17
#define OP_AMO 0x2F
#define OP_ALUW 0x3B
#define OP_MISC 0x0F
#define OP_LUI 0x37
#define OP_JAL 0x6F
#define OP_JALR 0x67
#define OP_BRANCH 0x63
#define OP_SYSTEM 0x73

static int rr(const char *s) {
    static const char *n[32] = {
        "zero", "ra", "sp", "gp", "tp", "t0", "t1", "t2", "s0", "s1", "a0",
        "a1", "a2", "a3", "a4", "a5", "a6", "a7", "s2", "s3", "s4", "s5",
        "s6", "s7", "s8", "s9", "s10", "s11", "t3", "t4", "t5", "t6"};
    for (int i = 0; i < 32; i++)
        if (!strcmp(s, n[i])) return i;
    if (!strcmp(s, "fp")) return 8;
    if (s[0] == 'x') {
        char *e = NULL;
        long v = strtol(s + 1, &e, 10);
        if (e && *e == 0 && v >= 0 && v < 32) return (int)v;
    }
    return -1;
}

static long long imm_of(const char *s) {
    char tmp[128];
    snprintf(tmp, sizeof tmp, "%s", s);
    char *t = trim(tmp);
    if (*t == '#') t++;
    return strtoll(t, NULL, 0);
}

/* signed 12-bit immediate, as used by I-type ALU / loads / stores / jalr */
static int fits_i12(long long v) { return v >= -2048 && v <= 2047; }

static int mem_of(const char *s, int *base, long long *disp) {
    char tmp[128];
    snprintf(tmp, sizeof tmp, "%s", s);
    char *lp = strchr(tmp, '(');
    if (!lp) return -1;
    *lp = 0;
    char *rp = strchr(lp + 1, ')');
    if (rp) *rp = 0;
    *disp = strtoll(trim(tmp), NULL, 0);
    *base = rr(trim(lp + 1));
    return *base >= 0 ? 0 : -1;
}

static uint32_t e_i(int op, int rd, int f3, int rs1, long long imm) {
    return ((uint32_t)imm & 0xfff) << 20 | (uint32_t)rs1 << 15 |
           (uint32_t)f3 << 12 | (uint32_t)rd << 7 | (uint32_t)op;
}
static uint32_t e_s(int op, int f3, int rs1, int rs2, long long imm) {
    return (((uint32_t)imm >> 5) & 0x7f) << 25 | (uint32_t)rs2 << 20 |
           (uint32_t)rs1 << 15 | (uint32_t)f3 << 12 |
           ((uint32_t)imm & 0x1f) << 7 | (uint32_t)op;
}
static uint32_t e_b(int op, int f3, int rs1, int rs2, long long imm) {
    uint32_t v = (uint32_t)imm;
    return ((v >> 12) & 1) << 31 | ((v >> 5) & 0x3f) << 25 |
           (uint32_t)rs2 << 20 | (uint32_t)rs1 << 15 | (uint32_t)f3 << 12 |
           ((v >> 1) & 0xf) << 8 | ((v >> 11) & 1) << 7 | (uint32_t)op;
}
static uint32_t e_j(int op, int rd, long long imm) {
    uint32_t v = (uint32_t)imm;
    return ((v >> 20) & 1) << 31 | ((v >> 1) & 0x3ff) << 21 |
           ((v >> 11) & 1) << 20 | ((v >> 12) & 0xff) << 12 | (uint32_t)rd << 7 |
           (uint32_t)op;
}
static uint32_t e_u(int op, int rd, uint32_t imm20) {
    return (imm20 & 0xfffff) << 12 | (uint32_t)rd << 7 | (uint32_t)op;
}
static uint32_t e_r(int op, int rd, int f3, int rs1, int rs2, int f7) {
    return (uint32_t)f7 << 25 | (uint32_t)rs2 << 20 | (uint32_t)rs1 << 15 |
           (uint32_t)f3 << 12 | (uint32_t)rd << 7 | (uint32_t)op;
}
static uint32_t e_shift(int op, int rd, int f3, int rs1, int shamt, int f6) {
    return (uint32_t)f6 << 26 | ((uint32_t)shamt & 0x3f) << 20 |
           (uint32_t)rs1 << 15 | (uint32_t)f3 << 12 | (uint32_t)rd << 7 |
           (uint32_t)op;
}
static uint32_t e_csr(int rd, int f3, int rs1, int csr) {
    return ((uint32_t)csr & 0xfff) << 20 | (uint32_t)rs1 << 15 |
           (uint32_t)f3 << 12 | (uint32_t)rd << 7 | OP_SYSTEM;
}
static uint32_t e_amo(int f5, int rd, int f3, int rs1, int rs2) {
    return (uint32_t)f5 << 27 | (uint32_t)rs2 << 20 | (uint32_t)rs1 << 15 |
           (uint32_t)f3 << 12 | (uint32_t)rd << 7 | OP_AMO;
}
static uint32_t e_f12(int op, int rd, int f3, int rs1, int f12) {
    return ((uint32_t)f12 & 0xfff) << 20 | (uint32_t)rs1 << 15 |
           (uint32_t)f3 << 12 | (uint32_t)rd << 7 | (uint32_t)op;
}

static void emit_li(AsmCtx *c, int rd, long long v) {
    if (v >= -2048 && v <= 2047) {
        asm_emit_u32(c, e_i(OP_ALUI, rd, 0, 0, v));
        return;
    }
    if (v >= INT32_MIN && v <= INT32_MAX) {
        long long hi = (v + 0x800) >> 12;
        long long lo = v - hi * 4096;
        asm_emit_u32(c, e_u(OP_LUI, rd, (uint32_t)hi));
        /* addiw truncates to 32 bits and sign-extends, which is what
         * RV64 `li` needs for signed 32-bit constants. */
        if (lo) asm_emit_u32(c, e_i(OP_ALUIW, rd, 0, rd, lo));
        return;
    }
    /* Full 64-bit constant: build it byte by byte using rd as the only
     * temporary.  The top byte is loaded via lui + srli, then each lower
     * byte is shifted in and ORed (ori's 12-bit immediate holds a byte). */
    uint64_t u = (uint64_t)v;
    int top = 7;
    while (top > 0 && ((u >> (8 * top)) & 0xff) == 0) top--;
    asm_emit_u32(c, e_u(OP_LUI, rd, (u >> (8 * top)) & 0xff));
    asm_emit_u32(c, e_shift(OP_ALUI, rd, 5, rd, 12, 0x00)); /* srli rd, rd, 12 */
    for (int i = top - 1; i >= 0; i--) {
        unsigned by = (unsigned)((u >> (8 * i)) & 0xff);
        asm_emit_u32(c, e_shift(OP_ALUI, rd, 1, rd, 8, 0x00)); /* slli rd, rd, 8 */
        asm_emit_u32(c, e_i(OP_ALUI, rd, 6, rd, (long long)by)); /* ori */
    }
}

static void emit16(AsmCtx *c, uint16_t v) {
    unsigned char b[2];
    put_u16(b, v);
    asm_emit(c, b, 2);
}
static int cr3(int r) { return (r >= 8 && r <= 15) ? r : -1; }

static uint16_t cj_enc(int64_t off) {
    uint16_t v = 0;
    v |= (uint16_t)((off >> 11) & 1) << 12;
    v |= (uint16_t)((off >> 4) & 1) << 11;
    v |= (uint16_t)((off >> 8) & 3) << 9;
    v |= (uint16_t)((off >> 10) & 1) << 8;
    v |= (uint16_t)((off >> 6) & 1) << 7;
    v |= (uint16_t)((off >> 7) & 1) << 6;
    v |= (uint16_t)((off >> 1) & 7) << 3;
    v |= (uint16_t)((off >> 5) & 1) << 2;
    return v;
}
static uint16_t cb_enc(int64_t off, int rs1p, int f3) {
    uint16_t v = (uint16_t)(f3 << 13);
    v |= (uint16_t)((off >> 8) & 1) << 12;
    v |= (uint16_t)((off >> 3) & 3) << 10;
    v |= (uint16_t)((rs1p - 8) & 7) << 7;
    v |= (uint16_t)((off >> 6) & 3) << 5;
    v |= (uint16_t)((off >> 1) & 3) << 3;
    v |= (uint16_t)((off >> 5) & 1) << 2;
    return v;
}

static int enc_c(AsmCtx *c, const char *mn, char ops[][128], int nops) {
    if (!strcmp(mn, "c.nop")) { emit16(c, 0x0001); return 0; }
    if (!strcmp(mn, "c.ebreak")) { emit16(c, 0x9002); return 0; }
    if (!strcmp(mn, "c.addi") || !strcmp(mn, "c.addiw") || !strcmp(mn, "c.li")) {
        if (nops != 2) return -1;
        int rd = rr(ops[0]);
        long long imm = imm_of(ops[1]);
        if (rd <= 0 || rd > 31 || imm < -32 || imm > 31) return -1;
        int f3 = !strcmp(mn, "c.addi") ? 0 : !strcmp(mn, "c.addiw") ? 1 : 2;
        emit16(c, (uint16_t)(f3 << 13) | (uint16_t)((imm >> 5) & 1) << 12 |
                       (uint16_t)rd << 7 | (uint16_t)(imm & 31) << 2 | 1);
        return 0;
    }
    if (!strcmp(mn, "c.lui")) {
        if (nops != 2) return -1;
        int rd = rr(ops[0]);
        long long imm = imm_of(ops[1]);
        if (rd <= 0 || rd == 2 || rd > 31 || imm == 0 || imm < -32 || imm > 31)
            return -1;
        emit16(c, 0x6000 | (uint16_t)((imm >> 5) & 1) << 12 |
                       (uint16_t)rd << 7 | (uint16_t)(imm & 31) << 2 | 1);
        return 0;
    }
    if (!strcmp(mn, "c.addi16sp")) {
        long long imm;
        if (nops == 2) imm = imm_of(ops[1]);
        else if (nops == 1) imm = imm_of(ops[0]);
        else return -1;
        if (imm % 16 || imm < -512 || imm > 496) return -1;
        emit16(c, 0x6101 | (uint16_t)((imm >> 9) & 1) << 12 |
                       (uint16_t)((imm >> 4) & 1) << 6 |
                       (uint16_t)((imm >> 6) & 1) << 5 |
                       (uint16_t)((imm >> 7) & 3) << 3 |
                       (uint16_t)((imm >> 5) & 1) << 2);
        return 0;
    }
    if (!strcmp(mn, "c.addi4spn")) {
        int rd;
        long long imm;
        if (nops == 3) { rd = rr(ops[0]); imm = imm_of(ops[2]); }
        else if (nops == 2) { rd = rr(ops[0]); imm = imm_of(ops[1]); }
        else return -1;
        if (cr3(rd) < 0 || imm < 4 || imm > 1020 || (imm & 3)) return -1;
        emit16(c, (uint16_t)(((imm >> 5) & 1) << 12) |
                       (uint16_t)(((imm >> 4) & 1) << 11) |
                       (uint16_t)(((imm >> 9) & 0xf) << 7) |
                       (uint16_t)(((imm >> 2) & 1) << 6) |
                       (uint16_t)(((imm >> 3) & 1) << 5) |
                       (uint16_t)((rd - 8) << 2));
        return 0;
    }
    if (!strcmp(mn, "c.lw") || !strcmp(mn, "c.ld") ||
        !strcmp(mn, "c.sw") || !strcmp(mn, "c.sd")) {
        if (nops != 2) return -1;
        int r = rr(ops[0]), base;
        long long off;
        if (cr3(r) < 0 || mem_of(ops[1], &base, &off) != 0 || cr3(base) < 0)
            return -1;
        int isld = !strcmp(mn, "c.ld") || !strcmp(mn, "c.sd");
        int isstore = !strcmp(mn, "c.sw") || !strcmp(mn, "c.sd");
        int f3 = isld ? 3 : 2;
        if (isstore) f3 += 4;
        if (off < 0 || (off & (isld ? 7 : 3))) return -1;
        if (isld) {
            if (off > 248) return -1;
            emit16(c, (uint16_t)(f3 << 13) | (uint16_t)(((off >> 3) & 7) << 10) |
                           (uint16_t)((base - 8) << 7) |
                           (uint16_t)(((off >> 7) & 3) << 5) |
                           (uint16_t)((r - 8) << 2));
        } else {
            if (off > 124) return -1;
            emit16(c, (uint16_t)(f3 << 13) | (uint16_t)(((off >> 3) & 7) << 10) |
                           (uint16_t)((base - 8) << 7) |
                           (uint16_t)(((off >> 2) & 1) << 6) |
                           (uint16_t)(((off >> 6) & 1) << 5) |
                           (uint16_t)((r - 8) << 2));
        }
        return 0;
    }
    if (!strcmp(mn, "c.lwsp") || !strcmp(mn, "c.ldsp") ||
        !strcmp(mn, "c.swsp") || !strcmp(mn, "c.sdsp")) {
        if (nops != 2) return -1;
        int r = rr(ops[0]), base;
        long long off;
        if (r <= 0 || r > 31 || mem_of(ops[1], &base, &off) != 0 || base != 2)
            return -1;
        int isstore = !strcmp(mn, "c.swsp") || !strcmp(mn, "c.sdsp");
        int isld = !strcmp(mn, "c.ldsp") || !strcmp(mn, "c.sdsp");
        if (off < 0 || (off & (isld ? 7 : 3))) return -1;
        if (!isstore) {
            if (isld) {
                if (off > 504) return -1;
                emit16(c, 0x6000 | (uint16_t)(((off >> 5) & 1) << 12) |
                               (uint16_t)(r << 7) | (uint16_t)(((off >> 3) & 3) << 5) |
                               (uint16_t)(((off >> 6) & 7) << 2) | 2);
            } else {
                if (off > 252) return -1;
                emit16(c, 0x4000 | (uint16_t)(((off >> 5) & 1) << 12) |
                               (uint16_t)(r << 7) | (uint16_t)(((off >> 2) & 7) << 4) |
                               (uint16_t)(((off >> 7) & 3) << 2) | 2);
            }
        } else {
            if (isld) {
                if (off > 504) return -1;
                emit16(c, 0xE000 | (uint16_t)(((off >> 3) & 7) << 10) |
                               (uint16_t)(((off >> 6) & 7) << 7) |
                               (uint16_t)(r << 2) | 2);
            } else {
                if (off > 252) return -1;
                emit16(c, 0xC000 | (uint16_t)(((off >> 2) & 0xf) << 9) |
                               (uint16_t)(((off >> 6) & 3) << 7) |
                               (uint16_t)(r << 2) | 2);
            }
        }
        return 0;
    }
    if (!strcmp(mn, "c.slli") || !strcmp(mn, "c.srli") || !strcmp(mn, "c.srai") ||
        !strcmp(mn, "c.andi")) {
        if (nops != 2) return -1;
        int r = rr(ops[0]);
        long long imm = imm_of(ops[1]);
        if (r <= 0 || r > 31) return -1;
        if (!strcmp(mn, "c.slli")) {
            if (imm < 0 || imm > 63) return -1;
            emit16(c, (uint16_t)(((imm >> 5) & 1) << 12) | (uint16_t)(r << 7) |
                           (uint16_t)((imm & 31) << 2) | 2);
        } else if (!strcmp(mn, "c.andi")) {
            if (cr3(r) < 0 || imm < -32 || imm > 31) return -1;
            emit16(c, 0x8800 | (uint16_t)(((imm >> 5) & 1) << 12) |
                           (uint16_t)((r - 8) << 7) |
                           (uint16_t)((imm & 31) << 2) | 1);
        } else {
            if (cr3(r) < 0 || imm < 0 || imm > 63) return -1;
            int f2 = !strcmp(mn, "c.srai") ? 1 : 0;
            emit16(c, 0x8000 | (uint16_t)(f2 << 10) |
                           (uint16_t)(((imm >> 5) & 1) << 12) |
                           (uint16_t)((r - 8) << 7) |
                           (uint16_t)((imm & 31) << 2) | 1);
        }
        return 0;
    }
    {
        static const struct { const char *n; int f2, w; } rr2[] = {
            {"c.sub", 0, 0}, {"c.xor", 1, 0}, {"c.or", 2, 0}, {"c.and", 3, 0},
            {"c.subw", 0, 1}, {"c.addw", 1, 1},
        };
        for (size_t i = 0; i < sizeof rr2 / sizeof rr2[0]; i++) {
            if (strcmp(mn, rr2[i].n)) continue;
            if (nops != 2) return -1;
            int a = rr(ops[0]), b = rr(ops[1]);
            if (cr3(a) < 0 || cr3(b) < 0) return -1;
            emit16(c, 0x8C00 | (uint16_t)(rr2[i].w << 12) |
                           (uint16_t)(rr2[i].f2 << 5) |
                           (uint16_t)((a - 8) << 7) |
                           (uint16_t)((b - 8) << 2) | 1);
            return 0;
        }
    }
    if (!strcmp(mn, "c.j")) {
        if (nops != 1) return -1;
        emit16(c, 0xA001);
        asm_fix(c, FIX_BRANCH, trim(ops[0]), 0, 2);
        return 0;
    }
    if (!strcmp(mn, "c.beqz") || !strcmp(mn, "c.bnez")) {
        if (nops != 2) return -1;
        int rs = rr(ops[0]);
        if (cr3(rs) < 0) return -1;
        emit16(c, (uint16_t)((!strcmp(mn, "c.beqz") ? 6 : 7) << 13) |
                       (uint16_t)((rs - 8) << 7) | 1);
        asm_fix(c, FIX_BRANCH, trim(ops[1]), 0, 2);
        return 0;
    }
    if (!strcmp(mn, "c.jr") || !strcmp(mn, "c.jalr")) {
        if (nops != 1) return -1;
        int rs = rr(ops[0]);
        if (rs <= 0 || rs > 31) return -1;
        emit16(c, (uint16_t)(!strcmp(mn, "c.jalr") ? 0x9002 : 0x8002) |
                       (uint16_t)(rs << 7));
        return 0;
    }
    if (!strcmp(mn, "c.mv") || !strcmp(mn, "c.add")) {
        if (nops != 2) return -1;
        int rd = rr(ops[0]), rs = rr(ops[1]);
        if (rd <= 0 || rs <= 0 || rd > 31 || rs > 31) return -1;
        emit16(c, (uint16_t)(!strcmp(mn, "c.add") ? 0x9002 : 0x8002) |
                       (uint16_t)(rd << 7) | (uint16_t)(rs << 2));
        return 0;
    }
    return -1;
}

static int enc(AsmCtx *c, const char *mn, char ops[][128], int nops) {
    if (!strncmp(mn, "c.", 2)) return enc_c(c, mn, ops, nops);
    /* Keep 32-bit instructions 4-byte aligned when C instructions precede. */
    if (c->sec == SEC_TEXT && (asm_offset(c) & 2)) emit16(c, 0x0001);
    if (!strcmp(mn, "ecall")) { asm_emit_u32(c, 0x00000073u); return 0; }
    if (!strcmp(mn, "ebreak")) { asm_emit_u32(c, 0x00100073u); return 0; }
    if (!strcmp(mn, "fence")) { asm_emit_u32(c, 0x0FF0000Fu); return 0; }
    if (!strcmp(mn, "fence.i")) { asm_emit_u32(c, 0x0000100Fu); return 0; }
    if (!strcmp(mn, "ret")) {
        asm_emit_u32(c, e_i(OP_JALR, 0, 0, 1, 0));
        return 0;
    }
    if (!strcmp(mn, "nop")) {
        asm_emit_u32(c, e_i(OP_ALUI, 0, 0, 0, 0));
        return 0;
    }
    if (!strcmp(mn, "li")) {
        if (nops != 2) return -1;
        int rd = rr(ops[0]);
        if (rd < 0) return -1;
        emit_li(c, rd, imm_of(ops[1]));
        return 0;
    }
    if (!strcmp(mn, "la")) {
        if (nops != 2) return -1;
        int rd = rr(ops[0]);
        if (rd < 0) return -1;
        asm_emit_u32(c, e_u(OP_LUI, rd, 0));
        asm_emit_u32(c, e_i(OP_ALUI, rd, 0, rd, 0));
        asm_fix(c, FIX_ABS_INSN, trim(ops[1]), 0, 8);
        return 0;
    }
    if (!strcmp(mn, "mv")) {
        if (nops != 2) return -1;
        int rd = rr(ops[0]), rs = rr(ops[1]);
        if (rd < 0 || rs < 0) return -1;
        asm_emit_u32(c, e_i(OP_ALUI, rd, 0, rs, 0));
        return 0;
    }
    if (!strcmp(mn, "neg")) {
        if (nops != 2) return -1;
        int rd = rr(ops[0]), rs = rr(ops[1]);
        if (rd < 0 || rs < 0) return -1;
        asm_emit_u32(c, e_r(OP_ALU, rd, 0, 0, rs, 0x20));
        return 0;
    }
    if (!strcmp(mn, "j")) {
        if (nops != 1) return -1;
        asm_emit_u32(c, e_j(OP_JAL, 0, 0));
        asm_fix(c, FIX_BRANCH, trim(ops[0]), 0, 4);
        return 0;
    }
    if (!strcmp(mn, "jal")) {
        if (nops != 2) return -1;
        int rd = rr(ops[0]);
        if (rd < 0) return -1;
        asm_emit_u32(c, e_j(OP_JAL, rd, 0));
        asm_fix(c, FIX_BRANCH, trim(ops[1]), 0, 4);
        return 0;
    }
    if (!strcmp(mn, "jalr")) {
        if (nops != 2) return -1;
        int rd = rr(ops[0]);
        if (rd < 0) return -1;
        int base;
        long long disp;
        if (mem_of(ops[1], &base, &disp) != 0) return -1;
        if (!fits_i12(disp)) return -1;
        asm_emit_u32(c, e_i(OP_JALR, rd, 0, base, disp));
        return 0;
    }
    if (!strcmp(mn, "beq") || !strcmp(mn, "bne") || !strcmp(mn, "blt") ||
        !strcmp(mn, "bge") || !strcmp(mn, "bltu") || !strcmp(mn, "bgeu")) {
        if (nops != 3) return -1;
        int rs1 = rr(ops[0]), rs2 = rr(ops[1]);
        if (rs1 < 0 || rs2 < 0) return -1;
        int f3 = !strcmp(mn, "beq") ? 0 : !strcmp(mn, "bne") ? 1
                 : !strcmp(mn, "blt") ? 4 : !strcmp(mn, "bge") ? 5
                 : !strcmp(mn, "bltu") ? 6 : 7;
        asm_emit_u32(c, e_b(OP_BRANCH, f3, rs1, rs2, 0));
        asm_fix(c, FIX_BRANCH, trim(ops[2]), 0, 4);
        return 0;
    }
    if (!strcmp(mn, "bgt") || !strcmp(mn, "ble") || !strcmp(mn, "bgtu") ||
        !strcmp(mn, "bleu")) {
        if (nops != 3) return -1;
        int rs1 = rr(ops[1]), rs2 = rr(ops[0]);
        if (rs1 < 0 || rs2 < 0) return -1;
        int f3 = (!strcmp(mn, "bgt") || !strcmp(mn, "bgtu")) ? 4 : 5;
        if (!strcmp(mn, "bgtu") || !strcmp(mn, "bleu")) f3 += 2;
        asm_emit_u32(c, e_b(OP_BRANCH, f3, rs1, rs2, 0));
        asm_fix(c, FIX_BRANCH, trim(ops[2]), 0, 4);
        return 0;
    }
    if (!strcmp(mn, "lui")) {
        if (nops != 2) return -1;
        int rd = rr(ops[0]);
        if (rd < 0) return -1;
        asm_emit_u32(c, e_u(OP_LUI, rd, (uint32_t)imm_of(ops[1])));
        return 0;
    }
    if (!strcmp(mn, "auipc")) {
        if (nops != 2) return -1;
        int rd = rr(ops[0]);
        if (rd < 0) return -1;
        asm_emit_u32(c, e_u(OP_AUIPC, rd, (uint32_t)imm_of(ops[1])));
        return 0;
    }
    if (!strcmp(mn, "addi") || !strcmp(mn, "xori") || !strcmp(mn, "slti") ||
        !strcmp(mn, "sltiu") || !strcmp(mn, "ori") || !strcmp(mn, "andi")) {
        if (nops != 3) return -1;
        int rd = rr(ops[0]), rs1 = rr(ops[1]);
        if (rd < 0 || rs1 < 0) return -1;
        int f3 = !strcmp(mn, "addi") ? 0 : !strcmp(mn, "xori") ? 4
                 : !strcmp(mn, "slti") ? 2 : !strcmp(mn, "sltiu") ? 3
                 : !strcmp(mn, "ori") ? 6 : 7;
        long long imm = imm_of(ops[2]);
        if (!fits_i12(imm)) return -1;
        asm_emit_u32(c, e_i(OP_ALUI, rd, f3, rs1, imm));
        return 0;
    }
    if (!strcmp(mn, "ld") || !strcmp(mn, "lb") || !strcmp(mn, "lbu") ||
        !strcmp(mn, "lw") || !strcmp(mn, "lh") || !strcmp(mn, "lhu") ||
        !strcmp(mn, "lwu")) {
        if (nops != 2) return -1;
        int rd = rr(ops[0]);
        int base;
        long long disp;
        if (rd < 0 || mem_of(ops[1], &base, &disp) != 0) return -1;
        if (!fits_i12(disp)) return -1;
        int f3 = !strcmp(mn, "ld") ? 3 : !strcmp(mn, "lb") ? 0
                 : !strcmp(mn, "lbu") ? 4 : !strcmp(mn, "lw") ? 2
                 : !strcmp(mn, "lhu") ? 5 : !strcmp(mn, "lwu") ? 6 : 1;
        asm_emit_u32(c, e_i(OP_LOAD, rd, f3, base, disp));
        return 0;
    }
    if (!strcmp(mn, "sd") || !strcmp(mn, "sb") || !strcmp(mn, "sw") ||
        !strcmp(mn, "sh")) {
        if (nops != 2) return -1;
        int rs = rr(ops[0]);
        int base;
        long long disp;
        if (rs < 0 || mem_of(ops[1], &base, &disp) != 0) return -1;
        if (!fits_i12(disp)) return -1;
        int f3 = !strcmp(mn, "sd") ? 3 : !strcmp(mn, "sb") ? 0
                 : !strcmp(mn, "sw") ? 2 : 1;
        asm_emit_u32(c, e_s(OP_STORE, f3, base, rs, disp));
        return 0;
    }
    if (!strcmp(mn, "slli") || !strcmp(mn, "srli") || !strcmp(mn, "srai")) {
        if (nops != 3) return -1;
        int rd = rr(ops[0]), rs = rr(ops[1]);
        long long sh = imm_of(ops[2]);
        if (rd < 0 || rs < 0 || sh < 0 || sh > 63) return -1;
        int f3 = !strcmp(mn, "slli") ? 1 : 5;
        int f6 = !strcmp(mn, "srai") ? 0x10 : 0;
        asm_emit_u32(c, e_shift(OP_ALUI, rd, f3, rs, (int)sh, f6));
        return 0;
    }
    if (!strcmp(mn, "addiw")) {
        if (nops != 3) return -1;
        int rd = rr(ops[0]), rs = rr(ops[1]);
        if (rd < 0 || rs < 0) return -1;
        long long imm = imm_of(ops[2]);
        if (!fits_i12(imm)) return -1;
        asm_emit_u32(c, e_i(OP_ALUIW, rd, 0, rs, imm));
        return 0;
    }
    if (!strcmp(mn, "slliw") || !strcmp(mn, "srliw") || !strcmp(mn, "sraiw")) {
        if (nops != 3) return -1;
        int rd = rr(ops[0]), rs = rr(ops[1]);
        long long sh = imm_of(ops[2]);
        if (rd < 0 || rs < 0 || sh < 0 || sh > 31) return -1;
        int f3 = !strcmp(mn, "slliw") ? 1 : 5;
        int f7 = !strcmp(mn, "sraiw") ? 0x20 : 0;
        asm_emit_u32(c, e_r(OP_ALUIW, rd, f3, rs, (int)sh, f7));
        return 0;
    }
    if (!strcmp(mn, "not") || !strcmp(mn, "sext.w")) {
        if (nops != 2) return -1;
        int rd = rr(ops[0]), rs = rr(ops[1]);
        if (rd < 0 || rs < 0) return -1;
        if (!strcmp(mn, "not"))
            asm_emit_u32(c, e_i(OP_ALUI, rd, 4, rs, -1));
        else
            asm_emit_u32(c, e_i(OP_ALUIW, rd, 0, rs, 0));
        return 0;
    }
    if (!strcmp(mn, "call") || !strcmp(mn, "tail")) {
        if (nops != 1) return -1;
        asm_emit_u32(c, e_j(OP_JAL, !strcmp(mn, "call") ? 1 : 0, 0));
        asm_fix(c, FIX_BRANCH, trim(ops[0]), 0, 4);
        return 0;
    }
    if (!strcmp(mn, "jr")) {
        if (nops != 1) return -1;
        int rs = rr(ops[0]);
        if (rs < 0) return -1;
        asm_emit_u32(c, e_i(OP_JALR, 0, 0, rs, 0));
        return 0;
    }
    if (!strcmp(mn, "csrrw") || !strcmp(mn, "csrrs") || !strcmp(mn, "csrrc") ||
        !strcmp(mn, "csrrwi") || !strcmp(mn, "csrrsi") || !strcmp(mn, "csrrci")) {
        if (nops != 3) return -1;
        int rd = rr(ops[0]);
        long long csr = imm_of(ops[1]);
        if (rd < 0 || csr < 0 || csr > 4095) return -1;
        int immform = strchr(mn, 'i') != NULL;
        int rs = immform ? (int)imm_of(ops[2]) : rr(ops[2]);
        if (rs < 0 || rs > 31) return -1;
        int f3 = !strncmp(mn, "csrrw", 5) ? 1
                 : !strncmp(mn, "csrrs", 5) ? 2 : 3;
        if (immform) f3 += 4;
        asm_emit_u32(c, e_csr(rd, f3, rs, (int)csr));
        return 0;
    }
    if (!strcmp(mn, "rdcycle") || !strcmp(mn, "rdtime") || !strcmp(mn, "rdinstret")) {
        if (nops != 1) return -1;
        int rd = rr(ops[0]);
        if (rd < 0) return -1;
        int csr = !strcmp(mn, "rdcycle") ? 0xC00 : !strcmp(mn, "rdtime") ? 0xC01 : 0xC02;
        asm_emit_u32(c, e_csr(rd, 2, 0, csr));
        return 0;
    }
    {
        static const struct { const char *n; int f5, f3; int has_rs2; } amos[] = {
            {"lr.w", 0x02, 2, 0}, {"lr.d", 0x02, 3, 0},
            {"sc.w", 0x03, 2, 1}, {"sc.d", 0x03, 3, 1},
            {"amoswap.w", 0x01, 2, 1}, {"amoswap.d", 0x01, 3, 1},
            {"amoadd.w", 0x00, 2, 1}, {"amoadd.d", 0x00, 3, 1},
            {"amoxor.w", 0x04, 2, 1}, {"amoxor.d", 0x04, 3, 1},
            {"amoand.w", 0x0C, 2, 1}, {"amoand.d", 0x0C, 3, 1},
            {"amoor.w", 0x08, 2, 1}, {"amoor.d", 0x08, 3, 1},
            {"amomin.w", 0x10, 2, 1}, {"amomin.d", 0x10, 3, 1},
            {"amomax.w", 0x14, 2, 1}, {"amomax.d", 0x14, 3, 1},
            {"amominu.w", 0x18, 2, 1}, {"amominu.d", 0x18, 3, 1},
            {"amomaxu.w", 0x1C, 2, 1}, {"amomaxu.d", 0x1C, 3, 1},
        };
        for (size_t i = 0; i < sizeof amos / sizeof amos[0]; i++) {
            if (strcmp(mn, amos[i].n)) continue;
            int base = -1;
            long long disp = 0;
            int rd = rr(ops[0]);
            int rs2 = 0;
            if (rd < 0) return -1;
            if (amos[i].has_rs2) {
                if (nops != 3) return -1;
                rs2 = rr(ops[1]);
                if (rs2 < 0 || mem_of(ops[2], &base, &disp) != 0 || disp != 0)
                    return -1;
            } else {
                if (nops != 2) return -1;
                if (mem_of(ops[1], &base, &disp) != 0 || disp != 0) return -1;
            }
            asm_emit_u32(c, e_amo(amos[i].f5, rd, amos[i].f3, base, rs2));
            return 0;
        }
    }
    {
        static const struct { const char *n; int f3, f7; uint32_t op; } bmi[] = {
            {"andn", 7, 0x20, OP_ALU}, {"orn", 6, 0x20, OP_ALU},
            {"xnor", 4, 0x20, OP_ALU}, {"min", 4, 0x05, OP_ALU},
            {"minu", 5, 0x05, OP_ALU}, {"max", 6, 0x05, OP_ALU},
            {"maxu", 7, 0x05, OP_ALU}, {"rol", 1, 0x30, OP_ALU},
            {"ror", 5, 0x30, OP_ALU},  {"bset", 1, 0x14, OP_ALU},
            {"bclr", 1, 0x24, OP_ALU}, {"binv", 1, 0x34, OP_ALU},
            {"bext", 5, 0x24, OP_ALU}, {"sh1add", 2, 0x10, OP_ALU},
            {"sh2add", 4, 0x10, OP_ALU}, {"sh3add", 6, 0x10, OP_ALU},
            {"czero.eqz", 5, 0x07, OP_ALU}, {"czero.nez", 7, 0x07, OP_ALU},
            {"add.uw", 0, 0x04, OP_ALUW},
            /* Official-LinxISA-style scalar spellings (teaching encodings). */
            {"addw", 0, 0x00, OP_ALUW}, {"subw", 0, 0x20, OP_ALUW},
            {"sllw", 1, 0x00, OP_ALUW}, {"srlw", 5, 0x00, OP_ALUW},
            {"sraw", 5, 0x20, OP_ALUW}, {"mulw", 0, 0x01, OP_ALUW},
            {"divw", 4, 0x01, OP_ALUW}, {"divuw", 5, 0x01, OP_ALUW},
            {"remw", 6, 0x01, OP_ALUW}, {"remuw", 7, 0x01, OP_ALUW},
            {"muluw", 0, 0x05, OP_ALUW},
            {"mulu", 0, 0x01, OP_ALU},
        };
        for (size_t i = 0; i < sizeof bmi / sizeof bmi[0]; i++) {
            if (strcmp(mn, bmi[i].n)) continue;
            if (nops != 3) return -1;
            int rd = rr(ops[0]), rs1 = rr(ops[1]), rs2 = rr(ops[2]);
            if (rd < 0 || rs1 < 0 || rs2 < 0) return -1;
            asm_emit_u32(c, e_r((int)bmi[i].op, rd, bmi[i].f3, rs1, rs2,
                               bmi[i].f7));
            return 0;
        }
    }
    if (!strcmp(mn, "zext.w") || !strcmp(mn, "zext.h")) {
        if (nops != 2) return -1;
        int rd = rr(ops[0]), rs = rr(ops[1]);
        if (rd < 0 || rs < 0) return -1;
        int f3 = !strcmp(mn, "zext.h") ? 4 : 0;
        asm_emit_u32(c, e_r(OP_ALUW, rd, f3, rs, 0, 0x04));
        return 0;
    }
    {
        static const struct { const char *n; int f3, f12; } f12ops[] = {
            {"clz", 1, 0x600}, {"ctz", 1, 0x601}, {"cpop", 1, 0x602},
            {"sext.b", 1, 0x604}, {"sext.h", 1, 0x605},
            {"orc.b", 5, 0x287}, {"rev8", 5, 0x6b8},
        };
        for (size_t i = 0; i < sizeof f12ops / sizeof f12ops[0]; i++) {
            if (strcmp(mn, f12ops[i].n)) continue;
            if (nops != 2) return -1;
            int rd = rr(ops[0]), rs = rr(ops[1]);
            if (rd < 0 || rs < 0) return -1;
            asm_emit_u32(c, e_f12(OP_ALUI, rd, f12ops[i].f3, rs,
                                  f12ops[i].f12));
            return 0;
        }
    }
    if (!strcmp(mn, "rori")) {
        if (nops != 3) return -1;
        int rd = rr(ops[0]), rs = rr(ops[1]);
        long long sh = imm_of(ops[2]);
        if (rd < 0 || rs < 0 || sh < 0 || sh > 63) return -1;
        asm_emit_u32(c, e_f12(OP_ALUI, rd, 5, rs, 0x600 | (int)sh));
        return 0;
    }
    if (!strcmp(mn, "bseti") || !strcmp(mn, "bclri") ||
        !strcmp(mn, "binvi") || !strcmp(mn, "bexti")) {
        if (nops != 3) return -1;
        int rd = rr(ops[0]), rs = rr(ops[1]);
        long long sh = imm_of(ops[2]);
        if (rd < 0 || rs < 0 || sh < 0 || sh > 63) return -1;
        int f7 = !strcmp(mn, "bseti") ? 0x14 : !strcmp(mn, "bclri") ? 0x24
                 : !strcmp(mn, "binvi") ? 0x34 : 0x24;
        int f3 = !strcmp(mn, "bexti") ? 5 : 1;
        asm_emit_u32(c, e_r(OP_ALUI, rd, f3, rs, (int)sh, f7));
        return 0;
    }
    if (!strcmp(mn, "slli.uw")) {
        if (nops != 3) return -1;
        int rd = rr(ops[0]), rs = rr(ops[1]);
        long long sh = imm_of(ops[2]);
        if (rd < 0 || rs < 0 || sh < 0 || sh > 63) return -1;
        asm_emit_u32(c, e_shift(OP_ALUIW, rd, 1, rs, (int)sh, 0x04));
        return 0;
    }
    {
        static const struct { const char *n; uint32_t w; } sys[] = {
            {"mret", 0x30200073u}, {"sret", 0x10200073u},
            {"uret", 0x00200073u}, {"wfi", 0x10500073u},
            {"pause", 0x0100000Fu}, {"fence.tso", 0x8330000Fu},
            {"unimp", 0x00000000u},
        };
        for (size_t i = 0; i < sizeof sys / sizeof sys[0]; i++) {
            if (strcmp(mn, sys[i].n)) continue;
            asm_emit_u32(c, sys[i].w);
            return 0;
        }
    }
    if (!strcmp(mn, "sfence.vma")) {
        int rs1v = 0, rs2v = 0;
        if (nops == 2) {
            rs1v = rr(ops[0]);
            rs2v = rr(ops[1]);
            if (rs1v < 0 || rs2v < 0) return -1;
        } else if (nops != 0) return -1;
        asm_emit_u32(c, 0x12000073u | (uint32_t)rs2v << 20 |
                            (uint32_t)rs1v << 15);
        return 0;
    }
    static const struct { const char *n; int f3, f7; } alu[] = {
        {"add", 0, 0x00}, {"sub", 0, 0x20}, {"sll", 1, 0x00}, {"slt", 2, 0x00},
        {"sltu", 3, 0x00}, {"xor", 4, 0x00}, {"srl", 5, 0x00}, {"or", 6, 0x00},
        {"and", 7, 0x00}, {"mul", 0, 0x01}, {"mulh", 1, 0x01},
        {"mulhsu", 2, 0x01}, {"mulhu", 3, 0x01}, {"div", 4, 0x01},
        {"divu", 5, 0x01}, {"rem", 6, 0x01}, {"remu", 7, 0x01},
        {"sra", 5, 0x20},
    };
    for (size_t i = 0; i < sizeof alu / sizeof alu[0]; i++) {
        if (strcmp(mn, alu[i].n)) continue;
        if (nops != 3) return -1;
        int rd = rr(ops[0]), rs1 = rr(ops[1]), rs2 = rr(ops[2]);
        if (rd < 0 || rs1 < 0 || rs2 < 0) return -1;
        asm_emit_u32(c, e_r(OP_ALU, rd, alu[i].f3, rs1, rs2, alu[i].f7));
        return 0;
    }
    fprintf(stderr, "%s:%d: unknown instruction '%s'\n", c->file, c->line, mn);
    return -1;
}

/* ------------------------------------------------------------------ */
static void patch_abs(unsigned char *p, int size, int64_t v) {
    (void)size;
    uint32_t hi = (uint32_t)((v + 0x800) >> 12);
    uint32_t lo = (uint32_t)(v & 0xfff);
    uint32_t w0 = get_u32(p);
    uint32_t w1 = get_u32(p + 4);
    w0 = (w0 & 0x00000fff) | ((hi & 0xfffff) << 12);
    w1 = (w1 & 0x000fffff) | ((lo & 0xfff) << 20);
    put_u32(p, w0);
    put_u32(p + 4, w1);
}

static int patch_branch(unsigned char *p, int size, int64_t S, int64_t P) {
    (void)size;
    uint16_t h = get_u16(p);
    if ((h & 3) != 3) {
        int64_t off = S - P;
        int f3 = (h >> 13) & 7;
        if (f3 == 5) { /* c.j: 12-bit signed even offset */
            if ((off & 1) || off < -2048 || off > 2046) return 0;
            put_u16(p, (uint16_t)(0xA001 | cj_enc(off)));
        } else if (f3 == 6 || f3 == 7) { /* c.beqz/c.bnez: 9-bit signed even */
            if ((off & 1) || off < -256 || off > 254) return 0;
            int rs1p = 8 + ((h >> 7) & 7);
            put_u16(p, (uint16_t)(cb_enc(off, rs1p, f3) | 1));
        }
        return 1;
    }
    uint32_t w = get_u32(p);
    int64_t off = S - P;
    if ((w & 0x7f) == OP_JAL) {          /* JAL: 21-bit signed even */
        if ((off & 1) || off < -(1LL << 20) || off > (1LL << 20) - 2) return 0;
        uint32_t v = (uint32_t)off;
        uint32_t imm = ((v >> 20) & 1) << 31 | ((v >> 1) & 0x3ff) << 21 |
                       ((v >> 11) & 1) << 20 | ((v >> 12) & 0xff) << 12;
        w = (w & 0x00000fff) | imm;
    } else if ((w & 0x7f) == OP_BRANCH) { /* BRANCH: 13-bit signed even */
        if ((off & 1) || off < -4096 || off > 4094) return 0;
        uint32_t v = (uint32_t)off;
        uint32_t imm = ((v >> 12) & 1) << 31 | ((v >> 5) & 0x3f) << 25 |
                       ((v >> 1) & 0xf) << 8 | ((v >> 11) & 1) << 7;
        w = (w & 0x01fff07f) | imm;
    }
    put_u32(p, w);
    return 1;
}

/* ------------------------------------------------------------------ */
static int64_t ci_imm6(uint16_t h) {
    return sext((((h >> 12) & 1) << 5) | ((h >> 2) & 31), 6);
}
static int64_t cj_imm(uint16_t h) {
    uint64_t v = 0;
    v |= (uint64_t)((h >> 12) & 1) << 11;
    v |= (uint64_t)((h >> 11) & 1) << 4;
    v |= (uint64_t)((h >> 9) & 3) << 8;
    v |= (uint64_t)((h >> 8) & 1) << 10;
    v |= (uint64_t)((h >> 7) & 1) << 6;
    v |= (uint64_t)((h >> 6) & 1) << 7;
    v |= (uint64_t)((h >> 3) & 7) << 1;
    v |= (uint64_t)((h >> 2) & 1) << 5;
    return sext(v, 12);
}
static int64_t cb_imm(uint16_t h) {
    uint64_t v = 0;
    v |= (uint64_t)((h >> 12) & 1) << 8;
    v |= (uint64_t)((h >> 10) & 3) << 3;
    v |= (uint64_t)((h >> 5) & 3) << 6;
    v |= (uint64_t)((h >> 3) & 3) << 1;
    v |= (uint64_t)((h >> 2) & 1) << 5;
    return sext(v, 9);
}

/* Execute a 16-bit RVC instruction. Returns 1 if it set pc, 0 otherwise,
 * -1 on an illegal encoding (the caller halts). */
static int emu_c(Cpu *c, uint16_t h, uint64_t pc0) {
    uint64_t *x = c->x;
    int q = h & 3, f3 = (h >> 13) & 7;
    if (h == 0x0000) return -1; /* unimp */
    if (q == 0) {
        if (f3 == 0) { /* c.addi4spn */
            uint32_t imm = (uint32_t)(((h >> 12) & 1) << 5) |
                           (uint32_t)(((h >> 11) & 1) << 4) |
                           (uint32_t)(((h >> 7) & 0xf) << 6) |
                           (uint32_t)(((h >> 6) & 1) << 2) |
                           (uint32_t)(((h >> 5) & 1) << 3);
            if (!imm) return -1;
            int rd = 8 + ((h >> 2) & 7);
            x[rd] = x[2] + imm;
        } else if (f3 == 2 || f3 == 3 || f3 == 6 || f3 == 7) {
            int isld = f3 == 3 || f3 == 7;
            int base = 8 + ((h >> 7) & 7);
            int r = 8 + ((h >> 2) & 7);
            uint64_t imm = isld
                ? (uint64_t)((((h >> 10) & 7) << 3) | (((h >> 5) & 3) << 6))
                : (uint64_t)((((h >> 10) & 7) << 3) | (((h >> 6) & 1) << 2) |
                             (((h >> 5) & 1) << 6));
            uint64_t addr = x[base] + imm;
            if (f3 == 2) x[r] = (uint64_t)(int64_t)(int32_t)mem_rd32(c, addr);
            else if (f3 == 3) x[r] = mem_rd64(c, addr);
            else if (f3 == 6) mem_wr32(c, addr, (uint32_t)x[r]);
            else mem_wr64(c, addr, x[r]);
        } else return -1;
    } else if (q == 1) {
        if (f3 == 0 || f3 == 1 || f3 == 2) {
            int rd = (h >> 7) & 31;
            int64_t imm = ci_imm6(h);
            if (f3 == 0) {
                if (rd == 0) { if (imm) return -1; }
                else x[rd] += (uint64_t)imm;
            } else if (f3 == 1) {
                if (rd == 0) return -1;
                x[rd] = (uint64_t)(int64_t)(int32_t)((uint32_t)x[rd] + (uint32_t)imm);
            } else {
                if (rd == 0) { }
                else x[rd] = (uint64_t)imm;
            }
        } else if (f3 == 3) {
            int rd = (h >> 7) & 31;
            if (rd == 2) {
                uint64_t iv = ((uint64_t)((h >> 12) & 1) << 9) |
                              ((uint64_t)((h >> 6) & 1) << 4) |
                              ((uint64_t)((h >> 5) & 1) << 6) |
                              ((uint64_t)((h >> 4) & 3) << 7) |
                              ((uint64_t)((h >> 2) & 1) << 5);
                int64_t imm = sext(iv, 10);
                if (!imm) return -1;
                x[2] += (uint64_t)imm;
            } else {
                int64_t iv = (((h >> 12) & 1) << 5) | ((h >> 2) & 31);
                if (rd == 0) return -1;
                x[rd] = (uint64_t)sext((uint64_t)(iv << 12), 18);
            }
        } else if (f3 == 4) {
            int sub = (h >> 10) & 3;
            if (sub != 3) {
                int r = 8 + ((h >> 7) & 7);
                unsigned sh = (unsigned)(((h >> 12) & 1) << 5) |
                              (unsigned)((h >> 2) & 31);
                if (sub == 0) x[r] >>= sh;
                else if (sub == 1) x[r] = (uint64_t)((int64_t)x[r] >> sh);
                else x[r] &= (uint64_t)ci_imm6(h);
            } else {
                int a = 8 + ((h >> 7) & 7), b = 8 + ((h >> 2) & 7);
                int f2 = (h >> 5) & 3, w = (h >> 12) & 1;
                if (!w) {
                    if (f2 == 0) x[a] -= x[b];
                    else if (f2 == 1) x[a] ^= x[b];
                    else if (f2 == 2) x[a] |= x[b];
                    else x[a] &= x[b];
                } else {
                    if (f2 == 0) x[a] = (uint64_t)(int64_t)(int32_t)((uint32_t)x[a] - (uint32_t)x[b]);
                    else if (f2 == 1) x[a] = (uint64_t)(int64_t)(int32_t)((uint32_t)x[a] + (uint32_t)x[b]);
                    else return -1;
                }
            }
        } else if (f3 == 5) {
            c->pc = pc0 + (uint64_t)cj_imm(h);
            return 1;
        } else {
            int r = 8 + ((h >> 7) & 7);
            int take = f3 == 6 ? x[r] == 0 : x[r] != 0;
            if (take) { c->pc = pc0 + (uint64_t)cb_imm(h); return 1; }
        }
    } else if (q == 2) {
        if (f3 == 0) {
            int rd = (h >> 7) & 31;
            unsigned sh = (unsigned)(((h >> 12) & 1) << 5) |
                          (unsigned)((h >> 2) & 31);
            if (rd == 0) { }
            else x[rd] <<= sh;
        } else if (f3 == 2 || f3 == 3) {
            int rd = (h >> 7) & 31;
            if (rd == 0) return -1;
            uint64_t imm = f3 == 2
                ? (uint64_t)((((h >> 12) & 1) << 5) | (((h >> 4) & 7) << 2) |
                             (((h >> 2) & 3) << 6))
                : (uint64_t)((((h >> 12) & 1) << 5) | (((h >> 5) & 3) << 3) |
                             (((h >> 2) & 7) << 6));
            uint64_t addr = x[2] + imm;
            x[rd] = f3 == 2 ? (uint64_t)(int64_t)(int32_t)mem_rd32(c, addr)
                            : mem_rd64(c, addr);
        } else if (f3 == 4) {
            int bit12 = (h >> 12) & 1, rd = (h >> 7) & 31, rs2 = (h >> 2) & 31;
            if (!bit12) {
                if (rs2 == 0) {
                    if (rd == 0) return -1;
                    c->pc = x[rd];
                    return 1;
                }
                if (rd == 0) return -1;
                x[rd] = x[rs2];
            } else {
                if (rs2 == 0) {
                    if (rd == 0) {
                        if (c->log) fprintf(c->log, "[emu] c.ebreak\n");
                        c->halted = 1;
                        c->exit_code = 0;
                        return 1;
                    }
                    x[1] = pc0 + 2;
                    c->pc = x[rd];
                    return 1;
                }
                if (rd == 0) return -1;
                x[rd] += x[rs2];
            }
        } else if (f3 == 6 || f3 == 7) {
            int rs2 = (h >> 2) & 31;
            uint64_t imm = f3 == 6
                ? (uint64_t)((((h >> 9) & 0xf) << 2) | (((h >> 7) & 3) << 6))
                : (uint64_t)((((h >> 10) & 7) << 3) | (((h >> 7) & 7) << 6));
            uint64_t addr = x[2] + imm;
            if (f3 == 6) mem_wr32(c, addr, (uint32_t)x[rs2]);
            else mem_wr64(c, addr, x[rs2]);
        } else return -1;
    } else return -1;
    x[0] = 0;
    return 0;
}

static int emu(Cpu *c) {
    while (!c->halted) {
        if (++c->steps > 50000000LL) {
            fprintf(stderr, "[emu] instruction limit reached\n");
            c->halted = 1;
            c->exit_code = 124;
            return 1;
        }
        uint64_t pc0 = c->pc;
        uint16_t h0 = mem_rd16(c, pc0);
        if (c->halted) return 1;
        if ((h0 & 3) != 3) {
            int flow = emu_c(c, h0, pc0);
            if (flow < 0) {
                fprintf(stderr, "[emu] %s: illegal compressed 0x%04x at 0x%"
                        PRIx64 "\n", "riscv64", h0, pc0);
                c->halted = 1;
                c->exit_code = 125;
                return 1;
            }
            if (c->halted) return 1;
            if (!flow) c->pc = pc0 + 2;
            continue;
        }
        uint32_t w = h0 | ((uint32_t)mem_rd16(c, pc0 + 2) << 16);
        c->pc = pc0 + 4;
        uint32_t op = w & 0x7f, rd = (w >> 7) & 31, f3 = (w >> 12) & 7,
                 rs1 = (w >> 15) & 31, rs2 = (w >> 20) & 31, f7 = w >> 25;
        if (getenv("MYTRACE"))
            fprintf(stderr, "[rv] pc=0x%" PRIx64 " w=0x%08x x5=%" PRIu64
                    " x6=%" PRIu64 " x7=%" PRIu64 " x10=%" PRIu64 "\n",
                    pc0, w, c->x[5], c->x[6], c->x[7], c->x[10]);
        uint64_t *x = c->x;
        if (op == OP_ALUI) {
            int64_t imm = sext((w >> 20) & 0xfff, 12);
            uint64_t a = x[rs1], r = 0;
            int ok = 1;
            if (f3 == 1) {
                uint32_t f12 = (w >> 20) & 0xfff;
                if (f12 < 0x40) r = a << (f12 & 0x3f);
                else if (f12 >= 0x280 && f12 <= 0x2bf)
                    r = a | (1ULL << (f12 & 0x3f));
                else if (f12 >= 0x480 && f12 <= 0x4bf)
                    r = a & ~(1ULL << (f12 & 0x3f));
                else if (f12 >= 0x680 && f12 <= 0x6bf)
                    r = a ^ (1ULL << (f12 & 0x3f));
                else if (f12 == 0x600) {
                    r = 64;
                    for (int k = 63; k >= 0; k--)
                        if ((a >> k) & 1) { r = (uint64_t)(63 - k); break; }
                } else if (f12 == 0x601) {
                    r = 64;
                    for (int k = 0; k < 64; k++)
                        if ((a >> k) & 1) { r = (uint64_t)k; break; }
                } else if (f12 == 0x602) {
                    r = (uint64_t)__builtin_popcountll(a);
                } else if (f12 == 0x604) {
                    r = (uint64_t)(int64_t)(int8_t)a;
                } else if (f12 == 0x605) {
                    r = (uint64_t)(int64_t)(int16_t)a;
                } else ok = 0;
            } else if (f3 == 5) {
                uint32_t f12 = (w >> 20) & 0xfff;
                if (f12 == 0x287) {
                    r = 0;
                    for (int k = 0; k < 8; k++)
                        if ((a >> (8 * k)) & 0xff) r |= 0xffULL << (8 * k);
                } else if (f12 == 0x6b8) {
                    for (int k = 0; k < 8; k++)
                        r |= ((a >> (8 * k)) & 0xff) << (56 - 8 * k);
                } else if (f12 >= 0x480 && f12 <= 0x4bf) {
                    r = (a >> (f12 & 0x3f)) & 1; /* bexti */
                } else {
                    unsigned sh = f12 & 0x3f;
                    unsigned top = f12 >> 6;
                    if (top == 0x00) r = a >> sh;
                    else if (top == 0x10) r = (uint64_t)((int64_t)a >> sh);
                    else if (top == 0x18) r = sh ? ((a >> sh) | (a << (64 - sh))) : a;
                    else ok = 0;
                }
            } else {
                switch (f3) {
                case 0: r = a + (uint64_t)imm; break;
                case 2: r = ((int64_t)a < imm) ? 1 : 0; break;
                case 3: r = (a < (uint64_t)imm) ? 1 : 0; break;
                case 4: r = a ^ (uint64_t)imm; break;
                case 6: r = a | (uint64_t)imm; break;
                case 7: r = a & (uint64_t)imm; break;
                default: ok = 0; break;
                }
            }
            if (!ok) goto bad;
            if (rd) x[rd] = r;
        } else if (op == OP_ALUIW) {
            int64_t imm = sext((w >> 20) & 0xfff, 12);
            if (f3 == 1 && ((w >> 26) & 0x3f) == 0x04) {
                /* slli.uw: zero-extend low 32 bits, shift in 64-bit domain */
                unsigned sh = (w >> 20) & 0x3f;
                if (rd) x[rd] = (uint64_t)(uint32_t)x[rs1] << sh;
            } else {
                uint32_t a32 = (uint32_t)x[rs1];
                uint32_t r32 = 0;
                int ok = 1;
                if (f3 == 0) r32 = a32 + (uint32_t)imm;
                else if (f3 == 1) {
                    unsigned sh = (w >> 20) & 0x1f;
                    if ((w >> 25) == 0x00) r32 = a32 << sh;  /* slliw */
                    else ok = 0;
                } else if (f3 == 5) {
                    unsigned sh = (w >> 20) & 0x1f;
                    if ((w >> 25) == 0x20) r32 = (uint32_t)((int32_t)a32 >> sh);
                    else if ((w >> 25) == 0x00) r32 = a32 >> sh;
                    else ok = 0;
                } else ok = 0;
                if (!ok) goto bad;
                if (rd) x[rd] = (uint64_t)(int64_t)(int32_t)r32;
            }
        } else if (op == OP_ALU || op == OP_ALUW) {
            uint64_t a = x[rs1], b = x[rs2], r = 0;
            int ok = 1;
            if (op == OP_ALUW) {
                uint32_t a32 = (uint32_t)a, b32 = (uint32_t)b;
                if (f7 == 0x04 && f3 == 0) {
                    if (rs2 == 0) r = a32;                     /* zext.w */
                    else r = (uint64_t)a32 + b32;              /* add.uw */
                } else if (f7 == 0x04 && f3 == 4 && rs2 == 0) {
                    r = a & 0xffff;                            /* zext.h */
                } else if (f7 == 0x00) {
                    if (f3 == 0) r = (uint64_t)(int64_t)(int32_t)(a32 + b32);
                    else if (f3 == 1) r = (uint64_t)(int64_t)(int32_t)(a32 << (b32 & 31));
                    else if (f3 == 5) r = (uint64_t)(int64_t)(int32_t)(a32 >> (b32 & 31));
                    else ok = 0;
                } else if (f7 == 0x20) {
                    if (f3 == 0) r = (uint64_t)(int64_t)(int32_t)(a32 - b32);
                    else if (f3 == 5) r = (uint64_t)(int64_t)((int32_t)a32 >> (b32 & 31));
                    else ok = 0;
                } else if (f7 == 0x01) {
                    switch (f3) {
                    case 0: r = (uint64_t)(int64_t)(int32_t)(a32 * b32); break;
                    case 4:
                        r = !b32 ? ~0ULL
                            : (a32 == 0x80000000u && b32 == 0xffffffffu)
                                  ? (uint64_t)(int64_t)INT32_MIN
                                  : (uint64_t)(int64_t)((int32_t)a32 / (int32_t)b32);
                        break;
                    case 5: r = !b32 ? ~0ULL
                                   : (uint64_t)(int64_t)(int32_t)(a32 / b32);
                        break;
                    case 6:
                        r = !b32 ? (uint64_t)(int64_t)(int32_t)a32
                            : (a32 == 0x80000000u && b32 == 0xffffffffu) ? 0
                            : (uint64_t)(int64_t)((int32_t)a32 % (int32_t)b32);
                        break;
                    case 7: r = !b32 ? (uint64_t)(int64_t)(int32_t)a32
                                   : (uint64_t)(int64_t)(int32_t)(a32 % b32);
                        break;
                    default: ok = 0; break;
                    }
                } else if (f7 == 0x05 && f3 == 0) {
                    r = (uint64_t)(a32 * b32);                 /* muluw */
                } else ok = 0;
            } else if (f7 == 0x00) {
                switch (f3) {
                case 0: r = a + b; break;
                case 1: r = a << (b & 63); break;
                case 2: r = (int64_t)a < (int64_t)b ? 1 : 0; break;
                case 3: r = a < b ? 1 : 0; break;
                case 4: r = a ^ b; break;
                case 5: r = a >> (b & 63); break;
                case 6: r = a | b; break;
                case 7: r = a & b; break;
                default: ok = 0; break;
                }
            } else if (f7 == 0x20) {
                switch (f3) {
                case 0: r = a - b; break;
                case 4: r = ~(a ^ b); break;
                case 5: r = (uint64_t)((int64_t)a >> (b & 63)); break;
                case 6: r = a | ~b; break;
                case 7: r = a & ~b; break;
                default: ok = 0; break;
                }
            } else if (f7 == 0x05) {
                switch (f3) {
                case 4: r = (int64_t)a < (int64_t)b ? a : b; break;
                case 5: r = a < b ? a : b; break;
                case 6: r = (int64_t)a > (int64_t)b ? a : b; break;
                case 7: r = a > b ? a : b; break;
                default: ok = 0; break;
                }
            } else if (f7 == 0x30) {
                unsigned sh = b & 63;
                if (f3 == 1) r = sh ? ((a << sh) | (a >> (64 - sh))) : a;
                else if (f3 == 5) r = sh ? ((a >> sh) | (a << (64 - sh))) : a;
                else ok = 0;
            } else if (f7 == 0x14 && f3 == 1) {
                r = a | (1ULL << (b & 63));
            } else if (f7 == 0x24 && f3 == 1) {
                r = a & ~(1ULL << (b & 63));
            } else if (f7 == 0x24 && f3 == 5) {
                r = (a >> (b & 63)) & 1;
            } else if (f7 == 0x34 && f3 == 1) {
                r = a ^ (1ULL << (b & 63));
            } else if (f7 == 0x10) {
                unsigned sh;
                if (f3 == 2) sh = 1;
                else if (f3 == 4) sh = 2;
                else if (f3 == 6) sh = 3;
                else { sh = 0; ok = 0; }
                if (ok) r = (a << sh) + b;
            } else if (f7 == 0x07) {
                if (f3 == 5) r = (b == 0) ? 0 : a;      /* czero.eqz */
                else if (f3 == 7) r = (b != 0) ? 0 : a; /* czero.nez */
                else ok = 0;
            } else if (f7 == 0x01) {
                switch (f3) {
                case 0: r = a * b; break;
                case 1: { __int128 p = (__int128)(int64_t)a * (int64_t)b; r = (uint64_t)(p >> 64); break; }
                case 2: { __int128 p = (__int128)(int64_t)a * (uint64_t)b; r = (uint64_t)(p >> 64); break; }
                case 3: { unsigned __int128 p = (unsigned __int128)a * b; r = (uint64_t)(p >> 64); break; }
                case 4:
                    if (!b) r = ~0ULL;
                    else if ((int64_t)a == INT64_MIN && (int64_t)b == -1) r = (uint64_t)INT64_MIN;
                    else r = (uint64_t)((int64_t)a / (int64_t)b);
                    break;
                case 5: r = b ? a / b : ~0ULL; break;
                case 6:
                    if (!b) r = a;
                    else if ((int64_t)a == INT64_MIN && (int64_t)b == -1) r = 0;
                    else r = (uint64_t)((int64_t)a % (int64_t)b);
                    break;
                case 7: r = b ? a % b : a; break;
                default: ok = 0; break;
                }
            } else ok = 0;
            if (!ok) goto bad;
            if (rd) x[rd] = r;
        } else if (op == OP_LOAD) {
            uint64_t addr = x[rs1] + (uint64_t)sext((w >> 20) & 0xfff, 12);
            uint64_t v = 0;
            if (f3 == 3) v = mem_rd64(c, addr);
            else if (f3 == 0) v = (uint64_t)(int64_t)(int8_t)mem_rd8(c, addr);
            else if (f3 == 4) v = mem_rd8(c, addr);
            else if (f3 == 1) v = (uint64_t)(int64_t)(int16_t)mem_rd16(c, addr);
            else if (f3 == 5) v = mem_rd16(c, addr);
            else if (f3 == 2) v = (uint64_t)(int64_t)(int32_t)mem_rd32(c, addr);
            else if (f3 == 6) v = mem_rd32(c, addr);
            else goto bad;
            if (c->halted) return 1;
            if (rd) x[rd] = v;
        } else if (op == OP_STORE) {
            uint64_t addr = x[rs1] + (uint64_t)sext((((w >> 25) & 0x7f) << 5) |
                                                     ((w >> 7) & 0x1f), 12);
            if (f3 == 3) mem_wr64(c, addr, x[rs2]);
            else if (f3 == 0) mem_wr8(c, addr, (uint8_t)x[rs2]);
            else if (f3 == 1) mem_wr16(c, addr, (uint16_t)x[rs2]);
            else if (f3 == 2) mem_wr32(c, addr, (uint32_t)x[rs2]);
            else goto bad;
            if (c->halted) return 1;
        } else if (op == OP_LUI) {
            if (rd) x[rd] = (uint64_t)(int64_t)(int32_t)(w & 0xfffff000);
        } else if (op == OP_AUIPC) {
            if (rd)
                x[rd] = pc0 + (uint64_t)(int64_t)(int32_t)(w & 0xfffff000);
        } else if (op == OP_MISC) {
            /* fence / fence.i / pause: no-op in this single-hart model */
        } else if (op == OP_JAL) {
            uint32_t v = w;
            int64_t imm = ((int64_t)(v >> 31) << 20) | (((v >> 12) & 0xff) << 12) |
                          (((v >> 20) & 1) << 11) | (((v >> 21) & 0x3ff) << 1);
            imm = sext((uint64_t)imm, 21);
            if (rd) x[rd] = pc0 + 4;
            c->pc = pc0 + (uint64_t)imm;
        } else if (op == OP_JALR) {
            int64_t imm = sext((w >> 20) & 0xfff, 12);
            uint64_t t = (x[rs1] + (uint64_t)imm) & ~1ULL;
            if (rd) x[rd] = pc0 + 4;
            c->pc = t;
        } else if (op == OP_BRANCH) {
            uint32_t v = w;
            int64_t imm = ((int64_t)((v >> 31) & 1) << 12) |
                          (((v >> 7) & 1) << 11) | (((v >> 25) & 0x3f) << 5) |
                          (((v >> 8) & 0xf) << 1);
            imm = sext((uint64_t)imm, 13);
            uint64_t a = x[rs1], b = x[rs2];
            int take = 0;
            switch (f3) {
            case 0: take = a == b; break;
            case 1: take = a != b; break;
            case 4: take = (int64_t)a < (int64_t)b; break;
            case 5: take = (int64_t)a >= (int64_t)b; break;
            case 6: take = a < b; break;
            case 7: take = a >= b; break;
            }
            if (take) c->pc = pc0 + (uint64_t)imm;
        } else if (op == OP_SYSTEM) {
            if (w == 0x00000073) {
                int64_t r = emu_syscall(c, (int64_t)x[17], (int64_t)x[10],
                                        (int64_t)x[11], (int64_t)x[12],
                                        (int64_t)x[13], (int64_t)x[14],
                                        (int64_t)x[15]);
                x[10] = (uint64_t)r;
            } else if (w == 0x00100073) {
                if (c->log) fprintf(c->log, "[emu] ebreak at 0x%" PRIx64 "\n", pc0);
                c->halted = 1;
                c->exit_code = 0;
            } else if (w == 0x30200073u) { /* mret */
                c->pc = c->csr[0x341];
                c->has_reservation = 0;
            } else if (w == 0x10200073u) { /* sret */
                c->pc = c->csr[0x141];
                c->has_reservation = 0;
            } else if (w == 0x00200073u) { /* uret */
                c->pc = c->csr[0x041];
                c->has_reservation = 0;
            } else if (w == 0x10500073u) { /* wfi */
                /* no interrupts in this model */
            } else if ((w & 0xfe007fffu) == 0x12000073u) { /* sfence.vma */
                c->has_reservation = 0;
            } else if (f3 == 1 || f3 == 2 || f3 == 3 || f3 == 5 || f3 == 6 ||
                       f3 == 7) {
                int csr = (int)(w >> 20) & 0xfff;
                int is_imm = f3 >= 5;
                uint64_t val = is_imm ? (uint64_t)((w >> 15) & 31) : x[rs1];
                uint64_t old = (csr == 0xC00 || csr == 0xC01 || csr == 0xC02)
                                   ? (uint64_t)c->steps
                                   : c->csr[csr];
                if (f3 == 1 || f3 == 5) c->csr[csr] = val;
                else if (f3 == 2 || f3 == 6) {
                    if (val) c->csr[csr] |= val;
                } else {
                    if (val) c->csr[csr] &= ~val;
                }
                if (rd) x[rd] = old;
            } else if ((w & 0x7f) == 0x73) {
                /* unknown SYSTEM encoding */
                goto bad;
            } else {
                goto bad;
            }
        } else if (op == OP_AMO) {
            int f5 = (int)(w >> 27);
            int amof3 = (int)(w >> 12) & 7;
            int aqrl = (int)(w >> 25) & 3;
            int rs2v = (int)(w >> 20) & 31;
            int rs1v = (int)(w >> 15) & 31;
            uint64_t addr = x[rs1v];
            (void)aqrl;
            if (amof3 != 2 && amof3 != 3) goto bad;
            int isw = amof3 == 2;
            uint64_t old = isw ? mem_rd32(c, addr) : mem_rd64(c, addr);
            uint64_t val = x[rs2v];
            uint64_t wb = old;
            if (f5 == 0x02) { /* LR */
                c->reservation = addr;
                c->has_reservation = 1;
                wb = old;
            } else if (f5 == 0x03) { /* SC */
                if (c->has_reservation && c->reservation == addr) {
                    if (isw) mem_wr32(c, addr, (uint32_t)val);
                    else mem_wr64(c, addr, val);
                    wb = 0;
                } else {
                    wb = 1;
                }
                c->has_reservation = 0;
            } else {
                uint64_t a = old, b = val, r = old;
                if (isw) { a &= 0xffffffffULL; b &= 0xffffffffULL; }
                switch (f5) {
                case 0x01: r = b; break;
                case 0x00: r = a + b; break;
                case 0x04: r = a ^ b; break;
                case 0x0C: r = a & b; break;
                case 0x08: r = a | b; break;
                case 0x10:
                    r = isw ? ((int32_t)a < (int32_t)b ? a : b)
                            : ((int64_t)a < (int64_t)b ? a : b);
                    break;
                case 0x14:
                    r = isw ? ((int32_t)a > (int32_t)b ? a : b)
                            : ((int64_t)a > (int64_t)b ? a : b);
                    break;
                case 0x18: r = a < b ? a : b; break;
                case 0x1C: r = a > b ? a : b; break;
                default: goto bad;
                }
                if (isw) mem_wr32(c, addr, (uint32_t)r);
                else mem_wr64(c, addr, r);
                wb = old;
            }
            if (rd) x[rd] = isw ? (uint64_t)(int64_t)(int32_t)wb : wb;
        } else {
            goto bad;
        }
        x[0] = 0;
        continue;
bad:
        fprintf(stderr, "[emu] %s: unknown instruction 0x%08x at 0x%" PRIx64 "\n",
                "riscv64", w, pc0);
        if (c->log)
            fprintf(c->log, "[emu] bad insn 0x%08x at 0x%" PRIx64 "\n", w, pc0);
        c->halted = 1;
        c->exit_code = 125;
        return 1;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
static const char *rname(int r) {
    static const char *n[32] = {
        "zero", "ra", "sp", "gp", "tp", "t0", "t1", "t2", "s0", "s1", "a0",
        "a1", "a2", "a3", "a4", "a5", "a6", "a7", "s2", "s3", "s4", "s5",
        "s6", "s7", "s8", "s9", "s10", "s11", "t3", "t4", "t5", "t6"};
    return n[r & 31];
}

static int64_t dec_j_imm(uint32_t w) {
    uint32_t v = w;
    uint64_t imm = ((uint64_t)(v >> 31) << 20) | (((v >> 12) & 0xff) << 12) |
                   (((v >> 20) & 1) << 11) | (((v >> 21) & 0x3ff) << 1);
    return sext(imm, 21);
}
static int64_t dec_b_imm(uint32_t w) {
    uint32_t v = w;
    uint64_t imm = ((uint64_t)((v >> 31) & 1) << 12) |
                   (((v >> 7) & 1) << 11) | (((v >> 25) & 0x3f) << 5) |
                   (((v >> 8) & 0xf) << 1);
    return sext(imm, 13);
}

static int disasm_c(uint16_t h, char *out, size_t outsz) {
    if (h == 0x0000) { snprintf(out, outsz, "c.unimp"); return 2; }
    int q = h & 3, f3 = (h >> 13) & 7;
    int rd = (h >> 7) & 31, rs2 = (h >> 2) & 31;
    int rdp = 8 + ((h >> 2) & 7);
    if (q == 0) {
        if (f3 == 0) {
            uint32_t imm = (uint32_t)(((h >> 12) & 1) << 5) |
                           (uint32_t)(((h >> 11) & 1) << 4) |
                           (uint32_t)(((h >> 7) & 0xf) << 6) |
                           (uint32_t)(((h >> 6) & 1) << 2) |
                           (uint32_t)(((h >> 5) & 1) << 3);
            snprintf(out, outsz, "c.addi4spn %s, sp, %u", rname(rdp), imm);
            return 2;
        }
        if (f3 == 2 || f3 == 3 || f3 == 6 || f3 == 7) {
            int isld = f3 == 3 || f3 == 7;
            int base = 8 + ((h >> 7) & 7);
            uint64_t imm = isld
                ? (uint64_t)((((h >> 10) & 7) << 3) | (((h >> 5) & 3) << 6))
                : (uint64_t)((((h >> 10) & 7) << 3) | (((h >> 6) & 1) << 2) |
                             (((h >> 5) & 1) << 6));
            const char *n = f3 == 2 ? "c.lw" : f3 == 3 ? "c.ld"
                            : f3 == 6 ? "c.sw" : "c.sd";
            snprintf(out, outsz, "%s %s, %" PRIu64 "(%s)", n, rname(rdp), imm,
                     rname(base));
            return 2;
        }
    } else if (q == 1) {
        if (f3 == 0 || f3 == 1 || f3 == 2) {
            const char *n = f3 == 0 ? "c.addi" : f3 == 1 ? "c.addiw" : "c.li";
            snprintf(out, outsz, "%s %s, %lld", n, rname(rd),
                     (long long)ci_imm6(h));
            return 2;
        }
        if (f3 == 3) {
            if (rd == 2) {
                uint64_t iv = ((uint64_t)((h >> 12) & 1) << 9) |
                              ((uint64_t)((h >> 6) & 1) << 4) |
                              ((uint64_t)((h >> 5) & 1) << 6) |
                              ((uint64_t)((h >> 4) & 3) << 7) |
                              ((uint64_t)((h >> 2) & 1) << 5);
                snprintf(out, outsz, "c.addi16sp sp, %lld",
                         (long long)sext(iv, 10));
            } else {
                int64_t iv = (((h >> 12) & 1) << 5) | ((h >> 2) & 31);
                snprintf(out, outsz, "c.lui %s, %lld", rname(rd),
                         (long long)sext((uint64_t)(iv << 12), 18));
            }
            return 2;
        }
        if (f3 == 4) {
            int sub = (h >> 10) & 3;
            if (sub != 3) {
                int r = 8 + ((h >> 7) & 7);
                unsigned sh = (unsigned)(((h >> 12) & 1) << 5) |
                              (unsigned)((h >> 2) & 31);
                if (sub == 2)
                    snprintf(out, outsz, "c.andi %s, %lld", rname(r),
                             (long long)ci_imm6(h));
                else
                    snprintf(out, outsz, "%s %s, %u",
                             sub == 0 ? "c.srli" : "c.srai", rname(r), sh);
            } else {
                int a = 8 + ((h >> 7) & 7), b = 8 + ((h >> 2) & 7);
                int f2 = (h >> 5) & 3, w = (h >> 12) & 1;
                const char *n = w ? (f2 == 0 ? "c.subw" : f2 == 1 ? "c.addw" : "?")
                                  : (f2 == 0 ? "c.sub" : f2 == 1 ? "c.xor"
                                     : f2 == 2 ? "c.or" : "c.and");
                snprintf(out, outsz, "%s %s, %s", n, rname(a), rname(b));
            }
            return 2;
        }
        if (f3 == 5) {
            snprintf(out, outsz, "c.j .%+lld", (long long)cj_imm(h));
            return 2;
        }
        snprintf(out, outsz, "%s %s, .%+lld", f3 == 6 ? "c.beqz" : "c.bnez",
                 rname(8 + ((h >> 7) & 7)), (long long)cb_imm(h));
        return 2;
    } else if (q == 2) {
        if (f3 == 0) {
            unsigned sh = (unsigned)(((h >> 12) & 1) << 5) |
                          (unsigned)((h >> 2) & 31);
            snprintf(out, outsz, "c.slli %s, %u", rname(rd), sh);
            return 2;
        }
        if (f3 == 2 || f3 == 3) {
            uint64_t imm = f3 == 2
                ? (uint64_t)((((h >> 12) & 1) << 5) | (((h >> 4) & 7) << 2) |
                             (((h >> 2) & 3) << 6))
                : (uint64_t)((((h >> 12) & 1) << 5) | (((h >> 5) & 3) << 3) |
                             (((h >> 2) & 7) << 6));
            snprintf(out, outsz, "%s %s, %" PRIu64 "(sp)",
                     f3 == 2 ? "c.lwsp" : "c.ldsp", rname(rd), imm);
            return 2;
        }
        if (f3 == 4) {
            int bit12 = (h >> 12) & 1;
            if (!bit12) {
                if (rs2 == 0) snprintf(out, outsz, "c.jr %s", rname(rd));
                else snprintf(out, outsz, "c.mv %s, %s", rname(rd), rname(rs2));
            } else {
                if (rs2 == 0) {
                    if (rd == 0) snprintf(out, outsz, "c.ebreak");
                    else snprintf(out, outsz, "c.jalr %s", rname(rd));
                } else {
                    snprintf(out, outsz, "c.add %s, %s", rname(rd), rname(rs2));
                }
            }
            return 2;
        }
        if (f3 == 6 || f3 == 7) {
            uint64_t imm = f3 == 6
                ? (uint64_t)((((h >> 9) & 0xf) << 2) | (((h >> 7) & 3) << 6))
                : (uint64_t)((((h >> 10) & 7) << 3) | (((h >> 7) & 7) << 6));
            snprintf(out, outsz, "%s %s, %" PRIu64 "(sp)",
                     f3 == 6 ? "c.swsp" : "c.sdsp", rname(rs2), imm);
            return 2;
        }
    }
    snprintf(out, outsz, ".word 0x%04x", h);
    return 2;
}

static int disasm(const unsigned char *p, int len, char *out, size_t outsz) {
    if (len < 2) return 0;
    uint16_t h0 = get_u16(p);
    if ((h0 & 3) != 3) return disasm_c(h0, out, outsz);
    if (len < 4) return 0;
    uint32_t w = get_u32(p);
    uint32_t op = w & 0x7f, rd = (w >> 7) & 31, f3 = (w >> 12) & 7,
             rs1 = (w >> 15) & 31, rs2 = (w >> 20) & 31, f7 = w >> 25;
    if (op == OP_LUI) {
        snprintf(out, outsz, "lui %s, 0x%x", rname(rd), (w >> 12) & 0xfffff);
        return 4;
    }
    if (op == OP_AUIPC) {
        snprintf(out, outsz, "auipc %s, 0x%x", rname(rd), (w >> 12) & 0xfffff);
        return 4;
    }
    if (op == OP_JAL) {
        snprintf(out, outsz, "jal %s, .%+lld", rname(rd),
                 (long long)dec_j_imm(w));
        return 4;
    }
    if (op == OP_JALR) {
        snprintf(out, outsz, "jalr %s, %lld(%s)", rname(rd),
                 (long long)sext((w >> 20) & 0xfff, 12), rname(rs1));
        return 4;
    }
    if (op == OP_BRANCH) {
        static const char *n[8] = {"beq", "bne", NULL, NULL, "blt", "bge",
                                   "bltu", "bgeu"};
        snprintf(out, outsz, "%s %s, %s, .%+lld", n[f3] ? n[f3] : "b?",
                 rname(rs1), rname(rs2), (long long)dec_b_imm(w));
        return 4;
    }
    if (op == OP_ALUI) {
        long long imm = sext((w >> 20) & 0xfff, 12);
        uint32_t f12 = (w >> 20) & 0xfff;
        if (f3 == 1) {
            if (f12 < 0x40)
                snprintf(out, outsz, "slli %s, %s, %u", rname(rd), rname(rs1),
                         (unsigned)f12);
            else if (f12 >= 0x280 && f12 <= 0x2bf)
                snprintf(out, outsz, "bseti %s, %s, %u", rname(rd), rname(rs1),
                         (unsigned)(f12 & 0x3f));
            else if (f12 >= 0x480 && f12 <= 0x4bf)
                snprintf(out, outsz, "bclri %s, %s, %u", rname(rd), rname(rs1),
                         (unsigned)(f12 & 0x3f));
            else if (f12 >= 0x680 && f12 <= 0x6bf)
                snprintf(out, outsz, "binvi %s, %s, %u", rname(rd), rname(rs1),
                         (unsigned)(f12 & 0x3f));
            else {
                const char *n = f12 == 0x600 ? "clz" : f12 == 0x601 ? "ctz"
                                : f12 == 0x602 ? "cpop" : f12 == 0x604 ? "sext.b"
                                : f12 == 0x605 ? "sext.h" : NULL;
                if (n) snprintf(out, outsz, "%s %s, %s", n, rname(rd), rname(rs1));
                else snprintf(out, outsz, ".word 0x%08x", w);
            }
        } else if (f3 == 5) {
            const char *n = NULL;
            unsigned sh = f12 & 0x3f;
            unsigned top = f12 >> 6;
            if (f12 == 0x287) n = "orc.b";
            else if (f12 == 0x6b8) n = "rev8";
            else if (f12 >= 0x480 && f12 <= 0x4bf) n = "bexti";
            else if (top == 0x00) n = "srli";
            else if (top == 0x10) n = "srai";
            else if (top == 0x18) n = "rori";
            if (n && (f12 == 0x287 || f12 == 0x6b8))
                snprintf(out, outsz, "%s %s, %s", n, rname(rd), rname(rs1));
            else if (n)
                snprintf(out, outsz, "%s %s, %s, %u", n, rname(rd), rname(rs1), sh);
            else snprintf(out, outsz, ".word 0x%08x", w);
        } else {
            const char *n = f3 == 0 ? "addi" : f3 == 2 ? "slti"
                            : f3 == 3 ? "sltiu" : f3 == 4 ? "xori"
                            : f3 == 6 ? "ori" : "andi";
            snprintf(out, outsz, "%s %s, %s, %lld", n, rname(rd), rname(rs1), imm);
        }
        return 4;
    }
    if (op == OP_ALUIW) {
        if (f3 == 0) {
            snprintf(out, outsz, "addiw %s, %s, %lld", rname(rd), rname(rs1),
                     (long long)sext((w >> 20) & 0xfff, 12));
        } else if (f3 == 1 && ((w >> 26) & 0x3f) == 0x04) {
            snprintf(out, outsz, "slli.uw %s, %s, %u", rname(rd), rname(rs1),
                     (unsigned)((w >> 20) & 0x3f));
        } else if (f3 == 1) {
            unsigned sh = (w >> 20) & 0x1f;
            snprintf(out, outsz, "slliw %s, %s, %u", rname(rd), rname(rs1), sh);
        } else if (f3 == 5) {
            unsigned sh = (w >> 20) & 0x1f;
            int sra = ((w >> 25) & 0x7f) == 0x20;
            snprintf(out, outsz, "%s %s, %s, %u", sra ? "sraiw" : "srliw",
                     rname(rd), rname(rs1), sh);
        } else {
            snprintf(out, outsz, ".word 0x%08x", w);
        }
        return 4;
    }
    if (op == OP_ALU || op == OP_ALUW) {
        int isw = op == OP_ALUW;
        const char *n = NULL;
        int two = 0;
        if (isw) {
            if (f7 == 0x04 && f3 == 0 && rs2 == 0) { n = "zext.w"; two = 1; }
            else if (f7 == 0x04 && f3 == 0) n = "add.uw";
            else if (f7 == 0x04 && f3 == 4 && rs2 == 0) { n = "zext.h"; two = 1; }
            else if (f7 == 0x00)
                n = f3 == 0 ? "addw" : f3 == 1 ? "sllw" : f3 == 5 ? "srlw" : NULL;
            else if (f7 == 0x20)
                n = f3 == 0 ? "subw" : f3 == 5 ? "sraw" : NULL;
            else if (f7 == 0x01) {
                static const char *w[8] = {"mulw", NULL, NULL, NULL,
                                           "divw", "divuw", "remw", "remuw"};
                n = w[f3];
            } else if (f7 == 0x05 && f3 == 0) n = "muluw";
        } else if (f7 == 0x00) {
            static const char *t[8] = {"add","sll","slt","sltu","xor","srl","or","and"};
            n = t[f3];
        } else if (f7 == 0x20) {
            n = f3 == 0 ? "sub" : f3 == 4 ? "xnor" : f3 == 5 ? "sra"
                : f3 == 6 ? "orn" : f3 == 7 ? "andn" : NULL;
        } else if (f7 == 0x05) {
            n = f3 == 4 ? "min" : f3 == 5 ? "minu" : f3 == 6 ? "max"
                : f3 == 7 ? "maxu" : NULL;
        } else if (f7 == 0x30) {
            n = f3 == 1 ? "rol" : f3 == 5 ? "ror" : NULL;
        } else if (f7 == 0x14 && f3 == 1) n = "bset";
        else if (f7 == 0x24 && f3 == 1) n = "bclr";
        else if (f7 == 0x24 && f3 == 5) n = "bext";
        else if (f7 == 0x34 && f3 == 1) n = "binv";
        else if (f7 == 0x10) n = f3 == 2 ? "sh1add" : f3 == 4 ? "sh2add"
                : f3 == 6 ? "sh3add" : NULL;
        else if (f7 == 0x07) n = f3 == 5 ? "czero.eqz" : f3 == 7 ? "czero.nez" : NULL;
        else if (f7 == 0x01) {
            static const char *m[8] = {"mul","mulh","mulhsu","mulhu","div",
                                       "divu","rem","remu"};
            n = m[f3];
        }
        if (n) {
            if (two) snprintf(out, outsz, "%s %s, %s", n, rname(rd), rname(rs1));
            else snprintf(out, outsz, "%s %s, %s, %s", n, rname(rd), rname(rs1),
                          rname(rs2));
        } else snprintf(out, outsz, ".word 0x%08x", w);
        return 4;
    }
    if (op == OP_LOAD) {
        static const char *n[8] = {"lb", "lh", "lw", "ld", "lbu", "lhu", "lwu", "?"};
        snprintf(out, outsz, "%s %s, %lld(%s)", n[f3], rname(rd),
                 (long long)sext((w >> 20) & 0xfff, 12), rname(rs1));
        return 4;
    }
    if (op == OP_STORE) {
        static const char *n[4] = {"sb", "sh", "sw", "sd"};
        snprintf(out, outsz, "%s %s, %lld(%s)", n[f3 & 3], rname(rs2),
                 (long long)sext((((w >> 25) & 0x7f) << 5) |
                                     ((w >> 7) & 0x1f),
                                 12),
                 rname(rs1));
        return 4;
    }
    if (op == OP_MISC) {
        const char *n = w == 0x0000100fu ? "fence.i"
                        : w == 0x0100000fu ? "pause"
                        : w == 0x8330000fu ? "fence.tso" : "fence";
        snprintf(out, outsz, "%s", n);
        return 4;
    }
    if (op == OP_SYSTEM) {
        if (w == 0x00000073u) { snprintf(out, outsz, "ecall"); return 4; }
        if (w == 0x00100073u) { snprintf(out, outsz, "ebreak"); return 4; }
        if (w == 0x30200073u) { snprintf(out, outsz, "mret"); return 4; }
        if (w == 0x10200073u) { snprintf(out, outsz, "sret"); return 4; }
        if (w == 0x00200073u) { snprintf(out, outsz, "uret"); return 4; }
        if (w == 0x10500073u) { snprintf(out, outsz, "wfi"); return 4; }
        if ((w & 0xfe007fffu) == 0x12000073u) {
            snprintf(out, outsz, "sfence.vma %s, %s", rname(rs1), rname(rs2));
            return 4;
        }
        if (f3 >= 1 && f3 <= 3) {
            static const char *n[4] = {"?", "csrrw", "csrrs", "csrrc"};
            snprintf(out, outsz, "%s %s, 0x%03x, %s", n[f3], rname(rd),
                     (w >> 20) & 0xfff, rname(rs1));
            return 4;
        }
        if (f3 >= 5 && f3 <= 7) {
            static const char *n[8] = {"?", "?", "?", "?", "?", "csrrwi",
                                       "csrrsi", "csrrci"};
            snprintf(out, outsz, "%s %s, 0x%03x, %u", n[f3], rname(rd),
                     (w >> 20) & 0xfff, rs1);
            return 4;
        }
    }
    if (op == OP_AMO) {
        int f5 = (int)(w >> 27);
        int amof3 = (int)(w >> 12) & 7;
        const char *suf = amof3 == 2 ? ".w" : amof3 == 3 ? ".d" : "?";
        const char *n = NULL;
        switch (f5) {
        case 0x02: n = "lr"; break;
        case 0x03: n = "sc"; break;
        case 0x01: n = "amoswap"; break;
        case 0x00: n = "amoadd"; break;
        case 0x04: n = "amoxor"; break;
        case 0x0C: n = "amoand"; break;
        case 0x08: n = "amoor"; break;
        case 0x10: n = "amomin"; break;
        case 0x14: n = "amomax"; break;
        case 0x18: n = "amominu"; break;
        case 0x1C: n = "amomaxu"; break;
        default: break;
        }
        if (n && (f5 == 0x02))
            snprintf(out, outsz, "lr%s %s, (%s)", suf, rname(rd), rname(rs1));
        else if (n)
            snprintf(out, outsz, "%s%s %s, %s, (%s)", n, suf, rname(rd),
                     rname(rs2), rname(rs1));
        else
            snprintf(out, outsz, ".word 0x%08x", w);
        return 4;
    }
    snprintf(out, outsz, ".word 0x%08x", w);
    return 4;
}

const Target tgt_riscv64 = {
    .id = ARCH_RISCV64,
    .name = "riscv64",
    .triple = "riscv64-linux-myos",
    .emach = 243,
    .load_base = 0x10000ULL,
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
