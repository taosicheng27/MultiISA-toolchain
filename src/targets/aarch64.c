/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * aarch64.c - AArch64 (ARMv8/A64) teaching subset back end.
 *
 * Uses x0-x30, sp/xzr, 64-bit movz/movk sequences for immediates and
 * symbol addresses, scaled ldr/str, stp/ldp for frame setup, conditional
 * compare + cset, and svc #0 for Linux-like system calls.
 */
#include "emu.h"

static int ar(const char *s) {
    if (!strcmp(s, "sp") || !strcmp(s, "xzr") || !strcmp(s, "wzr")) return 31;
    if (!strcmp(s, "fp")) return 29;
    if (!strcmp(s, "lr")) return 30;
    if ((s[0] == 'x' || s[0] == 'w') && s[1]) {
        char *e = NULL;
        long v = strtol(s + 1, &e, 10);
        if (e && *e == 0 && v >= 0 && v <= 30) return (int)v;
    }
    return -1;
}
static int is_reg(const char *s) { return ar(trim((char *)s)) >= 0; }
/* True if the token is shaped like a register but may be invalid (x99). */
static int looks_reg(const char *s) {
    char *t = trim((char *)s);
    return (t[0] == 'x' || t[0] == 'w') && t[1] >= '0' && t[1] <= '9';
}
static int is_wreg(const char *s) { char *t = trim((char *)s); return t[0] == 'w'; }
static int lsl_shift(const char *s) {
    const char *p = strstr(s, "lsl");
    if (!p) return 0;
    p += 3;
    while (*p == ' ' || *p == '#' || *p == '\t') p++;
    return (int)strtol(p, NULL, 0);
}
static int rt_of(uint32_t w) { return (int)(w & 31); }
static long long aimm(const char *s) {
    char tmp[128];
    snprintf(tmp, sizeof tmp, "%s", s);
    char *t = trim(tmp);
    if (*t == '#') t++;
    return strtoll(t, NULL, 0);
}
/* Decode an AArch64 bitmask immediate from its N:immr:imms fields. */
static uint64_t a64_bitmask_decode(int N, int immr, int imms) {
    uint32_t x = ((uint32_t)N << 6) | (~(uint32_t)imms & 0x3f);
    int len = -1;
    for (int i = 6; i >= 0; i--)
        if (x & (1u << i)) { len = i; break; }
    if (len < 1) return 0;
    int esize = 1 << len;
    uint32_t levels = (uint32_t)((1u << len) - 1);
    uint32_t S = (uint32_t)imms & levels;
    uint32_t R = (uint32_t)immr & levels;
    if (S == levels) return 0;
    uint64_t pattern = (1ULL << (S + 1)) - 1;
    if (esize == 64) {
        if (R) pattern = (pattern >> R) | (pattern << (64 - R));
    } else {
        uint64_t mask = (1ULL << esize) - 1;
        pattern &= mask;
        if (R) pattern = ((pattern >> R) | (pattern << (esize - R))) & mask;
    }
    uint64_t v = 0;
    for (int i = 0; i < 64; i += esize) v |= pattern << i;
    return v;
}
/* Find the N:immr:imms encoding for an immediate, or return 0. */
static int a64_bitmask_encode(uint64_t imm, int *N, int *immr, int *imms) {
    if (!imm || imm == ~0ULL) return 0;
    for (int n = 0; n < 2; n++)
        for (int r = 0; r < 64; r++)
            for (int s = 0; s < 64; s++)
                if (a64_bitmask_decode(n, r, s) == imm) {
                    *N = n; *immr = r; *imms = s;
                    return 1;
                }
    return 0;
}
static uint64_t rev_bytes(uint64_t v, int gran) {
    uint64_t r = 0;
    for (int i = 0; i < 64; i += gran) {
        uint64_t chunk = gran == 64 ? v
                        : (v >> i) & ((1ULL << gran) - 1);
        uint64_t out = 0;
        for (int b = 0; b < gran; b += 8)
            out = (out << 8) | ((chunk >> b) & 0xff);
        r |= out << i;
    }
    return r;
}
static int amem(const char *s, int *base, long long *off) {
    char tmp[128];
    snprintf(tmp, sizeof tmp, "%s", s);
    char *lb = strchr(tmp, '[');
    if (!lb) return -1;
    char *rb = strchr(lb, ']');
    if (rb) *rb = 0;
    lb++;
    char *comma = strchr(lb, ',');
    if (comma) {
        *comma = 0;
        *off = aimm(comma + 1);
    } else *off = 0;
    *base = ar(trim(lb));
    return *base >= 0 ? 0 : -1;
}

static uint32_t dp(int base, int rd, int rn, int rm) {
    return (uint32_t)base | (uint32_t)rm << 16 | (uint32_t)rn << 5 | (uint32_t)rd;
}
static uint32_t dpi(int base, int rd, int rn, int imm12) {
    return (uint32_t)base | ((uint32_t)imm12 & 0xfff) << 10 |
           (uint32_t)rn << 5 | (uint32_t)rd;
}

static int enc_addsub_imm(AsmCtx *c, int is_sub, int setf, int rd, int rn,
                          long long v) {
    if (v < 0) { is_sub = !is_sub; v = -v; }
    uint32_t imm12 = (uint32_t)v;
    int shift = 0;
    if (v > 4095) {
        if (v % 4096 == 0 && v / 4096 <= 4095) {
            imm12 = (uint32_t)(v / 4096);
            shift = 1;
        } else {
            fprintf(stderr, "%s:%d: immediate %lld does not fit AArch64 add/sub imm12\n",
                    c->file, c->line, v);
            return -1;
        }
    }
    uint32_t base = is_sub ? (setf ? 0xF1000000u : 0xD1000000u)
                           : (setf ? 0xB1000000u : 0x91000000u);
    asm_emit_u32(c, base | (uint32_t)shift << 22 | imm12 << 10 |
                        (uint32_t)rn << 5 | (uint32_t)rd);
    return 0;
}

static void emit_mov_imm(AsmCtx *c, int rd, uint64_t v) {
    int first = 1;
    for (int hw = 0; hw < 4; hw++) {
        uint32_t chunk = (uint32_t)((v >> (16 * hw)) & 0xffff);
        if (first) {
            asm_emit_u32(c, 0xD2800000u | (uint32_t)hw << 21 | chunk << 5 | (uint32_t)rd);
            first = 0;
        } else if (chunk) {
            asm_emit_u32(c, 0xF2800000u | (uint32_t)hw << 21 | chunk << 5 | (uint32_t)rd);
        }
    }
}

static int cond_code(const char *s) {
    static const char *n[] = {"eq", "ne", "cs", "cc", "mi", "pl", "vs", "vc",
                              "hi", "ls", "ge", "lt", "gt", "le", "al", "nv"};
    for (int i = 0; i < 16; i++)
        if (!strcmp(s, n[i])) return i;
    if (!strcmp(s, "hs")) return 2;
    if (!strcmp(s, "lo")) return 3;
    return -1;
}

static int enc(AsmCtx *c, const char *mn, char ops[][128], int nops) {
    if (!strcmp(mn, "nop")) { asm_emit_u32(c, 0xD503201F); return 0; }
    if (!strcmp(mn, "ret")) {
        int rn = nops ? ar(ops[0]) : 30;
        if (rn < 0) return -1;
        asm_emit_u32(c, 0xD65F0000u | (uint32_t)rn << 5);
        return 0;
    }
    if (!strcmp(mn, "svc")) {
        long long v = nops ? aimm(ops[0]) : 0;
        asm_emit_u32(c, 0xD4000001u | ((uint32_t)v & 0xffff) << 5);
        return 0;
    }
    if (!strcmp(mn, "b") || !strcmp(mn, "bl")) {
        if (nops != 1) return -1;
        asm_emit_u32(c, !strcmp(mn, "b") ? 0x14000000u : 0x94000000u);
        asm_fix(c, FIX_BRANCH, trim(ops[0]), 0, 4);
        return 0;
    }
    if (!strcmp(mn, "cbz") || !strcmp(mn, "cbnz")) {
        if (nops != 2) return -1;
        int rt = ar(ops[0]);
        if (rt < 0) return -1;
        asm_emit_u32(c, (!strcmp(mn, "cbz") ? 0xB4000000u : 0xB5000000u) |
                            (uint32_t)rt);
        asm_fix(c, FIX_BRANCH, trim(ops[1]), 0, 4);
        return 0;
    }
    if (!strcmp(mn, "b.eq") || !strcmp(mn, "b.ne") || !strcmp(mn, "b.lt") ||
        !strcmp(mn, "b.le") || !strcmp(mn, "b.gt") || !strcmp(mn, "b.ge")) {
        if (nops != 1) return -1;
        int cc = cond_code(mn + 2);
        if (cc < 0) return -1;
        asm_emit_u32(c, 0x54000000u | (uint32_t)cc);
        asm_fix(c, FIX_BRANCH, trim(ops[0]), 0, 4);
        return 0;
    }
    if (!strcmp(mn, "cmp")) {
        if (nops != 2) return -1;
        int rn = ar(ops[0]);
        if (rn < 0) return -1;
        if (is_reg(ops[1])) {
            int rm = ar(ops[1]);
            if (rm < 0) return -1;
            asm_emit_u32(c, 0xEB00001Fu | (uint32_t)rm << 16 | (uint32_t)rn << 5);
        } else {
            return enc_addsub_imm(c, 1, 1, 31, rn, aimm(ops[1]));
        }
        return 0;
    }
    if (!strcmp(mn, "cset")) {
        if (nops != 2) return -1;
        int rd = ar(ops[0]);
        int cc = cond_code(trim(ops[1]));
        if (rd < 0 || cc < 0) return -1;
        asm_emit_u32(c, 0x9A9F07E0u | (uint32_t)(cc ^ 1) << 12 | (uint32_t)rd);
        return 0;
    }
    if (!strcmp(mn, "movn") || !strcmp(mn, "movz") || !strcmp(mn, "movk")) {
        if (nops < 2) return -1;
        int rd = ar(ops[0]);
        if (rd < 0) return -1;
        uint32_t imm = (uint32_t)aimm(ops[1]) & 0xffff;
        int shift = nops > 2 ? lsl_shift(ops[2]) : 0;
        if (shift % 16 || shift > 48) return -1;
        uint32_t base = !strcmp(mn, "movn") ? 0x92800000u
                        : !strcmp(mn, "movz") ? 0xD2800000u : 0xF2800000u;
        asm_emit_u32(c, base | (uint32_t)(shift / 16) << 21 | imm << 5 | (uint32_t)rd);
        return 0;
    }
    if (!strcmp(mn, "mov")) {
        if (nops != 2) return -1;
        int rd = ar(ops[0]);
        if (rd < 0) return -1;
        if (is_reg(ops[1])) {
            int rm = ar(ops[1]);
            if (rm < 0) return -1;
            if (rd == 31 || rm == 31) {
                /* mov to/from sp: add with immediate zero */
                asm_emit_u32(c, 0x91000000u | (uint32_t)rm << 5 | (uint32_t)rd);
            } else {
                asm_emit_u32(c, 0xAA0003E0u | (uint32_t)rm << 16 | (uint32_t)rd);
            }
            return 0;
        }
        char tmp[128];
        snprintf(tmp, sizeof tmp, "%s", trim(ops[1]));
        long long v = 0;
        if (parse_ll(tmp[0] == '#' ? tmp + 1 : tmp, &v)) {
            emit_mov_imm(c, rd, (uint64_t)v);
            return 0;
        }
        /* symbol address: movz + movk (low 32 bits) */
        asm_emit_u32(c, 0xD2800000u | (uint32_t)rd);
        asm_emit_u32(c, 0xF2A00000u | (uint32_t)rd);
        asm_fix(c, FIX_ABS_INSN, tmp, 0, 8);
        return 0;
    }
    if (!strcmp(mn, "add") || !strcmp(mn, "sub") || !strcmp(mn, "adds") ||
        !strcmp(mn, "subs")) {
        if (nops != 3) return -1;
        int rd = ar(ops[0]), rn = ar(ops[1]);
        if (rd < 0 || rn < 0) return -1;
        int sub = !strcmp(mn, "sub") || !strcmp(mn, "subs");
        int setf = !strcmp(mn, "adds") || !strcmp(mn, "subs");
        if (is_reg(ops[2])) {
            int rm = ar(ops[2]);
            if (rm < 0) return -1;
            uint32_t base = sub ? (setf ? 0xEB000000u : 0xCB000000u)
                                : (setf ? 0xAB000000u : 0x8B000000u);
            asm_emit_u32(c, base | (uint32_t)rm << 16 | (uint32_t)rn << 5 |
                                (uint32_t)rd);
            return 0;
        }
        if (looks_reg(ops[2])) return -1;  /* malformed register, not an immediate */
        return enc_addsub_imm(c, sub, setf, rd, rn, aimm(ops[2]));
    }
    if (!strcmp(mn, "cmn")) {
        if (nops != 2) return -1;
        int rn = ar(ops[0]);
        if (rn < 0) return -1;
        if (is_reg(ops[1])) {
            int rm = ar(ops[1]);
            if (rm < 0) return -1;
            asm_emit_u32(c, 0xAB00001Fu | (uint32_t)rm << 16 | (uint32_t)rn << 5);
        } else {
            return enc_addsub_imm(c, 0, 1, 31, rn, aimm(ops[1]));
        }
        return 0;
    }
    if (!strcmp(mn, "adc") || !strcmp(mn, "sbc") || !strcmp(mn, "adcs") ||
        !strcmp(mn, "sbcs")) {
        if (nops != 3) return -1;
        int rd = ar(ops[0]), rn = ar(ops[1]), rm = ar(ops[2]);
        if (rd < 0 || rn < 0 || rm < 0) return -1;
        uint32_t base = !strcmp(mn, "adc") ? 0x9A000000u
                        : !strcmp(mn, "sbc") ? 0xDA000000u
                        : !strcmp(mn, "adcs") ? 0xBA000000u : 0xFA000000u;
        asm_emit_u32(c, base | (uint32_t)rm << 16 | (uint32_t)rn << 5 |
                            (uint32_t)rd);
        return 0;
    }
    if (!strcmp(mn, "neg")) {
        if (nops != 2) return -1;
        int rd = ar(ops[0]), rm = ar(ops[1]);
        if (rd < 0 || rm < 0) return -1;
        asm_emit_u32(c, 0xCB000000u | (uint32_t)rm << 16 | 31u << 5 | (uint32_t)rd);
        return 0;
    }
    if (!strcmp(mn, "mvn") || !strcmp(mn, "orn") || !strcmp(mn, "bic") ||
        !strcmp(mn, "eon")) {
        int rd, rn, rm;
        if (!strcmp(mn, "mvn")) {
            if (nops != 2) return -1;
            rd = ar(ops[0]); rm = ar(ops[1]); rn = 31;
        } else {
            if (nops != 3) return -1;
            rd = ar(ops[0]); rn = ar(ops[1]); rm = ar(ops[2]);
        }
        if (rd < 0 || rn < 0 || rm < 0) return -1;
        uint32_t base = !strcmp(mn, "bic") ? 0x8A200000u
                        : !strcmp(mn, "eon") ? 0xCA200000u : 0xAA200000u;
        asm_emit_u32(c, base | (uint32_t)rm << 16 | (uint32_t)rn << 5 |
                            (uint32_t)rd);
        return 0;
    }
    if ((!strcmp(mn, "lsl") || !strcmp(mn, "lsr") || !strcmp(mn, "asr")) &&
        nops == 3 && !is_reg(ops[2])) {
        int rd = ar(ops[0]), rn = ar(ops[1]);
        long long sh = aimm(ops[2]);
        if (rd < 0 || rn < 0 || sh < 0 || sh > 63) return -1;
        uint32_t base = !strcmp(mn, "asr") ? 0x93400000u : 0xD3400000u;
        uint32_t immr = !strcmp(mn, "lsl") ? (uint32_t)((64 - sh) & 63)
                                           : (uint32_t)sh;
        uint32_t imms = !strcmp(mn, "lsl") ? (uint32_t)(63 - sh) : 63u;
        asm_emit_u32(c, base | immr << 16 | imms << 10 | (uint32_t)rn << 5 |
                            (uint32_t)rd);
        return 0;
    }
    if (!strcmp(mn, "ubfm") || !strcmp(mn, "sbfm")) {
        if (nops != 4) return -1;
        int rd = ar(ops[0]), rn = ar(ops[1]);
        long long immr = aimm(ops[2]), imms = aimm(ops[3]);
        if (rd < 0 || rn < 0 || immr < 0 || immr > 63 || imms < 0 || imms > 63)
            return -1;
        uint32_t base = !strcmp(mn, "sbfm") ? 0x93400000u : 0xD3400000u;
        asm_emit_u32(c, base | (uint32_t)immr << 16 | (uint32_t)imms << 10 |
                            (uint32_t)rn << 5 | (uint32_t)rd);
        return 0;
    }
    if (!strcmp(mn, "ubfx") || !strcmp(mn, "sbfx")) {
        if (nops != 4) return -1;
        int rd = ar(ops[0]), rn = ar(ops[1]);
        long long lsb = aimm(ops[2]), width = aimm(ops[3]);
        if (rd < 0 || rn < 0 || lsb < 0 || width < 1 || lsb + width > 64)
            return -1;
        uint32_t base = !strcmp(mn, "sbfx") ? 0x93400000u : 0xD3400000u;
        asm_emit_u32(c, base | (uint32_t)lsb << 16 |
                            (uint32_t)(lsb + width - 1) << 10 |
                            (uint32_t)rn << 5 | (uint32_t)rd);
        return 0;
    }
    if ((!strcmp(mn, "and") || !strcmp(mn, "orr") || !strcmp(mn, "eor") ||
         !strcmp(mn, "ands")) && nops == 3 && !is_reg(ops[2])) {
        int rd = ar(ops[0]), rn = ar(ops[1]);
        if (rd < 0 || rn < 0) return -1;
        int N, immr, imms;
        if (!a64_bitmask_encode((uint64_t)aimm(ops[2]), &N, &immr, &imms))
            return -1;
        uint32_t base = !strcmp(mn, "and") ? 0x92000000u
                        : !strcmp(mn, "orr") ? 0xB2000000u
                        : !strcmp(mn, "eor") ? 0xD2000000u : 0xF2000000u;
        asm_emit_u32(c, base | (uint32_t)N << 22 | (uint32_t)immr << 16 |
                            (uint32_t)imms << 10 | (uint32_t)rn << 5 |
                            (uint32_t)rd);
        return 0;
    }
    if (!strcmp(mn, "tst") && nops == 2 && !is_reg(ops[1])) {
        int rn = ar(ops[0]);
        if (rn < 0) return -1;
        int N, immr, imms;
        if (!a64_bitmask_encode((uint64_t)aimm(ops[1]), &N, &immr, &imms))
            return -1;
        asm_emit_u32(c, 0xF2000000u | (uint32_t)N << 22 |
                            (uint32_t)immr << 16 | (uint32_t)imms << 10 |
                            (uint32_t)rn << 5 | 31u);
        return 0;
    }
    if (!strcmp(mn, "extr")) {
        if (nops != 4) return -1;
        int rd = ar(ops[0]), rn = ar(ops[1]), rm = ar(ops[2]);
        long long lsb = aimm(ops[3]);
        if (rd < 0 || rn < 0 || rm < 0 || lsb < 0 || lsb > 63) return -1;
        asm_emit_u32(c, 0x93C00000u | (uint32_t)rm << 16 |
                            (uint32_t)lsb << 10 | (uint32_t)rn << 5 |
                            (uint32_t)rd);
        return 0;
    }
    if (!strcmp(mn, "rev") || !strcmp(mn, "rev16") || !strcmp(mn, "rev32") ||
        !strcmp(mn, "clz") || !strcmp(mn, "rbit")) {
        if (nops != 2) return -1;
        int rd = ar(ops[0]), rn = ar(ops[1]);
        if (rd < 0 || rn < 0) return -1;
        uint32_t base = !strcmp(mn, "rev") ? 0xDAC00C00u
                        : !strcmp(mn, "rev16") ? 0xDAC00400u
                        : !strcmp(mn, "rev32") ? 0xDAC00800u
                        : !strcmp(mn, "clz") ? 0xDAC01000u : 0xDAC00000u;
        asm_emit_u32(c, base | (uint32_t)rn << 5 | (uint32_t)rd);
        return 0;
    }
    if (!strcmp(mn, "ccmp") || !strcmp(mn, "ccmn")) {
        if (nops != 4) return -1;
        int rn = ar(ops[0]), rm = ar(ops[1]);
        long long nzcv = aimm(ops[2]);
        int cc = cond_code(trim(ops[3]));
        if (rn < 0 || rm < 0 || cc < 0 || nzcv < 0 || nzcv > 15) return -1;
        uint32_t base = !strcmp(mn, "ccmp") ? 0xFA400000u : 0xBA400000u;
        asm_emit_u32(c, base | (uint32_t)rm << 16 | (uint32_t)cc << 12 |
                            (uint32_t)nzcv | (uint32_t)rn << 5);
        return 0;
    }
    if (!strcmp(mn, "mul") || !strcmp(mn, "sdiv") || !strcmp(mn, "udiv") ||
        !strcmp(mn, "and") || !strcmp(mn, "orr") || !strcmp(mn, "eor") ||
        !strcmp(mn, "lsl") || !strcmp(mn, "lsr") || !strcmp(mn, "asr") ||
        !strcmp(mn, "ror")) {
        if (nops != 3) return -1;
        int rd = ar(ops[0]), rn = ar(ops[1]), rm = ar(ops[2]);
        if (rd < 0 || rn < 0 || rm < 0) return -1;
        uint32_t base;
        if (!strcmp(mn, "mul")) base = 0x9B007C00u;
        else if (!strcmp(mn, "sdiv")) base = 0x9AC00C00u;
        else if (!strcmp(mn, "udiv")) base = 0x9AC00800u;
        else if (!strcmp(mn, "and")) base = 0x8A000000u;
        else if (!strcmp(mn, "orr")) base = 0xAA000000u;
        else if (!strcmp(mn, "eor")) base = 0xCA000000u;
        else if (!strcmp(mn, "lsl")) base = 0x9AC02000u;
        else if (!strcmp(mn, "lsr")) base = 0x9AC02400u;
        else if (!strcmp(mn, "asr")) base = 0x9AC02800u;
        else base = 0x9AC02C00u;
        asm_emit_u32(c, dp((int)base, rd, rn, rm));
        return 0;
    }
    if (!strcmp(mn, "madd")) {
        if (nops != 4) return -1;
        int rd = ar(ops[0]), rn = ar(ops[1]), rm = ar(ops[2]), ra = ar(ops[3]);
        if (rd < 0 || rn < 0 || rm < 0 || ra < 0) return -1;
        asm_emit_u32(c, 0x9B000000u | (uint32_t)rm << 16 | (uint32_t)ra << 10 |
                            (uint32_t)rn << 5 | (uint32_t)rd);
        return 0;
    }
    if (!strcmp(mn, "mneg")) {
        if (nops != 3) return -1;
        int rd = ar(ops[0]), rn = ar(ops[1]), rm = ar(ops[2]);
        if (rd < 0 || rn < 0 || rm < 0) return -1;
        asm_emit_u32(c, 0x9B008000u | (uint32_t)rm << 16 | 31u << 10 |
                            (uint32_t)rn << 5 | (uint32_t)rd);
        return 0;
    }
    if (!strcmp(mn, "sxtb") || !strcmp(mn, "sxth") || !strcmp(mn, "sxtw") ||
        !strcmp(mn, "uxtb") || !strcmp(mn, "uxth")) {
        if (nops != 2) return -1;
        int rd = ar(ops[0]), rn = ar(ops[1]);
        if (rd < 0 || rn < 0) return -1;
        uint32_t base = !strcmp(mn, "sxtb") ? 0x93401C00u
                        : !strcmp(mn, "sxth") ? 0x93403C00u
                        : !strcmp(mn, "sxtw") ? 0x93407C00u
                        : !strcmp(mn, "uxtb") ? 0x53001C00u : 0x53003C00u;
        asm_emit_u32(c, base | (uint32_t)rn << 5 | (uint32_t)rd);
        return 0;
    }
    if (!strcmp(mn, "msub")) {
        if (nops != 4) return -1;
        int rd = ar(ops[0]), rn = ar(ops[1]), rm = ar(ops[2]), ra = ar(ops[3]);
        if (rd < 0 || rn < 0 || rm < 0 || ra < 0) return -1;
        asm_emit_u32(c, 0x9B008000u | (uint32_t)rm << 16 | (uint32_t)ra << 10 |
                            (uint32_t)rn << 5 | (uint32_t)rd);
        return 0;
    }
    if (!strcmp(mn, "stp") || !strcmp(mn, "ldp")) {
        if (nops != 3) return -1;
        int rt = ar(ops[0]), rt2 = ar(ops[1]);
        int base;
        long long off;
        if (rt < 0 || rt2 < 0 || amem(ops[2], &base, &off) != 0) return -1;
        if (off % 8) return -1;
        long long imm7 = off / 8;
        int ld = !strcmp(mn, "ldp");
        asm_emit_u32(c, (ld ? 0xA9400000u : 0xA9000000u) |
                            ((uint32_t)imm7 & 0x7f) << 15 |
                            (uint32_t)rt2 << 10 | (uint32_t)base << 5 | (uint32_t)rt);
        return 0;
    }
    if (!strcmp(mn, "ldr") || !strcmp(mn, "str") || !strcmp(mn, "ldrb") ||
        !strcmp(mn, "strb") || !strcmp(mn, "ldrsb") || !strcmp(mn, "ldrh") ||
        !strcmp(mn, "strh") ||         !strcmp(mn, "ldrsh") || !strcmp(mn, "ldrsw") ||
        !strcmp(mn, "ldur") || !strcmp(mn, "stur") ||
        !strcmp(mn, "ldurb") || !strcmp(mn, "ldurh") ||
        !strcmp(mn, "sturb") || !strcmp(mn, "sturh")) {
        if (nops != 2) return -1;
        int rt = ar(ops[0]);
        int base;
        long long off;
        if (rt < 0 || amem(ops[1], &base, &off) != 0) return -1;
        if (!strcmp(mn, "ldur") || !strcmp(mn, "stur") ||
            !strcmp(mn, "ldurb") || !strcmp(mn, "ldurh") ||
            !strcmp(mn, "sturb") || !strcmp(mn, "sturh")) {
            if (off < -256 || off > 255) return -1;
            uint32_t baseop = !strcmp(mn, "ldur") ? 0xF8400000u
                            : !strcmp(mn, "stur") ? 0xF8000000u
                            : !strcmp(mn, "ldurb") ? 0x38400000u
                            : !strcmp(mn, "sturb") ? 0x38000000u
                            : !strcmp(mn, "ldurh") ? 0x78400000u : 0x78000000u;
            asm_emit_u32(c, baseop | ((uint32_t)off & 0x1ff) << 12 |
                                (uint32_t)base << 5 | (uint32_t)rt);
            return 0;
        }
        if (off < 0) return -1;
        uint32_t baseop;
        long long scaled = off;
        if (!strcmp(mn, "ldr")) {
            if (is_wreg(ops[0])) { baseop = 0xB9400000u; scaled = off / 4; if (off % 4) return -1; }
            else { baseop = 0xF9400000u; scaled = off / 8; if (off % 8) return -1; }
        } else if (!strcmp(mn, "str")) {
            if (is_wreg(ops[0])) { baseop = 0xB9000000u; scaled = off / 4; if (off % 4) return -1; }
            else { baseop = 0xF9000000u; scaled = off / 8; if (off % 8) return -1; }
        } else if (!strcmp(mn, "ldrb")) baseop = 0x39400000u;
        else if (!strcmp(mn, "strb")) baseop = 0x39000000u;
        else if (!strcmp(mn, "ldrsb")) baseop = 0x39800000u;
        else if (!strcmp(mn, "ldrh")) { baseop = 0x79400000u; scaled = off / 2; if (off % 2) return -1; }
        else if (!strcmp(mn, "strh")) { baseop = 0x79000000u; scaled = off / 2; if (off % 2) return -1; }
        else if (!strcmp(mn, "ldrsh")) { baseop = 0x79800000u; scaled = off / 2; if (off % 2) return -1; }
        else { baseop = 0xB9800000u; scaled = off / 4; if (off % 4) return -1; }
        if (scaled < 0 || scaled > 0xfff) return -1;
        asm_emit_u32(c, baseop | (uint32_t)scaled << 10 | (uint32_t)base << 5 |
                            (uint32_t)rt);
        return 0;
    }
    if (!strcmp(mn, "br") || !strcmp(mn, "blr")) {
        if (nops != 1) return -1;
        int rn = ar(ops[0]);
        if (rn < 0) return -1;
        asm_emit_u32(c, (!strcmp(mn, "br") ? 0xD61F0000u : 0xD63F0000u) |
                            (uint32_t)rn << 5);
        return 0;
    }
    if (!strcmp(mn, "tbz") || !strcmp(mn, "tbnz")) {
        if (nops != 3) return -1;
        int rt = ar(ops[0]);
        long long bit = aimm(ops[1]);
        if (rt < 0 || bit < 0 || bit > 63) return -1;
        uint32_t w = (!strcmp(mn, "tbz") ? 0x36000000u : 0x37000000u) |
                     (uint32_t)(bit & 31) << 19 |
                     (uint32_t)((bit >> 5) & 1) << 31 | (uint32_t)rt;
        asm_emit_u32(c, w);
        asm_fix(c, FIX_BRANCH, trim(ops[2]), 0, 4);
        return 0;
    }
    if (!strcmp(mn, "csel") || !strcmp(mn, "csinc") || !strcmp(mn, "csinv") ||
        !strcmp(mn, "csneg")) {
        if (nops != 4) return -1;
        int rd = ar(ops[0]), rn = ar(ops[1]), rm = ar(ops[2]);
        int cc = cond_code(trim(ops[3]));
        if (rd < 0 || rn < 0 || rm < 0 || cc < 0) return -1;
        uint32_t base = !strcmp(mn, "csel") ? 0x9A800000u
                        : !strcmp(mn, "csinc") ? 0x9A800400u
                        : !strcmp(mn, "csinv") ? 0xDA800000u : 0xDA800400u;
        asm_emit_u32(c, base | (uint32_t)rm << 16 | (uint32_t)cc << 12 |
                            (uint32_t)rn << 5 | (uint32_t)rd);
        return 0;
    }
    if (!strcmp(mn, "dmb") || !strcmp(mn, "dsb") || !strcmp(mn, "isb")) {
        uint32_t w = !strcmp(mn, "dmb") ? 0xD50330BFu
                     : !strcmp(mn, "dsb") ? 0xD503309Fu : 0xD50330DFu;
        asm_emit_u32(c, w);
        return 0;
    }
    if (!strcmp(mn, "brk") || !strcmp(mn, "hlt")) {
        long long v = nops ? aimm(ops[0]) : 0;
        asm_emit_u32(c, (!strcmp(mn, "brk") ? 0xD4200000u : 0xD4400000u) |
                            ((uint32_t)v & 0xffff) << 5);
        return 0;
    }
    if (!strcmp(mn, "adr")) {
        if (nops != 2) return -1;
        int rd = ar(ops[0]);
        if (rd < 0) return -1;
        asm_emit_u32(c, 0x10000000u | (uint32_t)rd);
        asm_fix(c, FIX_BRANCH, trim(ops[1]), 0, 4);
        return 0;
    }
    fprintf(stderr, "%s:%d: unknown instruction '%s'\n", c->file, c->line, mn);
    return -1;
}

/* ------------------------------------------------------------------ */
static void patch_abs(unsigned char *p, int size, int64_t v) {
    (void)size;
    uint32_t w0 = get_u32(p), w1 = get_u32(p + 4);
    w0 = (w0 & ~(0xffffu << 5)) | (((uint32_t)v & 0xffff) << 5);
    w1 = (w1 & ~(0xffffu << 5)) | ((((uint32_t)v >> 16) & 0xffff) << 5);
    put_u32(p, w0);
    put_u32(p + 4, w1);
}

static int patch_branch(unsigned char *p, int size, int64_t S, int64_t P) {
    (void)size;
    uint32_t w = get_u32(p);
    int64_t off = S - P;
    if ((w & 0x7C000000u) == 0x14000000u) {          /* B / BL, imm26 */
        if ((off & 3) || off < -(1LL << 27) || off > (1LL << 27) - 4) return 0;
        uint32_t imm26 = (uint32_t)(off >> 2) & 0x3ffffff;
        w = (w & 0xFC000000u) | imm26;
    } else if ((w & 0x7E000000u) == 0x34000000u ||  /* CBZ / CBNZ, imm19 */
               (w & 0xFF000010u) == 0x54000000u) {   /* B.cond, imm19 */
        if ((off & 3) || off < -(1LL << 20) || off > (1LL << 20) - 4) return 0;
        uint32_t imm19 = (uint32_t)(off >> 2) & 0x7ffff;
        w = (w & ~(0x7ffffu << 5)) | imm19 << 5;
    } else if ((w & 0x7E000000u) == 0x36000000u) {   /* TBZ / TBNZ, imm14 */
        if ((off & 3) || off < -(1LL << 15) || off > (1LL << 15) - 4) return 0;
        uint32_t imm14 = (uint32_t)(off >> 2) & 0x3fff;
        w = (w & ~(0x3fffu << 5)) | imm14 << 5;
    } else if ((w & 0x9F000000u) == 0x10000000u) {   /* ADR / ADRP, imm21 */
        if (off < -(1LL << 20) || off > (1LL << 20) - 1) return 0;
        uint32_t immlo = (uint32_t)(off & 3) << 29;
        uint32_t immhi = (((uint32_t)(off >> 2)) & 0x7ffff) << 5;
        w = (w & 0x1F00001Fu) | immlo | immhi;
    }
    put_u32(p, w);
    return 1;
}

/* ------------------------------------------------------------------ */
/* flags: N=8 Z=4 C=2 V=1 */
static uint64_t xr(Cpu *c, int r, int sp_is_reg) {
    if (r == 31) return sp_is_reg ? c->x[31] : 0;
    return c->x[r];
}
static void xw(Cpu *c, int r, uint64_t v, int sp_is_reg) {
    if (r == 31) { if (sp_is_reg) c->x[31] = v; return; }
    c->x[r] = v;
}
static void set_nzcv(Cpu *c, uint64_t a, uint64_t b, uint64_t r, int sub) {
    uint64_t f = 0;
    if (r >> 63) f |= 8;
    if (!r) f |= 4;
    if (sub ? (a >= b) : 0) f |= 2;
    if (((a ^ b) & (a ^ r)) >> 63) f |= 1;
    c->flags = f;
}
static int acset(Cpu *c, int cc) {
    int n = !!(c->flags & 8), z = !!(c->flags & 4), cf = !!(c->flags & 2),
        v = !!(c->flags & 1);
    switch (cc) {
    case 0: return z;
    case 1: return !z;
    case 2: return cf;
    case 3: return !cf;
    case 4: return n;
    case 5: return !n;
    case 6: return v;
    case 7: return !v;
    case 8: return cf && !z;
    case 9: return !cf || z;
    case 10: return n == v;
    case 11: return n != v;
    case 12: return !z && n == v;
    case 13: return z || n != v;
    default: return 1;
    }
}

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
        int rd = w & 31, rn = (w >> 5) & 31, rm = (w >> 16) & 31;
        if ((w & 0x7C000000u) == 0x14000000u) {
            int64_t off = sext(w & 0x3ffffffu, 26) * 4;
            if ((w & 0x80000000u) != 0) c->x[30] = pc0 + 4;
            c->pc = pc0 + (uint64_t)off;
        } else if ((w & 0x7E000000u) == 0x34000000u) {
            int64_t off = sext((w >> 5) & 0x7ffffu, 19) * 4;
            int nz = (w & 0x01000000u) != 0;
            uint64_t v = xr(c, rt_of(w), 0);
            if (getenv("MYTRACE"))
                fprintf(stderr, "[arm trace] pc=0x%" PRIx64 " cbz%s rt=%d v=%" PRIu64
                        " off=%" PRId64 "\n", pc0, nz ? "nz" : "", rt_of(w), v, off);
            if ((v != 0) == nz) c->pc = pc0 + (uint64_t)off;
        } else if ((w & 0xFF000010u) == 0x54000000u) {
            int64_t off = sext((w >> 5) & 0x7ffffu, 19) * 4;
            if (acset(c, w & 0xf)) c->pc = pc0 + (uint64_t)off;
        } else if ((w & 0xFFFFFC1Fu) == 0xD65F0000u) {
            c->pc = xr(c, (w >> 5) & 31, 0);
        } else if ((w & 0xFFE0001Fu) == 0xD4000001u) {
            int64_t r = emu_syscall(c, (int64_t)c->x[8], (int64_t)c->x[0],
                                    (int64_t)c->x[1], (int64_t)c->x[2],
                                    (int64_t)c->x[3], (int64_t)c->x[4],
                                    (int64_t)c->x[5]);
            c->x[0] = (uint64_t)r;
        } else if ((w & 0x7F800000u) == 0x52800000u ||
                   (w & 0x7F800000u) == 0x72800000u ||
                   (w & 0x7F800000u) == 0x12800000u) {
            int movk = (w & 0x20000000u) != 0;
            int movn = (w & 0x40000000u) == 0;
            int hw = (w >> 21) & 3;
            uint64_t imm = (w >> 5) & 0xffff;
            uint64_t v = xr(c, rd, 0);
            if (movk) v = (v & ~(0xffffULL << (16 * hw))) | (imm << (16 * hw));
            else {
                v = imm << (16 * hw);
                if (movn) v = ~v;
            }
            xw(c, rd, v, 0);
        } else if ((w & 0x7F800000u) == 0x11000000u ||
                   (w & 0x7F800000u) == 0x51000000u) {
            int sub = (w & 0x40000000u) != 0;
            uint64_t imm = (w >> 10) & 0xfff;
            if (w & 0x00400000u) imm <<= 12;
            uint64_t a = xr(c, rn, 1);
            uint64_t r = sub ? a - imm : a + imm;
            xw(c, rd, r, 1);
        } else if ((w & 0x7F800000u) == 0x31000000u ||
                   (w & 0x7F800000u) == 0x71000000u) {
            int sub = (w & 0x40000000u) != 0;
            uint64_t imm = (w >> 10) & 0xfff;
            if (w & 0x00400000u) imm <<= 12;
            uint64_t a = xr(c, rn, 1);
            uint64_t r = sub ? a - imm : a + imm;
            set_nzcv(c, a, imm, r, sub);
            /* With S=1, register 31 is xzr, not sp. */
            xw(c, rd, r, 0);
        } else if ((w & 0x7F200000u) == 0x2B000000u ||
                   (w & 0x7F200000u) == 0x6B000000u) {
            int sub = (w & 0x40000000u) != 0;
            uint64_t a = xr(c, rn, 0), b = xr(c, rm, 0);
            uint64_t r = sub ? a - b : a + b;
            set_nzcv(c, a, b, r, sub);
            xw(c, rd, r, 0);
        } else if ((w & 0x1F800000u) == 0x12000000u) {
            int sf = (w >> 31) & 1;
            uint64_t imm = a64_bitmask_decode((w >> 22) & 1, (w >> 16) & 63,
                                              (w >> 10) & 63);
            if (!sf) imm &= 0xffffffffULL;
            uint64_t a = xr(c, rn, 0), r = 0;
            int opc = (w >> 29) & 3;
            if (opc == 0) r = a & imm;
            else if (opc == 1) r = a | imm;
            else if (opc == 2) r = a ^ imm;
            else {
                r = a & imm;
                uint64_t nz = 0;
                if (sf ? (r >> 63) : ((r >> 31) & 1)) nz |= 8;
                if (!r) nz |= 4;
                c->flags = nz;
            }
            if (!sf) r &= 0xffffffffULL;
            xw(c, rd, r, 0);
        } else if ((w & 0x7FE00000u) == 0x13C00000u) {
            int sf = (w >> 31) & 1;
            int rm2 = (w >> 16) & 31;
            unsigned lsb = (unsigned)((w >> 10) & (sf ? 63 : 31));
            int width = sf ? 64 : 32;
            uint64_t mask = sf ? ~0ULL : 0xffffffffULL;
            uint64_t a = xr(c, rn, 0) & mask, b = xr(c, rm2, 0) & mask;
            uint64_t r = lsb ? ((a >> lsb) | (b << (width - lsb))) : a;
            xw(c, rd, r & mask, 0);
        } else if ((w & 0xFFFFFC00u) == 0xDAC00C00u ||
                   (w & 0xFFFFFC00u) == 0xDAC00400u ||
                   (w & 0xFFFFFC00u) == 0xDAC00800u ||
                   (w & 0xFFFFFC00u) == 0xDAC01000u ||
                   (w & 0xFFFFFC00u) == 0xDAC00000u) {
            uint32_t kind = w & 0xFFFFFC00u;
            uint64_t v = xr(c, rn, 0), r = 0;
            if (kind == 0xDAC00C00u) r = rev_bytes(v, 64);
            else if (kind == 0xDAC00400u) r = rev_bytes(v, 16);
            else if (kind == 0xDAC00800u) r = rev_bytes(v, 32);
            else if (kind == 0xDAC01000u)
                r = v ? (uint64_t)__builtin_clzll(v) : 64;
            else {
                for (int i = 0; i < 64; i++) r = (r << 1) | ((v >> i) & 1);
            }
            xw(c, rd, r, 0);
        } else if ((w & 0x7FE00000u) == 0x7A400000u ||
                   (w & 0x7FE00000u) == 0x3A400000u) {
            int isadd = (w & 0x7FE00000u) == 0x3A400000u;
            int cc = (w >> 12) & 15, nzcv = (int)(w & 15);
            int rm2 = (w >> 16) & 31;
            uint64_t a = xr(c, rn, 0), b = xr(c, rm2, 0);
            int take = acset(c, cc);
            uint64_t r, nz = 0;
            if (isadd) {
                r = a + b;
                if (r >> 63) nz |= 8;
                if (!r) nz |= 4;
                if (r < a) nz |= 2;
                if (((a ^ r) & (b ^ r)) >> 63) nz |= 1;
            } else {
                r = a - b;
                if (r >> 63) nz |= 8;
                if (!r) nz |= 4;
                if (a >= b) nz |= 2;
                if (((a ^ b) & (a ^ r)) >> 63) nz |= 1;
            }
            c->flags = take ? nz : (uint64_t)nzcv;
        } else if ((w & 0x7FE0FC00u) == 0x1A000000u ||
                   (w & 0x7FE0FC00u) == 0x5A000000u ||
                   (w & 0x7FE0FC00u) == 0x3A000000u ||
                   (w & 0x7FE0FC00u) == 0x7A000000u) {
            uint32_t kind = w & 0x7FE0FC00u;
            int sub = kind == 0x5A000000u || kind == 0x7A000000u;
            int setf = kind == 0x3A000000u || kind == 0x7A000000u;
            uint64_t a = xr(c, rn, 0), b = xr(c, rm, 0);
            uint64_t carry = (c->flags & 2) ? 1 : 0;
            uint64_t r;
            if (!sub) {
                unsigned __int128 s = (unsigned __int128)a + b + carry;
                r = (uint64_t)s;
                if (setf) {
                    uint64_t nz = 0;
                    if (r >> 63) nz |= 8;
                    if (!r) nz |= 4;
                    if (s >> 64) nz |= 2;
                    if (((a ^ r) & (b ^ r)) >> 63) nz |= 1;
                    c->flags = nz;
                }
            } else {
                uint64_t be = b + (carry ? 0 : 1);
                r = a - be;
                if (setf) {
                    uint64_t nz = 0;
                    if (r >> 63) nz |= 8;
                    if (!r) nz |= 4;
                    if (a >= be) nz |= 2;
                    if (((a ^ be) & (a ^ r)) >> 63) nz |= 1;
                    c->flags = nz;
                }
            }
            xw(c, rd, r, 0);
        } else if ((w & 0x7F200000u) == 0x0B000000u ||
                   (w & 0x7F200000u) == 0x4B000000u) {
            int sub = (w & 0x40000000u) != 0;
            uint64_t a = xr(c, rn, 0), b = xr(c, rm, 0);
            xw(c, rd, sub ? a - b : a + b, 0);
        } else if ((w & 0x7F000000u) == 0x0A000000u ||
                   (w & 0x7F000000u) == 0x2A000000u ||
                   (w & 0x7F000000u) == 0x4A000000u) {
            uint64_t a = xr(c, rn, 0), b = xr(c, rm, 0), r;
            int op = (w >> 29) & 3;
            if (w & 0x00200000u) b = ~b; /* ORN/BIC/EON */
            if (op == 0) r = a & b;
            else if (op == 1) r = a | b;
            else r = a ^ b;
            xw(c, rd, r, 0);
        } else if ((w & 0xFFE0FC00u) == 0x9B007C00u) {
            xw(c, rd, xr(c, rn, 0) * xr(c, rm, 0), 0);
        } else if ((w & 0xFFE08000u) == 0x9B000000u) {
            int ra = (w >> 10) & 31;
            xw(c, rd, xr(c, ra, 0) + xr(c, rn, 0) * xr(c, rm, 0), 0);
        } else if ((w & 0xFFE08000u) == 0x9B008000u) {
            int ra = (w >> 10) & 31;
            xw(c, rd, xr(c, ra, 0) - xr(c, rn, 0) * xr(c, rm, 0), 0);
        } else if ((w & 0xFFE0FC00u) == 0x9AC00C00u ||
                   (w & 0xFFE0FC00u) == 0x9AC00800u) {
            uint64_t b = xr(c, rm, 0);
            if (!b) { c->halted = 1; c->exit_code = 136; return 1; }
            if ((w & 0xFFE0FC00u) == 0x9AC00C00u)
                xw(c, rd, (uint64_t)((int64_t)xr(c, rn, 0) / (int64_t)b), 0);
            else
                xw(c, rd, xr(c, rn, 0) / b, 0);
        } else if ((w & 0xFFE0FC00u) == 0x9AC02000u ||
                   (w & 0xFFE0FC00u) == 0x9AC02400u ||
                   (w & 0xFFE0FC00u) == 0x9AC02800u ||
                   (w & 0xFFE0FC00u) == 0x9AC02C00u) {
            uint32_t kind = w & 0xFFE0FC00u;
            unsigned sh = (unsigned)(xr(c, rm, 0) & 63);
            uint64_t a = xr(c, rn, 0);
            uint64_t r;
            if (kind == 0x9AC02000u) r = a << sh;
            else if (kind == 0x9AC02400u) r = a >> sh;
            else if (kind == 0x9AC02800u) r = (uint64_t)((int64_t)a >> sh);
            else r = sh ? ((a >> sh) | (a << (64 - sh))) : a;
            xw(c, rd, r, 0);
        } else if ((w & 0xFFFFFC00u) == 0x93401C00u ||
                   (w & 0xFFFFFC00u) == 0x93403C00u ||
                   (w & 0xFFFFFC00u) == 0x93407C00u ||
                   (w & 0xFFFFFC00u) == 0x53001C00u ||
                   (w & 0xFFFFFC00u) == 0x53003C00u) {
            uint32_t kind = w & 0xFFFFFC00u;
            uint64_t a = xr(c, rn, 0), r;
            if (kind == 0x93401C00u) r = (uint64_t)(int64_t)(int8_t)a;
            else if (kind == 0x93403C00u) r = (uint64_t)(int64_t)(int16_t)a;
            else if (kind == 0x93407C00u) r = (uint64_t)(int64_t)(int32_t)a;
            else if (kind == 0x53001C00u) r = a & 0xff;
            else r = a & 0xffff;
            xw(c, rd, r, 0);
        } else if ((w & 0xFFE0FC1Fu) == 0xEB00001Fu) {
            uint64_t a = xr(c, rn, 0), b = xr(c, rm, 0);
            set_nzcv(c, a, b, a - b, 1);
        } else if ((w & 0xFFE00FE0u) == 0x9A8007E0u) {
            int invcc = (w >> 12) & 0xf;
            xw(c, rd, acset(c, invcc ^ 1) ? 1 : 0, 0);
        } else if ((w & 0xFFC00000u) == 0xA9000000u ||
                   (w & 0xFFC00000u) == 0xA9400000u) {
            int ld = (w & 0x00400000u) != 0;
            int rt = w & 31, rt2 = (w >> 10) & 31;
            int64_t off = sext((w >> 15) & 0x7f, 7) * 8;
            uint64_t addr = xr(c, rn, 1) + (uint64_t)off;
            if (ld) {
                xw(c, rt, mem_rd64(c, addr), 0);
                xw(c, rt2, mem_rd64(c, addr + 8), 0);
            } else {
                mem_wr64(c, addr, xr(c, rt, 0));
                mem_wr64(c, addr + 8, xr(c, rt2, 0));
            }
            if (c->halted) return 1;
        } else if ((w & 0xFFE00000u) == 0xF8400000u ||
                   (w & 0xFFE00000u) == 0xF8000000u ||
                   (w & 0xFFE00000u) == 0x38400000u ||
                   (w & 0xFFE00000u) == 0x38000000u ||
                   (w & 0xFFE00000u) == 0x78400000u ||
                   (w & 0xFFE00000u) == 0x78000000u) {
            uint32_t kind = w & 0xFFE00000u;
            int ld = (kind == 0xF8400000u || kind == 0x38400000u ||
                      kind == 0x78400000u);
            int64_t off = sext((w >> 12) & 0x1ff, 9);
            uint64_t addr = xr(c, rn, 1) + (uint64_t)off;
            if (kind == 0xF8400000u || kind == 0xF8000000u) {
                if (ld) xw(c, rd, mem_rd64(c, addr), 0);
                else mem_wr64(c, addr, xr(c, rt_of(w), 0));
            } else if (kind == 0x38400000u || kind == 0x38000000u) {
                if (ld) xw(c, rd, mem_rd8(c, addr), 0);
                else mem_wr8(c, addr, (uint8_t)xr(c, rt_of(w), 0));
            } else {
                if (ld) xw(c, rd, mem_rd16(c, addr), 0);
                else mem_wr16(c, addr, (uint16_t)xr(c, rt_of(w), 0));
            }
            if (c->halted) return 1;
        } else if ((w & 0xFFC00000u) == 0xB9400000u ||
                   (w & 0xFFC00000u) == 0xB9000000u) {
            int ld = (w & 0x00400000u) != 0;
            uint64_t addr = xr(c, rn, 1) + (uint64_t)((w >> 10) & 0xfff) * 4;
            if (ld) xw(c, rd, mem_rd32(c, addr), 0);
            else mem_wr32(c, addr, (uint32_t)xr(c, rt_of(w), 0));
            if (c->halted) return 1;
        } else if ((w & 0xFFC00000u) == 0xB9800000u) {
            uint64_t addr = xr(c, rn, 1) + (uint64_t)((w >> 10) & 0xfff) * 4;
            xw(c, rd, (uint64_t)(int64_t)(int32_t)mem_rd32(c, addr), 0);
            if (c->halted) return 1;
        } else if ((w & 0xFFC00000u) == 0x79400000u ||
                   (w & 0xFFC00000u) == 0x79000000u ||
                   (w & 0xFFC00000u) == 0x79800000u) {
            uint32_t kind = w & 0xFFC00000u;
            uint64_t addr = xr(c, rn, 1) + (uint64_t)((w >> 10) & 0xfff) * 2;
            if (kind == 0x79400000u) xw(c, rd, mem_rd16(c, addr), 0);
            else if (kind == 0x79000000u) mem_wr16(c, addr, (uint16_t)xr(c, rt_of(w), 0));
            else xw(c, rd, (uint64_t)(int64_t)(int16_t)mem_rd16(c, addr), 0);
            if (c->halted) return 1;
        } else if ((w & 0xFFC00000u) == 0xF9400000u ||
                   (w & 0xFFC00000u) == 0xF9000000u) {
            int ld = (w & 0x00400000u) != 0;
            uint64_t addr = xr(c, rn, 1) + (uint64_t)((w >> 10) & 0xfff) * 8;
            if (ld) xw(c, rd, mem_rd64(c, addr), 0);
            else mem_wr64(c, addr, xr(c, rt_of(w), 0));
            if (c->halted) return 1;
        } else if ((w & 0xFFC00000u) == 0x39400000u ||
                   (w & 0xFFC00000u) == 0x39000000u ||
                   (w & 0xFFC00000u) == 0x39800000u) {
            uint64_t addr = xr(c, rn, 1) + (uint64_t)((w >> 10) & 0xfff);
            uint32_t kind = w & 0xFFC00000u;
            if (kind == 0x39400000u) xw(c, rd, mem_rd8(c, addr), 0);
            else if (kind == 0x39000000u) mem_wr8(c, addr, (uint8_t)xr(c, rt_of(w), 0));
            else xw(c, rd, (uint64_t)(int64_t)(int8_t)mem_rd8(c, addr), 0);
            if (c->halted) return 1;
        } else if ((w & 0xFFFFFC1Fu) == 0xD61F0000u ||
                   (w & 0xFFFFFC1Fu) == 0xD63F0000u) {
            uint64_t t = xr(c, (w >> 5) & 31, 0);
            if ((w & 0xFFFFFC1Fu) == 0xD63F0000u) c->x[30] = pc0 + 4;
            c->pc = t;
        } else if ((w & 0x7E000000u) == 0x36000000u) {
            int64_t off = sext((w >> 5) & 0x3fffu, 14) * 4;
            int bit = (int)(((w >> 31) & 1) << 5 | ((w >> 19) & 31));
            uint64_t v = xr(c, rt_of(w), 0);
            int nz = (w & 0x01000000u) != 0;
            if (((v >> bit) & 1) == (uint64_t)nz) c->pc = pc0 + (uint64_t)off;
        } else if ((w & 0x7FE00C00u) == 0x1A800000u ||
                   (w & 0x7FE00C00u) == 0x1A800400u ||
                   (w & 0x7FE00C00u) == 0x5A800000u ||
                   (w & 0x7FE00C00u) == 0x5A800400u) {
            uint32_t kind = w & 0x7FE00C00u;
            int cc = (w >> 12) & 0xf;
            uint64_t a = xr(c, rn, 0), b = xr(c, rm, 0), r;
            if (acset(c, cc)) r = a;
            else if (kind == 0x1A800400u) r = b + 1;
            else if (kind == 0x5A800000u) r = ~b;
            else if (kind == 0x5A800400u) r = (uint64_t)(-(int64_t)b);
            else r = b;
            xw(c, rd, r, 0);
        } else if (w == 0xD50330BFu || w == 0xD503309Fu || w == 0xD50330DFu) {
            /* dmb/dsb/isb: no-op in the single-core model */
        } else if ((w & 0xFFE0001Fu) == 0xD4200000u ||
                   (w & 0xFFE0001Fu) == 0xD4400000u) {
            c->halted = 1;
            c->exit_code = ((w & 0xFFE0001Fu) == 0xD4200000u) ? 133 : 0;
        } else if ((w & 0x7F800000u) == 0x13000000u ||
                   (w & 0x7F800000u) == 0x53000000u) {
            int sbfm = (w & 0x7F800000u) == 0x13000000u;
            unsigned immr = (w >> 16) & 0x3f, imms = (w >> 10) & 0x3f;
            uint64_t a = xr(c, rn, 0), r;
            if (!sbfm) {
                if (imms == 63) r = a >> immr;
                else if (immr == 0) {
                    unsigned bits = imms + 1;
                    r = bits == 64 ? a : (a & ((1ULL << bits) - 1));
                } else if (imms < immr) {
                    unsigned sh = 63 - imms;
                    if (((64 - sh) & 63) == immr) r = a << sh;
                    else r = (a >> immr) & ((1ULL << (imms + 1)) - 1);
                } else {
                    unsigned bits = imms - immr + 1;
                    r = (a >> immr) & (bits == 64 ? ~0ULL : ((1ULL << bits) - 1));
                }
            } else {
                if (imms == 63) r = (uint64_t)((int64_t)a >> immr);
                else if (immr == 0) {
                    unsigned bits = imms + 1;
                    r = (uint64_t)sext(a & (bits == 64 ? ~0ULL : ((1ULL << bits) - 1)), bits);
                } else {
                    unsigned bits = imms - immr + 1;
                    r = (uint64_t)sext((a >> immr) &
                                           (bits == 64 ? ~0ULL : ((1ULL << bits) - 1)),
                                       bits);
                }
            }
            xw(c, rd, r, 0);
        } else if ((w & 0x9F000000u) == 0x10000000u) {
            int64_t off = ((int64_t)((w >> 29) & 3)) |
                          ((int64_t)((w >> 5) & 0x7ffff) << 2);
            off = sext((uint64_t)off, 21);
            xw(c, rd, pc0 + (uint64_t)off, 0);
        } else {
            fprintf(stderr, "[emu] aarch64: unknown instruction 0x%08x at 0x%"
                    PRIx64 "\n", w, pc0);
            c->halted = 1; c->exit_code = 125; return 1;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ */
static int disasm(const unsigned char *p, int len, char *out, size_t outsz) {
    if (len < 4) return 0;
    uint32_t w = get_u32(p);
    int rd = w & 31, rn = (w >> 5) & 31, rm = (w >> 16) & 31;
    if ((w & 0x7C000000u) == 0x14000000u) {
        snprintf(out, outsz, "%s .%+d", (w & 0x80000000u) ? "bl" : "b",
                 (int)sext(w & 0x3ffffffu, 26) * 4);
        return 4;
    }
    if ((w & 0xFFFFFC1Fu) == 0xD65F0000u) { snprintf(out, outsz, "ret"); return 4; }
    if ((w & 0xFFE0001Fu) == 0xD4000001u) { snprintf(out, outsz, "svc #0"); return 4; }
    if ((w & 0x7F800000u) == 0x52800000u) {
        snprintf(out, outsz, "movz x%d, #0x%x", rd, (w >> 5) & 0xffff);
        return 4;
    }
    if ((w & 0x7F800000u) == 0x72800000u) {
        snprintf(out, outsz, "movk x%d, #0x%x", rd, (w >> 5) & 0xffff);
        return 4;
    }
    if ((w & 0x7F800000u) == 0x11000000u || (w & 0x7F800000u) == 0x51000000u) {
        snprintf(out, outsz, "%s x%d, x%d, #%u",
                 (w & 0x40000000u) ? "sub" : "add", rd, rn, (w >> 10) & 0xfff);
        return 4;
    }
    if ((w & 0x7F200000u) == 0x0B000000u || (w & 0x7F200000u) == 0x4B000000u) {
        snprintf(out, outsz, "%s x%d, x%d, x%d",
                 (w & 0x40000000u) ? "sub" : "add", rd, rn, rm);
        return 4;
    }
    if ((w & 0x1F800000u) == 0x12000000u) {
        uint64_t imm = a64_bitmask_decode((w >> 22) & 1, (w >> 16) & 63,
                                          (w >> 10) & 63);
        static const char *n[] = {"and", "orr", "eor", "ands"};
        snprintf(out, outsz, "%s x%d, x%d, #0x%" PRIx64, n[(w >> 29) & 3], rd,
                 rn, imm);
        return 4;
    }
    if ((w & 0x7FE00000u) == 0x13C00000u) {
        snprintf(out, outsz, "extr x%d, x%d, x%d, #%u", rd, rn, rm,
                 (unsigned)((w >> 10) & 63));
        return 4;
    }
    if ((w & 0xFFFFFC00u) == 0xDAC00C00u ||
        (w & 0xFFFFFC00u) == 0xDAC00400u ||
        (w & 0xFFFFFC00u) == 0xDAC00800u ||
        (w & 0xFFFFFC00u) == 0xDAC01000u ||
        (w & 0xFFFFFC00u) == 0xDAC00000u) {
        uint32_t kind = w & 0xFFFFFC00u;
        const char *n = kind == 0xDAC00C00u ? "rev"
                        : kind == 0xDAC00400u ? "rev16"
                        : kind == 0xDAC00800u ? "rev32"
                        : kind == 0xDAC01000u ? "clz" : "rbit";
        snprintf(out, outsz, "%s x%d, x%d", n, rd, rn);
        return 4;
    }
    if ((w & 0x7FE00000u) == 0x7A400000u || (w & 0x7FE00000u) == 0x3A400000u) {
        static const char *cc[] = {"eq", "ne", "cs", "cc", "mi", "pl", "vs",
                                   "vc", "hi", "ls", "ge", "lt", "gt", "le",
                                   "al", "nv"};
        snprintf(out, outsz, "%s x%d, x%d, #%u, %s",
                 (w & 0x7FE00000u) == 0x3A400000u ? "ccmn" : "ccmp", rn, rm,
                 (unsigned)(w & 15), cc[(w >> 12) & 15]);
        return 4;
    }
    if ((w & 0xFFE00000u) == 0x38400000u ||
        (w & 0xFFE00000u) == 0x38000000u ||
        (w & 0xFFE00000u) == 0x78400000u ||
        (w & 0xFFE00000u) == 0x78000000u) {
        uint32_t kind = w & 0xFFE00000u;
        const char *n = kind == 0x38400000u ? "ldurb"
                        : kind == 0x38000000u ? "sturb"
                        : kind == 0x78400000u ? "ldurh" : "sturh";
        snprintf(out, outsz, "%s w%d, [x%d, #%d]", n, rd, rn,
                 (int)sext((w >> 12) & 0x1ff, 9));
        return 4;
    }
    if ((w & 0xFFE0FC1Fu) == 0xEB00001Fu) {
        snprintf(out, outsz, "cmp x%d, x%d", rn, rm);
        return 4;
    }
    if ((w & 0xFFC00000u) == 0xF9400000u || (w & 0xFFC00000u) == 0xF9000000u) {
        int ld = (w & 0x00400000u) != 0;
        snprintf(out, outsz, "%s x%d, [x%d, #%u]", ld ? "ldr" : "str", rd, rn,
                 ((w >> 10) & 0xfff) * 8);
        return 4;
    }
    if ((w & 0xFFC00000u) == 0xA9000000u || (w & 0xFFC00000u) == 0xA9400000u) {
        int ld = (w & 0x00400000u) != 0;
        snprintf(out, outsz, "%s x%d, x%d, [x%d]", ld ? "ldp" : "stp", w & 31,
                 (w >> 10) & 31, rn);
        return 4;
    }
    snprintf(out, outsz, ".word 0x%08x", w);
    return 4;
}

const Target tgt_aarch64 = {
    .id = ARCH_AARCH64,
    .name = "aarch64",
    .triple = "aarch64-linux-myos",
    .emach = 183,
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
    .local_base = 8,
    .encode = enc,
    .patch_abs = patch_abs,
    .patch_branch = patch_branch,
    .run = emu,
    .disasm = disasm,
};
