/* SPDX-License-Identifier: BSD-3-Clause */
/* target.c - target registry and assembler-side helpers. */
#include "target.h"

const Target *targets[ARCH_COUNT] = {
    &tgt_x86_64, &tgt_aarch64, &tgt_riscv64, &tgt_loongarch64, &tgt_linxisa,
};

const char *arch_name(int id) {
    switch (id) {
    case ARCH_X86_64: return "x86_64";
    case ARCH_AARCH64: return "aarch64";
    case ARCH_RISCV64: return "riscv64";
    case ARCH_LOONGARCH64: return "loongarch64";
    case ARCH_LINXISA: return "linxisa";
    default: return "unknown";
    }
}

const Target *target_by_name(const char *name) {
    if (!name) return NULL;
    for (int i = 0; i < ARCH_COUNT; i++)
        if (strcmp(targets[i]->name, name) == 0) return targets[i];
    /* accept common aliases */
    if (!strcmp(name, "arm64")) return &tgt_aarch64;
    if (!strcmp(name, "aarch64_be")) return &tgt_aarch64;
    if (!strcmp(name, "riscv")) return &tgt_riscv64;
    if (!strcmp(name, "loongarch")) return &tgt_loongarch64;
    if (!strcmp(name, "x86-64") || !strcmp(name, "amd64")) return &tgt_x86_64;
    return NULL;
}

const Target *target_by_emach(int emach) {
    for (int i = 0; i < ARCH_COUNT; i++)
        if (targets[i]->emach == emach) return targets[i];
    return NULL;
}

const Target *target_from_argv0(const char *argv0, const char *suffix) {
    const char *base = strrchr(argv0, '/');
    base = base ? base + 1 : argv0;
    for (int i = 0; i < ARCH_COUNT; i++) {
        size_t tl = strlen(targets[i]->triple);
        if (strncmp(base, targets[i]->triple, tl) == 0) {
            const char *rest = base + tl;
            if (*rest == '-' && strcmp(rest + 1, suffix) == 0) return targets[i];
        }
    }
    /* bare tool name, e.g. "as" */
    if (strcmp(base, suffix) == 0) return NULL;
    return NULL;
}

/* ------------------------------------------------------------------ */
/* assembler helpers                                                   */
/* ------------------------------------------------------------------ */
void asm_emit(AsmCtx *c, const void *p, size_t n) {
    buf_add(&c->obj->sec[c->sec], p, n);
}

void asm_emit_u32(AsmCtx *c, uint32_t v) {
    unsigned char b[4];
    put_u32(b, v);
    asm_emit(c, b, 4);
}

void asm_emit_u64(AsmCtx *c, uint64_t v) {
    unsigned char b[8];
    put_u64(b, v);
    asm_emit(c, b, 8);
}

uint64_t asm_offset(AsmCtx *c) { return c->obj->sec[c->sec].len; }

void asm_fix(AsmCtx *c, int type, const char *sym, int64_t addend, int size) {
    obj_add_fix(c->obj, c->sec, (uint32_t)asm_offset(c), type, sym, addend, size);
    /* The fixup refers to the sequence that ends at the current offset. */
    c->obj->fix[c->obj->nfix - 1].off =
        (uint32_t)(asm_offset(c) - (uint64_t)size);
}
