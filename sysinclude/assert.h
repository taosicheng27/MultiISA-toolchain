/* SPDX-License-Identifier: BSD-3-Clause */
#ifndef MY_ASSERT_H
#define MY_ASSERT_H
void abort(void);
#define assert(x) do { if (!(x)) abort(); } while (0)
#endif
