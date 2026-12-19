/* SPDX-License-Identifier: BSD-3-Clause */
/* config.h - included with -I and angle brackets by tests/pp.c. */
#ifndef CONFIG_H
#define CONFIG_H
#define GREETING "preprocessor ok"
#define LIMIT 10
#define ADD(a, b) ((a) + (b))
#define SUM3(a, b, c) ((a) + (b) + (c))
#define DOUBLE(x) ADD((x), (x))
#define SEVEN() 7
#endif
