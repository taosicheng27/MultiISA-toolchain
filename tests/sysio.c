/* SPDX-License-Identifier: BSD-3-Clause */
/* sysio.c - open/read/lseek/close and brk through the runtime wrappers. */
int my_open(char *path, int flags, int mode);
int my_read(int fd, char *buf, int len);
int my_close(int fd);
int my_lseek(int fd, int off, int whence);
int my_brk(int addr);
int puts(char *s);

int main(int argc, char **argv) {
    if (argc != 2) return 9;
    int fd = my_open(argv[1], 0, 0);
    if (fd < 0) return 1;
    char buf[64];
    int n = my_read(fd, buf, 63);
    if (n < 0) return 2;
    my_close(fd);
    if (n < 2) return 3;
    if (buf[0] != 'O' || buf[1] != 'K') return 4;

    int b = my_brk(0);
    if (b <= 0) return 5;
    int nb = my_brk(b + 4096);
    if (nb != b + 4096) return 6;
    char *p = (char *)b;
    p[0] = 7;
    p[1] = 8;
    if (p[0] != 7 || p[1] != 8) return 7;

    int fd2 = my_open(argv[1], 0, 0);
    if (fd2 < 0) return 8;
    if (my_lseek(fd2, 1, 0) != 1) return 10;
    char c[2];
    if (my_read(fd2, c, 1) != 1) return 11;
    my_close(fd2);
    if (c[0] != 'K') return 12;
    puts("sysio ok");
    return 0;
}
