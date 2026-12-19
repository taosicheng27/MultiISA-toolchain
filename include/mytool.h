/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * mytool.h - common utilities for the MultiISA educational toolchain.
 *
 * Everything in this project is C17 and has no external dependencies
 * besides the C standard library and the host kernel.
 *
 * Logging policy: every tool writes its diagnostics into ./logs/.
 * The directory is created on demand; logs are appended so a full
 * toolchain run can be inspected afterwards.
 */
#ifndef MYTOOL_H
#define MYTOOL_H

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <errno.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#ifndef MYTOOL_VERSION
#define MYTOOL_VERSION "0.7.0"
#endif
#define MYTOOL_NAME "multiisa-toolchain"

/* ------------------------------------------------------------------ */
/* growable byte buffer                                                */
/* ------------------------------------------------------------------ */
typedef struct {
    unsigned char *data;
    size_t len;
    size_t cap;
} Buf;

void buf_init(Buf *b);
void buf_free(Buf *b);
void buf_reserve(Buf *b, size_t extra);
void buf_add(Buf *b, const void *p, size_t n);
void buf_putc(Buf *b, int c);
void buf_puts(Buf *b, const char *s);
void buf_printf(Buf *b, const char *fmt, ...);
void buf_align(Buf *b, size_t align, int fill);
void buf_reset(Buf *b);

/* ------------------------------------------------------------------ */
/* allocation / fatal errors                                           */
/* ------------------------------------------------------------------ */
void *xmalloc(size_t n);
void *xcalloc(size_t n, size_t sz);
void *xrealloc(void *p, size_t n);
char *xstrdup(const char *s);
void die(const char *fmt, ...) __attribute__((noreturn));
void warnx_(const char *fmt, ...);

/* ------------------------------------------------------------------ */
/* logging                                                             */
/* ------------------------------------------------------------------ */
extern FILE *g_log;
/* Opens logs/<tool>[-<arch>].log in append mode. Never fails hard:
 * if the file cannot be opened logging falls back to stderr. */
void log_open(const char *tool, const char *arch);
void log_close(void);
void log_printf(const char *fmt, ...);

#define LOG(...) log_printf(__VA_ARGS__)
#define LOGF(...) do { if (g_log) fprintf(g_log, __VA_ARGS__); } while (0)

/* ------------------------------------------------------------------ */
/* file helpers                                                        */
/* ------------------------------------------------------------------ */
int mkdir_p(const char *path);
char *read_file(const char *path, size_t *len_out);
int write_file(const char *path, const void *data, size_t len);
int file_exists(const char *path);
/* Directory containing the running executable. */
char *self_dir(void);
/* Join two paths, caller frees. */
char *path_join(const char *a, const char *b);

/* ------------------------------------------------------------------ */
/* string helpers                                                      */
/* ------------------------------------------------------------------ */
char *trim(char *s);
int parse_ll(const char *s, long long *out); /* decimal/hex, optional - */
int parse_ull(const char *s, unsigned long long *out);
int starts_with(const char *s, const char *pfx);
int ends_with(const char *s, const char *sfx);
/* Split "a, b, [c, d]" into at most max pieces, bracket/paren aware. */
int split_operands(const char *s, char out[][128], int max);
char *skip_ws(char *s);

/* ------------------------------------------------------------------ */
/* little endian helpers (host is assumed to be little endian; we also */
/* handle big endian hosts by explicit byte shuffling)                 */
/* ------------------------------------------------------------------ */
static inline void put_u16(unsigned char *p, uint16_t v) {
    p[0] = (unsigned char)(v & 0xff);
    p[1] = (unsigned char)((v >> 8) & 0xff);
}
static inline void put_u32(unsigned char *p, uint32_t v) {
    p[0] = (unsigned char)(v & 0xff);
    p[1] = (unsigned char)((v >> 8) & 0xff);
    p[2] = (unsigned char)((v >> 16) & 0xff);
    p[3] = (unsigned char)((v >> 24) & 0xff);
}
static inline void put_u64(unsigned char *p, uint64_t v) {
    for (int i = 0; i < 8; i++) p[i] = (unsigned char)((v >> (8 * i)) & 0xff);
}
static inline uint16_t get_u16(const unsigned char *p) {
    return (uint16_t)(p[0] | (p[1] << 8));
}
static inline uint32_t get_u32(const unsigned char *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline uint64_t get_u64(const unsigned char *p) {
    uint64_t v = 0;
    for (int i = 7; i >= 0; i--) v = (v << 8) | p[i];
    return v;
}
static inline uint64_t align_up(uint64_t v, uint64_t a) {
    return (v + a - 1) & ~(a - 1);
}

/* Bounds helpers for parsing untrusted byte images. */
static inline int mem_range_ok(size_t off, size_t size, size_t len) {
    return off <= len && size <= len - off;
}
static inline const char *mem_str_ok(const char *base, size_t len, size_t off) {
    if (!base || off >= len) return "";
    const char *s = base + off;
    return memchr(s, '\0', len - off) ? s : "";
}

#endif /* MYTOOL_H */
