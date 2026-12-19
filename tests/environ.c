/* SPDX-License-Identifier: BSD-3-Clause */
/* environ.c - __environ publication by __libc_start_main/getenv.
 *
 * The emulator places [argc][argv...][NULL][envp...][NULL] on the initial
 * stack.  Scrt1 computes envp, __libc_start_main stores it in __environ,
 * and getenv() searches that array.
 */
#include <stdio.h>
#include <stdlib.h>

int main(void) {
    char *v = getenv("MYOS");
    if (!v) {
        puts("environ: MYOS missing");
        return 1;
    }
    printf("environ: MYOS=%s\n", v);
    if (getenv("NO_SUCH_VARIABLE_X")) {
        puts("environ: unexpected variable");
        return 1;
    }
    return 0;
}
