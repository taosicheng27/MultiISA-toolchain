/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * pp.c - preprocessor feature test.
 * Compiled with: -I include -DCMDLINE
 * Expected: "preprocessor ok" and exit status 0.
 */
#include <config.h>

#ifndef LIMIT
#error LIMIT must be defined
#endif

#if LIMIT < 5
#define SCALE 1
#elif LIMIT == 10
#define SCALE 2
#else
#define SCALE 3
#endif

#ifdef CMDLINE
#define TAG 1
#else
#define TAG 0
#endif

#if __LINE__ < 1
#error __LINE__ must expand to a positive line number
#endif

#if ADD(1, 2) != 3
#error function-like macro expansion in #if failed
#endif
#if DOUBLE(2) != 4
#error nested function-like macro expansion failed
#endif

#define TEMP 9
#undef TEMP
#ifdef TEMP
#error TEMP should have been undefined
#endif

int puts(char *s);

int main(void) {
    int i;
    int s = 0;
    char *fn = __FILE__;
    if (fn == 0) return 9;
    if (__LINE__ < 1) return 9;
    int ln1 = __LINE__; /* the blank line below must advance __LINE__ */

    int ln2 = __LINE__;
    if (ln2 - ln1 != 2) return 9;
    if (SCALE != 2) return 7;
    if (!TAG) return 8;
    if (ADD(LIMIT, 1) != 11) return 5;
    if (SUM3(1, 2, 3) != 6) return 6;
    if (SUM3((1 + 1), 2, (3 - 1)) != 6) return 6;
    if (DOUBLE(LIMIT) != 20) return 4;
    if (SEVEN() != 7) return 3;
    for (i = 1; i <= LIMIT; i = i + 1) {
        s = s + i;
    }
    puts(GREETING);
    if (s != 55) return 1;
    return 0;
}
