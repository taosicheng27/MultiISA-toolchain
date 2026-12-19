/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * obj.c - ELF64 relocatable object emission/parsing and ar archives.
 */
#include "obj.h"

#include <elf.h>

const char *sec_name(int sec) {
    switch (sec) {
    case SEC_TEXT: return ".text";
    case SEC_RODATA: return ".rodata";
    case SEC_DATA: return ".data";
    case SEC_BSS: return ".bss";
    case SEC_INIT: return ".init";
    case SEC_FINI: return ".fini";
    default: return "?";
    }
}

void obj_init(Obj *o, int emach) {
    memset(o, 0, sizeof *o);
    o->emach = emach;
    for (int i = 0; i < SEC_COUNT; i++) buf_init(&o->sec[i]);
}

void obj_free(Obj *o) {
    for (int i = 0; i < SEC_COUNT; i++) buf_free(&o->sec[i]);
    free(o->syms);
    free(o->fix);
    memset(o, 0, sizeof *o);
}

ObjSym *obj_add_sym(Obj *o, const char *name, int sec, uint64_t off, int global,
                    int is_func) {
    if (o->nsyms == o->capsyms) {
        o->capsyms = o->capsyms ? o->capsyms * 2 : 16;
        o->syms = (ObjSym *)xrealloc(o->syms, (size_t)o->capsyms * sizeof *o->syms);
    }
    ObjSym *s = &o->syms[o->nsyms++];
    memset(s, 0, sizeof *s);
    snprintf(s->name, sizeof s->name, "%s", name);
    s->sec = sec;
    s->off = off;
    s->global = global;
    s->is_func = is_func;
    return s;
}

ObjSym *obj_find_sym(Obj *o, const char *name) {
    for (int i = 0; i < o->nsyms; i++)
        if (strcmp(o->syms[i].name, name) == 0) return &o->syms[i];
    return NULL;
}

void obj_add_fix(Obj *o, int sec, uint32_t off, int type, const char *sym,
                 int64_t addend, int size) {
    if (o->nfix == o->capfix) {
        o->capfix = o->capfix ? o->capfix * 2 : 16;
        o->fix = (Fixup *)xrealloc(o->fix, (size_t)o->capfix * sizeof *o->fix);
    }
    Fixup *f = &o->fix[o->nfix++];
    memset(f, 0, sizeof *f);
    f->sec = sec;
    f->off = off;
    f->type = type;
    f->size = size;
    f->addend = addend;
    snprintf(f->sym, sizeof f->sym, "%s", sym);
}

/* ------------------------------------------------------------------ */
/* relocatable writer                                                  */
/* ------------------------------------------------------------------ */
enum {
    OS_NULL = 0,
    OS_TEXT,
    OS_RODATA,
    OS_DATA,
    OS_BSS,
    OS_INIT,
    OS_FINI,
    OS_RELA_TEXT,
    OS_RELA_DATA,
    OS_RELA_INIT,
    OS_RELA_FINI,
    OS_RELA_RODATA,
    OS_SYMTAB,
    OS_STRTAB,
    OS_SHSTRTAB,
    OS_COUNT
};

typedef struct {
    const char *name;
    int sec; /* SEC_* or -1 */
    uint64_t off, size;
    int global, is_func;
} SymRec;

static int symrec_cmp(const void *a, const void *b) {
    const SymRec *x = (const SymRec *)a, *y = (const SymRec *)b;
    if (x->global != y->global) return x->global - y->global;
    /* Sort by name as well so the emitted symbol table is stable across
     * runs and libc implementations (qsort is not stable). */
    return strcmp(x->name, y->name);
}

int obj_write_elf(const Obj *o, const char *path) {
    static const char *names[OS_COUNT] = {
        "",           ".text",      ".rodata",    ".data",
        ".bss",       ".init",      ".fini",      ".rela.text",
        ".rela.data", ".rela.init", ".rela.fini", ".rela.rodata",
        ".symtab",    ".strtab",    ".shstrtab"};

    Buf shstr, str, symtab;
    buf_init(&shstr);
    buf_init(&str);
    buf_init(&symtab);
    uint32_t shstr_off[OS_COUNT];
    buf_putc(&shstr, 0);
    for (int i = 1; i < OS_COUNT; i++) {
        shstr_off[i] = (uint32_t)shstr.len;
        buf_puts(&shstr, names[i]);
        buf_putc(&shstr, 0);
    }
    shstr_off[0] = 0;

    /* collect symbols: object definitions first, then undefined refs */
    SymRec *recs = NULL;
    int nrec = 0, cap = 0;
    for (int i = 0; i < o->nsyms; i++) {
        const ObjSym *s = &o->syms[i];
        if (nrec == cap) {
            cap = cap ? cap * 2 : 16;
            recs = (SymRec *)xrealloc(recs, (size_t)cap * sizeof *recs);
        }
        SymRec *r = &recs[nrec++];
        r->name = s->name;
        r->sec = s->sec;
        r->off = s->off;
        r->size = s->size;
        r->global = s->global || s->sec < 0;
        r->is_func = s->is_func;
    }
    for (int i = 0; i < o->nfix; i++) {
        int found = 0;
        for (int j = 0; j < nrec; j++)
            if (strcmp(recs[j].name, o->fix[i].sym) == 0) { found = 1; break; }
        if (!found) {
            if (nrec == cap) {
                cap = cap ? cap * 2 : 16;
                recs = (SymRec *)xrealloc(recs, (size_t)cap * sizeof *recs);
            }
            SymRec *r = &recs[nrec++];
            r->name = o->fix[i].sym;
            r->sec = -1;
            r->off = 0;
            r->size = 0;
            r->global = 1;
            r->is_func = 0;
        }
    }
    if (nrec > 1) qsort(recs, (size_t)nrec, sizeof *recs, symrec_cmp);
    int first_global = 1;
    while (first_global - 1 < nrec && !recs[first_global - 1].global) first_global++;

    /* symbol and string table */
    Elf64_Sym nullsym;
    memset(&nullsym, 0, sizeof nullsym);
    buf_add(&symtab, &nullsym, sizeof nullsym);
    buf_putc(&str, 0);
    uint32_t *name_off = (uint32_t *)xcalloc((size_t)(nrec ? nrec : 1), sizeof(uint32_t));
    for (int i = 0; i < nrec; i++) {
        name_off[i] = (uint32_t)str.len;
        buf_puts(&str, recs[i].name);
        buf_putc(&str, 0);
    }
    for (int i = 0; i < nrec; i++) {
        Elf64_Sym s;
        memset(&s, 0, sizeof s);
        s.st_name = name_off[i];
        int bind = recs[i].global ? STB_GLOBAL : STB_LOCAL;
        int type = recs[i].is_func ? STT_FUNC : STT_OBJECT;
        if (recs[i].sec < 0) type = STT_NOTYPE;
        s.st_info = ELF64_ST_INFO(bind, type);
        if (recs[i].sec < 0) {
            s.st_shndx = SHN_UNDEF;
        } else {
            s.st_shndx = (Elf64_Half)(OS_TEXT + recs[i].sec);
            s.st_value = recs[i].off;
            s.st_size = recs[i].size;
        }
        buf_add(&symtab, &s, sizeof s);
    }
    /* relocation sections */
    Buf rela_text, rela_data, rela_rodata, rela_init, rela_fini;
    buf_init(&rela_text);
    buf_init(&rela_data);
    buf_init(&rela_rodata);
    buf_init(&rela_init);
    buf_init(&rela_fini);
    for (int i = 0; i < o->nfix; i++) {
        const Fixup *f = &o->fix[i];
        int si = -1;
        for (int j = 0; j < nrec; j++)
            if (strcmp(recs[j].name, f->sym) == 0) { si = j + 1; break; }
        if (si < 0) continue;
        Elf64_Rela r;
        memset(&r, 0, sizeof r);
        r.r_offset = f->off;
        r.r_info = ELF64_R_INFO((Elf64_Xword)si, (Elf64_Xword)f->type);
        r.r_addend = f->addend;
        if (f->sec == SEC_TEXT) buf_add(&rela_text, &r, sizeof r);
        else if (f->sec == SEC_DATA) buf_add(&rela_data, &r, sizeof r);
        else if (f->sec == SEC_RODATA) buf_add(&rela_rodata, &r, sizeof r);
        else if (f->sec == SEC_INIT) buf_add(&rela_init, &r, sizeof r);
        else if (f->sec == SEC_FINI) buf_add(&rela_fini, &r, sizeof r);
    }

    /* file layout */
    Buf file;
    buf_init(&file);
    buf_reserve(&file, 4096);
    Elf64_Ehdr eh;
    memset(&eh, 0, sizeof eh);
    /* placeholders filled after layout */
    buf_add(&file, &eh, sizeof eh);

    uint64_t off_text = align_up(file.len, 16);
    buf_align(&file, 16, 0);
    buf_add(&file, o->sec[SEC_TEXT].data, o->sec[SEC_TEXT].len);
    uint64_t off_init = align_up(file.len, 16);
    buf_align(&file, 16, 0);
    buf_add(&file, o->sec[SEC_INIT].data, o->sec[SEC_INIT].len);
    uint64_t off_fini = align_up(file.len, 16);
    buf_align(&file, 16, 0);
    buf_add(&file, o->sec[SEC_FINI].data, o->sec[SEC_FINI].len);
    uint64_t off_rodata = align_up(file.len, 8);
    buf_align(&file, 8, 0);
    buf_add(&file, o->sec[SEC_RODATA].data, o->sec[SEC_RODATA].len);
    uint64_t off_data = align_up(file.len, 8);
    buf_align(&file, 8, 0);
    buf_add(&file, o->sec[SEC_DATA].data, o->sec[SEC_DATA].len);
    uint64_t off_rela_text = align_up(file.len, 8);
    buf_align(&file, 8, 0);
    buf_add(&file, rela_text.data, rela_text.len);
    uint64_t off_rela_data = align_up(file.len, 8);
    buf_align(&file, 8, 0);
    buf_add(&file, rela_data.data, rela_data.len);
    uint64_t off_rela_rodata = align_up(file.len, 8);
    buf_align(&file, 8, 0);
    buf_add(&file, rela_rodata.data, rela_rodata.len);
    uint64_t off_rela_init = align_up(file.len, 8);
    buf_align(&file, 8, 0);
    buf_add(&file, rela_init.data, rela_init.len);
    uint64_t off_rela_fini = align_up(file.len, 8);
    buf_align(&file, 8, 0);
    buf_add(&file, rela_fini.data, rela_fini.len);
    uint64_t off_symtab = align_up(file.len, 8);
    buf_align(&file, 8, 0);
    buf_add(&file, symtab.data, symtab.len);
    uint64_t off_strtab = file.len;
    buf_add(&file, str.data, str.len);
    uint64_t off_shstr = file.len;
    buf_add(&file, shstr.data, shstr.len);
    uint64_t off_sh = align_up(file.len, 8);
    buf_align(&file, 8, 0);

    Elf64_Shdr sh[OS_COUNT];
    memset(sh, 0, sizeof sh);
    sh[OS_TEXT].sh_name = shstr_off[OS_TEXT];
    sh[OS_TEXT].sh_type = SHT_PROGBITS;
    sh[OS_TEXT].sh_flags = SHF_ALLOC | SHF_EXECINSTR;
    sh[OS_TEXT].sh_offset = off_text;
    sh[OS_TEXT].sh_size = o->sec[SEC_TEXT].len;
    sh[OS_TEXT].sh_addralign = 16;
    sh[OS_RODATA].sh_name = shstr_off[OS_RODATA];
    sh[OS_RODATA].sh_type = SHT_PROGBITS;
    sh[OS_RODATA].sh_flags = SHF_ALLOC;
    sh[OS_RODATA].sh_offset = off_rodata;
    sh[OS_RODATA].sh_size = o->sec[SEC_RODATA].len;
    sh[OS_RODATA].sh_addralign = 8;
    sh[OS_DATA].sh_name = shstr_off[OS_DATA];
    sh[OS_DATA].sh_type = SHT_PROGBITS;
    sh[OS_DATA].sh_flags = SHF_ALLOC | SHF_WRITE;
    sh[OS_DATA].sh_offset = off_data;
    sh[OS_DATA].sh_size = o->sec[SEC_DATA].len;
    sh[OS_DATA].sh_addralign = 8;
    sh[OS_BSS].sh_name = shstr_off[OS_BSS];
    sh[OS_BSS].sh_type = SHT_NOBITS;
    sh[OS_BSS].sh_flags = SHF_ALLOC | SHF_WRITE;
    sh[OS_BSS].sh_offset = off_data + o->sec[SEC_DATA].len;
    sh[OS_BSS].sh_size = o->bss_size;
    sh[OS_BSS].sh_addralign = 8;
    sh[OS_INIT].sh_name = shstr_off[OS_INIT];
    sh[OS_INIT].sh_type = SHT_PROGBITS;
    sh[OS_INIT].sh_flags = SHF_ALLOC | SHF_EXECINSTR;
    sh[OS_INIT].sh_offset = off_init;
    sh[OS_INIT].sh_size = o->sec[SEC_INIT].len;
    sh[OS_INIT].sh_addralign = 4;
    sh[OS_FINI].sh_name = shstr_off[OS_FINI];
    sh[OS_FINI].sh_type = SHT_PROGBITS;
    sh[OS_FINI].sh_flags = SHF_ALLOC | SHF_EXECINSTR;
    sh[OS_FINI].sh_offset = off_fini;
    sh[OS_FINI].sh_size = o->sec[SEC_FINI].len;
    sh[OS_FINI].sh_addralign = 4;
    sh[OS_RELA_TEXT].sh_name = shstr_off[OS_RELA_TEXT];
    sh[OS_RELA_TEXT].sh_type = SHT_RELA;
    sh[OS_RELA_TEXT].sh_offset = off_rela_text;
    sh[OS_RELA_TEXT].sh_size = rela_text.len;
    sh[OS_RELA_TEXT].sh_link = OS_SYMTAB;
    sh[OS_RELA_TEXT].sh_info = OS_TEXT;
    sh[OS_RELA_TEXT].sh_addralign = 8;
    sh[OS_RELA_TEXT].sh_entsize = sizeof(Elf64_Rela);
    sh[OS_RELA_DATA].sh_name = shstr_off[OS_RELA_DATA];
    sh[OS_RELA_DATA].sh_type = SHT_RELA;
    sh[OS_RELA_DATA].sh_offset = off_rela_data;
    sh[OS_RELA_DATA].sh_size = rela_data.len;
    sh[OS_RELA_DATA].sh_link = OS_SYMTAB;
    sh[OS_RELA_DATA].sh_info = OS_DATA;
    sh[OS_RELA_DATA].sh_addralign = 8;
    sh[OS_RELA_DATA].sh_entsize = sizeof(Elf64_Rela);
    sh[OS_RELA_RODATA].sh_name = shstr_off[OS_RELA_RODATA];
    sh[OS_RELA_RODATA].sh_type = SHT_RELA;
    sh[OS_RELA_RODATA].sh_offset = off_rela_rodata;
    sh[OS_RELA_RODATA].sh_size = rela_rodata.len;
    sh[OS_RELA_RODATA].sh_link = OS_SYMTAB;
    sh[OS_RELA_RODATA].sh_info = OS_RODATA;
    sh[OS_RELA_RODATA].sh_addralign = 8;
    sh[OS_RELA_RODATA].sh_entsize = sizeof(Elf64_Rela);
    sh[OS_RELA_INIT].sh_name = shstr_off[OS_RELA_INIT];
    sh[OS_RELA_INIT].sh_type = SHT_RELA;
    sh[OS_RELA_INIT].sh_offset = off_rela_init;
    sh[OS_RELA_INIT].sh_size = rela_init.len;
    sh[OS_RELA_INIT].sh_link = OS_SYMTAB;
    sh[OS_RELA_INIT].sh_info = OS_INIT;
    sh[OS_RELA_INIT].sh_addralign = 8;
    sh[OS_RELA_INIT].sh_entsize = sizeof(Elf64_Rela);
    sh[OS_RELA_FINI].sh_name = shstr_off[OS_RELA_FINI];
    sh[OS_RELA_FINI].sh_type = SHT_RELA;
    sh[OS_RELA_FINI].sh_offset = off_rela_fini;
    sh[OS_RELA_FINI].sh_size = rela_fini.len;
    sh[OS_RELA_FINI].sh_link = OS_SYMTAB;
    sh[OS_RELA_FINI].sh_info = OS_FINI;
    sh[OS_RELA_FINI].sh_addralign = 8;
    sh[OS_RELA_FINI].sh_entsize = sizeof(Elf64_Rela);
    sh[OS_SYMTAB].sh_name = shstr_off[OS_SYMTAB];
    sh[OS_SYMTAB].sh_type = SHT_SYMTAB;
    sh[OS_SYMTAB].sh_offset = off_symtab;
    sh[OS_SYMTAB].sh_size = symtab.len;
    sh[OS_SYMTAB].sh_link = OS_STRTAB;
    sh[OS_SYMTAB].sh_info = (uint32_t)first_global;
    sh[OS_SYMTAB].sh_addralign = 8;
    sh[OS_SYMTAB].sh_entsize = sizeof(Elf64_Sym);
    sh[OS_STRTAB].sh_name = shstr_off[OS_STRTAB];
    sh[OS_STRTAB].sh_type = SHT_STRTAB;
    sh[OS_STRTAB].sh_offset = off_strtab;
    sh[OS_STRTAB].sh_size = str.len;
    sh[OS_STRTAB].sh_addralign = 1;
    sh[OS_SHSTRTAB].sh_name = shstr_off[OS_SHSTRTAB];
    sh[OS_SHSTRTAB].sh_type = SHT_STRTAB;
    sh[OS_SHSTRTAB].sh_offset = off_shstr;
    sh[OS_SHSTRTAB].sh_size = shstr.len;
    sh[OS_SHSTRTAB].sh_addralign = 1;

    buf_add(&file, sh, sizeof sh);

    eh.e_ident[EI_MAG0] = ELFMAG0;
    eh.e_ident[EI_MAG1] = ELFMAG1;
    eh.e_ident[EI_MAG2] = ELFMAG2;
    eh.e_ident[EI_MAG3] = ELFMAG3;
    eh.e_ident[EI_CLASS] = ELFCLASS64;
    eh.e_ident[EI_DATA] = ELFDATA2LSB;
    eh.e_ident[EI_VERSION] = EV_CURRENT;
    eh.e_ident[EI_OSABI] = ELFOSABI_SYSV;
    eh.e_type = ET_REL;
    eh.e_machine = (Elf64_Half)o->emach;
    eh.e_version = EV_CURRENT;
    eh.e_ehsize = sizeof(Elf64_Ehdr);
    eh.e_shentsize = sizeof(Elf64_Shdr);
    eh.e_shnum = OS_COUNT;
    eh.e_shoff = off_sh;
    eh.e_shstrndx = OS_SHSTRTAB;
    memcpy(file.data, &eh, sizeof eh);

    int rc = write_file(path, file.data, file.len);
    buf_free(&file);
    buf_free(&shstr);
    buf_free(&str);
    buf_free(&symtab);
    buf_free(&rela_text);
    buf_free(&rela_data);
    buf_free(&rela_rodata);
    buf_free(&rela_init);
    buf_free(&rela_fini);
    free(recs);
    free(name_off);
    return rc;
}

/* ------------------------------------------------------------------ */
/* relocatable reader                                                  */
/* ------------------------------------------------------------------ */
/* Object files and archive members may come from untrusted input, so
 * section/data offsets are validated with mem_range_ok/mem_str_ok. */

int obj_read_elf_mem(const unsigned char *data, size_t len, Obj *o) {
    if (len < sizeof(Elf64_Ehdr)) return -1;
    if (memcmp(data, ELFMAG, SELFMAG) != 0) return -1;
    if (data[EI_CLASS] != ELFCLASS64) return -1;
    Elf64_Ehdr eh;
    memcpy(&eh, data, sizeof eh);
    if (eh.e_type != ET_REL) return -1;
    if (!mem_range_ok((size_t)eh.e_shoff,
                      (size_t)eh.e_shnum * sizeof(Elf64_Shdr), len))
        return -1;

    obj_init(o, eh.e_machine);
    size_t sh_bytes = (size_t)eh.e_shnum * sizeof(Elf64_Shdr);
    Elf64_Shdr *sh = (Elf64_Shdr *)xcalloc(eh.e_shnum ? eh.e_shnum : 1,
                                           sizeof(Elf64_Shdr));
    memcpy(sh, data + eh.e_shoff, sh_bytes);

    const char *shstr = NULL;
    size_t shstr_len = 0;
    if (eh.e_shstrndx < eh.e_shnum &&
        mem_range_ok(sh[eh.e_shstrndx].sh_offset, sh[eh.e_shstrndx].sh_size, len)) {
        shstr = (const char *)data + sh[eh.e_shstrndx].sh_offset;
        shstr_len = sh[eh.e_shstrndx].sh_size;
    }

    int sec_to_shdr[SEC_COUNT];
    for (int i = 0; i < SEC_COUNT; i++) sec_to_shdr[i] = -1;
    const Elf64_Shdr *symsh = NULL, *strsh = NULL;
    int rela_text_sh = -1, rela_data_sh = -1, rela_rodata_sh = -1;
    int rela_init_sh = -1, rela_fini_sh = -1;

    for (int i = 1; i < eh.e_shnum; i++) {
        const char *nm = mem_str_ok(shstr, shstr_len, sh[i].sh_name);
        int has_data = sh[i].sh_type != SHT_NOBITS;
        if (has_data && !mem_range_ok(sh[i].sh_offset, sh[i].sh_size, len))
            continue; /* section payload is out of range */
        if (strcmp(nm, ".text") == 0) {
            buf_add(&o->sec[SEC_TEXT], data + sh[i].sh_offset,
                    (size_t)sh[i].sh_size);
            sec_to_shdr[SEC_TEXT] = i;
        } else if (strcmp(nm, ".rodata") == 0) {
            buf_add(&o->sec[SEC_RODATA], data + sh[i].sh_offset,
                    (size_t)sh[i].sh_size);
            sec_to_shdr[SEC_RODATA] = i;
        } else if (strcmp(nm, ".data") == 0) {
            buf_add(&o->sec[SEC_DATA], data + sh[i].sh_offset,
                    (size_t)sh[i].sh_size);
            sec_to_shdr[SEC_DATA] = i;
        } else if (strcmp(nm, ".bss") == 0) {
            o->bss_size = sh[i].sh_size;
            sec_to_shdr[SEC_BSS] = i;
        } else if (strcmp(nm, ".init") == 0) {
            buf_add(&o->sec[SEC_INIT], data + sh[i].sh_offset,
                    (size_t)sh[i].sh_size);
            sec_to_shdr[SEC_INIT] = i;
        } else if (strcmp(nm, ".fini") == 0) {
            buf_add(&o->sec[SEC_FINI], data + sh[i].sh_offset,
                    (size_t)sh[i].sh_size);
            sec_to_shdr[SEC_FINI] = i;
        } else if (strcmp(nm, ".symtab") == 0) {
            symsh = &sh[i];
        } else if (strcmp(nm, ".strtab") == 0) {
            strsh = &sh[i];
        } else if (strcmp(nm, ".rela.text") == 0) {
            rela_text_sh = i;
        } else if (strcmp(nm, ".rela.data") == 0) {
            rela_data_sh = i;
        } else if (strcmp(nm, ".rela.init") == 0) {
            rela_init_sh = i;
        } else if (strcmp(nm, ".rela.fini") == 0) {
            rela_fini_sh = i;
        } else if (strcmp(nm, ".rela.rodata") == 0) {
            rela_rodata_sh = i;
        }
    }
    if (!symsh || !strsh ||
        !mem_range_ok(symsh->sh_offset, symsh->sh_size, len) ||
        !mem_range_ok(strsh->sh_offset, strsh->sh_size, len)) {
        free(sh);
        obj_free(o);
        return -1;
    }
    size_t nsym = symsh->sh_size / sizeof(Elf64_Sym);
    /* Copy out of the raw file image: section data inside an archive
     * member is not guaranteed to be 8-byte aligned, so casting would be
     * undefined behaviour on strict-alignment hosts. */
    size_t sym_bytes = nsym * sizeof(Elf64_Sym);
    Elf64_Sym *syms = xmalloc(sym_bytes ? sym_bytes : 1);
    memcpy(syms, data + symsh->sh_offset, sym_bytes);
    const char *str = (const char *)data + strsh->sh_offset;
    size_t str_len = strsh->sh_size;

    for (size_t i = 1; i < nsym; i++) {
        const char *nm = mem_str_ok(str, str_len, syms[i].st_name);
        int sec = -1;
        if (syms[i].st_shndx != SHN_UNDEF) {
            for (int s = 0; s < SEC_COUNT; s++)
                if (sec_to_shdr[s] == syms[i].st_shndx) sec = s;
            if (sec < 0) continue; /* ignore symbols in unsupported sections */
        }
        ObjSym *os = obj_add_sym(o, nm, sec, syms[i].st_value, 0, 0);
        os->global = ELF64_ST_BIND(syms[i].st_info) != STB_LOCAL;
        os->is_func = ELF64_ST_TYPE(syms[i].st_info) == STT_FUNC;
        os->size = syms[i].st_size;
    }

    {
        int shidx[5] = {rela_text_sh, rela_data_sh, rela_rodata_sh,
                        rela_init_sh, rela_fini_sh};
        int secs[5] = {SEC_TEXT, SEC_DATA, SEC_RODATA, SEC_INIT, SEC_FINI};
        for (int pass = 0; pass < 5; pass++) {
            int shi = shidx[pass];
            int sec = secs[pass];
            if (shi < 0) continue;
            if (!mem_range_ok(sh[shi].sh_offset, sh[shi].sh_size, len)) continue;
            size_t n = sh[shi].sh_size / sizeof(Elf64_Rela);
            const unsigned char *rbase = data + sh[shi].sh_offset;
            for (size_t i = 0; i < n; i++) {
                Elf64_Rela re;
                memcpy(&re, rbase + i * sizeof re, sizeof re);
                size_t si = ELF64_R_SYM(re.r_info);
                if (si >= nsym) continue;
                obj_add_fix(o, sec, (uint32_t)re.r_offset,
                            (int)ELF64_R_TYPE(re.r_info),
                            mem_str_ok(str, str_len, syms[si].st_name),
                            re.r_addend, 0);
            }
        }
    }
    free(syms);
    free(sh);
    return 0;
}

int obj_read_elf(const char *path, Obj *o) {
    size_t len = 0;
    char *p = read_file(path, &len);
    if (!p) return -1;
    int rc = obj_read_elf_mem((const unsigned char *)p, len, o);
    free(p);
    return rc;
}

/* ------------------------------------------------------------------ */
/* archives                                                            */
/* ------------------------------------------------------------------ */
static void field(unsigned char *dst, size_t width, const char *s) {
    memset(dst, ' ', width);
    size_t n = strlen(s);
    if (n > width) n = width;
    memcpy(dst, s, n);
}

static void ar_hdr_write(unsigned char h[60], const char *name, size_t size) {
    char tmp[32];
    memset(h, ' ', 60);
    field(h, 16, name);
    /* GNU ar terminates member names with '/'. */
    {
        size_t n = strlen(name);
        if (n < 16) h[n] = '/';
    }
    snprintf(tmp, sizeof tmp, "%d", 0);
    field(h + 16, 12, tmp);
    field(h + 28, 6, "0");
    field(h + 34, 6, "0");
    field(h + 40, 8, "644");
    snprintf(tmp, sizeof tmp, "%zu", size);
    field(h + 48, 10, tmp);
    h[58] = '`';
    h[59] = '\n';
}

int ar_write(const char *path, char **files, int nfiles) {
    Buf out;
    buf_init(&out);
    buf_add(&out, "!<arch>\n", 8);
    for (int i = 0; i < nfiles; i++) {
        size_t len = 0;
        char *data = read_file(files[i], &len);
        if (!data) { buf_free(&out); return -1; }
        const char *base = strrchr(files[i], '/');
        base = base ? base + 1 : files[i];
        unsigned char h[60];
        ar_hdr_write(h, base, len);
        buf_add(&out, h, 60);
        buf_add(&out, data, len);
        if (len & 1) buf_putc(&out, '\n');
        free(data);
    }
    int rc = write_file(path, out.data, out.len);
    buf_free(&out);
    return rc;
}

int ar_read_named(const char *path, Obj **objs, char ***names, int *count) {
    size_t len = 0;
    char *p = read_file(path, &len);
    if (!p) return -1;
    if (len < 8 || memcmp(p, "!<arch>\n", 8) != 0) { free(p); return -1; }
    Obj *arr = NULL;
    char **nms = NULL;
    int n = 0, cap = 0;
    size_t off = 8;
    while (off + 60 <= len) {
        unsigned char *h = (unsigned char *)p + off;
        if (h[58] != '`' || h[59] != '\n') break;
        char mname[17];
        memcpy(mname, h, 16);
        mname[16] = 0;
        char *slash = strchr(mname, '/');
        if (slash) *slash = 0;
        char *mn = trim(mname);
        char sz[11];
        memcpy(sz, h + 48, 10);
        sz[10] = 0;
        long msize = strtol(sz, NULL, 10);
        if (msize < 0 || off + 60 + (size_t)msize > len) break;
        const unsigned char *m = h + 60;
        if (msize >= 4 && m[0] == 0x7f && m[1] == 'E' && m[2] == 'L' &&
            m[3] == 'F') {
            if (n == cap) {
                cap = cap ? cap * 2 : 8;
                arr = (Obj *)xrealloc(arr, (size_t)cap * sizeof *arr);
                nms = (char **)xrealloc(nms, (size_t)cap * sizeof(char *));
            }
            if (obj_read_elf_mem(m, (size_t)msize, &arr[n]) == 0) {
                nms[n] = xstrdup(mn[0] ? mn : "member");
                n++;
            }
        }
        off += 60 + (size_t)msize;
        if (msize & 1) off++;
    }
    free(p);
    *objs = arr;
    *count = n;
    if (names) *names = nms;
    else {
        for (int i = 0; i < n; i++) free(nms ? nms[i] : NULL);
        free(nms);
    }
    return 0;
}

int ar_read(const char *path, Obj **objs, int *count) {
    return ar_read_named(path, objs, NULL, count);
}

int ar_list(const char *path, int verbose) {
    size_t len = 0;
    char *p = read_file(path, &len);
    if (!p) return -1;
    if (len < 8 || memcmp(p, "!<arch>\n", 8) != 0) { free(p); return -1; }
    size_t off = 8;
    while (off + 60 <= len) {
        unsigned char *h = (unsigned char *)p + off;
        if (h[58] != '`' || h[59] != '\n') break;
        char nm[17];
        memcpy(nm, h, 16);
        nm[16] = 0;
        char *slash = strchr(nm, '/');
        if (slash) *slash = 0;
        char sz[11];
        memcpy(sz, h + 48, 10);
        sz[10] = 0;
        long msize = strtol(sz, NULL, 10);
        if (msize < 0) break;
        if (verbose) printf("%8ld %s\n", msize, trim(nm));
        else printf("%s\n", trim(nm));
        off += 60 + (size_t)msize;
        if (msize & 1) off++;
    }
    free(p);
    return 0;
}

int ar_extract(const char *path, const char *dir) {
    size_t len = 0;
    char *p = read_file(path, &len);
    if (!p) return -1;
    if (len < 8 || memcmp(p, "!<arch>\n", 8) != 0) { free(p); return -1; }
    size_t off = 8;
    int rc = 0;
    while (off + 60 <= len) {
        unsigned char *h = (unsigned char *)p + off;
        if (h[58] != '`' || h[59] != '\n') break;
        char nm[17];
        memcpy(nm, h, 16);
        nm[16] = 0;
        char *slash = strchr(nm, '/');
        if (slash) *slash = 0;
        char sz[11];
        memcpy(sz, h + 48, 10);
        sz[10] = 0;
        long msize = strtol(sz, NULL, 10);
        if (msize < 0 || off + 60 + (size_t)msize > len) break;
        const char *base = trim(nm);
        if (base[0] == 0 || !strcmp(base, "/") || !strcmp(base, "//")) {
            off += 60 + (size_t)msize;
            if (msize & 1) off++;
            continue;
        }
        char target[1024];
        if (dir && dir[0]) snprintf(target, sizeof target, "%s/%s", dir, base);
        else snprintf(target, sizeof target, "%s", base);
        if (write_file(target, h + 60, (size_t)msize) != 0) {
            fprintf(stderr, "myar: cannot extract %s\n", target);
            rc = -1;
        }
        off += 60 + (size_t)msize;
        if (msize & 1) off++;
    }
    free(p);
    return rc;
}
