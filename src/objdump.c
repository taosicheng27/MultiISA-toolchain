/* SPDX-License-Identifier: BSD-3-Clause */
/* objdump.c - myobjdump, disassembler for the five teaching ISAs. */
#include "target.h"

#include <elf.h>

static const char *sec_name_of(const char *shstr, size_t len, const Elf64_Shdr *sh) {
    return mem_str_ok(shstr, len, sh->sh_name);
}

int main(int argc, char **argv) {
    const char *file = NULL;
    const char *want_sec = ".text";
    int headers_only = 0;
    int show_syms = 0;
    int explicit_d = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-h")) headers_only = 1;
        else if (!strcmp(argv[i], "-d")) explicit_d = 1;
        else if (!strcmp(argv[i], "-t")) show_syms = 1;
        else if (!strcmp(argv[i], "-j") && i + 1 < argc) want_sec = argv[++i];
        else if (argv[i][0] == '-') {}
        else file = argv[i];
    }
    if (!file) { fprintf(stderr, "usage: myobjdump [-d] [-h] [-t] [-j sec] file\n"); return 1; }
    size_t len = 0;
    unsigned char *data = (unsigned char *)read_file(file, &len);
    if (!data) return 1;
    if (len < sizeof(Elf64_Ehdr) || memcmp(data, ELFMAG, SELFMAG) != 0) {
        fprintf(stderr, "myobjdump: not an ELF file\n");
        return 1;
    }
    Elf64_Ehdr eh;
    memcpy(&eh, data, sizeof eh);
    const Target *t = target_by_emach(eh.e_machine);
    log_open("objdump", t ? t->name : NULL);
    LOG("objdump %s machine=%u target=%s", file, eh.e_machine, t ? t->name : "?");
    if (!t) {
        fprintf(stderr, "myobjdump: unsupported machine %u\n", eh.e_machine);
        return 1;
    }
    if (!eh.e_shnum ||
        !mem_range_ok((size_t)eh.e_shoff,
                      (size_t)eh.e_shnum * sizeof(Elf64_Shdr), len)) {
        fprintf(stderr, "myobjdump: no sections\n");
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
    int textidx = -1;
    for (int i = 0; i < eh.e_shnum; i++) {
        const char *nm = sec_name_of(shstr, shstr_len, &sh[i]);
        if (!strcmp(nm, want_sec)) textidx = i;
        if (!strcmp(nm, ".symtab")) symsh = &sh[i];
        if (!strcmp(nm, ".strtab")) strsh = &sh[i];
        if (headers_only)
            printf("%2d %-16s type=%u addr=0x%" PRIx64 " off=0x%" PRIx64
                   " size=0x%" PRIx64 "\n", i, nm, sh[i].sh_type, sh[i].sh_addr,
                   sh[i].sh_offset, sh[i].sh_size);
    }
    if (headers_only) { free(sh); free(data); return 0; }
    const char *strs = NULL;
    size_t strs_len = 0;
    Elf64_Sym *syms = NULL;
    size_t nsyms = 0;
    if (symsh && strsh &&
        mem_range_ok(symsh->sh_offset, symsh->sh_size, len) &&
        mem_range_ok(strsh->sh_offset, strsh->sh_size, len)) {
        nsyms = symsh->sh_size / sizeof(Elf64_Sym);
        syms = (Elf64_Sym *)xcalloc(nsyms ? nsyms : 1, sizeof(Elf64_Sym));
        memcpy(syms, data + symsh->sh_offset, nsyms * sizeof(Elf64_Sym));
        strs = (const char *)data + strsh->sh_offset;
        strs_len = strsh->sh_size;
    }
    if (show_syms) {
        printf("\nSYMBOL TABLE:\n");
        for (size_t i = 1; i < nsyms; i++) {
            if (!syms[i].st_name) continue;
            int st = ELF64_ST_TYPE(syms[i].st_info);
            int bd = ELF64_ST_BIND(syms[i].st_info);
            const char *tn = st == STT_FUNC ? "FUNC"
                             : st == STT_OBJECT ? "OBJECT"
                             : st == STT_SECTION ? "SECTION" : "NOTYPE";
            const char *bn = bd == STB_GLOBAL ? "g"
                             : bd == STB_WEAK ? "w" : "l";
            char ndx[64];
            if (syms[i].st_shndx == SHN_UNDEF) snprintf(ndx, sizeof ndx, "*UND*");
            else if (syms[i].st_shndx == SHN_ABS) snprintf(ndx, sizeof ndx, "*ABS*");
            else if (syms[i].st_shndx < eh.e_shnum)
                snprintf(ndx, sizeof ndx, "%s",
                         mem_str_ok(shstr, shstr_len,
                                    sh[syms[i].st_shndx].sh_name));
            else snprintf(ndx, sizeof ndx, "%u", syms[i].st_shndx);
            printf("%016" PRIx64 " %-7s %s %-8s %s\n", syms[i].st_value, tn, bn,
                   ndx, mem_str_ok(strs, strs_len, syms[i].st_name));
        }
        if (!explicit_d) { free(syms); free(sh); free(data); return 0; }
    }
    if (textidx < 0) {
        fprintf(stderr, "myobjdump: no %s section\n", want_sec);
        return 1;
    }
    const Elf64_Shdr *text = &sh[textidx];
    if (!mem_range_ok(text->sh_offset, text->sh_size, len)) {
        fprintf(stderr, "myobjdump: truncated %s section\n", want_sec);
        free(syms);
        free(sh);
        free(data);
        return 1;
    }
    const unsigned char *code = data + text->sh_offset;
    size_t code_len = text->sh_size;
    printf("\n%s:     file format elf64-%s\n\n", file, t->name);
    printf("Disassembly of section %s:\n\n", want_sec);
    for (size_t off = 0; off < code_len;) {
        uint64_t addr = (eh.e_type == ET_EXEC ? text->sh_addr : 0) + off;
        for (size_t i = 0; i < nsyms; i++) {
            if (syms[i].st_shndx != textidx || !syms[i].st_name) continue;
            uint64_t v = syms[i].st_value;
            uint64_t cur = eh.e_type == ET_EXEC ? addr : off;
            if (v == cur)
                printf("\n%016" PRIx64 " <%s>:\n", addr,
                       mem_str_ok(strs, strs_len, syms[i].st_name));
        }
        char line[256];
        int used = t->disasm(code + off, (int)(code_len - off), line, sizeof line);
        if (used <= 0) {
            snprintf(line, sizeof line, ".byte 0x%02x", code[off]);
            used = 1;
        }
        if ((size_t)used > code_len - off) used = (int)(code_len - off);
        printf("  %8" PRIx64 ":", addr);
        for (int i = 0; i < used && i < 8; i++) printf(" %02x", code[off + i]);
        for (int i = used; i < 8; i++) printf("   ");
        printf("  %s\n", line);
        off += (size_t)used;
    }
    free(syms);
    free(sh);
    free(data);
    log_close();
    return 0;
}
