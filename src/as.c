/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * as.c - myas, a small GNU-as compatible assembler driver.
 *
 * Supported directives:
 *   .text .data .rodata .bss .section
 *   .global/.globl .align .p2align .byte .short .word/.long .quad
 *   .asciz/.string .space/.zero .type .size .ident .file .extern
 *
 * Instruction syntax is the per-architecture subset documented in
 * docs/ISA_SUBSETS.md.  Everything is assembled in one pass because all
 * instruction forms emitted by the compiler have fixed sizes; relocations
 * are left to myld.
 */
#include "target.h"

static int is_ident_start(int c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' ||
           c == '.' || c == '$';
}
static int is_ident_char(int c) {
    return is_ident_start(c) || (c >= '0' && c <= '9');
}

static void define_label(Obj *o, const char *name, int sec, uint64_t off) {
    ObjSym *s = obj_find_sym(o, name);
    if (s) {
        if (s->sec >= 0 && (s->off != off || s->sec != sec)) {
            fprintf(stderr, "duplicate label '%s'\n", name);
            exit(2);
        }
        s->sec = sec;
        s->off = off;
        if (sec == SEC_TEXT) s->is_func = 1;
        return;
    }
    obj_add_sym(o, name, sec, off, 0, sec == SEC_TEXT);
}

static void mark_global(Obj *o, const char *name) {
    ObjSym *s = obj_find_sym(o, name);
    if (!s) s = obj_add_sym(o, name, -1, 0, 1, 0);
    s->global = 1;
}

/* Decode a C-style string literal (the operand includes quotes). */
static int decode_string(const char *s, Buf *out) {
    if (*s != '"') return -1;
    s++;
    while (*s && *s != '"') {
        unsigned char ch = (unsigned char)*s++;
        if (ch == '\\') {
            ch = (unsigned char)*s++;
            switch (ch) {
            case 'n': ch = '\n'; break;
            case 't': ch = '\t'; break;
            case 'r': ch = '\r'; break;
            case '0': ch = 0; break;
            case '\\': ch = '\\'; break;
            case '"': ch = '"'; break;
            case '\'': ch = '\''; break;
            case 'x': {
                unsigned v = 0;
                int n = 0;
                while (n < 2) {
                    int c = (unsigned char)*s;
                    int d;
                    if (c >= '0' && c <= '9') d = c - '0';
                    else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
                    else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
                    else break;
                    v = v * 16 + (unsigned)d;
                    s++;
                    n++;
                }
                ch = (unsigned char)v;
                break;
            }
            default: break;
            }
        }
        buf_putc(out, ch);
    }
    if (*s != '"') return -1;
    return 0;
}

static int section_from_name(const char *n) {
    if (!strcmp(n, ".init")) return SEC_INIT;
    if (!strcmp(n, ".fini")) return SEC_FINI;
    if (!strncmp(n, ".text", 5)) return SEC_TEXT;
    if (!strncmp(n, ".rodata", 7)) return SEC_RODATA;
    if (!strncmp(n, ".data", 5)) return SEC_DATA;
    if (!strncmp(n, ".bss", 4)) return SEC_BSS;
    return -1;
}

static void emit_data(AsmCtx *c, const void *p, size_t n) {
    if (c->sec == SEC_BSS) {
        c->obj->bss_size += n;
        return;
    }
    asm_emit(c, p, n);
}

static void align_section(AsmCtx *c, uint64_t a) {
    if (a <= 1) return;
    if (c->sec == SEC_BSS)
        c->obj->bss_size = align_up(c->obj->bss_size, a);
    else
        buf_align(&c->obj->sec[c->sec], (size_t)a, 0);
}

static int handle_directive(AsmCtx *c, char *line) {
    char *p = line + 1;
    char *sp = p;
    while (*sp && *sp != ' ' && *sp != '\t') sp++;
    char name[64];
    size_t n = (size_t)(sp - p);
    if (n >= sizeof name) return -1;
    memcpy(name, p, n);
    name[n] = 0;
    char *rest = trim(sp);

    if (!strcmp(name, "text")) { c->sec = SEC_TEXT; return 0; }
    if (!strcmp(name, "data")) { c->sec = SEC_DATA; return 0; }
    if (!strcmp(name, "rodata")) { c->sec = SEC_RODATA; return 0; }
    if (!strcmp(name, "bss")) { c->sec = SEC_BSS; return 0; }
    if (!strcmp(name, "section")) {
        char *arg = rest;
        char sec[128];
        size_t k = 0;
        while (arg[k] && arg[k] != ',' && arg[k] != ' ' && k < sizeof sec - 1) {
            sec[k] = arg[k];
            k++;
        }
        sec[k] = 0;
        if (!strcmp(sec, ".note.GNU-stack") || !strcmp(sec, ".comment"))
            return 0;
        int s = section_from_name(sec);
        if (s < 0) {
            fprintf(stderr, "%s:%d: unsupported section '%s'\n", c->file, c->line, sec);
            return -1;
        }
        c->sec = s;
        return 0;
    }
    if (!strcmp(name, "global") || !strcmp(name, "globl")) {
        char ops[8][128];
        int k = split_operands(rest, ops, 8);
        for (int i = 0; i < k; i++) mark_global(c->obj, trim(ops[i]));
        return 0;
    }
    if (!strcmp(name, "extern")) return 0;
    if (!strcmp(name, "type") || !strcmp(name, "size") || !strcmp(name, "file") ||
        !strcmp(name, "ident") || !strcmp(name, "cfi_startproc") ||
        !strcmp(name, "cfi_endproc"))
        return 0;
    if (!strcmp(name, "align") || !strcmp(name, "p2align") ||
        !strcmp(name, "balign")) {
        long long v = 0;
        if (!parse_ll(rest, &v) || v < 0) return -1;
        uint64_t a = !strcmp(name, "p2align") ? (uint64_t)(1ULL << v) : (uint64_t)v;
        align_section(c, a ? a : 1);
        return 0;
    }
    if (!strcmp(name, "byte") || !strcmp(name, "short") || !strcmp(name, "word") ||
        !strcmp(name, "long") || !strcmp(name, "quad") || !strcmp(name, "dword")) {
        int sz = !strcmp(name, "byte") ? 1 : !strcmp(name, "short") ? 2
                 : !strcmp(name, "quad") ? 8 : 4;
        char ops[512][128];
        int k = split_operands(rest, ops, 512);
        if (k < 0) return -1;
        for (int i = 0; i < k; i++) {
            char *t = trim(ops[i]);
            long long v = 0;
            if (parse_ll(t, &v)) {
                unsigned char b[8];
                put_u64(b, (uint64_t)v);
                emit_data(c, b, (size_t)sz);
            } else if (sz == 8) {
                unsigned char b[8] = {0};
                emit_data(c, b, 8);
                asm_fix(c, FIX_ABS64, t, 0, 8);
            } else {
                fprintf(stderr, "%s:%d: symbol in %s is only supported for .quad\n",
                        c->file, c->line, name);
                return -1;
            }
        }
        return 0;
    }
    if (!strcmp(name, "asciz") || !strcmp(name, "string") ||
        !strcmp(name, "ascii")) {
        Buf b;
        buf_init(&b);
        char *t = trim(rest);
        if (decode_string(t, &b) != 0) {
            fprintf(stderr, "%s:%d: bad string literal\n", c->file, c->line);
            buf_free(&b);
            return -1;
        }
        if (strcmp(name, "ascii") != 0) buf_putc(&b, 0);
        emit_data(c, b.data, b.len);
        buf_free(&b);
        return 0;
    }
    if (!strcmp(name, "space") || !strcmp(name, "zero")) {
        char ops[2][128];
        int k = split_operands(rest, ops, 2);
        long long n = 0;
        long long fill = 0;
        if (k < 1 || !parse_ll(ops[0], &n) || n < 0) return -1;
        if (k > 1) parse_ll(ops[1], &fill);
        if (c->sec == SEC_BSS) {
            c->obj->bss_size += (uint64_t)n;
        } else {
            unsigned char chunk[256];
            memset(chunk, (int)(fill & 0xff), sizeof chunk);
            long long left = n;
            while (left > 0) {
                long long take = left > (long long)sizeof chunk
                                     ? (long long)sizeof chunk
                                     : left;
                asm_emit(c, chunk, (size_t)take);
                left -= take;
            }
        }
        return 0;
    }
    fprintf(stderr, "%s:%d: unknown directive '.%s'\n", c->file, c->line, name);
    return -1;
}

static int assemble_file(const Target *t, const char *in, const char *out) {
    size_t len = 0;
    char *src = read_file(in, &len);
    if (!src) {
        fprintf(stderr, "myas: cannot read %s\n", in);
        return 1;
    }
    Obj obj;
    obj_init(&obj, t->emach);
    AsmCtx c;
    memset(&c, 0, sizeof c);
    c.obj = &obj;
    c.sec = SEC_TEXT;
    c.file = in;
    c.line = 0;

    char *save = NULL;
    int failed = 0;
    int ninsn = 0;
    for (char *line = strtok_r(src, "\n", &save); line;
         line = strtok_r(NULL, "\n", &save)) {
        c.line++;
        /* comments */
        char *cmt = strstr(line, "//");
        if (cmt) *cmt = 0;
        cmt = strchr(line, ';');
        if (cmt) *cmt = 0;
        char *s = trim(line);
        if (!*s) continue;

        /* labels, possibly several on a line */
        for (;;) {
            char *colon = strchr(s, ':');
            if (!colon) break;
            /* a colon is a label separator only if the prefix is one token */
            int ok = 1;
            for (char *q = s; q < colon; q++)
                if (!is_ident_char((unsigned char)*q)) { ok = 0; break; }
            if (!ok || colon == s || !is_ident_start((unsigned char)s[0])) break;
            char name[128];
            size_t n = (size_t)(colon - s);
            if (n >= sizeof name) { failed = 1; break; }
            memcpy(name, s, n);
            name[n] = 0;
            uint64_t off = c.sec == SEC_BSS ? obj.bss_size : asm_offset(&c);
            define_label(&obj, name, c.sec, off);
            s = trim(colon + 1);
            if (!*s) break;
        }
        if (failed) break;
        if (!*s) continue;

        if (*s == '.') {
            if (handle_directive(&c, s) != 0) { failed = 1; break; }
            continue;
        }
        /* instruction */
        char mn[64];
        size_t k = 0;
        char *q = s;
        while (*q && *q != ' ' && *q != '\t' && k < sizeof mn - 1) mn[k++] = *q++;
        mn[k] = 0;
        char *rest = trim(q);
        char ops[4][128];
        int nops = 0;
        if (*rest) {
            nops = split_operands(rest, ops, 4);
            if (nops < 0) {
                fprintf(stderr, "%s:%d: too many operands\n", in, c.line);
                failed = 1;
                break;
            }
        }
        if (t->encode(&c, mn, ops, nops) != 0) {
            fprintf(stderr, "%s:%d: failed to assemble '%s'\n", in, c.line, s);
            failed = 1;
            break;
        }
        ninsn++;
    }
    free(src);
    if (failed) { obj_free(&obj); return 1; }
    if (obj_write_elf(&obj, out) != 0) {
        fprintf(stderr, "myas: cannot write %s\n", out);
        obj_free(&obj);
        return 1;
    }
    LOG("assembled %s -> %s arch=%s insns=%d text=%zu rodata=%zu data=%zu bss=%"
        PRIu64 " syms=%d relocs=%d", in, out, t->name, ninsn,
        obj.sec[SEC_TEXT].len, obj.sec[SEC_RODATA].len, obj.sec[SEC_DATA].len,
        obj.bss_size, obj.nsyms, obj.nfix);
    obj_free(&obj);
    return 0;
}

int main(int argc, char **argv) {
    const Target *t = target_from_argv0(argv[0], "as");
    const char *out = NULL;
    const char *in = NULL;
    const char *tn = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--target") && i + 1 < argc) tn = argv[++i];
        else if (starts_with(argv[i], "--target=")) tn = argv[i] + 9;
        else if (!strcmp(argv[i], "-o") && i + 1 < argc) out = argv[++i];
        else if (!strcmp(argv[i], "--version")) {
            printf("myas (%s %s)\n", MYTOOL_NAME, MYTOOL_VERSION);
            return 0;
        } else if (!strcmp(argv[i], "-v")) {
            /* accepted for driver compatibility */
        } else if (argv[i][0] == '-') {
            fprintf(stderr, "myas: unknown option %s\n", argv[i]);
            return 1;
        } else in = argv[i];
    }
    if (tn) t = target_by_name(tn);
    if (!t) t = &tgt_x86_64;
    if (!in) {
        fprintf(stderr, "usage: myas [--target=ARCH] [-o out.o] file.s\n");
        return 1;
    }
    log_open("myas", t->name);
    char *autoout = NULL;
    if (!out) {
        size_t n = strlen(in);
        autoout = xstrdup(in);
        if (n > 2 && !strcmp(in + n - 2, ".s")) strcpy(autoout + n - 2, ".o");
        else {
            free(autoout);
            autoout = (char *)xmalloc(n + 3);
            sprintf(autoout, "%s.o", in);
        }
        out = autoout;
    }
    LOG("command line: myas --target=%s -o %s %s", t->name, out, in);
    int rc = assemble_file(t, in, out);
    free(autoout);
    log_close();
    return rc;
}
