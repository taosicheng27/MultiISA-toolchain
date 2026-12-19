/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * ptr.c - char pointers, pointer arithmetic and byte loads.
 * Expected output: "Hi!" followed by a newline; exit status 0.
 */
int putchar(int c);

int main(void) {
    char *s = "Hi!";
    putchar(*s);
    putchar(*(s + 1));
    putchar(*(s + 2));
    putchar('\n');
    return 0;
}
