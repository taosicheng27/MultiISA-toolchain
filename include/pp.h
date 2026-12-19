/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * pp.h - small C preprocessor used by mycc (and available as mycpp).
 *
 * Supported: line splicing, comments, #include "..." / <...>, object-like
 * and function-like #define/#undef (including variadic macros and
 * __VA_ARGS__), #ifdef/#ifndef/#if/#elif/#else/#endif with a small
 * constant-expression evaluator, #error/#warning, #pragma once, -I/-D/-U,
 * plus __LINE__ and __FILE__.  The # and ## operators are not implemented.
 */
#ifndef PP_H
#define PP_H

#include "mytool.h"

typedef struct PP PP;

PP *pp_new(void);
void pp_free(PP *pp);
void pp_add_include_dir(PP *pp, const char *dir);
int pp_define(PP *pp, const char *def); /* NAME or NAME=VALUE */
int pp_undef(PP *pp, const char *name);
int pp_process_file(PP *pp, const char *path, Buf *out);
int pp_error_count(const PP *pp);

#endif /* PP_H */
