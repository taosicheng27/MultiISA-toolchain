/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * myapp.c - the reference application used by the test and release suites.
 *
 * Exercises: function calls, recursion, parameters, locals, for loop,
 * comparisons, string literals, external runtime calls and a non-zero
 * computation result.  Expected output and exit status:
 *
 *   Hello from multiisa toolchain!
 *   math ok
 *   exit status 0
 */
int puts(char *s);

int fib(int n) {
    if (n < 2) return n;
    return fib(n - 1) + fib(n - 2);
}

int main(void) {
    int i;
    int sum = 0;
    int q = 8;
    /* Discarded arithmetic expressions exercise the -O1 dead-value pass. */
    q / 2;
    q % 3;
    q + 1;
    q * 2;
    if (q != 8) return 2;
    for (i = 1; i <= 10; i = i + 1) {
        sum = sum + i;
    }
    puts("Hello from multiisa toolchain!");
    if (sum == 55) {
        puts("math ok");
        return fib(10) - 55;
    }
    return 1;
}
