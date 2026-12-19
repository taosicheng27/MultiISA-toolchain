/* SPDX-License-Identifier: BSD-3-Clause */
/* emu.c - myrun, the process-level ISA simulator driver. */
#include "emu.h"

int main(int argc, char **argv) {
    const Target *t = target_from_argv0(argv[0], "run");
    const char *tn = NULL;
    const char *file = NULL;
    const char *guest[64];
    EmuConfig cfg;
    int nguest = 0;
    int no_more_opts = 0;
    memset(&cfg, 0, sizeof cfg);
    for (int i = 1; i < argc; i++) {
        if (!no_more_opts && !strcmp(argv[i], "--")) { no_more_opts = 1; continue; }
        if (!no_more_opts && file && argv[i][0] != '-') {
            if (nguest < 63) guest[nguest++] = argv[i];
            continue;
        }
        if (!no_more_opts && !strcmp(argv[i], "--target") && i + 1 < argc) tn = argv[++i];
        else if (!no_more_opts && starts_with(argv[i], "--target=")) tn = argv[i] + 9;
        else if (!no_more_opts && !strcmp(argv[i], "--version")) {
            printf("myrun (%s %s)\n", MYTOOL_NAME, MYTOOL_VERSION);
            return 0;
        } else if (!no_more_opts && !strcmp(argv[i], "--rootfs") && i + 1 < argc) {
            cfg.rootfs = argv[++i];
        } else if (!no_more_opts && starts_with(argv[i], "--rootfs=")) {
            cfg.rootfs = argv[i] + 9;
        } else if (!no_more_opts && !strcmp(argv[i], "--fs-ro")) {
            cfg.fs_ro = 1;
        } else if (!no_more_opts && !strcmp(argv[i], "--fs-none")) {
            cfg.fs_none = 1;
        } else if (!no_more_opts && !strcmp(argv[i], "-v")) {
        } else if (!no_more_opts && argv[i][0] == '-' && argv[i][1]) {
            fprintf(stderr, "myrun: unknown option %s\n", argv[i]);
            return 1;
        } else if (!file) {
            file = argv[i];
        } else {
            if (nguest < 63) guest[nguest++] = argv[i];
        }
    }
    if (tn) t = target_by_name(tn);
    if (!t) {
        /* infer from the ELF header */
        FILE *f = file ? fopen(file, "rb") : NULL;
        unsigned char h[20];
        unsigned machine = 0;
        if (f) {
            if (fread(h, 1, 20, f) == 20 && h[0] == 0x7f && h[1] == 'E')
                machine = (unsigned)h[18] | ((unsigned)h[19] << 8);
            fclose(f);
        }
        t = target_by_emach((int)machine);
    }
    if (!t) {
        fprintf(stderr, "myrun: cannot determine target; use --target=ARCH\n");
        return 1;
    }
    if (!file) {
        fprintf(stderr, "usage: myrun [--target=ARCH] [--rootfs=DIR] [--fs-ro]"
                " [--fs-none] program [args...]\n");
        return 1;
    }
    char *gargv[64];
    gargv[0] = (char *)file;
    for (int i = 0; i < nguest; i++) gargv[i + 1] = (char *)guest[i];
    int gargc = 1 + nguest;
    log_open("emu", t->name);
    LOG("command line: myrun --target=%s %s argc=%d", t->name, file, gargc);
    int rc = emu_run(file, t, gargc, gargv, &cfg);
    LOG("guest exit code %d", rc);
    log_close();
    return rc;
}
