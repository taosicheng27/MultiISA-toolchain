/* SPDX-License-Identifier: BSD-3-Clause */
/* main.c - multi-object/archive link test driver. */
int pub_add(int a, int b);
int pub_mul(int a, int b);

int main(void) {
    if (pub_add(2, 3) != 5) return 1;
    if (pub_mul(4, 5) != 20) return 2;
    return 0;
}
