/* SPDX-License-Identifier: BSD-3-Clause */
/* rtlib.c - runtime library (libmyc) coverage test.
 * Exercises string/stdlib/ctype/stdint plus printf formatting.
 * Runs on all five ISAs; exit 0 on success.
 */
#include <stdio.h>
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <limits.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>

int main(void) {
    char buf[64];
    char buf2[64];
    char *end;
    int i;
    int n;

    if (sizeof(size_t) != 8) return 1;
    if (sizeof(uint8_t) != 1 || sizeof(uint64_t) != 8) return 2;
    if (sizeof(int64_t) != 8 || sizeof(bool) != 8) return 3;
    if (LONG_MAX <= 0) return 4;

    /* string.h */
    strcpy(buf, "hello");
    strcat(buf, " world");
    if (strcmp(buf, "hello world") != 0) return 10;
    if (strlen(buf) != 11) return 11;
    if (strnlen(buf, 5) != 5) return 12;
    strncpy(buf2, "abcdef", 3);
    buf2[3] = 0;
    if (strcmp(buf2, "abc") != 0) return 13;
    if (strncmp("abcdef", "abcxyz", 3) != 0) return 14;
    if (strchr(buf, 'w') != buf + 6) return 15;
    if (strrchr(buf, 'l') != buf + 9) return 16;
    if (strstr(buf, "world") != buf + 6) return 17;
    if (strstr(buf, "zzz") != (char *)0) return 18;
    memset(buf2, 'Q', 3);
    buf2[3] = 0;
    if (strcmp(buf2, "QQQ") != 0) return 19;
    memcpy(buf2, "xyz", 4);
    if (memcmp(buf2, "xyz", 3) != 0) return 20;
    if (memcmp("abc", "abd", 3) >= 0) return 21;
    memmove(buf + 1, buf, 5);
    buf[6] = 0;
    if (strcmp(buf, "hhello") != 0) return 22;

    /* stdlib.h */
    if (atoi(" -42") != -42) return 30;
    if (abs(-7) != 7 || abs(7) != 7) return 31;
    if (labs(-9L) != 9) return 32;
    end = (char *)0;
    if (strtol("0x1f", &end, 0) != 31 || *end != 0) return 33;
    if (strtol("-123abc", &end, 10) != -123 || *end != 'a') return 34;
    srand(123);
    i = rand();
    srand(123);
    if (i != rand()) return 35;
    if (i < 0 || i > RAND_MAX) return 36;

    char *p = (char *)malloc(64);
    if (!p) return 40;
    p[0] = 'A';
    p[63] = 'Z';
    char *q = (char *)calloc(8, 4);
    if (!q) return 41;
    for (i = 0; i < 32; i++) if (q[i] != 0) return 42;
    q[0] = 7;
    char *r = (char *)realloc(q, 64);
    if (!r) return 43;
    if (r[0] != 7) return 44;
    free(r);
    free(p);

    /* ctype.h */
    if (!isdigit('7') || isdigit('a')) return 50;
    if (!isalpha('Q') || isalnum('#')) return 51;
    if (!isspace('\t') || !isxdigit('f')) return 52;
    if (toupper('q') != 'Q' || tolower('Q') != 'q') return 53;

    /* printf: formats, width/flags/modifiers and return value */
    n = printf("abc");
    if (n != 3) return 60;
    n = printf("\nnum=%d u=%u x=%x X=%X o=%o w=%5d z=%05d\n",
               -42, 42, 255, 255, 8, 7, 7);
    if (n <= 0) return 61;
    printf("s=%s c=%c p=%p l=%ld\n", "hi", 'Z', (void *)0, (long)-5);
    printf("null=[%s] left=[%-5d] hex8=[%08x]\n", (char *)0, 3, 0x2a);
    printf("rtlib ok (%d)\n", 42);
    return 0;
}
