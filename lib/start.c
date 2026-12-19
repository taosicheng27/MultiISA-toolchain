/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * start.c - minimal glibc-style process startup for MultiISA-toolchain.
 *
 * Scrt1.o's _start reads the kernel/emulator stack, computes argc, argv
 * and envp, then calls __libc_start_main().  This routine mirrors the
 * essential glibc sequence:
 *
 *     __environ = envp;
 *     _init();                 (crti.o prologue + application ctors)
 *     status = main(argc, argv);
 *     _fini();                 (application dtors + crtn.o epilogue)
 *
 * The caller in Scrt1.o then hands the status to my_exit().  As with the
 * rest of the teaching ABI, arguments live on the stack in source order;
 * main is called with argc/argv only so a two-parameter main stays
 * compatible, while envp is published through __environ/environ.
 */
int main(int argc, char **argv, char **envp);
void _init(void);
void _fini(void);

char **__environ;
char **environ;

int __libc_start_main(int argc, char **argv, char **envp) {
    __environ = envp;
    environ = envp;
    _init();
    int status = main(argc, argv, envp);
    _fini();
    return status;
}

char *getenv(const char *name) {
    char **p = __environ;
    if (!p) return (char *)0;
    while (*p) {
        const char *e = *p;
        int i = 0;
        while (name[i] && e[i] == name[i]) i++;
        if (!name[i] && e[i] == '=') return (char *)(e + i + 1);
        p++;
    }
    return (char *)0;
}
