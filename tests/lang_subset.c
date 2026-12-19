/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * lang_subset.c - core C language-subset coverage: typedef, enum, sizeof, casts,
 * unsigned arithmetic, arrays (1-D/2-D/initializers), structs, unions,
 * pointers/arrow, pointer arithmetic, switch/goto.
 * Expected: exit status 0.
 */
typedef unsigned int uint;
typedef struct {
    int x;
    int y;
} Point;

struct Pair {
    int a;
    int b;
};

union Bits {
    int word;
    char bytes[8];
};

enum Color { RED = 1, GREEN = 4, BLUE };

int ga[3] = {4, 5, 6};
char gs[] = "ok";
struct Pair gp;
Point gpt;

int sw(int x) {
    int r = 0;
    switch (x) {
    case 1:
        r = 10;
        break;
    case 2:
        r = 20;
        /* fall through */
    case 3:
        r = r + 3;
        break;
    default:
        r = -1;
    }
    return r;
}

int sum_arr(int a[], int n) {
    int i;
    int s = 0;
    for (i = 0; i < n; i = i + 1) s = s + a[i];
    return s;
}

int main(void) {
    int i;
    int j;
    int code = 0;

    /* enum + sizeof */
    if (RED != 1 || GREEN != 4 || BLUE != 5) return 1;
    if (sizeof(int) != 8 || sizeof(char) != 1) return 2;
    if (sizeof(Point) != 16 || sizeof(struct Pair) != 16) return 3;

    /* 1-D array initializer and zero fill */
    int a[4] = {1, 2, 3};
    if (a[0] != 1 || a[1] != 2 || a[2] != 3 || a[3] != 0) return 4;
    if (sizeof a != 32) return 5;

    /* 2-D array */
    int m[2][3];
    for (i = 0; i < 2; i = i + 1)
        for (j = 0; j < 3; j = j + 1) m[i][j] = i * 10 + j;
    if (m[0][2] != 2 || m[1][2] != 12) return 6;
    if (sizeof m != 48) return 7;

    /* char array string initializer */
    char buf[8] = "hi";
    if (buf[0] != 'h' || buf[1] != 'i' || buf[2] != 0 || buf[7] != 0) return 8;
    char *s = "xyz";
    if (s[1] != 'y') return 9;

    /* pointer arithmetic and array parameter */
    int *p = a;
    if (*(p + 1) != 2) return 10;
    if (p[2] != 3) return 11;
    if (sum_arr(a, 4) != 6) return 12;
    if (*(&a[1] + 1) != 3) return 13;

    /* struct, typedef, pointer/arrow */
    Point pt;
    pt.x = 7;
    pt.y = 9;
    if (pt.x + pt.y != 16) return 14;
    Point *pp = &pt;
    pp->x = pp->x + 1;
    if (pt.x != 8 || sizeof pt != 16) return 15;

    /* global struct and arrays */
    gp.a = 3;
    gp.b = 4;
    gpt.x = 5;
    gpt.y = 6;
    if (gp.a + gp.b + gpt.x + gpt.y != 18) return 16;
    if (ga[0] + ga[1] + ga[2] != 15) return 17;
    if (gs[0] != 'o' || gs[1] != 'k' || gs[2] != 0) return 18;

    /* union aliasing */
    union Bits u;
    u.word = 0x41;
    if (u.bytes[0] != 0x41) return 19;

    /* sizeof expression */
    if (sizeof(pt) != sizeof(Point)) return 20;

    /* casts */
    int v = 0x1ff;
    if ((unsigned char)v != 255) return 21;
    if ((char)v != -1) return 22;
    if ((int)(unsigned char)v != 255) return 23;

    /* unsigned arithmetic / comparison / division / shift */
    uint x = 0;
    x = x - 1;
    if (!(x > 5)) return 24;
    if ((x / 2) != 0x7fffffffffffffff) return 25;
    if ((x % 7) != 1) return 26;
    if ((x >> 60) != 15) return 27;
    uint y = 100;
    if (y / 3 != 33 || y % 3 != 1) return 28;

    /* signed arithmetic shift */
    int neg = -16;
    if ((neg >> 2) != -4) return 29;
    if (!((unsigned int)0 - 1 > 1)) return 44;

    /* switch / fallthrough / default */
    if (sw(1) != 10) return 30;
    if (sw(2) != 23) return 31;
    if (sw(3) != 3) return 32;
    if (sw(4) != -1) return 33;

    /* goto and labels */
    int g = 0;
    i = 0;
again:
    if (i < 3) {
        g = g + i;
        i = i + 1;
        goto again;
    }
    if (g != 3) return 34;

    /* switch fallthrough into default-free case with break in a loop */
    for (i = 0; i < 3; i = i + 1) {
        switch (i) {
        case 0:
            continue;
        case 1:
            code = code + 1;
            break;
        default:
            code = code + 10;
        }
    }
    if (code != 11) return 35;

    /* signed/unsigned char objects: 1-byte store, signed/zero-extend load */
    char sc[2];
    sc[0] = -1;
    if (sc[0] != -1) return 36;
    unsigned char uc[2];
    uc[0] = 255;
    if (uc[0] != 255) return 37;
    if (sizeof(unsigned char) != 1) return 38;

    /* struct containing an array, and array of structs */
    struct WithArr { int a[3]; int n; };
    struct WithArr wa;
    wa.a[1] = 7;
    wa.n = 2;
    if (wa.a[1] != 7 || wa.n != 2) return 39;
    if (sizeof(struct WithArr) != 32) return 40;
    struct Pair arrp[2];
    arrp[0].a = 1;
    arrp[1].a = 2;
    if (arrp[1].a != 2) return 41;
    struct Pair *qp = arrp;
    if ((qp + 1)->a != 2) return 42;
    if (sizeof arrp != 32) return 43;

    return 0;
}
