/* SPDX-License-Identifier: BSD-3-Clause */
#ifndef MY_STDLIB_H
#define MY_STDLIB_H
#include <stddef.h>
void *malloc(size_t n);
void *calloc(size_t n, size_t size);
void *realloc(void *p, size_t n);
void free(void *p);
void exit(int code);
void abort(void);
int abs(int v);
long labs(long v);
int atoi(const char *s);
long strtol(const char *s, char **endptr, int base);
char *getenv(const char *name);
int rand(void);
void srand(unsigned int seed);
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#define RAND_MAX 2147483647
#endif
