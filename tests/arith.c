/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * arith.c - arithmetic, global storage, division and logical operators.
 * Expected: exit status 0 and no output.
 */
int g;

int add4(int a, int b, int c, int d) {
    return a + b + c + d;
}

int main(void) {
    int i;
    int s = 0;
    g = 7;
    for (i = 1; i <= 10; i = i + 1) {
        if (i % 2 == 0) s = s + i;
        else s = s - i;
    }
    if (s != 5) return 1;
    if (g != 7) return 2;
    if ((g * 6 - 2) != 40) return 3;
    if ((g / 2) != 3) return 4;
    if ((g % 4) != 3) return 5;
    if (!(s == 5 && g == 7)) return 6;
    if (s > 4 || g < 7) {
        if (s != 5) return 7;
    }
    if (add4(1, 2, 3, 4) != 10) return 8;
    {
        int s2 = 0;
        for (int j = 0; j < 5; j = j + 1) s2 = s2 + j;
        if (s2 != 10) return 9;
    }
    return 0;
}
