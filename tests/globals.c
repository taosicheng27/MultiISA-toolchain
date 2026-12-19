/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * globals.c - initialized global variables and a global string pointer.
 * Expected output: "G"; exit status 0.
 */
int puts(char *s);
char *msg = "G";
int counter = 3;

int main(void) {
    puts(msg);
    if (counter != 3) return 1;
    counter = counter + 1;
    return counter - 4;
}
