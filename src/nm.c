/* SPDX-License-Identifier: BSD-3-Clause */
/* nm.c - mynm, symbol table lister. */
#include "mytool.h"

#include <elf.h>

typedef struct {
    uint64_t value;
    char type;
    const char *name;
} NmSym;

static int cmp(const void *a, const void *b) {
    const NmSym *x = (const NmSym *)a, *y = (const NmSym *)b;
    if (x->value != y->value) return x->value < y->value ? -1 : 1;
    return strcmp(x->name, y->name);
}

static char type_letter(const char *secname, int is_func, int is_weak, int local) {
    char c = '?';
    if (secname && !strcmp(secname, ".text")) c = 'T';
    else if (secname && !strcmp(secname, ".rodata")) c = 'R';
    else if (secname && !strcmp(secname, ".data")) c = 'D';
    else if (secname && !strcmp(secname, ".bss")) c = 'B';
    else c = is_func ? 'T' : 'D';
    if (is_weak) return is_func ? 'W' : 'V';
    if (local) c = (char)(c - 'A' + 'a');
    return c;
}

int main(int argc, char **argv) {
    const char *file = NULL;
    int only_undef = 0, only_extern = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-u")) only_undef = 1;
        else if (!strcmp(argv[i], "-g")) only_extern = 1;
        else if (argv[i][0] != '-') file = argv[i];
    }
    if (!file) {
        fprintf(stderr, "usage: mynm [-u] [-g] file\n");
        return 1;
    }
    size_t len = 0;
    unsigned char *data = (unsigned char *)read_file(file, &len);
    if (!data) return 1;
    log_open("nm", NULL);
    if (len < sizeof(Elf64_Ehdr) || memcmp(data, ELFMAG, SELFMAG) != 0) {
        fprintf(stderr, "mynm: not an ELF file\n");
        return 1;
    }
    Elf64_Ehdr eh;
    memcpy(&eh, data, sizeof eh);
    if (eh.e_shnum == 0 ||
        !mem_range_ok((size_t)eh.e_shoff,
                      (size_t)eh.e_shnum * sizeof(Elf64_Shdr), len)) {
        fprintf(stderr, "mynm: no section headers\n");
        return 1;
    }
    Elf64_Shdr *sh = (Elf64_Shdr *)xcalloc(eh.e_shnum, sizeof(Elf64_Shdr));
    memcpy(sh, data + eh.e_shoff, (size_t)eh.e_shnum * sizeof(Elf64_Shdr));
    const char *shstr = NULL;
    size_t shstr_len = 0;
    if (eh.e_shstrndx < eh.e_shnum &&
        mem_range_ok(sh[eh.e_shstrndx].sh_offset,
                     sh[eh.e_shstrndx].sh_size, len)) {
        shstr = (const char *)data + sh[eh.e_shstrndx].sh_offset;
        shstr_len = sh[eh.e_shstrndx].sh_size;
    }
    const Elf64_Shdr *symsh = NULL, *strsh = NULL;
    for (int i = 0; i < eh.e_shnum; i++) {
        const char *nm = mem_str_ok(shstr, shstr_len, sh[i].sh_name);
        if (!strcmp(nm, ".symtab")) symsh = &sh[i];
        if (!strcmp(nm, ".strtab")) strsh = &sh[i];
    }
    if (!symsh || !strsh ||
        !mem_range_ok(symsh->sh_offset, symsh->sh_size, len) ||
        !mem_range_ok(strsh->sh_offset, strsh->sh_size, len)) {
        fprintf(stderr, "mynm: no symbol table\n");
        return 1;
    }
    size_t n = symsh->sh_size / sizeof(Elf64_Sym);
    Elf64_Sym *syms = (Elf64_Sym *)xcalloc(n ? n : 1, sizeof(Elf64_Sym));
    memcpy(syms, data + symsh->sh_offset, n * sizeof(Elf64_Sym));
    const char *str = (const char *)data + strsh->sh_offset;
    size_t str_len = strsh->sh_size;
    NmSym *out = (NmSym *)xcalloc(n ? n : 1, sizeof *out);
    size_t k = 0;
    for (size_t i = 1; i < n; i++) {
        if (!syms[i].st_name) continue;
        int bind = ELF64_ST_BIND(syms[i].st_info);
        int stype = ELF64_ST_TYPE(syms[i].st_info);
        int local = bind == STB_LOCAL;
        int is_weak = bind == STB_WEAK;
        char type;
        const char *secname = NULL;
        if (syms[i].st_shndx == SHN_UNDEF) type = 'U';
        else if (syms[i].st_shndx == SHN_COMMON) type = 'C';
        else if (syms[i].st_shndx == SHN_ABS) type = 'A';
        else {
            if (syms[i].st_shndx < eh.e_shnum)
                secname = mem_str_ok(shstr, shstr_len,
                                     sh[syms[i].st_shndx].sh_name);
            type = type_letter(secname, stype == STT_FUNC, is_weak, local);
        }
        if (only_undef && type != 'U') continue;
        if (only_extern && local) continue;
        out[k].value = syms[i].st_value;
        out[k].type = type;
        out[k].name = mem_str_ok(str, str_len, syms[i].st_name);
        k++;
    }
    if (k > 1) qsort(out, k, sizeof *out, cmp);
    for (size_t i = 0; i < k; i++) {
        if (out[i].type == 'U') printf("                 U %s\n", out[i].name);
        else printf("%016" PRIx64 " %c %s\n", out[i].value, out[i].type, out[i].name);
    }
    LOG("nm %s: %zu symbols", file, k);
    free(out);
    free(syms);
    free(sh);
    free(data);
    log_close();
    return 0;
}
