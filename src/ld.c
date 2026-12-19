/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * ld.c - myld, a small static ELF linker.
 *
 * Layout: two PT_LOAD segments.
 *   seg 0 (R+X): ELF header, program headers, .text, .rodata
 *   seg 1 (R+W): .data + .bss
 *
 * Symbol resolution supports ordinary objects and (whole) ar archives.
 * Relocations are the three private types emitted by myas.
 */
#include "target.h"

#include <elf.h>

typedef struct {
    char *name;
    uint64_t addr;
    int sec;
    int is_func;
} GSymbol;

typedef struct {
    Obj obj;
    char *path;
    uint64_t sec_off[SEC_COUNT];
    uint64_t sec_addr[SEC_COUNT];
} Input;

typedef struct {
    GSymbol *g;
    int n, cap;
} GSymTab;

typedef struct {
    char *path;
    Obj *objs;
    char **names;
    int count;
    int *pulled;
} Archive;

static int str_has(char **v, int n, const char *s) {
    for (int i = 0; i < n; i++)
        if (!strcmp(v[i], s)) return 1;
    return 0;
}

static void str_add(char ***v, int *n, int *cap, const char *s) {
    if (str_has(*v, *n, s)) return;
    if (*n == *cap) {
        *cap = *cap ? *cap * 2 : 32;
        *v = (char **)xrealloc(*v, (size_t)*cap * sizeof(char *));
    }
    (*v)[(*n)++] = xstrdup(s);
}

static void str_free(char **v, int n) {
    for (int i = 0; i < n; i++) free(v[i]);
    free(v);
}

/* Does this object define name as a global symbol in an allocated section? */
static int obj_defines(const Obj *o, const char *name) {
    for (int i = 0; i < o->nsyms; i++) {
        const ObjSym *s = &o->syms[i];
        if (s->sec >= 0 && s->global && !strcmp(s->name, name)) return 1;
    }
    return 0;
}

static void gsym_add(GSymTab *t, const char *name, uint64_t addr, int sec, int isf) {
    for (int i = 0; i < t->n; i++) {
        if (strcmp(t->g[i].name, name) == 0) {
            if (t->g[i].addr != addr) {
                fprintf(stderr, "myld: duplicate global symbol '%s'\n", name);
                exit(2);
            }
            return;
        }
    }
    if (t->n == t->cap) {
        t->cap = t->cap ? t->cap * 2 : 32;
        t->g = (GSymbol *)xrealloc(t->g, (size_t)t->cap * sizeof *t->g);
    }
    t->g[t->n].name = xstrdup(name);
    t->g[t->n].addr = addr;
    t->g[t->n].sec = sec;
    t->g[t->n].is_func = isf;
    t->n++;
}

static GSymbol *gsym_find(GSymTab *t, const char *name) {
    for (int i = 0; i < t->n; i++)
        if (strcmp(t->g[i].name, name) == 0) return &t->g[i];
    return NULL;
}

static void add_object(Input **arr, int *n, int *cap, Obj o, const char *path) {
    if (*n == *cap) {
        *cap = *cap ? *cap * 2 : 16;
        *arr = (Input *)xrealloc(*arr, (size_t)*cap * sizeof **arr);
    }
    (*arr)[*n].obj = o;
    (*arr)[*n].path = xstrdup(path);
    (*n)++;
}

static int add_archive(Archive **arr, int *n, int *cap, const char *path) {
    Obj *objs = NULL;
    char **names = NULL;
    int cnt = 0;
    if (ar_read_named(path, &objs, &names, &cnt) != 0) return -1;
    if (*n == *cap) {
        *cap = *cap ? *cap * 2 : 8;
        *arr = (Archive *)xrealloc(*arr, (size_t)*cap * sizeof **arr);
    }
    Archive *a = &(*arr)[(*n)++];
    memset(a, 0, sizeof *a);
    a->path = xstrdup(path);
    a->objs = objs;
    a->names = names;
    a->count = cnt;
    a->pulled = (int *)xcalloc((size_t)(cnt ? cnt : 1), sizeof(int));
    return 0;
}

static void write_map(const char *path, Input *in, int nin, Archive *ars,
                      int nars, uint64_t text, uint64_t ro, uint64_t data,
                      uint64_t bss, uint64_t init, uint64_t fini, uint64_t tv,
                      uint64_t rv, uint64_t dv, uint64_t bv, uint64_t iv,
                      uint64_t fv, GSymTab *gt, const char *entry) {
    Buf b;
    buf_init(&b);
    buf_puts(&b, "# myld link map\n\n");
    buf_printf(&b, "Entry: %s\n\n", entry);
    buf_puts(&b, "Sections:\n");
    buf_printf(&b, "  .text   0x%08" PRIx64 " size 0x%" PRIx64 "\n", tv, text);
    buf_printf(&b, "  .init   0x%08" PRIx64 " size 0x%" PRIx64 "\n", iv, init);
    buf_printf(&b, "  .fini   0x%08" PRIx64 " size 0x%" PRIx64 "\n", fv, fini);
    buf_printf(&b, "  .rodata 0x%08" PRIx64 " size 0x%" PRIx64 "\n", rv, ro);
    buf_printf(&b, "  .data   0x%08" PRIx64 " size 0x%" PRIx64 "\n", dv, data);
    buf_printf(&b, "  .bss    0x%08" PRIx64 " size 0x%" PRIx64 "\n", bv, bss);
    buf_puts(&b, "\nInputs:\n");
    for (int i = 0; i < nin; i++)
        buf_printf(&b, "  %s\n", in[i].path);
    if (nars) {
        buf_puts(&b, "\nArchives:\n");
        for (int a = 0; a < nars; a++) {
            buf_printf(&b, "  %s\n", ars[a].path);
            for (int m = 0; m < ars[a].count; m++)
                buf_printf(&b, "    %s %s\n", ars[a].names[m],
                           ars[a].pulled[m] ? "[pulled]" : "[skipped]");
        }
    }
    buf_puts(&b, "\nSymbols:\n");
    for (int i = 0; i < gt->n; i++)
        buf_printf(&b, "  0x%016" PRIx64 " %c %s\n", gt->g[i].addr,
                   gt->g[i].is_func ? 'T' : 'D', gt->g[i].name);
    write_file(path, b.data, b.len);
    buf_free(&b);
}

int main(int argc, char **argv) {
    const Target *t = target_from_argv0(argv[0], "ld");
    const char *out = "a.out";
    const char *entry_name = "_start";
    const char *tn = NULL;
    const char *map_path = NULL;
    const char *files[256];
    const char *forced[64];
    int nforced = 0;
    int nfiles = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-o") && i + 1 < argc) out = argv[++i];
        else if (!strcmp(argv[i], "-e") && i + 1 < argc) entry_name = argv[++i];
        else if (!strcmp(argv[i], "--entry") && i + 1 < argc) entry_name = argv[++i];
        else if (!strcmp(argv[i], "-Map") && i + 1 < argc) map_path = argv[++i];
        else if (starts_with(argv[i], "-Map=")) map_path = argv[i] + 5;
        else if (!strcmp(argv[i], "-u") && i + 1 < argc) {
            if (nforced < 64) forced[nforced++] = argv[++i];
        } else if (!strcmp(argv[i], "--target") && i + 1 < argc) tn = argv[++i];
        else if (starts_with(argv[i], "--target=")) tn = argv[i] + 9;
        else if (!strcmp(argv[i], "-v")) {}
        else if (argv[i][0] == '-' && argv[i][1]) {
            /* ignore -L/-l/-static/-nostdlib style switches */
        } else if (nfiles < 256) files[nfiles++] = argv[i];
    }
    if (tn) t = target_by_name(tn);
    if (nfiles == 0) {
        fprintf(stderr,
                "usage: myld [--target=ARCH] [-o out] [-e sym] [-Map file] "
                "[-u sym] objects...\n");
        return 1;
    }

    Input *in = NULL;
    int nin = 0, capin = 0;
    Archive *ars = NULL;
    int nars = 0, capars = 0;
    for (int i = 0; i < nfiles; i++) {
        if (ends_with(files[i], ".a")) {
            if (add_archive(&ars, &nars, &capars, files[i]) != 0) {
                fprintf(stderr, "myld: cannot read archive '%s'\n", files[i]);
                return 1;
            }
            continue;
        }
        Obj o;
        if (obj_read_elf(files[i], &o) != 0) {
            fprintf(stderr, "myld: cannot read '%s'\n", files[i]);
            return 1;
        }
        add_object(&in, &nin, &capin, o, files[i]);
    }

    /* ---- pull archive members that satisfy still-undefined symbols ---- */
    for (;;) {
        char **defined = NULL;
        int nd = 0, cd = 0;
        for (int i = 0; i < nin; i++)
            for (int k = 0; k < in[i].obj.nsyms; k++) {
                ObjSym *s = &in[i].obj.syms[k];
                if (s->sec >= 0 && s->global) str_add(&defined, &nd, &cd, s->name);
            }
        char **needed = NULL;
        int nn = 0, cn = 0;
        str_add(&needed, &nn, &cn, entry_name);
        for (int i = 0; i < nforced; i++) str_add(&needed, &nn, &cn, forced[i]);
        for (int i = 0; i < nin; i++) {
            Obj *o = &in[i].obj;
            for (int k = 0; k < o->nfix; k++) {
                ObjSym *ls = obj_find_sym(o, o->fix[k].sym);
                if (ls && ls->sec >= 0) continue; /* resolved in-object */
                if (str_has(defined, nd, o->fix[k].sym)) continue;
                str_add(&needed, &nn, &cn, o->fix[k].sym);
            }
        }
        int changed = 0;
        for (int a = 0; a < nars; a++) {
            Archive *ar = &ars[a];
            for (int m = 0; m < ar->count; m++) {
                if (ar->pulled[m]) continue;
                int want = 0;
                for (int k = 0; k < ar->objs[m].nsyms; k++) {
                    ObjSym *s = &ar->objs[m].syms[k];
                    if (s->sec < 0 || !s->global) continue;
                    if (str_has(needed, nn, s->name) &&
                        !str_has(defined, nd, s->name)) {
                        want = 1;
                        break;
                    }
                }
                if (!want) continue;
                char label[1024];
                snprintf(label, sizeof label, "%s(%s)", ar->path, ar->names[m]);
                add_object(&in, &nin, &capin, ar->objs[m], label);
                ar->pulled[m] = 1;
                changed = 1;
            }
        }
        str_free(defined, nd);
        str_free(needed, nn);
        if (!changed) break;
    }
    for (int a = 0; a < nars; a++)
        for (int m = 0; m < ars[a].count; m++)
            if (!ars[a].pulled[m]) obj_free(&ars[a].objs[m]);
    if (nin == 0) {
        fprintf(stderr, "myld: no input objects (archives supplied nothing)\n");
        return 1;
    }
    if (!t) t = target_by_emach(in[0].obj.emach);
    if (!t) {
        fprintf(stderr, "myld: unknown machine %d\n", in[0].obj.emach);
        return 1;
    }
    log_open("myld", t->name);
    LOG("command line: myld --target=%s -o %s -e %s", t->name, out, entry_name);
    for (int i = 0; i < nin; i++) {
        if (in[i].obj.emach != t->emach) {
            fprintf(stderr, "myld: %s has machine %d, expected %d\n", in[i].path,
                    in[i].obj.emach, t->emach);
            return 1;
        }
        LOG("input %s: text=%zu init=%zu fini=%zu rodata=%zu data=%zu bss=%" PRIu64
            " syms=%d relocs=%d",
            in[i].path, in[i].obj.sec[SEC_TEXT].len, in[i].obj.sec[SEC_INIT].len,
            in[i].obj.sec[SEC_FINI].len, in[i].obj.sec[SEC_RODATA].len,
            in[i].obj.sec[SEC_DATA].len, in[i].obj.bss_size, in[i].obj.nsyms,
            in[i].obj.nfix);
    }

    /* ---- layout sections ---- */
    uint64_t text_cursor = 0, ro_cursor = 0, data_cursor = 0, bss_cursor = 0;
    uint64_t init_cursor = 0, fini_cursor = 0;
    for (int i = 0; i < nin; i++) {
        text_cursor = align_up(text_cursor, 16);
        in[i].sec_off[SEC_TEXT] = text_cursor;
        text_cursor += in[i].obj.sec[SEC_TEXT].len;
        init_cursor = align_up(init_cursor, 4);
        in[i].sec_off[SEC_INIT] = init_cursor;
        init_cursor += in[i].obj.sec[SEC_INIT].len;
        fini_cursor = align_up(fini_cursor, 4);
        in[i].sec_off[SEC_FINI] = fini_cursor;
        fini_cursor += in[i].obj.sec[SEC_FINI].len;
        ro_cursor = align_up(ro_cursor, 8);
        in[i].sec_off[SEC_RODATA] = ro_cursor;
        ro_cursor += in[i].obj.sec[SEC_RODATA].len;
        data_cursor = align_up(data_cursor, 8);
        in[i].sec_off[SEC_DATA] = data_cursor;
        data_cursor += in[i].obj.sec[SEC_DATA].len;
        bss_cursor = align_up(bss_cursor, 8);
        in[i].sec_off[SEC_BSS] = bss_cursor;
        bss_cursor += in[i].obj.bss_size;
    }

    uint64_t base = t->load_base;
    uint64_t hdrs = sizeof(Elf64_Ehdr) + 2 * sizeof(Elf64_Phdr);
    uint64_t text_file = align_up(hdrs, 16);
    uint64_t init_file = align_up(text_file + text_cursor, 4);
    uint64_t fini_file = align_up(init_file + init_cursor, 4);
    uint64_t ro_file = align_up(fini_file + fini_cursor, 8);
    uint64_t data_file = align_up(ro_file + ro_cursor, 4096);
    uint64_t data_vaddr = base + data_file;
    uint64_t bss_vaddr = data_vaddr + align_up(data_cursor, 16);
    uint64_t text_vaddr = base + text_file;
    uint64_t init_vaddr = base + init_file;
    uint64_t fini_vaddr = base + fini_file;
    uint64_t ro_vaddr = base + ro_file;

    uint64_t sec_addr_static[SEC_COUNT] = {text_vaddr, ro_vaddr, data_vaddr,
                                           bss_vaddr,  init_vaddr, fini_vaddr};
    for (int i = 0; i < nin; i++)
        for (int s = 0; s < SEC_COUNT; s++)
            in[i].sec_addr[s] = sec_addr_static[s] + in[i].sec_off[s];

    /* ---- global symbol table ---- */
    GSymTab gt;
    memset(&gt, 0, sizeof gt);
    for (int i = 0; i < nin; i++) {
        Obj *o = &in[i].obj;
        for (int k = 0; k < o->nsyms; k++) {
            ObjSym *s = &o->syms[k];
            if (s->sec < 0 || !s->global) continue;
            gsym_add(&gt, s->name, in[i].sec_addr[s->sec] + s->off, s->sec,
                     s->is_func);
        }
    }
    GSymbol *entry = gsym_find(&gt, entry_name);
    if (!entry) {
        fprintf(stderr, "myld: entry symbol '%s' not found\n", entry_name);
        return 1;
    }
    LOG("entry %s at 0x%" PRIx64, entry_name, entry->addr);
    LOG("layout text=0x%" PRIx64 " init=0x%" PRIx64 " fini=0x%" PRIx64
        " rodata=0x%" PRIx64 " data=0x%" PRIx64 " bss=0x%" PRIx64,
        text_vaddr, init_vaddr, fini_vaddr, ro_vaddr, data_vaddr, bss_vaddr);

    /* ---- build file image ---- */
    Buf file;
    buf_init(&file);
    buf_reserve(&file, (size_t)(data_file + data_cursor + 4096));
    Elf64_Ehdr eh;
    memset(&eh, 0, sizeof eh);
    buf_add(&file, &eh, sizeof eh);
    Elf64_Phdr ph[2];
    memset(ph, 0, sizeof ph);
    buf_add(&file, ph, sizeof ph);
    buf_align(&file, 16, 0);
    for (int i = 0; i < nin; i++) {
        while (file.len - text_file < in[i].sec_off[SEC_TEXT]) buf_putc(&file, 0);
        buf_add(&file, in[i].obj.sec[SEC_TEXT].data, in[i].obj.sec[SEC_TEXT].len);
    }
    buf_align(&file, 4, 0);
    for (int i = 0; i < nin; i++) {
        while (file.len - init_file < in[i].sec_off[SEC_INIT]) buf_putc(&file, 0);
        buf_add(&file, in[i].obj.sec[SEC_INIT].data, in[i].obj.sec[SEC_INIT].len);
    }
    buf_align(&file, 4, 0);
    for (int i = 0; i < nin; i++) {
        while (file.len - fini_file < in[i].sec_off[SEC_FINI]) buf_putc(&file, 0);
        buf_add(&file, in[i].obj.sec[SEC_FINI].data, in[i].obj.sec[SEC_FINI].len);
    }
    buf_align(&file, 8, 0);
    for (int i = 0; i < nin; i++) {
        while (file.len - ro_file < in[i].sec_off[SEC_RODATA]) buf_putc(&file, 0);
        buf_add(&file, in[i].obj.sec[SEC_RODATA].data,
                in[i].obj.sec[SEC_RODATA].len);
    }
    buf_align(&file, 4096, 0);
    for (int i = 0; i < nin; i++) {
        while (file.len - data_file < in[i].sec_off[SEC_DATA]) buf_putc(&file, 0);
        buf_add(&file, in[i].obj.sec[SEC_DATA].data, in[i].obj.sec[SEC_DATA].len);
    }

    /* ---- resolve relocations ---- */
    int nrel = 0, nerr = 0;
    for (int i = 0; i < nin; i++) {
        Obj *o = &in[i].obj;
        for (int k = 0; k < o->nfix; k++) {
            Fixup *f = &o->fix[k];
            ObjSym *ls = obj_find_sym(o, f->sym);
            uint64_t S = 0;
            int found = 0;
            if (ls && ls->sec >= 0) {
                S = in[i].sec_addr[ls->sec] + ls->off;
                found = 1;
            } else {
                GSymbol *g = gsym_find(&gt, f->sym);
                if (g) { S = g->addr; found = 1; }
            }
            if (!found) {
                fprintf(stderr, "myld: undefined symbol '%s' referenced in %s\n",
                        f->sym, in[i].path);
                LOG("undefined symbol '%s' referenced in %s", f->sym, in[i].path);
                nerr++;
                continue;
            }
            S += (uint64_t)f->addend;
            uint64_t P = in[i].sec_addr[f->sec] + f->off;
            if (f->sec == SEC_TEXT || f->sec == SEC_RODATA || f->sec == SEC_DATA ||
                f->sec == SEC_INIT || f->sec == SEC_FINI) {
                uint64_t fo = P - base; /* alloc sections are mapped 1:1 */
                uint64_t need = f->type == FIX_ABS64 ? 8 : 16;
                if (fo + need > file.len) {
                    fprintf(stderr, "myld: relocation outside image\n");
                    nerr++;
                    continue;
                }
                unsigned char *p = file.data + fo;
                if (f->type == FIX_BRANCH) {
                    if (!t->patch_branch(p, f->size, (int64_t)S, (int64_t)P)) {
                        fprintf(stderr, "myld: branch displacement out of range "
                                "(symbol '%s', offset %lld)\n", f->sym,
                                (long long)(S - P));
                        LOG("branch out of range: %s d=%lld", f->sym,
                            (long long)(S - P));
                        nerr++;
                    }
                } else if (f->type == FIX_ABS_INSN) {
                    t->patch_abs(p, f->size, (int64_t)S);
                } else if (f->type == FIX_ABS64) {
                    put_u64(p, S);
                }
                nrel++;
            }
        }
    }
    if (nerr) {
        fprintf(stderr, "myld: %d unresolved relocation(s)\n", nerr);
        return 1;
    }

    /* ---- symbol table + section headers ---- */
    Buf strtab, symtab, shstrtab;
    buf_init(&strtab);
    buf_init(&symtab);
    buf_init(&shstrtab);
    buf_putc(&strtab, 0);
    {
        Elf64_Sym nul;
        memset(&nul, 0, sizeof nul);
        buf_add(&symtab, &nul, sizeof nul);
    }
    typedef struct { const char *name; uint64_t val; uint64_t sz; int sec; int global; int isf; } SR;
    SR *srs = NULL;
    int nsr = 0, capsr = 0;
    for (int i = 0; i < nin; i++) {
        Obj *o = &in[i].obj;
        for (int k = 0; k < o->nsyms; k++) {
            ObjSym *s = &o->syms[k];
            if (s->sec < 0) continue;
            if (nsr == capsr) {
                capsr = capsr ? capsr * 2 : 32;
                srs = (SR *)xrealloc(srs, (size_t)capsr * sizeof *srs);
            }
            srs[nsr].name = s->name;
            srs[nsr].val = in[i].sec_addr[s->sec] + s->off;
            srs[nsr].sz = s->size;
            srs[nsr].sec = s->sec;
            srs[nsr].global = s->global;
            srs[nsr].isf = s->is_func;
            nsr++;
        }
    }
    int first_global = 1;
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < nsr; i++) {
            if (pass == 0 ? srs[i].global : !srs[i].global) continue;
            Elf64_Sym es;
            memset(&es, 0, sizeof es);
            es.st_name = (uint32_t)strtab.len;
            buf_puts(&strtab, srs[i].name);
            buf_putc(&strtab, 0);
            es.st_info = ELF64_ST_INFO(srs[i].global ? STB_GLOBAL : STB_LOCAL,
                                       srs[i].isf ? STT_FUNC : STT_OBJECT);
            es.st_shndx = (Elf64_Half)(1 + srs[i].sec);
            es.st_value = srs[i].val;
            es.st_size = srs[i].sz;
            buf_add(&symtab, &es, sizeof es);
            if (pass == 1 && first_global == 1) first_global = i + 2;
        }
    }
    /* recompute first_global robustly */
    first_global = 1;
    for (int i = 0; i < nsr; i++)
        if (!srs[i].global) first_global++;

    static const char *shnames[10] = {"",     ".text",  ".rodata", ".data",
                                      ".bss", ".init",  ".fini",   ".symtab",
                                      ".strtab", ".shstrtab"};
    int shoff[10];
    buf_putc(&shstrtab, 0);
    for (int i = 1; i < 10; i++) {
        shoff[i] = (int)shstrtab.len;
        buf_puts(&shstrtab, shnames[i]);
        buf_putc(&shstrtab, 0);
    }
    shoff[0] = 0;
    uint64_t off_symtab = align_up(file.len, 8);
    buf_align(&file, 8, 0);
    buf_add(&file, symtab.data, symtab.len);
    uint64_t off_strtab = file.len;
    buf_add(&file, strtab.data, strtab.len);
    uint64_t off_shstrtab = file.len;
    buf_add(&file, shstrtab.data, shstrtab.len);
    uint64_t off_sh = align_up(file.len, 8);
    buf_align(&file, 8, 0);

    Elf64_Shdr sh[10];
    memset(sh, 0, sizeof sh);
    sh[1].sh_name = (uint32_t)shoff[1];
    sh[1].sh_type = SHT_PROGBITS;
    sh[1].sh_flags = SHF_ALLOC | SHF_EXECINSTR;
    sh[1].sh_addr = text_vaddr;
    sh[1].sh_offset = text_file;
    sh[1].sh_size = text_cursor;
    sh[1].sh_addralign = 16;
    sh[2].sh_name = (uint32_t)shoff[2];
    sh[2].sh_type = SHT_PROGBITS;
    sh[2].sh_flags = SHF_ALLOC;
    sh[2].sh_addr = ro_vaddr;
    sh[2].sh_offset = ro_file;
    sh[2].sh_size = ro_cursor;
    sh[2].sh_addralign = 8;
    sh[3].sh_name = (uint32_t)shoff[3];
    sh[3].sh_type = SHT_PROGBITS;
    sh[3].sh_flags = SHF_ALLOC | SHF_WRITE;
    sh[3].sh_addr = data_vaddr;
    sh[3].sh_offset = data_file;
    sh[3].sh_size = data_cursor;
    sh[3].sh_addralign = 8;
    sh[4].sh_name = (uint32_t)shoff[4];
    sh[4].sh_type = SHT_NOBITS;
    sh[4].sh_flags = SHF_ALLOC | SHF_WRITE;
    sh[4].sh_addr = bss_vaddr;
    sh[4].sh_offset = data_file + data_cursor;
    sh[4].sh_size = bss_cursor;
    sh[4].sh_addralign = 8;
    sh[5].sh_name = (uint32_t)shoff[5];
    sh[5].sh_type = SHT_PROGBITS;
    sh[5].sh_flags = SHF_ALLOC | SHF_EXECINSTR;
    sh[5].sh_addr = init_vaddr;
    sh[5].sh_offset = init_file;
    sh[5].sh_size = init_cursor;
    sh[5].sh_addralign = 4;
    sh[6].sh_name = (uint32_t)shoff[6];
    sh[6].sh_type = SHT_PROGBITS;
    sh[6].sh_flags = SHF_ALLOC | SHF_EXECINSTR;
    sh[6].sh_addr = fini_vaddr;
    sh[6].sh_offset = fini_file;
    sh[6].sh_size = fini_cursor;
    sh[6].sh_addralign = 4;
    sh[7].sh_name = (uint32_t)shoff[7];
    sh[7].sh_type = SHT_SYMTAB;
    sh[7].sh_offset = off_symtab;
    sh[7].sh_size = symtab.len;
    sh[7].sh_link = 8;
    sh[7].sh_info = (uint32_t)first_global;
    sh[7].sh_addralign = 8;
    sh[7].sh_entsize = sizeof(Elf64_Sym);
    sh[8].sh_name = (uint32_t)shoff[8];
    sh[8].sh_type = SHT_STRTAB;
    sh[8].sh_offset = off_strtab;
    sh[8].sh_size = strtab.len;
    sh[8].sh_addralign = 1;
    sh[9].sh_name = (uint32_t)shoff[9];
    sh[9].sh_type = SHT_STRTAB;
    sh[9].sh_offset = off_shstrtab;
    sh[9].sh_size = shstrtab.len;
    sh[9].sh_addralign = 1;
    buf_add(&file, sh, sizeof sh);

    /* ELF header */
    eh.e_ident[EI_MAG0] = ELFMAG0;
    eh.e_ident[EI_MAG1] = ELFMAG1;
    eh.e_ident[EI_MAG2] = ELFMAG2;
    eh.e_ident[EI_MAG3] = ELFMAG3;
    eh.e_ident[EI_CLASS] = ELFCLASS64;
    eh.e_ident[EI_DATA] = ELFDATA2LSB;
    eh.e_ident[EI_VERSION] = EV_CURRENT;
    eh.e_ident[EI_OSABI] = ELFOSABI_SYSV;
    eh.e_type = ET_EXEC;
    eh.e_machine = (Elf64_Half)t->emach;
    eh.e_version = EV_CURRENT;
    eh.e_entry = entry->addr;
    eh.e_phoff = sizeof(Elf64_Ehdr);
    eh.e_shoff = off_sh;
    eh.e_ehsize = sizeof(Elf64_Ehdr);
    eh.e_phentsize = sizeof(Elf64_Phdr);
    eh.e_phnum = 2;
    eh.e_shentsize = sizeof(Elf64_Shdr);
    eh.e_shnum = 10;
    eh.e_shstrndx = 9;
    memcpy(file.data, &eh, sizeof eh);

    uint64_t rx_end_file = ro_file + ro_cursor;
    ph[0].p_type = PT_LOAD;
    ph[0].p_flags = PF_R | PF_X;
    ph[0].p_offset = 0;
    ph[0].p_vaddr = base;
    ph[0].p_paddr = base;
    ph[0].p_filesz = rx_end_file;
    ph[0].p_memsz = rx_end_file;
    ph[0].p_align = 0x1000;
    ph[1].p_type = PT_LOAD;
    ph[1].p_flags = PF_R | PF_W;
    ph[1].p_offset = data_file;
    ph[1].p_vaddr = data_vaddr;
    ph[1].p_paddr = data_vaddr;
    ph[1].p_filesz = data_cursor;
    ph[1].p_memsz = align_up(data_cursor, 16) + bss_cursor;
    ph[1].p_align = 0x1000;
    memcpy(file.data + sizeof(Elf64_Ehdr), ph, sizeof ph);

    int rc = write_file(out, file.data, file.len);
    if (rc == 0) {
        chmod(out, 0755);
        LOG("wrote %s: text=%" PRIu64 " init=%" PRIu64 " fini=%" PRIu64
            " rodata=%" PRIu64 " data=%" PRIu64 " bss=%" PRIu64
            " relocs=%d symbols=%d entry=0x%" PRIx64,
            out, text_cursor, init_cursor, fini_cursor, ro_cursor, data_cursor,
            bss_cursor, nrel, nsr, entry->addr);
        if (map_path) {
            write_map(map_path, in, nin, ars, nars, text_cursor, ro_cursor,
                      data_cursor, bss_cursor, init_cursor, fini_cursor,
                      text_vaddr, ro_vaddr, data_vaddr, bss_vaddr, init_vaddr,
                      fini_vaddr, &gt, entry_name);
            LOG("wrote link map %s", map_path);
        }
    } else
        fprintf(stderr, "myld: cannot write %s\n", out);
    buf_free(&file);
    buf_free(&strtab);
    buf_free(&symtab);
    buf_free(&shstrtab);
    free(srs);
    for (int i = 0; i < nin; i++) {
        obj_free(&in[i].obj);
        free(in[i].path);
    }
    free(in);
    for (int a = 0; a < nars; a++) {
        for (int m = 0; m < ars[a].count; m++) free(ars[a].names[m]);
        free(ars[a].names);
        free(ars[a].objs);
        free(ars[a].pulled);
        free(ars[a].path);
    }
    free(ars);
    for (int i = 0; i < gt.n; i++) free(gt.g[i].name);
    free(gt.g);
    log_close();
    return rc == 0 ? 0 : 1;
}
