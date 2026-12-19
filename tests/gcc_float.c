/* SPDX-License-Identifier: BSD-3-Clause */
/* gcc_float.c - scalar floating-point coverage (teaching soft-float subset).
 *
 * `double`/`float` are stored as 64-bit IEEE-754 values in integer
 * registers; arithmetic is implemented in lib/softfloat.c.  The values
 * below are chosen to be exactly representable so the expected output is
 * identical on every target regardless of rounding mode.
 */
#include <stdio.h>

static double gd = 1.5;

double addd(double a, double b) { return a + b; }
double mulf(double a, float b) { return a * b; }

int main(void) {
    double a = 2.5, b = 1.25;
    double sum = a + b;          /* 3.750000 */
    double dif = a - b;          /* 1.250000 */
    double prd = a * b;          /* 3.125000 */
    double quo = 6.0 / 4.0;      /* 1.500000 */

    double n = -1.75;
    double neg = n + 2.25;       /* 0.500000 */
    double nmul = n * 2.25;      /* -3.937500 */

    double negv = -a;            /* -2.500000 */
    int i = (int)3.9;            /* 3 */
    double fromi = (double)i;    /* 3.000000 */

    int lt = a < b;              /* 0 */
    int le = b <= 1.25;          /* 1 */
    int gt = a > b;              /* 1 */
    int eq = (a == 2.5);         /* 1 */
    int ne = (a != b);           /* 1 */
    int ge = (b >= 1.25);        /* 1 */

    double fa = addd(a, b);      /* 3.750000 */
    double fm = mulf(2.0, 0.5);  /* 1.000000 */
    gd = gd * 2.0;               /* 3.000000 */

    printf("%f %f %f %f\n", sum, dif, prd, quo);
    printf("%f %f %f\n", neg, nmul, negv);
    printf("%f %d %f\n", fromi, i, gd);
    printf("%d%d%d%d%d%d\n", lt, le, gt, eq, ne, ge);
    printf("%.2f %.2f %.3f\n", fa, fm, neg);
    printf("%f\n", 0.5 * 0.3333333333333333);

    int bad = 0;
    bad = bad || lt != 0 || le != 1 || gt != 1;
    bad = bad || eq != 1 || ne != 1 || ge != 1;
    bad = bad || i != 3 || gd != 3.0;
    bad = bad || (int)(sum * 100.0) != 375;
    bad = bad || (int)(nmul * 100.0) != -393;
    bad = bad || (int)(fa * 100.0) != 375;
    bad = bad || (int)(fm * 100.0) != 100;
    bad = bad || (int)(negv * 100.0) != -250;
    if (bad) return 1;
    puts("float ok");
    return 0;
}
