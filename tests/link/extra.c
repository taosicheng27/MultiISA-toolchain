/* SPDX-License-Identifier: BSD-3-Clause */
/* extra.c - must NOT be pulled unless referenced or forced with -u. */
int extra_data = 42;
int extra_should_not_link(void) { return 99; }
