/* SPDX-License-Identifier: BSD-3-Clause */
#ifndef MY_STDIO_H
#define MY_STDIO_H
#include <stddef.h>
#include <stdarg.h>
/* Minimal stdio for the mycc teaching runtime.
 * printf is lowered by the compiler to my_vprintf; see docs/LANGUAGE.md. */
int printf(const char *fmt, ...);
int vprintf(const char *fmt, va_list ap);
int puts(const char *s);
int putchar(int c);
#endif
