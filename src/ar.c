/* SPDX-License-Identifier: BSD-3-Clause */
/* ar.c - myar, a simple ar archive tool (rcs / t / tv / x). */
#include "obj.h"

int main(int argc, char **argv) {
    log_open("ar", NULL);
    if (argc < 3) {
        fprintf(stderr, "usage: myar rcs archive.a files...\n"
                        "       myar t|tv archive.a\n"
                        "       myar x archive.a [dir]\n");
        return 1;
    }
    const char *cmd = argv[1];
    if (*cmd == '-') cmd++;
    int list = 0, create = 0, extract = 0, verbose = 0;
    for (const char *p = cmd; *p; p++) {
        if (*p == 't') list = 1;
        if (*p == 'x') extract = 1;
        if (*p == 'v') verbose = 1;
        if (*p == 'r' || *p == 'q') create = 1;
    }
    if (list) {
        int rc = ar_list(argv[2], verbose);
        LOG("ar t %s rc=%d", argv[2], rc);
        return rc;
    }
    if (extract) {
        int rc = ar_extract(argv[2], argc > 3 ? argv[3] : NULL);
        LOG("ar x %s rc=%d", argv[2], rc);
        return rc;
    }
    if (create) {
        if (argc < 4) {
            fprintf(stderr, "myar: no members\n");
            return 1;
        }
        int rc = ar_write(argv[2], &argv[3], argc - 3);
        if (rc == 0) fprintf(stderr, "myar: wrote %s (%d members)\n", argv[2],
                             argc - 3);
        LOG("ar rcs %s: %d members rc=%d", argv[2], argc - 3, rc);
        return rc;
    }
    fprintf(stderr, "myar: unsupported operation '%s'\n", argv[1]);
    return 1;
}
