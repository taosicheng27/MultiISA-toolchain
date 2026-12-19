/* SPDX-License-Identifier: BSD-3-Clause */
/* perm.c - writing to .rodata must trap (W^X protection). */
int main(void) {
    char *s = "readonly";
    s[0] = 'X';
    return 0;
}
