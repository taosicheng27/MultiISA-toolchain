/* SPDX-License-Identifier: BSD-3-Clause */
/* syscall_unmap_trap.c - accessing a munmap'ed page must trap/fail. */
#include <sys/mman.h>

long my_mmap(long addr, long len, long prot, long flags, long fd, long off);
long my_munmap(long addr, long len);

int main(void) {
    char *p = (char *)my_mmap(0, 4096, PROT_READ | PROT_WRITE,
                              MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if ((long)p < 0) return 1;
    if (my_munmap((long)p, 4096) != 0) return 2;
    p[0] = 7;
    if (p[0] == 7) return 3;
    return 0;
}
