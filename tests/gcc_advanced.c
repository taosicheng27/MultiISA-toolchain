/* SPDX-License-Identifier: BSD-3-Clause */
/* gcc_advanced.c - advanced GCC/C compatibility coverage.
 *
 *   - function pointers (direct, parameter, global, struct return)
 *   - struct/union by-value parameters and aggregate returns
 *   - designated initializers and compound literals
 *   - general variadic functions with stdarg.h (not just printf)
 */
#include <stdio.h>
#include <stdarg.h>

typedef struct { int x; int y; } P;
typedef union { int i; char c; } U;

static P gsp = {.y = 8, .x = 7};
static int ga[5] = {[3] = 30, [0] = 10};
static int (*gfp)(int, int) = 0;

int add(int a, int b) { return a + b; }
int sub(int a, int b) { return a - b; }
P mk(int x, int y) { P p = {.x = x, .y = y}; return p; }
int sum(P p) { return p.x + p.y; }
P addp(P a, P b) {
    P r = {.x = a.x + b.x, .y = a.y + b.y};
    return r;
}
int apply(int (*f)(int, int), int a, int b) { return f(a, b); }
int sumv(int n, ...) {
    va_list ap;
    va_start(ap, n);
    int s = 0;
    for (int i = 0; i < n; i = i + 1) s = s + va_arg(ap, int);
    va_end(ap);
    return s;
}
P (*mkfp)(int, int) = mk;

int main(void) {
    int (*fp)(int, int) = add;
    int r = fp(3, 4);
    fp = sub;
    r = r + fp(7, 2);
    gfp = add;
    r = r + gfp(2, 3);
    r = r + apply(mkfp ? add : sub, 1, 1);

    P a = {.x = 1, .y = 2};
    P b = mk(3, 4);
    P c = addp(a, b);
    int s = sum(c);
    int t = sum(mk(5, 6));
    int m = ((P){.x = 4, .y = 5}).x + ((P){.x = 4, .y = 5}).y;
    U u = {.i = 65};
    int v = sumv(4, 1, 2, 3, 4) + sumv(2, 10, 20);

    printf("r=%d gsp=%d,%d ga=%d,%d,%d c=%d,%d s=%d t=%d m=%d u=%d,%c v=%d\n",
           r, gsp.x, gsp.y, ga[0], ga[3], ga[4], c.x, c.y, s, t, m,
           u.i, u.c, v);
    int bad = 0;
    bad = bad || r != 19;      /* 7 + 5 + 5 + 2 */
    bad = bad || gsp.x != 7 || gsp.y != 8;
    bad = bad || ga[0] != 10 || ga[3] != 30 || ga[4] != 0;
    bad = bad || c.x != 4 || c.y != 6 || s != 10;
    bad = bad || t != 11 || m != 9 || u.i != 65 || u.c != 'A';
    bad = bad || v != 40;      /* 10 + 30 */
    if (bad) return 1;
    puts("advanced ok");
    return 0;
}
