/* SPDX-License-Identifier: BSD-3-Clause */
/* args.c - argc/argv passed by Scrt1 from the initial process stack. */
int puts(char *s);

int main(int argc, char **argv) {
    if (argc != 3) return argc;
    if (argv[0][0] == 0) return 10;
    if (argv[1][0] != 'h' || argv[1][1] != 'i' || argv[1][2] != 0) return 11;
    if (argv[2][0] != 'o' || argv[2][1] != 'k' || argv[2][2] != 0) return 12;
    puts(argv[1]);
    return 0;
}
