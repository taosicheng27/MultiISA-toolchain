/* SPDX-License-Identifier: BSD-3-Clause */
/* ctor.c - __attribute__((constructor/destructor)) ordering test.
 *
 * Constructors are emitted as calls into .init (between the crti prologue
 * and the crtn epilogue); destructors into .fini.  __libc_start_main runs
 * the chain as _init() -> main() -> _fini().
 */
int printf(const char *fmt, ...);
int puts(const char *s);

int g;

__attribute__((constructor))
void early(void) {
    g = 10;
    puts("ctor: early");
}

__attribute__((constructor))
void late(void) {
    g = g + 5;
    puts("ctor: late");
}

__attribute__((destructor))
void fini(void) {
    puts("dtor: fini");
}

__attribute__((destructor))
void fini2(void) {
    puts("dtor: fini2");
}

int main(void) {
    printf("main: g=%d\n", g);
    if (g == 15) return 0;
    return 1;
}
