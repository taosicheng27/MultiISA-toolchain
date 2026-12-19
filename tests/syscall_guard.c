/* SPDX-License-Identifier: BSD-3-Clause */
/* syscall_guard.c - --rootfs/--fs-ro/--fs-none isolation tests.
 * Usage: guard rw | guard ro | guard none
 */
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <sys/stat.h>

long my_open(const char *path, long flags, long mode);
long my_read(long fd, void *buf, long len);
long my_write(long fd, const void *buf, long len);
long my_close(long fd);

int main(int argc, char **argv) {
    char buf[16];
    const char *mode = (argc > 1) ? argv[1] : "rw";
    long fd;
    long n;

    if (strcmp(mode, "none") == 0) {
        if (my_open("hello.txt", O_RDONLY, 0) != -1) return 1;
        if (my_open("/etc/passwd", O_RDONLY, 0) != -1) return 2;
        if (my_open("../escape.txt", O_RDONLY, 0) != -1) return 3;
        puts("guard none ok");
        return 0;
    }

    /* Relative paths inside rootfs are readable. */
    fd = my_open("hello.txt", O_RDONLY, 0);
    if (fd < 0) return 10;
    memset(buf, 0, sizeof buf);
    n = my_read(fd, buf, 6);
    if (my_close(fd) != 0) return 11;
    if (n != 6 || memcmp(buf, "guard\n", 6) != 0) return 12;

    /* Absolute paths and .. traversal are rejected under --rootfs. */
    if (my_open("/etc/passwd", O_RDONLY, 0) != -1) return 13;
    if (my_open("../escape.txt", O_RDONLY, 0) != -1) return 14;
    if (my_open("sub/../../escape.txt", O_RDONLY, 0) != -1) return 15;
    if (my_open("a/../hello.txt", O_RDONLY, 0) != -1) return 16;

    if (strcmp(mode, "ro") == 0) {
        if (my_open("hello.txt", O_WRONLY, 0) != -1) return 20;
        if (my_open("hello.txt", O_RDWR, 0) != -1) return 21;
        if (my_open("new.txt", O_RDWR | O_CREAT | O_TRUNC, 0644) != -1)
            return 22;
        if (my_open("hello.txt", O_RDONLY | O_APPEND, 0) != -1) return 23;
        puts("guard ro ok");
        return 0;
    }

    fd = my_open("new.txt", O_RDWR | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return 30;
    if (my_write(fd, "ok", 2) != 2) return 31;
    if (my_close(fd) != 0) return 32;
    fd = my_open("new.txt", O_RDONLY, 0);
    if (fd < 0) return 33;
    memset(buf, 0, sizeof buf);
    n = my_read(fd, buf, 2);
    if (my_close(fd) != 0) return 34;
    if (n != 2 || memcmp(buf, "ok", 2) != 0) return 35;

    puts("guard rw ok");
    return 0;
}
