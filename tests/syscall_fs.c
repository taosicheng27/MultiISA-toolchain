/* SPDX-License-Identifier: BSD-3-Clause */
/* syscall_fs.c - open flags, read/write/lseek/fstat/close behavior tests. */
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <sys/stat.h>

long my_open(const char *path, long flags, long mode);
long my_read(long fd, void *buf, long len);
long my_write(long fd, const void *buf, long len);
long my_lseek(long fd, long off, long whence);
long my_close(long fd);
long my_fstat(long fd, struct stat *st);

int main(void) {
    char buf[16];
    struct stat st;
    long fd;
    long n;

    fd = my_open("fs_test.tmp", O_RDWR | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return 1;
    if (my_write(fd, "hello\n", 6) != 6) return 2;
    if (my_lseek(fd, 0, 0) != 0) return 3;
    memset(buf, 0, sizeof buf);
    if (my_read(fd, buf, 6) != 6) return 4;
    if (memcmp(buf, "hello\n", 6) != 0) return 5;
    if (my_lseek(fd, 0, 2) != 6) return 6;
    if (my_lseek(fd, 2, 0) != 2) return 7;
    if (my_read(fd, buf, 4) != 4) return 8;
    if (memcmp(buf, "llo\n", 4) != 0) return 9;
    if (my_fstat(fd, &st) != 0) return 10;
    if (!S_ISREG(st.st_mode)) return 11;
    if (st.st_size != 6) return 12;
    if (st.st_blocks != 1) return 13;
    if (st.st_blksize == 0) return 14;
    if (my_close(fd) != 0) return 15;
    if (my_close(fd) != -1) return 16;

    fd = my_open("fs_test.tmp", O_RDONLY, 0);
    if (fd < 0) return 20;
    if (my_write(fd, "x", 1) != -1) return 21;
    memset(buf, 0, sizeof buf);
    if (my_read(fd, buf, 6) != 6) return 22;
    if (memcmp(buf, "hello\n", 6) != 0) return 23;
    if (my_close(fd) != 0) return 24;

    if (my_open("fs_test.tmp", O_RDWR | O_CREAT | O_EXCL, 0644) != -1)
        return 30;
    fd = my_open("fs_test.tmp", O_RDWR | O_TRUNC, 0644);
    if (fd < 0) return 31;
    if (my_fstat(fd, &st) != 0 || st.st_size != 0) return 32;
    if (my_write(fd, "A", 1) != 1) return 33;
    if (my_close(fd) != 0) return 34;
    fd = my_open("fs_test.tmp", O_WRONLY | O_APPEND, 0);
    if (fd < 0) return 35;
    if (my_write(fd, "B", 1) != 1) return 36;
    if (my_close(fd) != 0) return 37;
    fd = my_open("fs_test.tmp", O_RDONLY, 0);
    if (fd < 0) return 38;
    memset(buf, 0, sizeof buf);
    n = my_read(fd, buf, 2);
    if (n != 2 || memcmp(buf, "AB", 2) != 0) return 39;
    if (my_close(fd) != 0) return 40;

    if (my_open("no_such_file_xyz", O_RDONLY, 0) != -1) return 41;
    if (my_open("fs_test.tmp", O_RDONLY | 0x40000000, 0) != -1) return 42;
    if (my_read(-1, buf, 1) != -1) return 43;
    if (my_write(20, "x", 1) != -1) return 44;
    if (my_lseek(-1, 0, 0) != -1) return 45;
    if (my_lseek(0, 0, 9) != -1) return 46;
    if (my_fstat(20, &st) != -1) return 47;
    if (my_close(-1) != -1) return 48;

    puts("fs ok");
    return 0;
}
