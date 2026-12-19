/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * x86_64.c - x86-64 back end (teaching subset).
 *
 * The subset is deliberately orthogonal: 64-bit general registers,
 * push/pop for the evaluation stack, 64-bit immediates, a small set of
 * ALU operations, byte loads/stores, near branches and Linux syscalls.
 * All branch instructions use rel32 so instruction lengths are fixed and
 * a single assembler pass is sufficient.
 */
#include "emu.h"

/* ------------------------------------------------------------------ */
/* helpers                                                             */
/* ------------------------------------------------------------------ */
static int reg_num(const char *s, int *is8) {
    static const char *r64[16] = {"rax", "rcx", "rdx", "rbx", "rsp", "rbp",
                                  "rsi", "rdi", "r8",  "r9",  "r10", "r11",
                                  "r12", "r13", "r14", "r15"};
    static const char *r8n[16] = {"al",  "cl",  "dl",  "bl",  "spl", "bpl",
                                  "sil", "dil", "r8b", "r9b", "r10b", "r11b",
                                  "r12b", "r13b", "r14b", "r15b"};
    for (int i = 0; i < 16; i++)
        if (strcmp(s, r64[i]) == 0) { *is8 = 0; return i; }
    for (int i = 0; i < 16; i++)
        if (strcmp(s, r8n[i]) == 0) { *is8 = 1; return i; }
    return -1;
}

typedef struct {
    int kind; /* 0 = none, 1 = reg, 2 = imm, 3 = sym, 4 = mem */
    int reg;
    int is8;
    long long imm;
    char sym[128];
    int base;    /* mem base register */
    long long disp;
    int size;    /* 0 default 64, 1 byte */
} XOp;

static void copy_trim(char *dst, size_t n, const char *src) {
    char tmp[256];
    snprintf(tmp, sizeof tmp, "%s", src);
    snprintf(dst, n, "%s", trim(tmp));
}

static int parse_operand(const char *src, XOp *o) {
    char s[256];
    memset(o, 0, sizeof *o);
    copy_trim(s, sizeof s, src);
    char *p = s;
    if (starts_with(p, "byte ")) { o->size = 1; p += 5; p = skip_ws(p); }
    else if (starts_with(p, "word ")) { o->size = 2; p += 5; p = skip_ws(p); }
    else if (starts_with(p, "dword ")) { o->size = 4; p += 6; p = skip_ws(p); }
    if (*p == '[') {
        p++;
        char *end = strchr(p, ']');
        if (!end) return -1;
        *end = 0;
        char *q = trim(p);
        char *plus = NULL;
        for (char *x = q; *x; x++)
            if (*x == '+' || *x == '-') { plus = x; break; }
        char base[32] = "";
        long long disp = 0;
        if (plus) {
            size_t n = (size_t)(plus - q);
            if (n >= sizeof base) return -1;
            memcpy(base, q, n);
            base[n] = 0;
            disp = strtoll(plus, NULL, 0);
        } else {
            snprintf(base, sizeof base, "%s", q);
        }
        int is8 = 0;
        int b = reg_num(trim(base), &is8);
        if (b < 0) return -1;
        o->kind = 4;
        o->base = b;
        o->disp = disp;
        return 0;
    }
    int is8 = 0;
    int r = reg_num(p, &is8);
    if (r >= 0) {
        o->kind = 1;
        o->reg = r;
        o->is8 = is8;
        return 0;
    }
    long long v;
    if (parse_ll(p, &v)) {
        o->kind = 2;
        o->imm = v;
        return 0;
    }
    if (starts_with(p, "offset ")) { p += 7; p = skip_ws(p); }
    if (*p) {
        o->kind = 3;
        snprintf(o->sym, sizeof o->sym, "%.*s", (int)sizeof o->sym - 1, p);
        return 0;
    }
    return -1;
}

static void emit8(AsmCtx *c, unsigned v) {
    unsigned char b = (unsigned char)v;
    asm_emit(c, &b, 1);
}
static void emit32(AsmCtx *c, uint32_t v) {
    unsigned char b[4];
    put_u32(b, v);
    asm_emit(c, b, 4);
}
static void emit_rex(AsmCtx *c, int w, int r, int b) {
    unsigned char v = (unsigned char)(0x40 | (w ? 8 : 0) | (r ? 4 : 0) | (b ? 1 : 0));
    if (v != 0x40) emit8(c, v);
}
static void emit_modrm_reg(AsmCtx *c, int reg, int rm) {
    emit8(c, (unsigned)(0xC0 | ((reg & 7) << 3) | (rm & 7)));
}

/* Emit a memory address operand.  Returns 1 if a REX.B byte is needed. */
static int emit_mem(AsmCtx *c, int base, long long disp, int regfield) {
    int rm = base & 7;
    int need_sib = (rm == 4);
    int mod;
    if (disp == 0 && rm != 5) mod = 0;
    else if (disp >= -128 && disp <= 127) mod = 1;
    else mod = 2;
    emit8(c, (unsigned)((mod << 6) | ((regfield & 7) << 3) | rm));
    if (need_sib) emit8(c, 0x24); /* scale=0 index=none base=rsp */
    if (mod == 1) emit8(c, (unsigned)(disp & 0xff));
    else if (mod == 2) emit32(c, (uint32_t)disp);
    return base >= 8;
}

static void emit_mem_rex(AsmCtx *c, int w, int reg, int base, int opcode,
                         long long disp) {
    int rbit = reg >= 8;
    int bbit = base >= 8;
    emit_rex(c, w, rbit, bbit);
    emit8(c, (unsigned)opcode);
    emit_mem(c, base, disp, reg);
}

static int cc_code(const char *mn, int *is_jcc) {
    struct { const char *n; int c; } t[] = {
        {"o", 0}, {"no", 1}, {"b", 2}, {"c", 2}, {"ae", 3}, {"nc", 3},
        {"e", 4}, {"z", 4}, {"ne", 5}, {"nz", 5}, {"be", 6}, {"a", 7},
        {"s", 8}, {"ns", 9}, {"l", 12}, {"ge", 13}, {"le", 14}, {"g", 15},
    };
    for (size_t i = 0; i < sizeof t / sizeof t[0]; i++)
        if (strcmp(mn, t[i].n) == 0) { *is_jcc = 1; return t[i].c; }
    return -1;
}

static void emit_abs_mov(AsmCtx *c, int reg, const char *sym) {
    emit_rex(c, 1, 0, reg >= 8);
    emit8(c, (unsigned)(0xB8 + (reg & 7)));
    for (int i = 0; i < 8; i++) emit8(c, 0);
    asm_fix(c, FIX_ABS_INSN, sym, 0, 10);
}

/* ------------------------------------------------------------------ */
/* assembler encoder                                                   */
/* ------------------------------------------------------------------ */
static int enc(AsmCtx *c, const char *mn, char ops[][128], int nops) {
    XOp a[4];
    memset(a, 0, sizeof a);
    for (int i = 0; i < nops; i++)
        if (parse_operand(ops[i], &a[i]) != 0) {
            fprintf(stderr, "%s:%d: bad x86 operand '%s'\n", c->file, c->line, ops[i]);
            return -1;
        }

    int is8 = 0;
    (void)is8;
    if (!strcmp(mn, "push") || !strcmp(mn, "pop")) {
        if (nops != 1) return -1;
        if (!strcmp(mn, "push") && a[0].kind == 2) {
            long long v = a[0].imm;
            if (v >= -128 && v <= 127) {
                emit8(c, 0x6A);
                emit8(c, (unsigned)(v & 0xff));
            } else {
                emit8(c, 0x68);
                emit32(c, (uint32_t)v);
            }
            return 0;
        }
        if (a[0].kind != 1) return -1;
        emit_rex(c, 0, 0, a[0].reg >= 8);
        emit8(c, (unsigned)((!strcmp(mn, "push") ? 0x50 : 0x58) + (a[0].reg & 7)));
        return 0;
    }
    if (!strcmp(mn, "ret")) { emit8(c, 0xC3); return 0; }
    if (!strcmp(mn, "leave")) { emit8(c, 0xC9); return 0; }
    if (!strcmp(mn, "nop")) { emit8(c, 0x90); return 0; }
    if (!strcmp(mn, "syscall")) {
        emit8(c, 0x0F);
        emit8(c, 0x05);
        return 0;
    }
    if (!strcmp(mn, "cqo")) {
        emit8(c, 0x48);
        emit8(c, 0x99);
        return 0;
    }
    if (!strcmp(mn, "int3")) { emit8(c, 0xCC); return 0; }
    if (!strcmp(mn, "hlt")) { emit8(c, 0xF4); return 0; }
    if (!strcmp(mn, "clc")) { emit8(c, 0xF8); return 0; }
    if (!strcmp(mn, "stc")) { emit8(c, 0xF9); return 0; }
    if (!strcmp(mn, "cmc")) { emit8(c, 0xF5); return 0; }
    if (!strcmp(mn, "bswap")) {
        if (nops != 1 || a[0].kind != 1) return -1;
        emit_rex(c, 1, 0, a[0].reg >= 8);
        emit8(c, 0x0F);
        emit8(c, (unsigned)(0xC8 + (a[0].reg & 7)));
        return 0;
    }
    if (!strcmp(mn, "inc") || !strcmp(mn, "dec")) {
        if (nops != 1 || a[0].kind != 1) return -1;
        emit_rex(c, 1, 0, a[0].reg >= 8);
        emit8(c, 0xFF);
        emit_modrm_reg(c, !strcmp(mn, "inc") ? 0 : 1, a[0].reg);
        return 0;
    }
    if (!strcmp(mn, "imul") && nops == 3 && a[0].kind == 1 &&
        a[2].kind == 2) {
        int rd = a[0].reg;
        int src8 = a[1].kind == 1 ? a[1].reg >= 8 : a[1].base >= 8;
        int use8 = a[2].imm >= -128 && a[2].imm <= 127;
        emit_rex(c, 1, rd >= 8, src8);
        emit8(c, use8 ? 0x6B : 0x69);
        if (a[1].kind == 1) emit_modrm_reg(c, rd, a[1].reg);
        else emit_mem(c, a[1].base, a[1].disp, rd);
        if (use8) emit8(c, (unsigned)(a[2].imm & 0xff));
        else emit32(c, (uint32_t)a[2].imm);
        return 0;
    }
    if ((!strcmp(mn, "shld") || !strcmp(mn, "shrd")) && nops == 3 &&
        a[1].kind == 1 && a[2].kind == 2) {
        int src = a[1].reg;
        int dst8 = a[0].kind == 1 ? a[0].reg >= 8 : a[0].base >= 8;
        emit_rex(c, 1, src >= 8, dst8);
        emit8(c, 0x0F);
        emit8(c, !strcmp(mn, "shld") ? 0xA4 : 0xAC);
        if (a[0].kind == 1) emit_modrm_reg(c, src, a[0].reg);
        else emit_mem(c, a[0].base, a[0].disp, src);
        emit8(c, (unsigned)(a[2].imm & 0xff));
        return 0;
    }
    if (!strcmp(mn, "bt") || !strcmp(mn, "bts") || !strcmp(mn, "btr") ||
        !strcmp(mn, "btc")) {
        if (nops != 2) return -1;
        int sub = !strcmp(mn, "bt") ? 4 : !strcmp(mn, "bts") ? 5
                  : !strcmp(mn, "btr") ? 6 : 7;
        int dst8 = a[0].kind == 1 ? a[0].reg >= 8 : a[0].base >= 8;
        if (a[1].kind == 2) {
            emit_rex(c, 1, 0, dst8);
            emit8(c, 0x0F);
            emit8(c, 0xBA);
            if (a[0].kind == 1) emit_modrm_reg(c, sub, a[0].reg);
            else emit_mem(c, a[0].base, a[0].disp, sub);
            emit8(c, (unsigned)(a[1].imm & 0xff));
            return 0;
        }
        if (a[1].kind == 1) {
            static const int op[] = {0xA3, 0xAB, 0xB3, 0xBB};
            emit_rex(c, 1, a[1].reg >= 8, dst8);
            emit8(c, 0x0F);
            emit8(c, (unsigned)op[sub - 4]);
            if (a[0].kind == 1) emit_modrm_reg(c, a[1].reg, a[0].reg);
            else emit_mem(c, a[0].base, a[0].disp, a[1].reg);
            return 0;
        }
        return -1;
    }
    if (!strcmp(mn, "xadd") || !strcmp(mn, "cmpxchg")) {
        if (nops != 2 || a[1].kind != 1) return -1;
        int dst8 = a[0].kind == 1 ? a[0].reg >= 8 : a[0].base >= 8;
        emit_rex(c, 1, a[1].reg >= 8, dst8);
        emit8(c, 0x0F);
        emit8(c, !strcmp(mn, "xadd") ? 0xC1 : 0xB1);
        if (a[0].kind == 1) emit_modrm_reg(c, a[1].reg, a[0].reg);
        else emit_mem(c, a[0].base, a[0].disp, a[1].reg);
        return 0;
    }
    if (!strcmp(mn, "mul") || !strcmp(mn, "div") || !strcmp(mn, "idiv") ||
        !strcmp(mn, "imul")) {
        if (nops == 1 && a[0].kind == 1) {
            int sub = !strcmp(mn, "mul") ? 4 : !strcmp(mn, "div") ? 6
                      : !strcmp(mn, "idiv") ? 7 : 5;
            emit_rex(c, 1, 0, a[0].reg >= 8);
            emit8(c, 0xF7);
            emit_modrm_reg(c, sub, a[0].reg);
            return 0;
        }
        if (strcmp(mn, "imul") || nops != 2) return -1;
    }
    if (!strcmp(mn, "call")) {
        if (nops != 1) return -1;
        if (a[0].kind == 1) { /* indirect call r/m64: FF /2 */
            emit_rex(c, 0, 0, a[0].reg >= 8);
            emit8(c, 0xFF);
            emit_modrm_reg(c, 2, a[0].reg);
            return 0;
        }
        emit8(c, 0xE8);
        emit32(c, 0);
        asm_fix(c, FIX_BRANCH, a[0].sym, 0, 5);
        return 0;
    }
    if (!strcmp(mn, "jmp")) {
        if (nops != 1) return -1;
        emit8(c, 0xE9);
        emit32(c, 0);
        asm_fix(c, FIX_BRANCH, a[0].sym, 0, 5);
        return 0;
    }
    {
        int isj = 0;
        const char *suffix = NULL;
        if (starts_with(mn, "j") && mn[1]) suffix = mn + 1;
        if (suffix) {
            int cc = cc_code(suffix, &isj);
            if (cc >= 0 && isj) {
                emit8(c, 0x0F);
                emit8(c, (unsigned)(0x80 + cc));
                emit32(c, 0);
                asm_fix(c, FIX_BRANCH, a[0].sym, 0, 6);
                return 0;
            }
        }
    }
    if (starts_with(mn, "set")) {
        int isj = 0;
        int cc = cc_code(mn + 3, &isj);
        if (cc < 0) return -1;
        if (nops != 1 || a[0].kind != 1 || !a[0].is8) return -1;
        if (a[0].reg >= 8) emit_rex(c, 0, 0, 1);
        emit8(c, 0x0F);
        emit8(c, (unsigned)(0x90 + cc));
        emit_modrm_reg(c, 0, a[0].reg & 7);
        return 0;
    }

    if (!strcmp(mn, "mov")) {
        if (nops != 2) return -1;
        if (a[0].kind == 1 && a[1].kind == 1) {
            emit_rex(c, 1, a[1].reg >= 8, a[0].reg >= 8);
            emit8(c, 0x89);
            emit_modrm_reg(c, a[1].reg, a[0].reg);
            return 0;
        }
        if (a[0].kind == 1 && a[1].kind == 2) {
            emit_rex(c, 1, 0, a[0].reg >= 8);
            emit8(c, (unsigned)(0xB8 + (a[0].reg & 7)));
            uint64_t v = (uint64_t)a[1].imm;
            unsigned char b[8];
            put_u64(b, v);
            asm_emit(c, b, 8);
            return 0;
        }
        if (a[0].kind == 1 && a[1].kind == 3) {
            emit_abs_mov(c, a[0].reg, a[1].sym);
            return 0;
        }
        if (a[0].kind == 1 && a[1].kind == 4) {
            if (a[0].size == 1) return -1;
            emit_mem_rex(c, 1, a[0].reg, a[1].base, 0x8B, a[1].disp);
            return 0;
        }
        if (a[0].kind == 4 && a[1].kind == 2) {
            /* mov qword [mem], imm32 (sign-extended by the CPU) */
            emit_rex(c, 1, 0, a[0].base >= 8);
            emit8(c, 0xC7);
            emit_mem(c, a[0].base, a[0].disp, 0);
            emit32(c, (uint32_t)a[1].imm);
            return 0;
        }
        if (a[0].kind == 4 && a[1].kind == 1) {
            if (a[1].is8) {
                /* mov byte [mem], r8 */
                emit_rex(c, 0, a[1].reg >= 8, a[0].base >= 8);
                emit8(c, 0x88);
                emit_mem(c, a[0].base, a[0].disp, a[1].reg);
                return 0;
            }
            emit_mem_rex(c, 1, a[1].reg, a[0].base, 0x89, a[0].disp);
            return 0;
        }
        return -1;
    }
    if (!strcmp(mn, "movsxd")) {
        if (nops != 2 || a[0].kind != 1 || a[1].kind != 4) return -1;
        emit_mem_rex(c, 1, a[0].reg, a[1].base, 0x63, a[1].disp);
        return 0;
    }
    if (!strcmp(mn, "movsx") || !strcmp(mn, "movzx")) {
        if (nops != 2) return -1;
        int sx = !strcmp(mn, "movsx");
        if (a[0].kind == 1 && a[1].kind == 4) {
            int word = a[1].size == 2;
            emit_rex(c, 1, a[0].reg >= 8, a[1].base >= 8);
            emit8(c, 0x0F);
            emit8(c, (unsigned)(sx ? (word ? 0xBF : 0xBE) : (word ? 0xB7 : 0xB6)));
            emit_mem(c, a[1].base, a[1].disp, a[0].reg);
            return 0;
        }
        if (a[0].kind == 1 && a[1].kind == 1 && a[1].is8) {
            emit_rex(c, 1, a[0].reg >= 8, a[1].reg >= 8);
            emit8(c, 0x0F);
            emit8(c, (unsigned)(sx ? 0xBE : 0xB6));
            emit_modrm_reg(c, a[0].reg, a[1].reg);
            return 0;
        }
        return -1;
    }
    if (!strcmp(mn, "lea")) {
        if (nops != 2 || a[0].kind != 1 || a[1].kind != 4) return -1;
        emit_mem_rex(c, 1, a[0].reg, a[1].base, 0x8D, a[1].disp);
        return 0;
    }
    if (!strcmp(mn, "xchg")) {
        if (nops != 2 || a[0].kind != 1 || a[1].kind != 1) return -1;
        emit_rex(c, 1, a[1].reg >= 8, a[0].reg >= 8);
        emit8(c, 0x87);
        emit_modrm_reg(c, a[1].reg, a[0].reg);
        return 0;
    }
    if (!strcmp(mn, "bsf") || !strcmp(mn, "bsr")) {
        if (nops != 2 || a[0].kind != 1 || a[1].kind != 1) return -1;
        emit_rex(c, 1, a[0].reg >= 8, a[1].reg >= 8);
        emit8(c, 0x0F);
        emit8(c, (unsigned)(!strcmp(mn, "bsf") ? 0xBC : 0xBD));
        emit_modrm_reg(c, a[0].reg, a[1].reg);
        return 0;
    }
    if (starts_with(mn, "cmov")) {
        int isj = 0;
        int cc = cc_code(mn + 4, &isj);
        if (cc < 0 || nops != 2 || a[0].kind != 1 || a[1].kind != 1) return -1;
        emit_rex(c, 1, a[0].reg >= 8, a[1].reg >= 8);
        emit8(c, 0x0F);
        emit8(c, (unsigned)(0x40 + cc));
        emit_modrm_reg(c, a[0].reg, a[1].reg);
        return 0;
    }
    if (!strcmp(mn, "imul")) {
        if (nops != 2 || a[0].kind != 1 || a[1].kind != 1) return -1;
        emit_rex(c, 1, a[0].reg >= 8, a[1].reg >= 8);
        emit8(c, 0x0F);
        emit8(c, 0xAF);
        emit_modrm_reg(c, a[0].reg, a[1].reg);
        return 0;
    }
    if (!strcmp(mn, "idiv")) {
        if (nops != 1 || a[0].kind != 1) return -1;
        emit_rex(c, 1, 0, a[0].reg >= 8);
        emit8(c, 0xF7);
        emit_modrm_reg(c, 7, a[0].reg);
        return 0;
    }
    if (!strcmp(mn, "neg") || !strcmp(mn, "not")) {
        if (nops != 1 || a[0].kind != 1) return -1;
        emit_rex(c, 1, 0, a[0].reg >= 8);
        emit8(c, 0xF7);
        emit_modrm_reg(c, !strcmp(mn, "neg") ? 3 : 2, a[0].reg);
        return 0;
    }
    if (!strcmp(mn, "shl") || !strcmp(mn, "shr") || !strcmp(mn, "sar") ||
        !strcmp(mn, "rol") || !strcmp(mn, "ror") || !strcmp(mn, "rcl") ||
        !strcmp(mn, "rcr")) {
        if (nops != 2 || a[0].kind != 1) return -1;
        int sub = !strcmp(mn, "shl") ? 4 : !strcmp(mn, "shr") ? 5
                  : !strcmp(mn, "sar") ? 7 : !strcmp(mn, "rol") ? 0
                  : !strcmp(mn, "ror") ? 1 : !strcmp(mn, "rcl") ? 2 : 3;
        if (a[1].kind == 1 && a[1].reg == 1) {
            emit_rex(c, 1, 0, a[0].reg >= 8);
            emit8(c, 0xD3);
            emit_modrm_reg(c, sub, a[0].reg);
            return 0;
        }
        if (a[1].kind == 2) {
            emit_rex(c, 1, 0, a[0].reg >= 8);
            emit8(c, (a[1].imm & 0xff) == 1 ? 0xD1 : 0xC1);
            emit_modrm_reg(c, sub, a[0].reg);
            if ((a[1].imm & 0xff) != 1) emit8(c, (unsigned)(a[1].imm & 0xff));
            return 0;
        }
        return -1;
    }
    if (!strcmp(mn, "test")) {
        if (nops != 2 || a[0].kind != 1) return -1;
        if (a[1].kind == 1) {
            emit_rex(c, 1, a[1].reg >= 8, a[0].reg >= 8);
            emit8(c, 0x85);
            emit_modrm_reg(c, a[1].reg, a[0].reg);
            return 0;
        }
        if (a[1].kind == 2) {
            emit_rex(c, 1, 0, a[0].reg >= 8);
            emit8(c, 0xF7);
            emit_modrm_reg(c, 0, a[0].reg);
            emit32(c, (uint32_t)a[1].imm);
            return 0;
        }
        return -1;
    }
    {
        static const struct { const char *n; int op_rr, op_rm; } alu[] = {
            {"add", 0x01, 0x03}, {"or", 0x09, 0x0B}, {"adc", 0x11, 0x13},
            {"sbb", 0x19, 0x1B}, {"and", 0x21, 0x23}, {"sub", 0x29, 0x2B},
            {"xor", 0x31, 0x33}, {"cmp", 0x39, 0x3B},
        };
        for (size_t i = 0; i < sizeof alu / sizeof alu[0]; i++) {
            if (strcmp(mn, alu[i].n) != 0) continue;
            if (nops != 2) return -1;
            if (a[0].kind == 1 && a[1].kind == 1) {
                emit_rex(c, 1, a[1].reg >= 8, a[0].reg >= 8);
                emit8(c, (unsigned)alu[i].op_rr);
                emit_modrm_reg(c, a[1].reg, a[0].reg);
                return 0;
            }
            if (a[0].kind == 1 && a[1].kind == 4) {
                emit_mem_rex(c, 1, a[0].reg, a[1].base, alu[i].op_rm, a[1].disp);
                return 0;
            }
            if (a[0].kind == 1 && a[1].kind == 2) {
                int sub = strcmp(mn, "add") == 0 ? 0 : strcmp(mn, "or") == 0 ? 1
                          : strcmp(mn, "and") == 0 ? 4 : strcmp(mn, "sub") == 0 ? 5
                          : strcmp(mn, "xor") == 0 ? 6 : 7;
                emit_rex(c, 1, 0, a[0].reg >= 8);
                emit8(c, 0x81);
                emit_modrm_reg(c, sub, a[0].reg);
                emit32(c, (uint32_t)a[1].imm);
                return 0;
            }
            return -1;
        }
    }
    fprintf(stderr, "%s:%d: unknown x86-64 instruction '%s'\n", c->file, c->line,
            mn);
    return -1;
}

/* ------------------------------------------------------------------ */
/* relocation patches                                                  */
/* ------------------------------------------------------------------ */
static void patch_abs(unsigned char *p, int size, int64_t value) {
    (void)size;
    put_u64(p + 2, (uint64_t)value);
}

static int patch_branch(unsigned char *p, int size, int64_t S, int64_t P) {
    (void)size;
    if (p[0] == 0xE8 || p[0] == 0xE9) {
        int64_t d = S - (P + 5);
        if (d < -2147483648LL || d > 2147483647LL) return 0;
        put_u32(p + 1, (uint32_t)d);
    } else if (p[0] == 0x0F && (p[1] & 0xF0) == 0x80) {
        int64_t d = S - (P + 6);
        if (d < -2147483648LL || d > 2147483647LL) return 0;
        put_u32(p + 2, (uint32_t)d);
    } else if (p[0] == 0xEB) {
        int64_t d = S - (P + 2);
        if (d < -128 || d > 127) return 0;
        p[1] = (unsigned char)d;
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* emulator                                                            */
/* ------------------------------------------------------------------ */
#define CF (1u << 0)
#define PF (1u << 2)
#define AF (1u << 4)
#define ZF (1u << 6)
#define SF (1u << 7)
#define OF (1u << 11)

static void set_szp(Cpu *c, uint64_t r, int width) {
    uint64_t sign = 1ULL << (width - 1);
    uint64_t mask = width == 64 ? ~0ULL : ((1ULL << width) - 1);
    r &= mask;
    c->flags &= ~(ZF | SF | PF);
    if (r == 0) c->flags |= ZF;
    if (r & sign) c->flags |= SF;
    unsigned char b = (unsigned char)r;
    b ^= b >> 4;
    b ^= b >> 2;
    b ^= b >> 1;
    if (!(b & 1)) c->flags |= PF;
}

/* Rotate through carry (RCL/RCR); returns the rotated value. */
static uint64_t rot_carry(Cpu *c, uint64_t v, unsigned cnt, int right) {
    uint64_t cf = (c->flags & CF) ? 1 : 0;
    for (unsigned i = 0; i < cnt; i++) {
        uint64_t nc;
        if (right) {
            nc = v & 1;
            v = (v >> 1) | (cf << 63);
        } else {
            nc = v >> 63;
            v = (v << 1) | cf;
        }
        cf = nc;
    }
    c->flags = (c->flags & ~CF) | (cf ? CF : 0);
    return v;
}

static void flags_sub(Cpu *c, uint64_t a, uint64_t b, int width) {
    uint64_t mask = width == 64 ? ~0ULL : ((1ULL << width) - 1);
    uint64_t r = (a - b) & mask;
    c->flags &= ~(CF | OF | AF);
    if (a < b) c->flags |= CF; /* for the masked widths this is exact */
    uint64_t sign = 1ULL << (width - 1);
    if (((a ^ b) & (a ^ r)) & sign) c->flags |= OF;
    if ((a ^ b ^ r) & 0x10) c->flags |= AF;
    set_szp(c, r, width);
}

static uint64_t add_with_flags(Cpu *c, uint64_t a, uint64_t b, int cin,
                              uint64_t *out) {
    uint64_t cf = (uint64_t)cin;
    unsigned __int128 s = (unsigned __int128)a + b + cf;
    uint64_t r = (uint64_t)s;
    c->flags &= ~(CF | OF | AF);
    if (s >> 64) c->flags |= CF;
    uint64_t be = b + cf;
    if (((a ^ r) & (be ^ r)) >> 63) c->flags |= OF;
    set_szp(c, r, 64);
    *out = r;
    return cf;
}
static void sub_with_flags(Cpu *c, uint64_t a, uint64_t b, int bin,
                           uint64_t *out) {
    uint64_t cf = (uint64_t)bin;
    uint64_t be = b + cf;
    uint64_t r = a - be;
    c->flags &= ~(CF | OF | AF);
    if (a < be) c->flags |= CF;
    if (((a ^ be) & (a ^ r)) >> 63) c->flags |= OF;
    set_szp(c, r, 64);
    *out = r;
}

static int cond_true(Cpu *c, int cc) {
    int zf = !!(c->flags & ZF), sf = !!(c->flags & SF), of = !!(c->flags & OF);
    int cf = !!(c->flags & CF);
    switch (cc) {
    case 0: return of;
    case 1: return !of;
    case 2: return cf;
    case 3: return !cf;
    case 4: return zf;
    case 5: return !zf;
    case 6: return cf || zf;
    case 7: return !cf && !zf;
    case 8: return sf;
    case 9: return !sf;
    case 12: return sf != of;
    case 13: return sf == of;
    case 14: return zf || sf != of;
    case 15: return !zf && sf == of;
    default: return 0;
    }
}

static int x86_run(Cpu *c) {
    while (!c->halted) {
        if (++c->steps > 50000000LL) {
            fprintf(stderr, "[emu] instruction limit reached\n");
            c->halted = 1;
            c->exit_code = 124;
            return 1;
        }
        uint64_t pc0 = c->pc;
        unsigned char b0 = mem_rd8(c, c->pc);
        if (c->halted) return 1;
        c->pc++;
        int rex = 0, rex_w = 0, rex_r = 0, rex_b = 0;
        while (b0 >= 0x40 && b0 <= 0x4F) {
            rex = 1;
            rex_w = (b0 >> 3) & 1;
            rex_r = (b0 >> 2) & 1;
            rex_b = b0 & 1;
            b0 = mem_rd8(c, c->pc++);
        }
        (void)rex;
        unsigned reg = 0, rm = 0;
        int mod = 0, is_reg = 0;
        uint64_t ea = 0;
        uint64_t regval = 0;
        unsigned char modrm = 0;

#define DECODE_MODRM()                                                          \
    do {                                                                        \
        modrm = mem_rd8(c, c->pc++);                                            \
        mod = (modrm >> 6) & 3;                                                 \
        reg = (((modrm >> 3) & 7) | (rex_r ? 8u : 0u));                         \
        rm = ((modrm & 7) | (rex_b ? 8u : 0u));                                 \
        if (mod == 3) {                                                         \
            is_reg = 1;                                                         \
            regval = c->x[rm & 15];                                             \
        } else {                                                                \
            is_reg = 0;                                                         \
            ea = c->x[(modrm & 7) | (rex_b ? 8 : 0)];                           \
            if ((modrm & 7) == 4) {                                             \
                unsigned char sib = mem_rd8(c, c->pc++);                        \
                ea = c->x[(sib & 7) | (rex_b ? 8 : 0)];                         \
            } else if ((modrm & 7) == 5 && mod == 0) {                          \
                ea = c->pc + 4 + (int64_t)(int32_t)mem_rd32(c, c->pc);          \
                c->pc += 4;                                                     \
            }                                                                   \
            if (mod == 1) ea += (int8_t)mem_rd8(c, c->pc++);                    \
            else if (mod == 2) {                                                \
                ea += (int32_t)mem_rd32(c, c->pc);                              \
                c->pc += 4;                                                     \
            }                                                                   \
        }                                                                       \
    } while (0)

        /* The code generator never uses a SIB index register. */

        if (b0 == 0x6A || b0 == 0x68) {
            int64_t v;
            if (b0 == 0x6A) { v = (int8_t)mem_rd8(c, c->pc); c->pc += 1; }
            else { v = (int32_t)mem_rd32(c, c->pc); c->pc += 4; }
            c->x[4] -= 8;
            mem_wr64(c, c->x[4], (uint64_t)v);
        } else if (b0 >= 0x50 && b0 <= 0x57) {
            uint64_t r = c->x[(b0 - 0x50) | (rex_b ? 8 : 0)];
            c->x[4] -= 8;
            mem_wr64(c, c->x[4], r);
        } else if (b0 >= 0x58 && b0 <= 0x5F) {
            uint64_t v = mem_rd64(c, c->x[4]);
            c->x[4] += 8;
            c->x[(b0 - 0x58) | (rex_b ? 8 : 0)] = v;
        } else if (b0 == 0x69 || b0 == 0x6B) {
            DECODE_MODRM();
            int64_t imm;
            if (b0 == 0x6B) { imm = (int8_t)mem_rd8(c, c->pc); c->pc += 1; }
            else { imm = (int32_t)mem_rd32(c, c->pc); c->pc += 4; }
            uint64_t v = is_reg ? regval : mem_rd64(c, ea);
            c->x[reg & 15] = v * (uint64_t)imm;
            c->flags &= ~(CF | OF);
        } else if (b0 >= 0xB8 && b0 <= 0xBF) {
            uint64_t v = rex_w ? mem_rd64(c, c->pc) : mem_rd32(c, c->pc);
            c->pc += rex_w ? 8 : 4;
            c->x[(b0 - 0xB8) | (rex_b ? 8 : 0)] = v;
        } else if (b0 == 0x63) {
            DECODE_MODRM();
            uint64_t v = is_reg ? (uint32_t)regval : mem_rd32(c, ea);
            c->x[reg & 15] = (uint64_t)(int64_t)(int32_t)(uint32_t)v;
        } else if (b0 == 0xC7) {
            DECODE_MODRM();
            int64_t imm = (int32_t)mem_rd32(c, c->pc);
            c->pc += 4;
            if (is_reg) c->x[rm & 15] = (uint64_t)imm;
            else mem_wr64(c, ea, (uint64_t)imm);
        } else if (b0 == 0x89 || b0 == 0x8B) {
            DECODE_MODRM();
            if (b0 == 0x89) {
                if (is_reg) c->x[rm & 15] = c->x[reg & 15];
                else mem_wr64(c, ea, c->x[reg & 15]);
            } else {
                if (is_reg) c->x[reg & 15] = regval;
                else c->x[reg & 15] = mem_rd64(c, ea);
            }
        } else if (b0 == 0x87) {
            DECODE_MODRM();
            uint64_t tmp = is_reg ? regval : mem_rd64(c, ea);
            if (is_reg) {
                c->x[rm & 15] = c->x[reg & 15];
                c->x[reg & 15] = tmp;
            } else {
                mem_wr64(c, ea, c->x[reg & 15]);
                c->x[reg & 15] = tmp;
            }
        } else if (b0 == 0x88) {
            DECODE_MODRM();
            uint8_t v = (uint8_t)c->x[reg & 15];
            if (is_reg) {
                if ((rm & 7) < 4) c->x[rm & 15] = (c->x[rm & 15] & ~0xffULL) | v;
                else c->x[rm & 15] = (c->x[rm & 15] & ~0xffULL) | v;
            } else mem_wr8(c, ea, v);
        } else if (b0 == 0x8D) {
            DECODE_MODRM();
            c->x[reg & 15] = ea;
        } else if (b0 == 0x0F) {
            unsigned char b1 = mem_rd8(c, c->pc++);
            if (b1 == 0x05) {
                int64_t num = (int64_t)c->x[0];
                int64_t a0 = (int64_t)c->x[7];
                int64_t a1 = (int64_t)c->x[6];
                int64_t a2 = (int64_t)c->x[2];
                int64_t a3 = (int64_t)c->x[10];
                int64_t a4 = (int64_t)c->x[8];
                int64_t a5 = (int64_t)c->x[9];
                int64_t r = emu_syscall(c, num, a0, a1, a2, a3, a4, a5);
                c->x[0] = (uint64_t)r;
            } else if (b1 == 0xB7 || b1 == 0xBF) {
                DECODE_MODRM();
                uint16_t v = is_reg ? (uint16_t)regval : mem_rd16(c, ea);
                c->x[reg & 15] = b1 == 0xBF ? (uint64_t)(int64_t)(int16_t)v : v;
            } else if (b1 >= 0x40 && b1 <= 0x4F) {
                DECODE_MODRM();
                if (cond_true(c, b1 - 0x40))
                    c->x[reg & 15] = is_reg ? regval : mem_rd64(c, ea);
            } else if (b1 == 0xBC || b1 == 0xBD) {
                DECODE_MODRM();
                uint64_t v = is_reg ? regval : mem_rd64(c, ea);
                if (!v) {
                    c->flags |= ZF;
                    c->x[reg & 15] = 0;
                } else {
                    c->flags &= ~ZF;
                    int idx = 0;
                    if (b1 == 0xBD) {
                        for (int k = 63; k >= 0; k--)
                            if ((v >> k) & 1) { idx = k; break; }
                    } else {
                        for (int k = 0; k < 64; k++)
                            if ((v >> k) & 1) { idx = k; break; }
                    }
                    c->x[reg & 15] = (uint64_t)idx;
                }
            } else if (b1 >= 0xC8 && b1 <= 0xCF) {
                int r = (b1 - 0xC8) | (rex_b ? 8 : 0);
                uint64_t v = c->x[r & 15], o = 0;
                for (int k = 0; k < 8; k++) o |= ((v >> (8 * k)) & 0xff) << (56 - 8 * k);
                c->x[r & 15] = o;
            } else if (b1 == 0xAF) {
                DECODE_MODRM();
                c->x[reg & 15] = (uint64_t)((int64_t)c->x[reg & 15] *
                                            (int64_t)regval);
            } else if (b1 == 0xA4 || b1 == 0xAC) {
                DECODE_MODRM();
                unsigned cnt = mem_rd8(c, c->pc++) & 63;
                uint64_t dst = is_reg ? regval : mem_rd64(c, ea);
                uint64_t src = c->x[reg & 15];
                if (cnt) {
                    if (b1 == 0xA4) dst = (dst << cnt) | (src >> (64 - cnt));
                    else dst = (dst >> cnt) | (src << (64 - cnt));
                }
                if (is_reg) c->x[rm & 15] = dst;
                else mem_wr64(c, ea, dst);
            } else if (b1 == 0xA3 || b1 == 0xAB || b1 == 0xB3 ||
                       b1 == 0xBB) {
                DECODE_MODRM();
                unsigned bit = (unsigned)(c->x[reg & 15] & 63);
                uint64_t v = is_reg ? regval : mem_rd64(c, ea);
                c->flags = (c->flags & ~CF) | ((v >> bit) & 1 ? CF : 0);
                if (b1 == 0xAB) v |= 1ULL << bit;
                else if (b1 == 0xB3) v &= ~(1ULL << bit);
                else if (b1 == 0xBB) v ^= 1ULL << bit;
                if (b1 != 0xA3) {
                    if (is_reg) c->x[rm & 15] = v;
                    else mem_wr64(c, ea, v);
                }
            } else if (b1 == 0xBA) {
                DECODE_MODRM();
                unsigned sub = (modrm >> 3) & 7;
                unsigned bit = mem_rd8(c, c->pc++) & 63;
                uint64_t v = is_reg ? regval : mem_rd64(c, ea);
                c->flags = (c->flags & ~CF) | ((v >> bit) & 1 ? CF : 0);
                if (sub == 5) v |= 1ULL << bit;
                else if (sub == 6) v &= ~(1ULL << bit);
                else if (sub == 7) v ^= 1ULL << bit;
                else if (sub != 4) goto bad;
                if (sub != 4) {
                    if (is_reg) c->x[rm & 15] = v;
                    else mem_wr64(c, ea, v);
                }
            } else if (b1 == 0xC1) {
                DECODE_MODRM();
                uint64_t src = c->x[reg & 15];
                uint64_t old = is_reg ? regval : mem_rd64(c, ea);
                uint64_t nv = old + src;
                if (is_reg) c->x[rm & 15] = nv;
                else mem_wr64(c, ea, nv);
                c->x[reg & 15] = old;
            } else if (b1 == 0xB1) {
                DECODE_MODRM();
                uint64_t src = c->x[reg & 15];
                uint64_t dst = is_reg ? regval : mem_rd64(c, ea);
                if (c->x[0] == dst) {
                    if (is_reg) c->x[rm & 15] = src;
                    else mem_wr64(c, ea, src);
                    c->flags |= ZF;
                } else {
                    c->x[0] = dst;
                    c->flags &= ~ZF;
                }
            } else if (b1 == 0xB6 || b1 == 0xBE) {
                DECODE_MODRM();
                uint8_t v = is_reg ? (uint8_t)regval : mem_rd8(c, ea);
                c->x[reg & 15] = b1 == 0xBE ? (uint64_t)(int64_t)(int8_t)v : v;
            } else if (b1 >= 0x90 && b1 <= 0x9F) {
                DECODE_MODRM();
                int cc = b1 - 0x90;
                c->x[rm & 15] = (c->x[rm & 15] & ~0xffULL) |
                                (cond_true(c, cc) ? 1 : 0);
            } else if (b1 >= 0x80 && b1 <= 0x8F) {
                int32_t rel = (int32_t)mem_rd32(c, c->pc);
                c->pc += 4;
                if (cond_true(c, b1 - 0x80)) c->pc += (int64_t)rel;
            } else {
                fprintf(stderr, "[emu] x86: unknown 0F %02x at 0x%" PRIx64 "\n",
                        b1, pc0);
                c->halted = 1;
                c->exit_code = 125;
                return 1;
            }
        } else if (b0 == 0x01 || b0 == 0x03 || b0 == 0x29 || b0 == 0x2B ||
                   b0 == 0x21 || b0 == 0x23 || b0 == 0x09 || b0 == 0x0B ||
                   b0 == 0x31 || b0 == 0x33 || b0 == 0x39 || b0 == 0x3B ||
                   b0 == 0x11 || b0 == 0x13 || b0 == 0x19 || b0 == 0x1B) {
            DECODE_MODRM();
            uint64_t src, dst;
            int rm_form = (b0 == 0x01 || b0 == 0x29 || b0 == 0x21 || b0 == 0x09 ||
                           b0 == 0x31 || b0 == 0x39 || b0 == 0x11 || b0 == 0x19);
            if (rm_form) {
                dst = is_reg ? regval : mem_rd64(c, ea);
                src = c->x[reg & 15];
            } else {
                dst = c->x[reg & 15];
                src = is_reg ? regval : mem_rd64(c, ea);
            }
            uint64_t out = dst;
            switch (b0) {
            case 0x01: case 0x03:
                add_with_flags(c, dst, src, 0, &out);
                break;
            case 0x11: case 0x13:
                add_with_flags(c, dst, src, !!(c->flags & CF), &out);
                break;
            case 0x29: case 0x2B:
                sub_with_flags(c, dst, src, 0, &out);
                break;
            case 0x19: case 0x1B:
                sub_with_flags(c, dst, src, !!(c->flags & CF), &out);
                break;
            case 0x21: case 0x23: out = dst & src; set_szp(c, out, 64); break;
            case 0x09: case 0x0B: out = dst | src; set_szp(c, out, 64); break;
            case 0x31: case 0x33: out = dst ^ src; set_szp(c, out, 64); break;
            case 0x39: case 0x3B:
                sub_with_flags(c, dst, src, 0, &out);
                break;
            }
            if (b0 == 0x39 || b0 == 0x3B) continue;
            if (rm_form) {
                if (is_reg) c->x[rm & 15] = out;
                else mem_wr64(c, ea, out);
            } else {
                c->x[reg & 15] = out;
            }
        } else if (b0 == 0x81 || b0 == 0x83) {
            DECODE_MODRM();
            unsigned sub = (modrm >> 3) & 7;
            int64_t imm;
            if (b0 == 0x81) { imm = (int32_t)mem_rd32(c, c->pc); c->pc += 4; }
            else { imm = (int8_t)mem_rd8(c, c->pc); c->pc += 1; }
            uint64_t dst = is_reg ? regval : mem_rd64(c, ea);
            uint64_t out = dst;
            int write = 1;
            switch (sub) {
            case 0: out = dst + (uint64_t)imm; set_szp(c, out, 64); break;
            case 1: out = dst | (uint64_t)imm; set_szp(c, out, 64); break;
            case 4: out = dst & (uint64_t)imm; set_szp(c, out, 64); break;
            case 5: flags_sub(c, dst, (uint64_t)imm, 64); out = dst - (uint64_t)imm; break;
            case 6: out = dst ^ (uint64_t)imm; set_szp(c, out, 64); break;
            case 7: flags_sub(c, dst, (uint64_t)imm, 64); write = 0; break;
            default: write = 0; break;
            }
            if (write) {
                if (is_reg) c->x[rm & 15] = out;
                else mem_wr64(c, ea, out);
            }
        } else if (b0 == 0x85) {
            DECODE_MODRM();
            uint64_t v = (is_reg ? regval : mem_rd64(c, ea)) & c->x[reg & 15];
            c->flags &= ~(CF | OF);
            set_szp(c, v, 64);
        } else if (b0 == 0xE8) {
            int32_t rel = (int32_t)mem_rd32(c, c->pc);
            c->pc += 4;
            uint64_t ret = c->pc;
            c->x[4] -= 8;
            mem_wr64(c, c->x[4], ret);
            c->pc = ret + (int64_t)rel;
        } else if (b0 == 0xE9) {
            int32_t rel = (int32_t)mem_rd32(c, c->pc);
            c->pc += 4 + (int64_t)rel;
        } else if (b0 == 0xEB) {
            int8_t rel = (int8_t)mem_rd8(c, c->pc++);
            c->pc += rel;
        } else if (b0 == 0xC3) {
            uint64_t ret = mem_rd64(c, c->x[4]);
            c->x[4] += 8;
            c->pc = ret;
        } else if (b0 == 0xC9) {
            c->x[4] = c->x[5];
            c->x[5] = mem_rd64(c, c->x[4]);
            c->x[4] += 8;
        } else if (b0 == 0x99) {
            c->x[2] = ((int64_t)c->x[0] < 0) ? ~0ULL : 0;
        } else if (b0 == 0xFF) {
            DECODE_MODRM();
            unsigned sub = (modrm >> 3) & 7;
            if (sub != 0 && sub != 1 && sub != 2) goto bad;
            uint64_t v = is_reg ? regval : mem_rd64(c, ea);
            if (sub == 2) { /* call r/m64 */
                c->x[4] -= 8;
                mem_wr64(c, c->x[4], c->pc);
                c->pc = v;
                continue;
            }
            uint64_t out = sub == 0 ? v + 1 : v - 1;
            uint64_t keepcf = c->flags & CF;
            set_szp(c, out, 64);
            c->flags = (c->flags & ~CF) | keepcf;
            if (sub == 0 && v == (uint64_t)INT64_MAX) c->flags |= OF;
            if (sub == 1 && v == (uint64_t)INT64_MIN) c->flags |= OF;
            if (is_reg) c->x[rm & 15] = out;
            else mem_wr64(c, ea, out);
        } else if (b0 == 0xF7) {
            DECODE_MODRM();
            unsigned sub = (modrm >> 3) & 7;
            uint64_t v = is_reg ? regval : mem_rd64(c, ea);
            if (sub == 0) {
                uint64_t imm = (uint64_t)(int64_t)(int32_t)mem_rd32(c, c->pc);
                c->pc += 4;
                uint64_t t = v & imm;
                c->flags &= ~(CF | OF);
                set_szp(c, t, 64);
            } else if (sub == 2) {
                c->flags &= ~(CF | OF);
                set_szp(c, ~v, 64);
                c->x[rm & 15] = ~v;
            } else if (sub == 3) {
                c->x[rm & 15] = (uint64_t)(-(int64_t)v);
            } else if (sub == 4) {
                unsigned __int128 p = (unsigned __int128)c->x[0] * v;
                c->x[0] = (uint64_t)p;
                c->x[2] = (uint64_t)(p >> 64);
                c->flags &= ~(CF | OF);
                if (c->x[2]) c->flags |= CF | OF;
            } else if (sub == 5) {
                __int128 p = (__int128)(int64_t)c->x[0] * (int64_t)v;
                c->x[0] = (uint64_t)p;
                c->x[2] = (uint64_t)(p >> 64);
                int64_t hi = (int64_t)(p >> 64), lo = (int64_t)(uint64_t)p;
                c->flags &= ~(CF | OF);
                if (hi != (lo >> 63)) c->flags |= CF | OF;
            } else if (sub == 6) {
                if (!v) {
                    fprintf(stderr, "[emu] division by zero\n");
                    c->halted = 1; c->exit_code = 136; return 1;
                }
                unsigned __int128 dv = ((unsigned __int128)c->x[2] << 64) | c->x[0];
                c->x[0] = (uint64_t)(dv / v);
                c->x[2] = (uint64_t)(dv % v);
            } else if (sub == 7) {
                if ((int64_t)v == 0) {
                    fprintf(stderr, "[emu] division by zero\n");
                    c->halted = 1; c->exit_code = 136; return 1;
                }
                __int128 dv = (__int128)(int64_t)c->x[2] * ((__int128)1 << 64) +
                              (__int128)(uint64_t)c->x[0];
                int64_t q = (int64_t)(dv / (int64_t)v);
                int64_t r = (int64_t)(dv % (int64_t)v);
                c->x[0] = (uint64_t)q;
                c->x[2] = (uint64_t)r;
            }
        } else if (b0 == 0xC1) {
            DECODE_MODRM();
            unsigned sub = (modrm >> 3) & 7;
            unsigned cnt = mem_rd8(c, c->pc++);
            uint64_t v = is_reg ? regval : mem_rd64(c, ea);
            cnt &= 63;
            if (cnt) {
                if (sub == 4) v <<= cnt;
                else if (sub == 5) v >>= cnt;
                else if (sub == 7) v = (uint64_t)((int64_t)v >> cnt);
                else if (sub == 0) v = (v << cnt) | (v >> (64 - cnt));
                else if (sub == 1) v = (v >> cnt) | (v << (64 - cnt));
                else if (sub == 2) v = rot_carry(c, v, cnt, 0);
                else if (sub == 3) v = rot_carry(c, v, cnt, 1);
                else goto bad;
            }
            if (is_reg) c->x[rm & 15] = v; else mem_wr64(c, ea, v);
        } else if (b0 == 0xD1) {
            DECODE_MODRM();
            unsigned sub = (modrm >> 3) & 7;
            uint64_t v = is_reg ? regval : mem_rd64(c, ea);
            if (sub == 4) v <<= 1;
            else if (sub == 5) v >>= 1;
            else if (sub == 7) v = (uint64_t)((int64_t)v >> 1);
            else if (sub == 0) v = (v << 1) | (v >> 63);
            else if (sub == 1) v = (v >> 1) | (v << 63);
            else if (sub == 2) v = rot_carry(c, v, 1, 0);
            else if (sub == 3) v = rot_carry(c, v, 1, 1);
            else goto bad;
            if (is_reg) c->x[rm & 15] = v; else mem_wr64(c, ea, v);
        } else if (b0 == 0xD3) {
            DECODE_MODRM();
            unsigned sub = (modrm >> 3) & 7;
            unsigned cnt = (unsigned)(c->x[1] & 63);
            uint64_t v = is_reg ? regval : mem_rd64(c, ea);
            if (cnt) {
                if (sub == 4) v <<= cnt;
                else if (sub == 5) v >>= cnt;
                else if (sub == 7) v = (uint64_t)((int64_t)v >> cnt);
                else if (sub == 0) v = (v << cnt) | (v >> (64 - cnt));
                else if (sub == 1) v = (v >> cnt) | (v << (64 - cnt));
                else if (sub == 2) v = rot_carry(c, v, cnt, 0);
                else if (sub == 3) v = rot_carry(c, v, cnt, 1);
                else goto bad;
            }
            if (is_reg) c->x[rm & 15] = v; else mem_wr64(c, ea, v);
        } else if (b0 == 0x90) {
            /* nop */
        } else if (b0 == 0xCC) {
            fprintf(stderr, "[emu] int3\n");
            c->halted = 1; c->exit_code = 133;
        } else if (b0 == 0xF4) {
            c->halted = 1; c->exit_code = 0;
        } else if (b0 == 0xF5) {
            c->flags ^= CF;
        } else if (b0 == 0xF8) {
            c->flags &= ~CF;
        } else if (b0 == 0xF9) {
            c->flags |= CF;
        } else {
            fprintf(stderr, "[emu] x86: unknown opcode 0x%02x at 0x%" PRIx64
                    "\n", b0, pc0);
            c->halted = 1;
            c->exit_code = 125;
            return 1;
        }
#undef DECODE_MODRM
    }
    return 0;
bad:
    fprintf(stderr, "[emu] x86: unsupported encoding at pc=0x%" PRIx64 "\n",
            c->pc);
    c->halted = 1;
    c->exit_code = 125;
    return 1;
}

/* ------------------------------------------------------------------ */
/* disassembler                                                        */
/* ------------------------------------------------------------------ */
static const char *r64name(int r) {
    static const char *n[16] = {"%rax", "%rcx", "%rdx", "%rbx", "%rsp", "%rbp",
                                "%rsi", "%rdi", "%r8",  "%r9",  "%r10", "%r11",
                                "%r12", "%r13", "%r14", "%r15"};
    return n[r & 15];
}

static int disasm(const unsigned char *p, int len, char *out, size_t outsz) {
    if (len < 1) return 0;
    int i = 0;
    int rex_w = 0, rex_b = 0;
    while (i < len && p[i] >= 0x40 && p[i] <= 0x4F) {
        rex_w = (p[i] >> 3) & 1;
        rex_b = p[i] & 1;
        i++;
    }
    if (i >= len) return i;
    unsigned op = p[i++];
    if (op == 0xC3) { snprintf(out, outsz, "ret"); return i; }
    if (op == 0xC9) { snprintf(out, outsz, "leave"); return i; }
    if (op == 0x90 && !rex_w) { snprintf(out, outsz, "nop"); return i; }
    if (op == 0x0F && i < len && p[i] == 0x05) {
        snprintf(out, outsz, "syscall");
        return i + 1;
    }
    if (op == 0x99 && rex_w) { snprintf(out, outsz, "cqo"); return i; }
    if (op >= 0x50 && op <= 0x57) {
        snprintf(out, outsz, "push %s", r64name((op - 0x50) | (rex_b ? 8 : 0)));
        return i;
    }
    if (op >= 0x58 && op <= 0x5F) {
        snprintf(out, outsz, "pop %s", r64name((op - 0x58) | (rex_b ? 8 : 0)));
        return i;
    }
    if (op >= 0xB8 && op <= 0xBF && rex_w && i + 8 <= len) {
        uint64_t v = get_u64(p + i);
        snprintf(out, outsz, "mov %s, 0x%" PRIx64, r64name((op - 0xB8) | (rex_b ? 8 : 0)), v);
        return i + 8;
    }
    if (op == 0xE8 && i + 4 <= len) {
        snprintf(out, outsz, "call .%+d", (int32_t)get_u32(p + i));
        return i + 4;
    }
    if (op == 0xE9 && i + 4 <= len) {
        snprintf(out, outsz, "jmp .%+d", (int32_t)get_u32(p + i));
        return i + 4;
    }
    if (i >= len) { snprintf(out, outsz, ".byte 0x%02x", op); return i; }
    unsigned char m = p[i];
    int mod = m >> 6, reg = ((m >> 3) & 7) | 0, rm = m & 7;
    if ((op == 0x89 || op == 0x8B || op == 0x8D || op == 0x01 || op == 0x29 ||
         op == 0x03 || op == 0x2B || op == 0x85 || op == 0x39) && mod == 3) {
        const char *mn = op == 0x89 ? "mov" : op == 0x8B ? "mov" : op == 0x8D ? "lea"
                        : op == 0x01 ? "add" : op == 0x29 ? "sub" : op == 0x03 ? "add"
                        : op == 0x2B ? "sub" : op == 0x85 ? "test" : "cmp";
        snprintf(out, outsz, "%s %s, %s", mn, r64name(rm | (rex_b ? 8 : 0)),
                 r64name(reg));
        return i + 1;
    }
    if (op == 0x0F && i + 1 < len) {
        unsigned char b1 = p[i];
        unsigned char mm = p[i + 1];
        int md = mm >> 6, rg = (mm >> 3) & 7, rmv = mm & 7;
        if (md == 3) {
            if ((b1 == 0xA4 || b1 == 0xAC) && i + 2 < len) {
                snprintf(out, outsz, "%s %s, %s, %u",
                         b1 == 0xA4 ? "shld" : "shrd",
                         r64name(rmv | (rex_b ? 8 : 0)), r64name(rg), p[i + 2]);
                return i + 3;
            }
            if (b1 == 0xA3 || b1 == 0xAB || b1 == 0xB3 || b1 == 0xBB) {
                static const char *bt[] = {"bt", "bts", "btr", "btc"};
                int k = b1 == 0xA3 ? 0 : b1 == 0xAB ? 1 : b1 == 0xB3 ? 2 : 3;
                snprintf(out, outsz, "%s %s, %s", bt[k],
                         r64name(rmv | (rex_b ? 8 : 0)), r64name(rg));
                return i + 2;
            }
            if (b1 == 0xBA && i + 2 < len) {
                static const char *bt[] = {"?", "?", "?", "?", "bt", "bts",
                                           "btr", "btc"};
                snprintf(out, outsz, "%s %s, %u", bt[rg],
                         r64name(rmv | (rex_b ? 8 : 0)), p[i + 2]);
                return i + 3;
            }
            if (b1 == 0xC1 || b1 == 0xB1) {
                snprintf(out, outsz, "%s %s, %s",
                         b1 == 0xC1 ? "xadd" : "cmpxchg",
                         r64name(rmv | (rex_b ? 8 : 0)), r64name(rg));
                return i + 2;
            }
        }
    }
    if ((op == 0xD1 || op == 0xD3) && mod == 3) {
        static const char *sh[] = {"rol", "ror", "rcl", "rcr", "shl", "shr",
                                   "?", "sar"};
        snprintf(out, outsz, "%s %s, %s", sh[reg], r64name(rm | (rex_b ? 8 : 0)),
                 op == 0xD1 ? "1" : "cl");
        return i + 1;
    }
    if ((op == 0x69 || op == 0x6B) && mod == 3 && i + 2 < len) {
        if (op == 0x6B) {
            snprintf(out, outsz, "imul %s, %s, %d", r64name(reg),
                     r64name(rm | (rex_b ? 8 : 0)), (int8_t)p[i + 1]);
            return i + 2;
        }
        if (i + 5 <= len) {
            snprintf(out, outsz, "imul %s, %s, %d", r64name(reg),
                     r64name(rm | (rex_b ? 8 : 0)), (int32_t)get_u32(p + i + 1));
            return i + 5;
        }
    }
    snprintf(out, outsz, ".byte 0x%02x", op);
    return i;
}

/* ------------------------------------------------------------------ */
const Target tgt_x86_64 = {
    .id = ARCH_X86_64,
    .name = "x86_64",
    .triple = "x86_64-linux-myos",
    .emach = 62,
    .load_base = 0x400000,
    .sys_read = 0,
    .sys_write = 1,
    .sys_open = 2,
    .sys_close = 3,
    .sys_lseek = 8,
    .sys_brk = 12,
    .sys_getpid = 39,
    .sys_mmap = 9,
    .sys_munmap = 11,
    .sys_fstat = 5,
    .open_at = 0,
    .sys_exit = 60,
    .local_base = 8,
    .encode = enc,
    .patch_abs = patch_abs,
    .patch_branch = patch_branch,
    .run = x86_run,
    .disasm = disasm,
};
