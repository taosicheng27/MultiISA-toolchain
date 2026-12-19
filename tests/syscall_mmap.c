/* SPDX-License-Identifier: BSD-3-Clause */
/* syscall_mmap.c - anonymous mmap/munmap and fstat syscall tests. */
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/mman.h>

long my_mmap(long addr, long len, long prot, long flags, long fd, long off);
long my_munmap(long addr, long len);
long my_fstat(long fd, struct stat *st);

int main(void) {
    char *p;
    char *q;
    char *base;
    long i;
    struct stat st;

    p = (char *)my_mmap(0, 8192, PROT_READ | PROT_WRITE,
                        MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if ((long)p < 0) return 1;
    if (((long)p & 4095) != 0) return 2;
    for (i = 0; i < 8192; i++) if (p[i] != 0) return 3;
    for (i = 0; i < 8192; i++) p[i] = (char)(i & 255);
    for (i = 0; i < 8192; i++)
        if (p[i] != (char)(i & 255)) return 4;

    if (my_mmap(0, 0, 3, 0x22, -1, 0) != -1) return 5;
    if (my_mmap(0, 8192, 0, 0x22, -1, 0) != -1) return 6;
    if (my_mmap(0, 8192, 3, 0x01, -1, 0) != -1) return 7;
    if (my_mmap(0, 8192, 3, 0x22, 0, 0) != -1) return 8;
    if (my_mmap(0, 8192, 3, 0x22, -1, 4096) != -1) return 9;
    if (my_mmap(4096, 8192, 3, 0x22, -1, 0) != -1) return 10;
    if (my_mmap(0, 0x10000000, 3, 0x22, -1, 0) != -1) return 11;

    q = (char *)my_mmap(0, 4096, PROT_READ | PROT_WRITE,
                        MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if ((long)q < 0) return 20;
    if (q == p) return 21;
    q[0] = 99;
    if (q[0] != 99) return 22;
    if (p[0] != 0 || p[8191] != (char)255) return 23;
    if (my_munmap((long)q, 4096) != 0) return 24;
    if (my_munmap((long)q, 4096) != -1) return 25;
    if (p[8191] != (char)255) return 26;

    /* Partial unmap splits a mapping into two independent regions. */
    base = (char *)my_mmap(0, 12288, PROT_READ | PROT_WRITE,
                           MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if ((long)base < 0) return 30;
    base[0] = 1;
    base[4096] = 2;
    base[8192] = 3;
    if (my_munmap((long)(base + 4096), 4096) != 0) return 31;
    if (base[0] != 1 || base[8192] != 3) return 32;
    if (my_munmap((long)base + 1, 4096) != -1) return 33;
    if (my_munmap((long)base, 4096) != 0) return 34;
    if (my_munmap((long)(base + 8192), 4096) != 0) return 35;
    if (my_munmap((long)base, 4096) != -1) return 36;

    if (my_fstat(1, &st) != 0) return 40;
    if ((st.st_mode & S_IFMT) == 0) return 41;
    if (my_fstat(-1, &st) != -1) return 42;
    if (my_fstat(20, &st) != -1) return 43;

    if (my_munmap((long)p, 8192) != 0) return 50;
    if (my_munmap((long)p, 8192) != -1) return 51;

    puts("mmap ok");
    return 0;
}
