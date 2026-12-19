/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * undef.c - negative test: compiling succeeds, but linking must fail
 * because the external function "missing" is not provided by any object
 * or by libmyc.
 */
int missing(void);

int main(void) {
    return missing();
}
