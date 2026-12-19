/* SPDX-License-Identifier: BSD-3-Clause */
/* rtlib_heap.c - libmyc heap allocator tests.
 * Exercises malloc/free reuse, coalescing, calloc overflow checking,
 * realloc growth/shrink/failure and defensive double-free handling.
 * Runs on all five ISAs at -O0/-O1; exit 0 on success.
 */
#include <stdio.h>
#include <stddef.h>
#include <stdlib.h>

unsigned long my_brk(unsigned long addr);

int main(void) {
    char *p;
    char *q;
    char *r;
    char *arr[4];
    unsigned long before;
    unsigned long after;
    unsigned long top;
    unsigned long huge;
    int i;

    p = (char *)malloc(64);
    if (!p) return 1;
    if (((unsigned long)p & 15) != 0) return 2;
    p[0] = 'A';
    p[63] = 'Z';
    if (p[0] != 'A' || p[63] != 'Z') return 3;
    free(p);

    /* An immediately freed block should be reused. */
    p = (char *)malloc(64);
    if (!p) return 4;
    free(p);
    q = (char *)malloc(64);
    if (!q) return 5;
    if (q != p) return 6;
    free(q);

    /* calloc zero-fills and rejects multiplication overflow. */
    q = (char *)calloc(8, 16);
    if (!q) return 10;
    if (((unsigned long)q & 15) != 0) return 11;
    for (i = 0; i < 128; i++) if (q[i] != 0) return 12;
    q[0] = 7;
    q[127] = 9;
    free(q);
    huge = 0x100000000UL;
    if (calloc((size_t)huge, (size_t)huge) != (void *)0) return 13;

    /* realloc grows while preserving old contents. */
    p = (char *)malloc(32);
    if (!p) return 20;
    for (i = 0; i < 32; i++) p[i] = (char)(i + 1);
    q = (char *)realloc(p, 256);
    if (!q) return 21;
    for (i = 0; i < 32; i++) if (q[i] != (char)(i + 1)) return 22;
    free(q);

    /* realloc shrinks and keeps the prefix. */
    p = (char *)malloc(256);
    if (!p) return 30;
    for (i = 0; i < 256; i++) p[i] = (char)(i + 3);
    q = (char *)realloc(p, 32);
    if (!q) return 31;
    for (i = 0; i < 32; i++) if (q[i] != (char)(i + 3)) return 32;
    free(q);

    /* realloc(NULL, n) and realloc(p, 0). */
    q = (char *)realloc((void *)0, 64);
    if (!q) return 40;
    q[0] = 1;
    free(q);
    p = (char *)malloc(16);
    if (!p) return 41;
    if (realloc(p, 0) != (void *)0) return 42;

    /* A failed realloc must leave the original block intact. */
    p = (char *)malloc(32);
    if (!p) return 50;
    p[0] = 11;
    p[31] = 22;
    huge = ~(unsigned long)0;
    if (realloc(p, (size_t)huge) != (void *)0) return 51;
    if (p[0] != 11 || p[31] != 22) return 52;
    free(p);

    /* free(NULL) and double free must be safe no-ops. */
    free((void *)0);
    p = (char *)malloc(32);
    if (!p) return 60;
    p[0] = 5;
    free(p);
    free(p);
    q = (char *)malloc(32);
    if (!q) return 61;
    q[0] = 6;
    free(q);

    /* Repeated alloc/free must not grow the break endlessly. */
    p = (char *)malloc(128);
    if (!p) return 70;
    free(p);
    before = my_brk(0);
    for (i = 0; i < 2000; i++) {
        p = (char *)malloc(128);
        if (!p) return 71;
        p[0] = (char)i;
        free(p);
    }
    after = my_brk(0);
    if (after != before) return 72;

    /* Freeing four adjacent blocks must coalesce them for a large request. */
    for (i = 0; i < 4; i++) {
        arr[i] = (char *)malloc(128);
        if (!arr[i]) return 80;
        arr[i][0] = (char)i;
    }
    top = my_brk(0);
    for (i = 0; i < 4; i++) free(arr[i]);
    p = (char *)malloc(512);
    if (!p) return 81;
    if (my_brk(0) != top) return 82;
    p[0] = 1;
    p[511] = 2;
    if (p[0] != 1 || p[511] != 2) return 83;
    free(p);

    /* Large allocation and zero-size allocation smoke checks. */
    p = (char *)malloc(4096);
    if (!p) return 90;
    for (i = 0; i < 4096; i += 512) p[i] = (char)(i / 512);
    for (i = 0; i < 4096; i += 512) if (p[i] != (char)(i / 512)) return 91;
    free(p);
    p = (char *)malloc(0);
    if (p) free(p);

    puts("heap ok");
    return 0;
}
