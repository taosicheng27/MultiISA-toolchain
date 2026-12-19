/* SPDX-License-Identifier: BSD-3-Clause */
/* size.c - mysize, a small equivalent of binutils `size`. */
#include "mytool.h"

#include <elf.h>

int main(int argc, char **argv) {
    const char *file = NULL;
    for (int i = 1; i < argc; i++)
        if (argv[i][0] != '-') file = argv[i];
    if (!file) { fprintf(stderr, "usage: mysize file\n"); return 1; }
    size_t len = 0;
    unsigned char *data = (unsigned char *)read_file(file, &len);
    if (!data) return 1;
    if (len < sizeof(Elf64_Ehdr) || memcmp(data, ELFMAG, SELFMAG) != 0) {
        fprintf(stderr, "mysize: not an ELF file\n");
        return 1;
    }
    Elf64_Ehdr eh;
    memcpy(&eh, data, sizeof eh);
    if (!eh.e_shnum ||
        !mem_range_ok((size_t)eh.e_shoff,
                      (size_t)eh.e_shnum * sizeof(Elf64_Shdr), len)) {
        fprintf(stderr, "mysize: no section headers\n");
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
    uint64_t text = 0, rodata = 0, data_sz = 0, bss = 0;
    for (int i = 0; i < eh.e_shnum; i++) {
        const char *n = mem_str_ok(shstr, shstr_len, sh[i].sh_name);
        if (!strcmp(n, ".text")) text += sh[i].sh_size;
        else if (!strcmp(n, ".rodata")) rodata += sh[i].sh_size;
        else if (!strcmp(n, ".data")) data_sz += sh[i].sh_size;
        else if (!strcmp(n, ".bss")) bss += sh[i].sh_size;
    }
    uint64_t total = text + rodata + data_sz + bss;
    printf("%8" PRIu64 " %8" PRIu64 " %8" PRIu64 " %8" PRIu64 " %8" PRIu64
           " %6" PRIx64 " %s\n", text, data_sz, bss, total, total, total, file);
    log_open("size", NULL);
    LOG("size %s: text=%" PRIu64 " rodata=%" PRIu64 " data=%" PRIu64
        " bss=%" PRIu64, file, text, rodata, data_sz, bss);
    free(sh);
    free(data);
    log_close();
    return 0;
}
