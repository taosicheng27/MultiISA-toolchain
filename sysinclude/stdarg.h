/* SPDX-License-Identifier: BSD-3-Clause */
#ifndef MY_STDARG_H
#define MY_STDARG_H
/* Stack-based varargs for the mycc teaching ABI.  All arguments occupy
 * 8-byte slots; aggregates use ceil(sizeof/8) slots. */
typedef char *va_list;
char *__va_start(void);
#define va_start(ap, last) ((ap) = __va_start())
#define va_arg(ap, type) \
    (((type *)((ap) += ((sizeof(type) + 7) & ~7UL)))[-1])
#define va_end(ap) ((void)0)
#define va_copy(dst, src) ((dst) = (src))
#endif
