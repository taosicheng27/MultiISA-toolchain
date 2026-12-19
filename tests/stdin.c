/* SPDX-License-Identifier: BSD-3-Clause */
/* stdin.c - read(2) from fd 0 (stdin) through my_read. */
int my_read(int fd, char *buf, int len);

int main(void) {
    char b[4];
    int n = my_read(0, b, 3);
    if (n != 1) return 1;
    if (b[0] != 'Z') return 2;
    return 0;
}
