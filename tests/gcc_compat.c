/* SPDX-License-Identifier: BSD-3-Clause */
/* gcc_compat.c - GCC/C compatibility and optimizer coverage.
 *
 * Exercises features commonly expected from a GCC-style compiler:
 *   - conditional operator ?: (arithmetic, pointer, nested, side effects)
 *   - static/extern storage, static local persistence, static inline
 *   - register/auto/volatile/const/restrict qualifiers
 *   - struct/union local and global initialization lists
 *   - struct assignment (byte copy)
 *   - -O1 algebraic identities, constant branches and strength reduction
 *
 * Exit status 0 means every check passed.
 */
#include <stdio.h>

typedef struct {
    int x;
    int y;
} Point;

typedef union {
    int i;
    char c;
} U;

static int gcount;
static Point gp = {7, 8};
static char gcat[] = "ab" "cd";

extern int later;
int later = 9;

static inline int sq(int x) { return x * x; }

static int bump(int x) {
    static int calls = 0;
    calls = calls + 1;
    gcount = gcount + 1;
    return x + calls;
}

int main(void) {
    int a = 3, b = 4;
    int m = a > b ? a : b;
    int n = a ? 10 : 20;
    int z = 0 ? 1 : 2;
    int *p = a > b ? &a : &b;
    const char *msg = m == 4 ? "ok" : "bad";
    static int s = 5;
    register int r = 2;
    auto int au = 6;
    volatile int v = 3;
    Point q = {1, 2};
    Point w;
    U u = {66};
    char lcat[] = "x" "y";
    static char scat[] = "s" "t";
    static Point sp = {9, 10};

    w = q;
    w.x = w.x + gp.x;

    int id = (a + 0) + (b * 1) + (r | 0) + (au ^ 0) + (v << 0) + (later / 1);
    int c1 = bump(1);
    int c2 = bump(1);
    int c3 = (z == 2) ? bump(10) : bump(20);

    int branch = 0;
    if (1) branch = 1;
    if (0) branch = 2;

    printf("%s m=%d n=%d z=%d s=%d g=%d c=%d,%d,%d later=%d sq=%d "
           "r=%d v=%d p=%d id=%d w=%d,%d u=%d,%c br=%d\n",
           msg, m, n, z, s, gcount, c1, c2, c3, later, sq(5), r, v, *p,
           id, w.x, w.y, u.i, u.c, branch);

    int bad = 0;
    bad = bad || m != 4;
    bad = bad || n != 10;
    bad = bad || z != 2;
    bad = bad || s != 5;
    bad = bad || gcount != 3;
    bad = bad || c1 != 2 || c2 != 3 || c3 != 13;
    bad = bad || later != 9 || sq(5) != 25;
    bad = bad || id != 27;
    bad = bad || w.x != 8 || w.y != 2;
    bad = bad || u.i != 66 || u.c != 'B';
    bad = bad || branch != 1;
    bad = bad || msg[0] != 'o';
    bad = bad || gcat[0] != 'a' || gcat[3] != 'd';
    bad = bad || lcat[0] != 'x' || lcat[1] != 'y';
    bad = bad || scat[0] != 's' || scat[1] != 't';
    bad = bad || sp.x != 9 || sp.y != 10;
    if (bad) return 1;
    puts("gcc ok");
    return 0;
}
