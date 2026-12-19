/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * bad.c - negative test: an undeclared identifier must be rejected by
 * the front end with a non-zero exit status and no object file.
 */
int main(void) {
    return does_not_exist;
}
