/* SPDX-License-Identifier: BSD-3-Clause */
/* readelf.c - myreadelf, a compact ELF reader for the teaching toolchain. */
#include "target.h"

#include <elf.h>

static const char *machine_name(int m) {
    const Target *t = target_by_emach(m);
    if (t) return t->name;
    if (m == EM_X86_64) return "x86-64";
    return "unknown";
}

int main(int argc, char **argv) {
    const char *file = NULL;
    int do_h = 0, do_l = 0, do_S = 0, do_s = 0, do_r = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-h")) do_h = 1;
        else if (!strcmp(argv[i], "-l")) do_l = 1;
        else if (!strcmp(argv[i], "-S")) do_S = 1;
        else if (!strcmp(argv[i], "-s")) do_s = 1;
        else if (!strcmp(argv[i], "-r")) do_r = 1;
        else if (!strcmp(argv[i], "-a")) do_h = do_l = do_S = do_s = do_r = 1;
        else if (argv[i][0] == '-') {}
        else file = argv[i];
    }
    if (!file) {
        fprintf(stderr, "usage: myreadelf [-h -l -S -s -r -a] file\n");
        return 1;
    }
    size_t len = 0;
    unsigned char *data = (unsigned char *)read_file(file, &len);
    if (!data) { fprintf(stderr, "myreadelf: cannot read %s\n", file); return 1; }
    if (len < sizeof(Elf64_Ehdr) || memcmp(data, ELFMAG, SELFMAG) != 0) {
        fprintf(stderr, "myreadelf: not an ELF file\n");
        return 1;
    }
    Elf64_Ehdr eh;
    memcpy(&eh, data, sizeof eh);
    if (eh.e_shnum &&
        !mem_range_ok((size_t)eh.e_shoff,
                      (size_t)eh.e_shnum * sizeof(Elf64_Shdr), len)) {
        fprintf(stderr, "myreadelf: truncated section header table\n");
        free(data);
        return 1;
    }
    log_open("readelf", NULL);
    LOG("readelf %s type=%u machine=%u", file, eh.e_type, eh.e_machine);
    if (!do_h && !do_l && !do_S && !do_s && !do_r) do_h = do_l = do_S = do_s = 1;

    if (do_h) {
        printf("ELF Header:\n");
        printf("  Class:                             ELF64\n");
        printf("  Type:                              %s\n",
               eh.e_type == ET_REL ? "REL" : eh.e_type == ET_EXEC ? "EXEC" : "?");
        printf("  Machine:                           %s (%u)\n",
               machine_name(eh.e_machine), eh.e_machine);
        printf("  Entry point address:               0x%08" PRIx64 "\n", eh.e_entry);
        printf("  Start of program headers:          %" PRIu64 "\n", eh.e_phoff);
        printf("  Start of section headers:          %" PRIu64 "\n", eh.e_shoff);
        printf("  Number of program headers:         %u\n", eh.e_phnum);
        printf("  Number of section headers:         %u\n", eh.e_shnum);
        printf("  Section header string table index: %u\n", eh.e_shstrndx);
    }
    if (do_l && eh.e_phnum) {
        if (eh.e_phentsize != sizeof(Elf64_Phdr) ||
            !mem_range_ok((size_t)eh.e_phoff,
                          (size_t)eh.e_phnum * sizeof(Elf64_Phdr), len)) {
            fprintf(stderr, "myreadelf: truncated program headers\n");
            free(data);
            return 1;
        }
        printf("\nProgram Headers:\n");
        printf("  %-14s %-12s %-18s %-18s %-10s %-10s %s\n", "Type", "Offset",
               "VirtAddr", "PhysAddr", "FileSiz", "MemSiz", "Flg");
        for (int i = 0; i < eh.e_phnum; i++) {
            Elf64_Phdr ph;
            memcpy(&ph, data + eh.e_phoff + (uint64_t)i * sizeof ph, sizeof ph);
            printf("  %-14s 0x%08" PRIx64 " 0x%016" PRIx64 " 0x%016" PRIx64
                   " 0x%08" PRIx64 " 0x%08" PRIx64 " %c%c%c\n",
                   ph.p_type == PT_LOAD ? "LOAD" : "OTHER", ph.p_offset,
                   ph.p_vaddr, ph.p_paddr, ph.p_filesz, ph.p_memsz,
                   (ph.p_flags & PF_R) ? 'R' : '-',
                   (ph.p_flags & PF_W) ? 'W' : '-',
                   (ph.p_flags & PF_X) ? 'E' : '-');
        }
    }
    if (eh.e_shnum == 0) {
        printf("\n(no section headers)\n");
        free(data);
        return 0;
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

    if (do_S) {
        printf("\nSection Headers:\n");
        printf("  [Nr] %-16s %-10s %-18s %-10s %-10s %-5s %s\n", "Name", "Type",
               "Address", "Offset", "Size", "Flags", "Align");
        for (int i = 0; i < eh.e_shnum; i++) {
            const char *nm = mem_str_ok(shstr, shstr_len, sh[i].sh_name);
            printf("  [%2d] %-16s 0x%08x 0x%016" PRIx64 " 0x%08" PRIx64
                   " 0x%08" PRIx64 " %s%c%c%c %" PRIu64 "\n",
                   i, nm, sh[i].sh_type, sh[i].sh_addr, sh[i].sh_offset,
                   sh[i].sh_size, (sh[i].sh_flags & SHF_ALLOC) ? "A" : " ",
                   (sh[i].sh_flags & SHF_WRITE) ? 'W' : '-',
                   (sh[i].sh_flags & SHF_EXECINSTR) ? 'X' : '-',
                   (sh[i].sh_flags & SHF_ALLOC) ? ' ' : '-', sh[i].sh_addralign);
        }
    }
    const Elf64_Shdr *symsh = NULL, *strsh = NULL;
    for (int i = 0; i < eh.e_shnum; i++) {
        const char *nm = mem_str_ok(shstr, shstr_len, sh[i].sh_name);
        if (!strcmp(nm, ".symtab")) symsh = &sh[i];
        if (!strcmp(nm, ".strtab")) strsh = &sh[i];
    }
    if (do_s && symsh && strsh &&
        mem_range_ok(symsh->sh_offset, symsh->sh_size, len) &&
        mem_range_ok(strsh->sh_offset, strsh->sh_size, len)) {
        size_t n = symsh->sh_size / sizeof(Elf64_Sym);
        Elf64_Sym *syms = (Elf64_Sym *)xcalloc(n ? n : 1, sizeof(Elf64_Sym));
        memcpy(syms, data + symsh->sh_offset, n * sizeof(Elf64_Sym));
        const char *str = (const char *)data + strsh->sh_offset;
        size_t str_len = strsh->sh_size;
        printf("\nSymbol table '.symtab' contains %zu entries:\n", n);
        printf("   Num: Value            Size Type    Bind   Vis      Ndx Name\n");
        for (size_t i = 0; i < n; i++) {
            int st = ELF64_ST_TYPE(syms[i].st_info);
            int bd = ELF64_ST_BIND(syms[i].st_info);
            const char *tn = st == STT_FUNC ? "FUNC"
                             : st == STT_OBJECT ? "OBJECT"
                             : st == STT_SECTION ? "SECTION"
                             : st == STT_FILE ? "FILE" : "NOTYPE";
            const char *bn = bd == STB_GLOBAL ? "GLOBAL"
                             : bd == STB_WEAK ? "WEAK" : "LOCAL";
            char ndx[64];
            if (syms[i].st_shndx == SHN_UNDEF) snprintf(ndx, sizeof ndx, "UND");
            else if (syms[i].st_shndx == SHN_ABS) snprintf(ndx, sizeof ndx, "ABS");
            else if (syms[i].st_shndx == SHN_COMMON) snprintf(ndx, sizeof ndx, "COM");
            else if (syms[i].st_shndx < eh.e_shnum)
                snprintf(ndx, sizeof ndx, "%s",
                         mem_str_ok(shstr, shstr_len,
                                    sh[syms[i].st_shndx].sh_name));
            else snprintf(ndx, sizeof ndx, "%u", syms[i].st_shndx);
            printf("  %3zu: %016" PRIx64 " %5" PRIu64 " %-7s %-6s %-8s %-3s %s\n",
                   i, syms[i].st_value, syms[i].st_size, tn, bn,
                   syms[i].st_other == STV_DEFAULT ? "DEFAULT" : "?",
                   ndx, mem_str_ok(str, str_len, syms[i].st_name));
        }
        free(syms);
    }
    if (do_r) {
        int any = 0;
        for (int i = 0; i < eh.e_shnum; i++) {
            if (sh[i].sh_type != SHT_RELA || !sh[i].sh_size) continue;
            if (!mem_range_ok(sh[i].sh_offset, sh[i].sh_size, len)) continue;
            any = 1;
            const char *nm = mem_str_ok(shstr, shstr_len, sh[i].sh_name);
            printf("\nRelocation section '%s':\n", nm);
            printf("  Offset          Info            Type            Sym.Value  Sym.Name + Addend\n");
            size_t n = sh[i].sh_size / sizeof(Elf64_Rela);
            unsigned char *raw = data + sh[i].sh_offset;
            const unsigned char *symraw = NULL;
            const char *str = NULL;
            size_t str_len = 0;
            if (symsh && strsh &&
                mem_range_ok(symsh->sh_offset, symsh->sh_size, len) &&
                mem_range_ok(strsh->sh_offset, strsh->sh_size, len)) {
                symraw = data + symsh->sh_offset;
                str = (const char *)data + strsh->sh_offset;
                str_len = strsh->sh_size;
            }
            for (size_t k = 0; k < n; k++) {
                Elf64_Rela rl;
                memcpy(&rl, raw + k * sizeof rl, sizeof rl);
                unsigned ti = (unsigned)ELF64_R_TYPE(rl.r_info);
                unsigned si = (unsigned)ELF64_R_SYM(rl.r_info);
                const char *tn = ti == FIX_ABS_INSN ? "ABS_INSN"
                                 : ti == FIX_ABS64 ? "ABS64"
                                 : ti == FIX_BRANCH ? "BRANCH" : NULL;
                char tbuf[32];
                if (!tn) { snprintf(tbuf, sizeof tbuf, "%u", ti); tn = tbuf; }
                uint64_t sv = 0;
                const char *sn = "?";
                if (symraw && str && si < symsh->sh_size / sizeof(Elf64_Sym)) {
                    Elf64_Sym es;
                    memcpy(&es, symraw + (size_t)si * sizeof es, sizeof es);
                    sv = es.st_value;
                    sn = mem_str_ok(str, str_len, es.st_name);
                }
                printf("  %016" PRIx64 " %016" PRIx64 " %-15s %08" PRIx64 "  %s%+lld\n",
                       rl.r_offset, rl.r_info, tn, sv, sn, (long long)rl.r_addend);
            }
        }
        if (!any) printf("\nNo relocations.\n");
    }
    free(sh);
    free(data);
    log_close();
    return 0;
}
