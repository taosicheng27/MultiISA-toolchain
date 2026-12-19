/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * linxisa.c - LinxISA v0.58 block-structured ISA scalar subset back end.
 *
 * Encodings follow the official LinxISA v0.58 catalog:
 *   https://github.com/LinxISA/linx-isa/tree/main/isa/v0.58
 * (opcodes/lx_32.opc, encoding/fields.json, semantics_conventions.json).
 *
 * This is a clearly scoped scalar teaching subset of the official ISA:
 *   * ALU: ADD/SUB/AND/OR/XOR/SLL/SRL/SRA, MUL/MULU, DIV/DIVU, REM/REMU,
 *     word forms, immediate forms, LUI, CMP/SETC comparisons;
 *   * memory: LB/LBU/LW/LWU/LD and SB/SW/SD, immediate and unscaled
 *     (.U) variants;
 *   * control: BSTART.STD DIRECT/COND/CALL/RET, SETRET, SETC.TGT, JR;
 *   * system: ACRC (Linux syscall trap), EBREAK.
 *
 * The block/command/tile families (BSTART tile engines, B.* records,
 * TLOAD/TSTORE/CUBE, 48/64-bit formats and the 16-bit C extension) are
 * not implemented.  Register names and encodings follow
 * registers/gpr_reg5.json, so zero/sp/a0-a7/ra/s0-s8/x0-x3 have their
 * official codes.
 *
 * RISC-V opcodes (0x33/0x13/0x03/0x23/0x2f/0x67/0x6f/0x73) are not
 * accepted by this target.
 */
#include "emu.h"

#include <stdio.h>

/* ---- opcode field values (bits 6..0 / 14..12) ---------------------- */
#define LX_OP_ALU_R   0x05 /* ADD SUB AND OR XOR SLL SRL SRA */
#define LX_OP_ALU_I   0x15 /* ADDI SUBI ANDI ORI XORI SLLI SRLI SRAI */
#define LX_OP_LUI     0x17
#define LX_OP_LOAD_R  0x09
#define LX_OP_LOAD_I  0x19
#define LX_OP_LOAD_U  0x29 /* LDI.U etc. */
#define LX_OP_STORE_I 0x59
#define LX_OP_JR      0x27
#define LX_OP_J       0x37
#define LX_OP_CMP_R   0x45
#define LX_OP_CMP_I   0x55
#define LX_OP_MUL     0x47
#define LX_OP_DIV     0x57
#define LX_OP_SETC_I  0x75
#define LX_OP_BSTART  0x01

/* low 15-bit tails for register-store forms */
#define LX_ST_SB 0x0049
#define LX_ST_SH 0x1049
#define LX_ST_SW 0x2049
#define LX_ST_SD 0x3049

/* low 15-bit tails for SETC register forms */
#define LX_SETC_EQ  0x0065
#define LX_SETC_NE  0x1065
#define LX_SETC_AND 0x2065
#define LX_SETC_OR  0x3065
#define LX_SETC_LT  0x4065
#define LX_SETC_GE  0x5065
#define LX_SETC_LTU 0x6065
#define LX_SETC_GEU 0x7065
#define LX_SETC_TGT 0x403B

/* low 15-bit tails for BSTART.STD forms */
#define LX_BSTART_FALL   0x1001
#define LX_BSTART_DIRECT 0x2001
#define LX_BSTART_COND   0x3001
#define LX_BSTART_CALL   0x4001
#define LX_BSTART_IND    0x5001
#define LX_BSTART_RET    0x7001

#define LX_ACRC_LOW20   0x0302B
#define LX_EBREAK_LOW24 0x10102B

/* ---- small helpers ------------------------------------------------- */
static uint32_t lx_r(int op, int funct, int rd, int ls, int rs, int rtype,
                     int shamt) {
    return ((uint32_t)(shamt & 31) << 27) | ((uint32_t)(rtype & 3) << 25) |
           ((uint32_t)(rs & 31) << 20) | ((uint32_t)(ls & 31) << 15) |
           ((uint32_t)(funct & 7) << 12) | ((uint32_t)(rd & 31) << 7) |
           (uint32_t)(op & 0x7f);
}
static uint32_t lx_i(int op, int funct, int rd, int ls, int imm) {
    return ((uint32_t)imm & 0xfff) << 20 | ((uint32_t)(ls & 31) << 15) |
           ((uint32_t)(funct & 7) << 12) | ((uint32_t)(rd & 31) << 7) |
           (uint32_t)(op & 0x7f);
}
static uint32_t lx_store_r(int funct, int value, int base, int index, int rtype,
                           int shamt) {
    return ((uint32_t)(value & 31) << 27) | ((uint32_t)(rtype & 3) << 25) |
           ((uint32_t)(index & 31) << 20) | ((uint32_t)(base & 31) << 15) |
           (uint32_t)((funct == 2 ? LX_ST_SW : funct == 3 ? LX_ST_SD
                              : funct == 1 ? LX_ST_SH : LX_ST_SB));
}
static uint32_t lx_store_i(int funct, int value, int base, int imm) {
    return ((uint32_t)imm & 0x7f) << 25 | ((uint32_t)(base & 31) << 20) |
           ((uint32_t)(value & 31) << 15) |
           ((uint32_t)(funct & 7) << 12) |
           (((uint32_t)imm >> 7) & 0x1f) << 7 | (uint32_t)LX_OP_STORE_I;
}
static uint32_t lx_setret(int uimm20) {
    return ((uint32_t)uimm20 & 0xfffff) << 12 | 0x507;
}
static uint32_t lx_jr(int src, int imm12) {
    uint32_t u = (uint32_t)imm12 & 0xfff;
    return ((u & 0x7f) << 25) | ((uint32_t)(src & 31) << 15) | (6u << 12) |
           (((u >> 7) & 0x1f) << 7) | LX_OP_JR;
}
static uint32_t lx_j(int simm22) {
    uint32_t u = (uint32_t)simm22 & 0x3fffff;
    return ((u & 0x1ffff) << 15) | (((u >> 17) & 0x1f) << 7) | LX_OP_J;
}
static uint32_t lx_bstart(int kind, int simm17) {
    uint32_t u = (uint32_t)simm17 & 0x1ffff;
    return (u << 15) | (uint32_t)kind;
}
static uint32_t lx_acrc(int type) {
    return ((uint32_t)(type & 0xf) << 20) | LX_ACRC_LOW20;
}
static uint32_t lx_ebreak(int imm4) {
    return ((uint32_t)(imm4 & 0xf) << 24) | LX_EBREAK_LOW24;
}

/* ---- register names (registers/gpr_reg5.json) ---------------------- */
static int lx_reg(const char *s) {
    if (!s || !*s) return -1;
    if (!strcmp(s, "zero") || !strcmp(s, "r0")) return 0;
    if (!strcmp(s, "sp") || !strcmp(s, "r1")) return 1;
    if (!strcmp(s, "ra") || !strcmp(s, "r10")) return 10;
    if (!strcmp(s, "fp") || !strcmp(s, "s0") || !strcmp(s, "r11")) return 11;
    if (s[0] == 'a' && s[1] >= '0' && s[1] <= '7' && !s[2])
        return 2 + (s[1] - '0');
    if (s[0] == 's' && s[1] >= '1' && s[1] <= '8' && !s[2])
        return 11 + (s[1] - '0');
    if (s[0] == 'x' && s[1] >= '0' && s[1] <= '3' && !s[2])
        return 20 + (s[1] - '0');
    if (s[0] == 't' && s[1] >= '1' && s[1] <= '4' && !s[2])
        return 23 + (s[1] - '0');
    if (s[0] == 'u' && s[1] >= '1' && s[1] <= '4' && !s[2])
        return 27 + (s[1] - '0');
    if (s[0] == 'r') {
        char *e = NULL;
        long v = strtol(s + 1, &e, 10);
        if (e && *e == 0 && v >= 0 && v < 32) return (int)v;
    }
    return -1;
}
static long long lx_imm(const char *s) {
    char tmp[128];
    snprintf(tmp, sizeof tmp, "%s", s);
    char *t = trim(tmp);
    if (*t == '#') t++;
    return strtoll(t, NULL, 0);
}
static int lx_dst(const char *s) {
    char tmp[128];
    snprintf(tmp, sizeof tmp, "%s", s);
    char *t = trim(tmp);
    if (t[0] == '-' && t[1] == '>') t = trim(t + 2);
    return lx_reg(t);
}

/* "[base, imm]" -> base register + signed byte immediate. */
static int lx_mem(const char *s, int *base, long long *imm) {
    char tmp[160];
    snprintf(tmp, sizeof tmp, "%s", s);
    char *t = trim(tmp);
    if (*t != '[') return -1;
    t++;
    char *e = strchr(t, ']');
    if (!e) return -1;
    char *c = strchr(t, ',');
    *imm = 0;
    if (c && c < e) {
        *c = 0;
        *base = lx_reg(trim(t));
        *imm = lx_imm(trim(c + 1));
    } else {
        *e = 0;
        *base = lx_reg(trim(t));
    }
    return *base < 0 ? -1 : 0;
}

/* ---- pseudo-instruction expansion ---------------------------------- */
static void lx_emit_li(AsmCtx *c, int rd, long long v) {
    uint64_t u = (uint64_t)v;
    if (v >= 0 && v <= 4095) {
        asm_emit_u32(c, lx_i(LX_OP_ALU_I, 0, rd, 0, (int)v));
        return;
    }
    if (v < 0 && v >= -4095) {
        asm_emit_u32(c, lx_i(LX_OP_ALU_I, 1, rd, 0, (int)-v));
        return;
    }
    if (v >= INT32_MIN && v <= INT32_MAX) {
        uint32_t uv = (uint32_t)v;
        uint32_t hi = (uv >> 12) & 0xfffff;
        uint32_t lo = uv & 0xfff;
        asm_emit_u32(c, (hi << 12) | ((uint32_t)(rd & 31) << 7) | LX_OP_LUI);
        if (lo) asm_emit_u32(c, lx_i(LX_OP_ALU_I, 0, rd, rd, (int)lo));
        return;
    }
    if (v > INT32_MAX && (uint64_t)v <= 0xffffffffULL) {
        /* LUI/ADDI sign-extends bit 31; clear the upper half for an
         * unsigned 32-bit value such as 0x9abcdef0. */
        uint32_t uv = (uint32_t)v;
        uint32_t hi = (uv >> 12) & 0xfffff;
        uint32_t lo = uv & 0xfff;
        asm_emit_u32(c, (hi << 12) | ((uint32_t)(rd & 31) << 7) | LX_OP_LUI);
        if (lo) asm_emit_u32(c, lx_i(LX_OP_ALU_I, 0, rd, rd, (int)lo));
        asm_emit_u32(c, lx_i(LX_OP_ALU_I, 7, rd, rd, 32)); /* slli 32 */
        asm_emit_u32(c, lx_i(LX_OP_ALU_I, 5, rd, rd, 32)); /* srli 32 */
        return;
    }
    int top = 7;
    while (top > 0 && ((u >> (8 * top)) & 0xff) == 0) top--;
    asm_emit_u32(c, lx_i(LX_OP_ALU_I, 0, rd, 0,
                         (int)((u >> (8 * top)) & 0xff)));
    for (int i = top - 1; i >= 0; i--) {
        unsigned by = (unsigned)((u >> (8 * i)) & 0xff);
        asm_emit_u32(c, lx_i(LX_OP_ALU_I, 7, rd, rd, 8));
        if (by) asm_emit_u32(c, lx_i(LX_OP_ALU_I, 0, rd, rd, (int)by));
    }
}
static void lx_emit_setc_reg(AsmCtx *c, int cond, int l, int r) {
    static const uint32_t tails[8] = {LX_SETC_EQ,  LX_SETC_NE,  LX_SETC_AND,
                                      LX_SETC_OR,  LX_SETC_LT,  LX_SETC_GE,
                                      LX_SETC_LTU, LX_SETC_GEU};
    asm_emit_u32(c, ((uint32_t)(r & 31) << 20) | ((uint32_t)(l & 31) << 15) |
                        tails[cond & 7]);
}
static void lx_emit_setc_imm(AsmCtx *c, int cond, int l, int imm) {
    asm_emit_u32(c, ((uint32_t)imm & 0xfff) << 20 |
                        ((uint32_t)(l & 31) << 15) |
                        ((uint32_t)(cond & 7) << 12) | LX_OP_SETC_I);
}
static void lx_emit_bstart_fix(AsmCtx *c, int kind, const char *label) {
    char buf[128];
    snprintf(buf, sizeof buf, "%s", label);
    asm_emit_u32(c, (uint32_t)kind);
    asm_fix(c, FIX_BRANCH, trim(buf), 0, 4);
}

/* ---- assembler ----------------------------------------------------- */
static int enc(AsmCtx *c, const char *mn, char ops[][128], int nops) {
    static const struct {
        const char *n;
        int op, funct, word;
    } alu3[] = {
        {"add", LX_OP_ALU_R, 0, 0},   {"sub", LX_OP_ALU_R, 1, 0},
        {"and", LX_OP_ALU_R, 2, 0},   {"or", LX_OP_ALU_R, 3, 0},
        {"xor", LX_OP_ALU_R, 4, 0},   {"srl", LX_OP_ALU_R, 5, 0},
        {"sra", LX_OP_ALU_R, 6, 0},   {"sll", LX_OP_ALU_R, 7, 0},
        {"mul", LX_OP_MUL, 0, 0},     {"mulu", LX_OP_MUL, 1, 0},
        {"mulw", LX_OP_MUL, 2, 0},    {"muluw", LX_OP_MUL, 3, 0},
        {"div", LX_OP_DIV, 0, 0},     {"divu", LX_OP_DIV, 1, 0},
        {"divw", LX_OP_DIV, 2, 0},    {"divuw", LX_OP_DIV, 3, 0},
        {"rem", LX_OP_DIV, 4, 0},     {"remu", LX_OP_DIV, 5, 0},
        {"remw", LX_OP_DIV, 6, 0},    {"remuw", LX_OP_DIV, 7, 0},
        {"addw", 0x25, 0, 1},         {"subw", 0x25, 1, 1},
        {"andw", 0x25, 2, 1},         {"orw", 0x25, 3, 1},
        {"xorw", 0x25, 4, 1},         {"srlw", 0x25, 5, 1},
        {"sraw", 0x25, 6, 1},         {"sllw", 0x25, 7, 1},
    };
    for (size_t i = 0; i < sizeof alu3 / sizeof alu3[0]; i++) {
        if (strcmp(mn, alu3[i].n)) continue;
        if (nops != 3) return -1;
        int l = lx_reg(ops[0]), r = lx_reg(ops[1]), d = lx_dst(ops[2]);
        if (l < 0 || r < 0 || d < 0) return -1;
        int rtype = (alu3[i].op == LX_OP_ALU_R &&
                     !(alu3[i].funct == 5 || alu3[i].funct == 6 ||
                       alu3[i].funct == 7)) ? 3 : 0;
        asm_emit_u32(c, lx_r(alu3[i].op, alu3[i].funct, d, l, r, rtype, 0));
        return 0;
    }

    static const struct {
        const char *n;
        int op, funct;
    } alu_i[] = {
        {"addi", LX_OP_ALU_I, 0}, {"subi", LX_OP_ALU_I, 1},
        {"andi", LX_OP_ALU_I, 2}, {"ori", LX_OP_ALU_I, 3},
        {"xori", LX_OP_ALU_I, 4}, {"srli", LX_OP_ALU_I, 5},
        {"srai", LX_OP_ALU_I, 6}, {"slli", LX_OP_ALU_I, 7},
        {"addiw", 0x35, 0},       {"subiw", 0x35, 1},
        {"andiw", 0x35, 2},       {"oriw", 0x35, 3},
        {"xoriw", 0x35, 4},       {"srliw", 0x35, 5},
        {"sraiw", 0x35, 6},       {"slliw", 0x35, 7},
    };
    for (size_t i = 0; i < sizeof alu_i / sizeof alu_i[0]; i++) {
        if (strcmp(mn, alu_i[i].n)) continue;
        if (nops != 3) return -1;
        int l = lx_reg(ops[0]), d = lx_dst(ops[2]);
        long long imm = lx_imm(ops[1]);
        if (l < 0 || d < 0) return -1;
        int is_shift = strstr(mn, "sll") || strstr(mn, "srl") || strstr(mn, "sra");
        if (is_shift) {
            if (imm < 0 || imm > 63) return -1;
        } else if (alu_i[i].funct <= 1) {
            if (imm < 0 || imm > 4095) return -1; /* uimm12 */
        } else {
            if (imm < -2048 || imm > 2047) return -1; /* simm12 */
        }
        asm_emit_u32(c, lx_i(alu_i[i].op, alu_i[i].funct, d, l, (int)imm));
        return 0;
    }

    static const struct {
        const char *n;
        int cond;
    } cmpr[] = {{"cmp.eq", 0}, {"cmp.ne", 1}, {"cmp.lt", 4},
                {"cmp.ge", 5}, {"cmp.ltu", 6}, {"cmp.geu", 7}};
    for (size_t i = 0; i < sizeof cmpr / sizeof cmpr[0]; i++) {
        if (strcmp(mn, cmpr[i].n)) continue;
        if (nops != 3) return -1;
        int l = lx_reg(ops[0]), r = lx_reg(ops[1]), d = lx_dst(ops[2]);
        if (l < 0 || r < 0 || d < 0) return -1;
        asm_emit_u32(c, lx_r(LX_OP_CMP_R, cmpr[i].cond, d, l, r, 0, 0));
        return 0;
    }
    static const struct {
        const char *n;
        int cond;
    } cmpi[] = {{"cmp.eqi", 0}, {"cmp.nei", 1}, {"cmp.lti", 4},
                {"cmp.gei", 5}, {"cmp.ltui", 6}, {"cmp.geui", 7}};
    for (size_t i = 0; i < sizeof cmpi / sizeof cmpi[0]; i++) {
        if (strcmp(mn, cmpi[i].n)) continue;
        if (nops != 3) return -1;
        int l = lx_reg(ops[0]), d = lx_dst(ops[2]);
        long long imm = lx_imm(ops[1]);
        if (l < 0 || d < 0) return -1;
        asm_emit_u32(c, lx_i(LX_OP_CMP_I, cmpi[i].cond, d, l, (int)imm));
        return 0;
    }

    static const struct {
        const char *n;
        int cond;
    } setc[] = {{"setc.eq", 0}, {"setc.ne", 1}, {"setc.and", 2},
                {"setc.or", 3}, {"setc.lt", 4}, {"setc.ge", 5},
                {"setc.ltu", 6}, {"setc.geu", 7}};
    for (size_t i = 0; i < sizeof setc / sizeof setc[0]; i++) {
        if (strcmp(mn, setc[i].n)) continue;
        if (nops != 2) return -1;
        int l = lx_reg(ops[0]), r = lx_reg(ops[1]);
        if (l < 0 || r < 0) return -1;
        lx_emit_setc_reg(c, setc[i].cond, l, r);
        return 0;
    }
    static const struct {
        const char *n;
        int cond;
    } setci[] = {{"setc.eqi", 0}, {"setc.nei", 1}, {"setc.andi", 2},
                 {"setc.ori", 3}, {"setc.lti", 4}, {"setc.gei", 5},
                 {"setc.ltui", 6}, {"setc.geui", 7}};
    for (size_t i = 0; i < sizeof setci / sizeof setci[0]; i++) {
        if (strcmp(mn, setci[i].n)) continue;
        if (nops != 2) return -1;
        int l = lx_reg(ops[0]);
        long long imm = lx_imm(ops[1]);
        if (l < 0) return -1;
        lx_emit_setc_imm(c, setci[i].cond, l, (int)imm);
        return 0;
    }
    if (!strcmp(mn, "setc.tgt")) {
        if (nops != 1) return -1;
        int r = lx_reg(ops[0]);
        if (r < 0) return -1;
        asm_emit_u32(c, ((uint32_t)(r & 31) << 15) | LX_SETC_TGT);
        return 0;
    }

    static const struct {
        const char *n;
        int op, funct, scale;
    } loads[] = {
        {"lb", LX_OP_LOAD_R, 0, 1},    {"lbu", LX_OP_LOAD_R, 4, 1},
        {"lw", LX_OP_LOAD_R, 2, 1},    {"lwu", LX_OP_LOAD_R, 6, 1},
        {"ld", LX_OP_LOAD_R, 3, 1},    {"lbi", LX_OP_LOAD_I, 0, 1},
        {"lbui", LX_OP_LOAD_I, 4, 1},  {"lwi", LX_OP_LOAD_I, 2, 4},
        {"lwui", LX_OP_LOAD_I, 6, 4},  {"ldi", LX_OP_LOAD_I, 3, 8},
        {"lwi.u", LX_OP_LOAD_U, 2, 1}, {"lwui.u", LX_OP_LOAD_U, 6, 1},
        {"ldi.u", LX_OP_LOAD_U, 3, 1},
    };
    for (size_t i = 0; i < sizeof loads / sizeof loads[0]; i++) {
        if (strcmp(mn, loads[i].n)) continue;
        if (nops != 2) return -1;
        int base, d = lx_dst(ops[1]);
        long long imm;
        if (lx_mem(ops[0], &base, &imm) != 0 || d < 0) return -1;
        if (loads[i].op == LX_OP_LOAD_R && imm != 0) {
            int uf = loads[i].funct;
            asm_emit_u32(c, lx_i(LX_OP_LOAD_U, uf, d, base, (int)imm));
        } else if (loads[i].op == LX_OP_LOAD_R) {
            asm_emit_u32(c, lx_r(LX_OP_LOAD_R, loads[i].funct, d, base, 0, 0, 0));
        } else {
            asm_emit_u32(c, lx_i(loads[i].op, loads[i].funct, d, base,
                                 (int)(imm / loads[i].scale)));
        }
        return 0;
    }

    static const struct {
        const char *n;
        int funct, scale;
    } stores_i[] = {
        {"sbi", 0, 1},  {"shi", 1, 2}, {"swi", 2, 4}, {"sdi", 3, 8},
        {"sbi.u", 0, 1}, {"shi.u", 5, 1}, {"swi.u", 6, 1}, {"sdi.u", 7, 1},
    };
    for (size_t i = 0; i < sizeof stores_i / sizeof stores_i[0]; i++) {
        if (strcmp(mn, stores_i[i].n)) continue;
        if (nops != 2) return -1;
        int v = lx_reg(ops[0]), base;
        long long imm;
        if (v < 0 || lx_mem(ops[1], &base, &imm) != 0) return -1;
        asm_emit_u32(c, lx_store_i(stores_i[i].funct, v, base,
                                   (int)(imm / stores_i[i].scale)));
        return 0;
    }
    static const struct {
        const char *n;
        int funct;
    } stores_r[] = {{"sb", 0}, {"sh", 1}, {"sw", 2}, {"sd", 3}};
    for (size_t i = 0; i < sizeof stores_r / sizeof stores_r[0]; i++) {
        if (strcmp(mn, stores_r[i].n)) continue;
        if (nops != 2) return -1;
        int v = lx_reg(ops[0]), base;
        long long off;
        if (v < 0 || lx_mem(ops[1], &base, &off) != 0) return -1;
        if (off == 0)
            asm_emit_u32(c, lx_store_r(stores_r[i].funct, v, base, 0, 0, 0));
        else
            asm_emit_u32(c, lx_store_i(stores_r[i].funct == 3 ? 7 :
                                       stores_r[i].funct == 2 ? 6 :
                                       stores_r[i].funct == 1 ? 5 : 0,
                                       v, base, (int)off));
        return 0;
    }

    if (!strcmp(mn, "jal") || !strcmp(mn, "call")) {
        const char *label;
        if (!strcmp(mn, "jal")) {
            if (nops != 2) return -1;
            label = ops[1];
        } else {
            if (nops != 1) return -1;
            label = ops[0];
        }
        asm_emit_u32(c, lx_setret(4)); /* return target = P + 8 */
        asm_emit_u32(c, LX_BSTART_CALL);
        {
            char buf[128];
            snprintf(buf, sizeof buf, "%s", label);
            asm_fix(c, FIX_BRANCH, trim(buf), 0, 4);
        }
        return 0;
    }
    if (!strcmp(mn, "j") || !strcmp(mn, "tail")) {
        if (nops != 1) return -1;
        lx_emit_bstart_fix(c, LX_BSTART_DIRECT, ops[0]);
        return 0;
    }
    if (!strcmp(mn, "jalr") || !strcmp(mn, "jr")) {
        if (nops < 1 || nops > 2) return -1;
        int s = lx_reg(ops[0]);
        long long imm = nops == 2 ? lx_imm(ops[1]) : 0;
        if (s < 0) return -1;
        asm_emit_u32(c, lx_jr(s, (int)imm));
        return 0;
    }
    if (!strcmp(mn, "ret")) {
        if (nops != 0) return -1;
        asm_emit_u32(c, ((uint32_t)10 << 15) | LX_SETC_TGT);
        asm_emit_u32(c, LX_BSTART_RET);
        return 0;
    }
    if (!strcmp(mn, "bstart.std")) {
        if (nops == 1 && !strcmp(trim(ops[0]), "fall")) {
            asm_emit_u32(c, LX_BSTART_FALL);
            return 0;
        }
        if (nops == 1 && !strcmp(trim(ops[0]), "ret")) {
            asm_emit_u32(c, LX_BSTART_RET);
            return 0;
        }
        if (nops != 2) return -1;
        char *k = trim(ops[0]);
        if (!strcmp(k, "direct")) {
            lx_emit_bstart_fix(c, LX_BSTART_DIRECT, ops[1]);
            return 0;
        }
        if (!strcmp(k, "cond")) {
            lx_emit_bstart_fix(c, LX_BSTART_COND, ops[1]);
            return 0;
        }
        if (!strcmp(k, "call")) {
            lx_emit_bstart_fix(c, LX_BSTART_CALL, ops[1]);
            return 0;
        }
        if (!strcmp(k, "ind")) {
            asm_emit_u32(c, LX_BSTART_IND);
            return 0;
        }
        return -1;
    }
    if (!strcmp(mn, "setret")) {
        if (nops != 2) return -1;
        long long v = lx_imm(ops[0]);
        if (v < 0 || v > 0xfffff) return -1;
        asm_emit_u32(c, lx_setret((int)v));
        return 0;
    }
    if (!strcmp(mn, "acrc")) {
        if (nops != 1) return -1;
        asm_emit_u32(c, lx_acrc((int)lx_imm(ops[0])));
        return 0;
    }
    if (!strcmp(mn, "ecall")) {
        asm_emit_u32(c, lx_acrc(1));
        return 0;
    }
    if (!strcmp(mn, "ebreak")) {
        int imm = nops ? (int)lx_imm(ops[0]) : 0;
        asm_emit_u32(c, lx_ebreak(imm));
        return 0;
    }
    if (!strcmp(mn, "nop")) {
        asm_emit_u32(c, lx_i(LX_OP_ALU_I, 0, 0, 0, 0));
        return 0;
    }

    if (!strcmp(mn, "mv") || !strcmp(mn, "mov")) {
        if (nops != 2) return -1;
        int d = lx_reg(ops[0]), s = lx_reg(ops[1]);
        if (d < 0 || s < 0) return -1;
        asm_emit_u32(c, lx_i(LX_OP_ALU_I, 0, d, s, 0));
        return 0;
    }
    if (!strcmp(mn, "neg")) {
        if (nops != 2) return -1;
        int d = lx_reg(ops[0]), s = lx_reg(ops[1]);
        if (d < 0 || s < 0) return -1;
        asm_emit_u32(c, lx_r(LX_OP_ALU_R, 1, d, 0, s, 3, 0));
        return 0;
    }
    if (!strcmp(mn, "not")) {
        if (nops != 2) return -1;
        int d = lx_reg(ops[0]), s = lx_reg(ops[1]);
        if (d < 0 || s < 0) return -1;
        asm_emit_u32(c, lx_i(LX_OP_ALU_I, 4, d, s, -1));
        return 0;
    }
    if (!strcmp(mn, "slt") || !strcmp(mn, "sltu")) {
        if (nops != 3) return -1;
        int d = lx_reg(ops[0]), l = lx_reg(ops[1]), r = lx_reg(ops[2]);
        if (d < 0 || l < 0 || r < 0) return -1;
        asm_emit_u32(c, lx_r(LX_OP_CMP_R, mn[3] == 'u' ? 6 : 4, d, l, r, 0, 0));
        return 0;
    }
    if (!strcmp(mn, "slti") || !strcmp(mn, "sltiu")) {
        if (nops != 3) return -1;
        int d = lx_reg(ops[0]), l = lx_reg(ops[1]);
        long long imm = lx_imm(ops[2]);
        if (d < 0 || l < 0) return -1;
        asm_emit_u32(c, lx_i(LX_OP_CMP_I, mn[3] == 'u' ? 6 : 4, d, l, (int)imm));
        return 0;
    }
    if (!strcmp(mn, "lui")) {
        if (nops != 2) return -1;
        long long imm = lx_imm(ops[0]);
        int d = lx_dst(ops[1]);
        if (d < 0) return -1;
        asm_emit_u32(c, ((uint32_t)imm & 0xfffff) << 12 |
                            ((uint32_t)d << 7) | LX_OP_LUI);
        return 0;
    }
    if (!strcmp(mn, "li")) {
        if (nops != 2) return -1;
        int d = lx_reg(ops[0]);
        if (d < 0) return -1;
        lx_emit_li(c, d, lx_imm(ops[1]));
        return 0;
    }
    if (!strcmp(mn, "la")) {
        if (nops != 2) return -1;
        int d = lx_reg(ops[0]);
        if (d < 0) return -1;
        asm_emit_u32(c, (uint32_t)d << 7 | LX_OP_LUI);
        asm_emit_u32(c, lx_i(LX_OP_ALU_I, 0, d, d, 0));
        asm_fix(c, FIX_ABS_INSN, trim(ops[1]), 0, 8);
        return 0;
    }
    if (!strcmp(mn, "sext.w")) {
        if (nops != 2) return -1;
        int d = lx_reg(ops[0]), s = lx_reg(ops[1]);
        if (d < 0 || s < 0) return -1;
        asm_emit_u32(c, lx_i(0x35, 0, d, s, 0));
        return 0;
    }
    if (!strcmp(mn, "zext.w")) {
        if (nops != 2) return -1;
        int d = lx_reg(ops[0]), s = lx_reg(ops[1]);
        if (d < 0 || s < 0) return -1;
        asm_emit_u32(c, lx_i(LX_OP_ALU_I, 7, d, s, 32));
        asm_emit_u32(c, lx_i(LX_OP_ALU_I, 5, d, d, 32));
        return 0;
    }
    static const struct {
        const char *n;
        int cond;
    } br[] = {{"beq", 0}, {"bne", 1}, {"blt", 4}, {"bge", 5},
              {"bltu", 6}, {"bgeu", 7}};
    for (size_t i = 0; i < sizeof br / sizeof br[0]; i++) {
        if (strcmp(mn, br[i].n)) continue;
        if (nops != 3) return -1;
        int l = lx_reg(ops[0]), r = lx_reg(ops[1]);
        if (l < 0 || r < 0) return -1;
        lx_emit_setc_reg(c, br[i].cond, l, r);
        lx_emit_bstart_fix(c, LX_BSTART_COND, ops[2]);
        return 0;
    }
    if (!strcmp(mn, "beqz") || !strcmp(mn, "bnez")) {
        if (nops != 2) return -1;
        int r = lx_reg(ops[0]);
        if (r < 0) return -1;
        if (mn[2] == 'q') lx_emit_setc_imm(c, 0, r, 0);
        else lx_emit_setc_imm(c, 1, r, 0);
        lx_emit_bstart_fix(c, LX_BSTART_COND, ops[1]);
        return 0;
    }
    return -1;
}

/* ---- relocation patching ------------------------------------------- */
static void patch_abs(unsigned char *p, int size, int64_t value) {
    (void)size;
    uint32_t w0 = get_u32(p), w1 = get_u32(p + 4);
    uint32_t hi = ((uint32_t)value >> 12) & 0xfffff;
    uint32_t lo = (uint32_t)value & 0xfff;
    w0 = (w0 & 0xfff) | (hi << 12);
    w1 = (w1 & 0xfffff) | (lo << 20);
    put_u32(p, w0);
    put_u32(p + 4, w1);
}
static int patch_branch(unsigned char *p, int size, int64_t S, int64_t P) {
    (void)size;
    uint32_t w = get_u32(p);
    int64_t d = S - P;
    if (d & 1) return 0;
    int64_t v = d >> 1;
    uint32_t low = w & 0x7fff;
    if (low == LX_BSTART_DIRECT || low == LX_BSTART_COND ||
        low == LX_BSTART_CALL) {
        if (v < -(1LL << 16) || v >= (1LL << 16)) return 0;
        put_u32(p, ((uint32_t)v & 0x1ffff) << 15 | low);
        return 1;
    }
    if ((w & 0x7f) == LX_OP_J) {
        if (v < -(1LL << 21) || v >= (1LL << 21)) return 0;
        put_u32(p, lx_j((int)v));
        return 1;
    }
    return 0;
}

/* ---- emulator ------------------------------------------------------ */
static uint64_t lx_srcr(uint64_t v, int rtype, int family) {
    if (family == 1 || family == 2) {
        if (rtype == 1) return (uint64_t)(int64_t)(int32_t)v;
        if (rtype == 2) return (uint64_t)(uint32_t)v;
        return v;
    }
    switch (rtype & 3) {
    case 0: return (uint64_t)(int64_t)(int32_t)v;
    case 1: return (uint64_t)(uint32_t)v;
    case 2: return (uint64_t)(-(int64_t)v);
    default: return v;
    }
}
static int lx_cond(int funct, uint64_t a, uint64_t b) {
    switch (funct & 7) {
    case 0: return a == b;
    case 1: return a != b;
    case 2: return (a & b) != 0;
    case 3: return (a | b) != 0;
    case 4: return (int64_t)a < (int64_t)b;
    case 5: return (int64_t)a >= (int64_t)b;
    case 6: return a < b;
    default: return a >= b;
    }
}
static void lx_trap_unknown(Cpu *c, uint32_t w, uint64_t pc) {
    fprintf(stderr, "[emu] linxisa: unknown instruction 0x%08x at 0x%" PRIx64 "\n",
            w, pc);
    c->halted = 1;
    c->exit_code = 125;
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
        uint32_t w = mem_rd32(c, c->pc);
        if (c->halted) return 1;
        uint64_t *x = c->x;
        int rd = (w >> 7) & 31, ls = (w >> 15) & 31, rs = (w >> 20) & 31;
        int funct = (w >> 12) & 7, rtype = (w >> 25) & 3;
        int shamt = (int)((w >> 27) & 31);
        c->pc += 4;

        if ((w & 0x000fffff) == LX_ACRC_LOW20 && (w >> 24) == 0) {
            int64_t r = emu_syscall(c, (int64_t)x[9], (int64_t)x[2],
                                    (int64_t)x[3], (int64_t)x[4], (int64_t)x[5],
                                    (int64_t)x[6], (int64_t)x[7]);
            x[2] = (uint64_t)r;
        } else if ((w & 0x0fffffff) == LX_EBREAK_LOW24) {
            c->halted = 1;
            c->exit_code = 0;
        } else {
            uint32_t low15 = w & 0x7fff;
            if (low15 == LX_BSTART_FALL || low15 == LX_BSTART_RET ||
                low15 == LX_BSTART_IND) {
                if (low15 == LX_BSTART_RET) c->pc = c->csr[0];
            } else if (low15 == LX_BSTART_DIRECT || low15 == LX_BSTART_COND ||
                       low15 == LX_BSTART_CALL) {
                int64_t off = sext((w >> 15) & 0x1ffff, 17) * 2;
                if (low15 != LX_BSTART_COND || (c->flags & 1))
                    c->pc = pc0 + (uint64_t)off;
            } else if (low15 == LX_SETC_TGT) {
                c->csr[0] = x[ls];
            } else if ((w & 0x7f) == LX_OP_J) {
                int64_t off = (int64_t)(((w >> 15) & 0x1ffff) |
                                        (((w >> 7) & 0x1f) << 17));
                c->pc = pc0 + (uint64_t)(sext((uint64_t)off, 22) * 2);
            } else if ((w & 0x7f) == LX_OP_JR) {
                int64_t imm = (int64_t)((w >> 25) & 0x7f) |
                              ((int64_t)((w >> 7) & 0x1f) << 7);
                c->pc = x[ls] + (uint64_t)(sext((uint64_t)imm, 12) * 2);
            } else if ((w & 0x7f) == LX_OP_LUI) {
                uint32_t imm20 = (w >> 12) & 0xfffff;
                if (rd) x[rd] = (uint64_t)(int64_t)(int32_t)(imm20 << 12);
            } else if ((w & 0xfff) == 0x507) {
                uint32_t uimm = (w >> 12) & 0xfffff;
                x[10] = pc0 + ((uint64_t)uimm << 1);
            } else if ((w & 0x7f) == LX_OP_CMP_R) {
                uint64_t a = x[ls], b = lx_srcr(x[rs], rtype, 1);
                if (rd) x[rd] = (uint64_t)lx_cond(funct, a, b);
            } else if ((w & 0x7f) == LX_OP_CMP_I) {
                uint64_t a = x[ls];
                uint64_t b = (funct == 6 || funct == 7)
                                 ? (uint64_t)((w >> 20) & 0xfff)
                                 : (uint64_t)(int64_t)sext((w >> 20) & 0xfff, 12);
                if (rd) x[rd] = (uint64_t)lx_cond(funct, a, b);
            } else if ((w & 0x7f) == LX_OP_SETC_I) {
                uint64_t a = x[ls];
                uint64_t b = (funct == 6 || funct == 7)
                                 ? (uint64_t)((w >> 20) & 0xfff)
                                 : (uint64_t)(int64_t)sext((w >> 20) & 0xfff, 12);
                c->flags = (c->flags & ~1ULL) | (uint64_t)lx_cond(funct, a, b);
            } else if (low15 == LX_SETC_EQ || low15 == LX_SETC_NE ||
                       low15 == LX_SETC_AND || low15 == LX_SETC_OR ||
                       low15 == LX_SETC_LT || low15 == LX_SETC_GE ||
                       low15 == LX_SETC_LTU || low15 == LX_SETC_GEU) {
                int cond = low15 == LX_SETC_EQ ? 0 : low15 == LX_SETC_NE ? 1
                           : low15 == LX_SETC_AND ? 2 : low15 == LX_SETC_OR ? 3
                           : low15 == LX_SETC_LT ? 4 : low15 == LX_SETC_GE ? 5
                           : low15 == LX_SETC_LTU ? 6 : 7;
                uint64_t a = x[ls], b = lx_srcr(x[rs], rtype, 1);
                c->flags = (c->flags & ~1ULL) | (uint64_t)lx_cond(cond, a, b);
            } else if ((w & 0x7f) == LX_OP_ALU_R) {
                uint64_t a = x[ls];
                uint64_t b = lx_srcr(x[rs], rtype, 0);
                if (shamt) b <<= shamt;
                uint64_t r = 0;
                switch (funct) {
                case 0: r = a + b; break;
                case 1: r = a - b; break;
                case 2: r = a & b; break;
                case 3: r = a | b; break;
                case 4: r = a ^ b; break;
                case 5: r = a >> (b & 63); break;
                case 6: r = (uint64_t)((int64_t)a >> (b & 63)); break;
                default: r = a << (b & 63); break;
                }
                if (rd) x[rd] = r;
            } else if ((w & 0x7f) == LX_OP_MUL) {
                uint64_t a = x[ls], b = x[rs], r;
                switch (funct) {
                case 0: r = (uint64_t)((int64_t)a * (int64_t)b); break;
                case 1: r = a * b; break;
                case 2: r = (uint64_t)(int64_t)(int32_t)((uint32_t)a * (uint32_t)b); break;
                default: r = (uint64_t)(uint32_t)((uint32_t)a * (uint32_t)b); break;
                }
                if (rd) x[rd] = r;
            } else if ((w & 0x7f) == LX_OP_DIV) {
                uint64_t a = x[ls], b = x[rs], r = UINT64_MAX;
                if (b != 0) {
                    if (funct == 0) r = (uint64_t)((int64_t)a / (int64_t)b);
                    else if (funct == 1) r = a / b;
                    else if (funct == 2) r = (uint64_t)(int64_t)(int32_t)((int32_t)a / (int32_t)b);
                    else if (funct == 3) r = (uint64_t)(int64_t)(int32_t)((uint32_t)a / (uint32_t)b);
                    else if (funct == 4) r = (uint64_t)((int64_t)a % (int64_t)b);
                    else if (funct == 5) r = a % b;
                    else if (funct == 6) r = (uint64_t)(int64_t)(int32_t)((int32_t)a % (int32_t)b);
                    else r = (uint64_t)(int64_t)(int32_t)((uint32_t)a % (uint32_t)b);
                }
                if (rd) x[rd] = r;
            } else if ((w & 0x7f) == LX_OP_ALU_I) {
                uint64_t a = x[ls];
                uint64_t imm = (uint64_t)((w >> 20) & 0xfff);
                uint64_t r = 0;
                switch (funct) {
                case 0: r = a + imm; break;
                case 1: r = a - imm; break;
                case 2: r = a & (uint64_t)(int64_t)sext(imm, 12); break;
                case 3: r = a | (uint64_t)(int64_t)sext(imm, 12); break;
                case 4: r = a ^ (uint64_t)(int64_t)sext(imm, 12); break;
                case 5: r = a >> (imm & 63); break;
                case 6: r = (uint64_t)((int64_t)a >> (imm & 63)); break;
                default: r = a << (imm & 63); break;
                }
                if (rd) x[rd] = r;
            } else if ((w & 0x7f) == 0x25 || (w & 0x7f) == 0x35) {
                uint64_t a = x[ls];
                uint32_t av = (uint32_t)a;
                uint64_t r = 0;
                if ((w & 0x7f) == 0x35) {
                    uint32_t imm = (w >> 20) & 0xfff;
                    switch (funct) {
                    case 0: r = (uint64_t)(int64_t)(int32_t)(av + imm); break;
                    case 1: r = (uint64_t)(int64_t)(int32_t)(av - imm); break;
                    case 2: r = (uint64_t)(int64_t)(int32_t)(av & imm); break;
                    case 3: r = (uint64_t)(int64_t)(int32_t)(av | imm); break;
                    case 4: r = (uint64_t)(int64_t)(int32_t)(av ^ imm); break;
                    case 5: r = (uint64_t)(int64_t)(int32_t)(av >> (imm & 31)); break;
                    case 6: r = (uint64_t)(int64_t)((int32_t)av >> (imm & 31)); break;
                    default: r = (uint64_t)(int64_t)(int32_t)(av << (imm & 31)); break;
                    }
                } else {
                    uint32_t bv = (uint32_t)lx_srcr(x[rs], rtype, 0);
                    switch (funct) {
                    case 0: r = (uint64_t)(int64_t)(int32_t)(av + bv); break;
                    case 1: r = (uint64_t)(int64_t)(int32_t)(av - bv); break;
                    case 2: r = (uint64_t)(int64_t)(int32_t)(av & bv); break;
                    case 3: r = (uint64_t)(int64_t)(int32_t)(av | bv); break;
                    case 4: r = (uint64_t)(int64_t)(int32_t)(av ^ bv); break;
                    case 5: r = (uint64_t)(int64_t)(int32_t)(av >> (bv & 31)); break;
                    case 6: r = (uint64_t)(int64_t)((int32_t)av >> (bv & 31)); break;
                    default: r = (uint64_t)(int64_t)(int32_t)(av << (bv & 31)); break;
                    }
                }
                if (rd) x[rd] = r;
            } else if ((w & 0x7f) == LX_OP_LOAD_R) {
                uint64_t addr = x[ls] + (lx_srcr(x[rs], rtype, 2) << shamt);
                uint64_t r = 0;
                if (funct == 0) r = (uint64_t)(int64_t)(int8_t)mem_rd8(c, addr);
                else if (funct == 1) r = (uint64_t)(int64_t)(int16_t)mem_rd16(c, addr);
                else if (funct == 2) r = (uint64_t)(int64_t)(int32_t)mem_rd32(c, addr);
                else if (funct == 3) r = mem_rd64(c, addr);
                else if (funct == 4) r = (uint64_t)mem_rd8(c, addr);
                else if (funct == 5) r = (uint64_t)mem_rd16(c, addr);
                else if (funct == 6) r = (uint64_t)mem_rd32(c, addr);
                else lx_trap_unknown(c, w, pc0);
                if (c->halted) return 1;
                if (rd) x[rd] = r;
            } else if ((w & 0x7f) == LX_OP_LOAD_I ||
                       (w & 0x7f) == LX_OP_LOAD_U) {
                int64_t imm = sext((w >> 20) & 0xfff, 12);
                int scale = ((w & 0x7f) == LX_OP_LOAD_U) ? 1
                            : funct == 3 ? 8 : funct == 2 ? 4 : funct == 1 ? 2 : 1;
                uint64_t addr = x[ls] + (uint64_t)(imm * scale);
                uint64_t r = 0;
                if (funct == 0) r = (uint64_t)(int64_t)(int8_t)mem_rd8(c, addr);
                else if (funct == 1) r = (uint64_t)(int64_t)(int16_t)mem_rd16(c, addr);
                else if (funct == 2) r = (uint64_t)(int64_t)(int32_t)mem_rd32(c, addr);
                else if (funct == 3) r = mem_rd64(c, addr);
                else if (funct == 4) r = (uint64_t)mem_rd8(c, addr);
                else if (funct == 5) r = (uint64_t)mem_rd16(c, addr);
                else r = (uint64_t)mem_rd32(c, addr);
                if (c->halted) return 1;
                if (rd) x[rd] = r;
            } else if (low15 == LX_ST_SB || low15 == LX_ST_SH ||
                       low15 == LX_ST_SW || low15 == LX_ST_SD) {
                int width = low15 == LX_ST_SB ? 1 : low15 == LX_ST_SH ? 2
                            : low15 == LX_ST_SW ? 4 : 8;
                uint64_t addr = x[ls] + (lx_srcr(x[rs], rtype, 2) << shamt);
                if (width == 1) mem_wr8(c, addr, (uint8_t)x[rd]);
                else if (width == 2) mem_wr16(c, addr, (uint16_t)x[rd]);
                else if (width == 4) mem_wr32(c, addr, (uint32_t)x[rd]);
                else mem_wr64(c, addr, x[rd]);
                if (c->halted) return 1;
            } else if ((w & 0x7f) == LX_OP_STORE_I) {
                int64_t imm = (int64_t)((w >> 25) & 0x7f) |
                              ((int64_t)((w >> 7) & 0x1f) << 7);
                imm = sext((uint64_t)imm, 12);
                int scale = funct == 3 ? 8 : funct == 2 ? 4 : funct == 1 ? 2 : 1;
                if (funct == 5 || funct == 6 || funct == 7) scale = 1;
                uint64_t addr = x[rs] + (uint64_t)(imm * scale);
                if (funct == 0 || funct == 5) mem_wr8(c, addr, (uint8_t)x[ls]);
                else if (funct == 1) mem_wr16(c, addr, (uint16_t)x[ls]);
                else if (funct == 2 || funct == 6) mem_wr32(c, addr, (uint32_t)x[ls]);
                else mem_wr64(c, addr, x[ls]);
                if (c->halted) return 1;
            } else {
                lx_trap_unknown(c, w, pc0);
                return 1;
            }
        }
        x[0] = 0;
    }
    return 0;
}

/* ---- disassembler -------------------------------------------------- */
static const char *lx_rname(int r) {
    static const char *n[32] = {"zero", "sp", "a0", "a1", "a2", "a3", "a4", "a5",
                                "a6", "a7", "ra", "s0", "s1", "s2", "s3", "s4",
                                "s5", "s6", "s7", "s8", "x0", "x1", "x2", "x3",
                                "t#1", "t#2", "t#3", "t#4", "u#1", "u#2", "u#3",
                                "u#4"};
    return (r >= 0 && r < 32) ? n[r] : "?";
}
static int disasm(const unsigned char *p, int len, char *out, size_t outsz) {
    if (len < 4) return 0;
    uint32_t w = get_u32(p);
    int rd = (w >> 7) & 31, ls = (w >> 15) & 31, rs = (w >> 20) & 31;
    int funct = (w >> 12) & 7;
    if ((w & 0x000fffff) == LX_ACRC_LOW20 && (w >> 24) == 0) {
        snprintf(out, outsz, "acrc %d", (int)((w >> 20) & 0xf));
        return 4;
    }
    if ((w & 0x0fffffff) == LX_EBREAK_LOW24) {
        snprintf(out, outsz, "ebreak %d", (int)((w >> 24) & 0xf));
        return 4;
    }
    uint32_t low15 = w & 0x7fff;
    if (low15 == LX_BSTART_FALL) { snprintf(out, outsz, "bstart.std fall"); return 4; }
    if (low15 == LX_BSTART_RET) { snprintf(out, outsz, "bstart.std ret"); return 4; }
    if (low15 == LX_BSTART_IND) { snprintf(out, outsz, "bstart.std ind"); return 4; }
    if (low15 == LX_BSTART_DIRECT || low15 == LX_BSTART_COND ||
        low15 == LX_BSTART_CALL) {
        int64_t off = sext((w >> 15) & 0x1ffff, 17) * 2;
        snprintf(out, outsz, "bstart.std %s, .%+lld",
                 low15 == LX_BSTART_DIRECT ? "direct" :
                 low15 == LX_BSTART_COND ? "cond" : "call", (long long)off);
        return 4;
    }
    if (low15 == LX_SETC_TGT) {
        snprintf(out, outsz, "setc.tgt %s", lx_rname(ls));
        return 4;
    }
    if ((w & 0xfff) == 0x507) {
        snprintf(out, outsz, "setret %u, ->ra", (w >> 12) & 0xfffff);
        return 4;
    }
    if ((w & 0x7f) == LX_OP_J) {
        int64_t v = (int64_t)(((w >> 15) & 0x1ffff) | (((w >> 7) & 0x1f) << 17));
        snprintf(out, outsz, "j .%+lld", (long long)(sext((uint64_t)v, 22) * 2));
        return 4;
    }
    if ((w & 0x7f) == LX_OP_JR) {
        int64_t imm = (int64_t)((w >> 25) & 0x7f) |
                      ((int64_t)((w >> 7) & 0x1f) << 7);
        snprintf(out, outsz, "jr %s, %lld", lx_rname(ls),
                 (long long)(sext((uint64_t)imm, 12) * 2));
        return 4;
    }
    if ((w & 0x7f) == LX_OP_LUI) {
        snprintf(out, outsz, "lui %u, ->%s", (w >> 12) & 0xfffff, lx_rname(rd));
        return 4;
    }
    static const struct { int op, funct; const char *n; } alu[] = {
        {LX_OP_ALU_R, 0, "add"}, {LX_OP_ALU_R, 1, "sub"},
        {LX_OP_ALU_R, 2, "and"}, {LX_OP_ALU_R, 3, "or"},
        {LX_OP_ALU_R, 4, "xor"}, {LX_OP_ALU_R, 5, "srl"},
        {LX_OP_ALU_R, 6, "sra"}, {LX_OP_ALU_R, 7, "sll"},
        {LX_OP_MUL, 0, "mul"},   {LX_OP_MUL, 1, "mulu"},
        {LX_OP_DIV, 0, "div"},   {LX_OP_DIV, 1, "divu"},
        {LX_OP_DIV, 4, "rem"},   {LX_OP_DIV, 5, "remu"},
    };
    for (size_t i = 0; i < sizeof alu / sizeof alu[0]; i++) {
        if ((int)(w & 0x7f) == alu[i].op && funct == alu[i].funct) {
            snprintf(out, outsz, "%s %s, %s, ->%s", alu[i].n, lx_rname(ls),
                     lx_rname(rs), lx_rname(rd));
            return 4;
        }
    }
    static const struct { const char *n; int cond; } cmpr[] = {
        {"cmp.eq", 0}, {"cmp.ne", 1}, {"cmp.lt", 4}, {"cmp.ge", 5},
        {"cmp.ltu", 6}, {"cmp.geu", 7}};
    for (size_t i = 0; i < sizeof cmpr / sizeof cmpr[0]; i++) {
        if ((w & 0x7f) == LX_OP_CMP_R && funct == cmpr[i].cond) {
            snprintf(out, outsz, "%s %s, %s, ->%s", cmpr[i].n, lx_rname(ls),
                     lx_rname(rs), lx_rname(rd));
            return 4;
        }
        if ((w & 0x7f) == LX_OP_CMP_I && funct == cmpr[i].cond) {
            snprintf(out, outsz, "%si %s, %lld, ->%s", cmpr[i].n, lx_rname(ls),
                     (long long)sext((w >> 20) & 0xfff, 12), lx_rname(rd));
            return 4;
        }
    }
    if ((w & 0x7f) == LX_OP_SETC_I && ((w >> 7) & 0x1f) == 0) {
        static const char *n[8] = {"setc.eqi", "setc.nei", "setc.andi",
                                   "setc.ori", "setc.lti", "setc.gei",
                                   "setc.ltui", "setc.geui"};
        snprintf(out, outsz, "%s %s, %lld", n[funct], lx_rname(ls),
                 (long long)sext((w >> 20) & 0xfff, 12));
        return 4;
    }
    {
        static const struct { uint32_t tail; const char *n; } sr[] = {
            {LX_SETC_EQ, "setc.eq"},  {LX_SETC_NE, "setc.ne"},
            {LX_SETC_AND, "setc.and"}, {LX_SETC_OR, "setc.or"},
            {LX_SETC_LT, "setc.lt"},  {LX_SETC_GE, "setc.ge"},
            {LX_SETC_LTU, "setc.ltu"}, {LX_SETC_GEU, "setc.geu"},
        };
        for (size_t i = 0; i < sizeof sr / sizeof sr[0]; i++) {
            if (low15 == sr[i].tail) {
                snprintf(out, outsz, "%s %s, %s", sr[i].n, lx_rname(ls),
                         lx_rname(rs));
                return 4;
            }
        }
    }
    if ((w & 0x7f) == LX_OP_ALU_I) {
        static const char *n[8] = {"addi", "subi", "andi", "ori",
                                   "xori", "srli", "srai", "slli"};
        long long imm = (funct == 5 || funct == 6 || funct == 7)
                            ? (long long)((w >> 20) & 0x3f)
                            : (long long)sext((w >> 20) & 0xfff, 12);
        snprintf(out, outsz, "%s %s, %lld, ->%s", n[funct], lx_rname(ls), imm,
                 lx_rname(rd));
        return 4;
    }
    static const struct { int op, funct; int scale; const char *n; } ld[] = {
        {LX_OP_LOAD_R, 0, 1, "lb"}, {LX_OP_LOAD_R, 4, 1, "lbu"},
        {LX_OP_LOAD_R, 2, 1, "lw"}, {LX_OP_LOAD_R, 6, 1, "lwu"},
        {LX_OP_LOAD_R, 3, 1, "ld"},
        {LX_OP_LOAD_I, 0, 1, "lbi"}, {LX_OP_LOAD_I, 4, 1, "lbui"},
        {LX_OP_LOAD_I, 2, 4, "lwi"}, {LX_OP_LOAD_I, 6, 4, "lwui"},
        {LX_OP_LOAD_I, 3, 8, "ldi"},
        {LX_OP_LOAD_U, 2, 1, "lwi.u"}, {LX_OP_LOAD_U, 6, 1, "lwui.u"},
        {LX_OP_LOAD_U, 3, 1, "ldi.u"},
    };
    for (size_t i = 0; i < sizeof ld / sizeof ld[0]; i++) {
        if ((int)(w & 0x7f) != ld[i].op || funct != ld[i].funct) continue;
        if (ld[i].op == LX_OP_LOAD_R)
            snprintf(out, outsz, "%s [%s, %s<<%d], ->%s", ld[i].n, lx_rname(ls),
                     lx_rname(rs), (int)((w >> 27) & 31), lx_rname(rd));
        else
            snprintf(out, outsz, "%s [%s, %lld], ->%s", ld[i].n, lx_rname(ls),
                     (long long)sext((w >> 20) & 0xfff, 12) * ld[i].scale,
                     lx_rname(rd));
        return 4;
    }
    if (low15 == LX_ST_SB || low15 == LX_ST_SH || low15 == LX_ST_SW ||
        low15 == LX_ST_SD) {
        const char *n = low15 == LX_ST_SB ? "sb" : low15 == LX_ST_SH ? "sh"
                        : low15 == LX_ST_SW ? "sw" : "sd";
        snprintf(out, outsz, "%s %s, [%s, %s<<%d]", n, lx_rname(rd),
                 lx_rname(ls), lx_rname(rs), (int)((w >> 27) & 31));
        return 4;
    }
    if ((w & 0x7f) == LX_OP_STORE_I) {
        int64_t imm = (int64_t)((w >> 25) & 0x7f) |
                      ((int64_t)((w >> 7) & 0x1f) << 7);
        int scale = funct == 3 ? 8 : funct == 2 ? 4 : funct == 1 ? 2 : 1;
        if (funct == 5 || funct == 6 || funct == 7) scale = 1;
        const char *n = funct == 3 ? "sdi" : funct == 2 ? "swi"
                        : funct == 1 ? "shi" : "sbi";
        if (funct == 5) n = "sbi.u";
        else if (funct == 6) n = "swi.u";
        else if (funct == 7) n = "sdi.u";
        snprintf(out, outsz, "%s %s, [%s, %lld]", n, lx_rname(ls),
                 lx_rname(rs), (long long)(sext((uint64_t)imm, 12) * scale));
        return 4;
    }
    snprintf(out, outsz, ".word 0x%08x", w);
    return 4;
}

const Target tgt_linxisa = {
    .id = ARCH_LINXISA,
    .name = "linxisa",
    .triple = "linxisa-linux-myos",
    .emach = 0x4C58,
    .load_base = 0x400000ULL,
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
