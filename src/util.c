/* SPDX-License-Identifier: BSD-3-Clause */
/* util.c - buffers, logging, files, string helpers. */
#include "mytool.h"

#include <limits.h>

FILE *g_log = NULL;

/* ------------------------------------------------------------------ */
/* buffers                                                             */
/* ------------------------------------------------------------------ */
void buf_init(Buf *b) { b->data = NULL; b->len = 0; b->cap = 0; }

void buf_free(Buf *b) {
    free(b->data);
    b->data = NULL;
    b->len = b->cap = 0;
}

void buf_reserve(Buf *b, size_t extra) {
    if (extra > SIZE_MAX - b->len) die("buffer size overflow");
    size_t need = b->len + extra;
    if (need <= b->cap) return;
    size_t cap = b->cap ? b->cap : 256;
    while (cap < need) {
        if (cap > SIZE_MAX / 2) { cap = need; break; }
        cap *= 2;
    }
    b->data = (unsigned char *)xrealloc(b->data, cap);
    b->cap = cap;
}

void buf_add(Buf *b, const void *p, size_t n) {
    buf_reserve(b, n);
    if (n) memcpy(b->data + b->len, p, n);
    b->len += n;
}

void buf_putc(Buf *b, int c) {
    unsigned char ch = (unsigned char)c;
    buf_add(b, &ch, 1);
}

void buf_puts(Buf *b, const char *s) { buf_add(b, s, strlen(s)); }

void buf_printf(Buf *b, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    va_list ap2;
    va_copy(ap2, ap);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n < 0) { va_end(ap2); return; }
    buf_reserve(b, (size_t)n + 1);
    vsnprintf((char *)b->data + b->len, (size_t)n + 1, fmt, ap2);
    va_end(ap2);
    b->len += (size_t)n;
}

void buf_align(Buf *b, size_t align, int fill) {
    while (b->len % align) buf_putc(b, fill);
}

void buf_reset(Buf *b) { b->len = 0; }

/* ------------------------------------------------------------------ */
/* allocation                                                          */
/* ------------------------------------------------------------------ */
void *xmalloc(size_t n) {
    void *p = malloc(n ? n : 1);
    if (!p) die("out of memory (%zu bytes)", n);
    return p;
}

void *xcalloc(size_t n, size_t sz) {
    void *p = calloc(n ? n : 1, sz ? sz : 1);
    if (!p) die("out of memory (%zu x %zu bytes)", n, sz);
    return p;
}

void *xrealloc(void *p, size_t n) {
    void *q = realloc(p, n ? n : 1);
    if (!q) die("out of memory (%zu bytes)", n);
    return q;
}

char *xstrdup(const char *s) {
    size_t n = strlen(s) + 1;
    char *p = (char *)xmalloc(n);
    memcpy(p, s, n);
    return p;
}

void die(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "fatal: ");
    vfprintf(stderr, fmt, ap);
    fprintf(stderr, "\n");
    va_end(ap);
    if (g_log) {
        va_start(ap, fmt);
        fprintf(g_log, "fatal: ");
        vfprintf(g_log, fmt, ap);
        fprintf(g_log, "\n");
        va_end(ap);
        fflush(g_log);
    }
    exit(2);
}

void warnx_(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "warning: ");
    vfprintf(stderr, fmt, ap);
    fprintf(stderr, "\n");
    va_end(ap);
    va_start(ap, fmt);
    if (g_log) {
        fprintf(g_log, "warning: ");
        vfprintf(g_log, fmt, ap);
        fprintf(g_log, "\n");
    }
    va_end(ap);
}

/* ------------------------------------------------------------------ */
/* logging                                                             */
/* ------------------------------------------------------------------ */
void log_open(const char *tool, const char *arch) {
    const char *dir = getenv("MULTIISA_LOGDIR");
    if (!dir || !*dir) dir = "logs";
    mkdir_p(dir);
    char path[1024];
    if (arch && *arch)
        snprintf(path, sizeof path, "%s/%s-%s.log", dir, tool, arch);
    else
        snprintf(path, sizeof path, "%s/%s.log", dir, tool);
    g_log = fopen(path, "a");
    if (!g_log) {
        g_log = stderr;
        fprintf(stderr, "warning: cannot open %s: %s\n", path, strerror(errno));
        return;
    }
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    fprintf(g_log, "\n===== %s %s/%s pid=%ld %04d-%02d-%02d %02d:%02d:%02d =====\n",
            tool, MYTOOL_NAME, MYTOOL_VERSION, (long)getpid(), tm.tm_year + 1900,
            tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
    fflush(g_log);
}

void log_close(void) {
    if (g_log && g_log != stderr) { fflush(g_log); fclose(g_log); }
    g_log = NULL;
}

void log_printf(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    if (g_log) { vfprintf(g_log, fmt, ap); fputc('\n', g_log); }
    va_end(ap);
}

/* ------------------------------------------------------------------ */
/* files                                                               */
/* ------------------------------------------------------------------ */
int mkdir_p(const char *path) {
    char tmp[1024];
    size_t n = strlen(path);
    if (n >= sizeof tmp) return -1;
    memcpy(tmp, path, n + 1);
    for (size_t i = 1; i <= n; i++) {
        if (tmp[i] == '/' || tmp[i] == '\0') {
            char save = tmp[i];
            tmp[i] = '\0';
            if (mkdir(tmp, 0777) != 0 && errno != EEXIST) return -1;
            tmp[i] = save;
        }
    }
    return 0;
}

char *read_file(const char *path, size_t *len_out) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long sz = ftell(f);
    if (sz < 0) { fclose(f); return NULL; }
    rewind(f);
    char *p = (char *)xmalloc((size_t)sz + 1);
    size_t got = fread(p, 1, (size_t)sz, f);
    fclose(f);
    p[got] = '\0';
    if (len_out) *len_out = got;
    return p;
}

int write_file(const char *path, const void *data, size_t len) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    size_t n = fwrite(data, 1, len, f);
    if (fclose(f) != 0) return -1;
    return n == len ? 0 : -1;
}

int file_exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0;
}

char *self_dir(void) {
    char buf[4096];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
    if (n <= 0) return xstrdup(".");
    buf[n] = '\0';
    char *slash = strrchr(buf, '/');
    if (!slash) return xstrdup(".");
    *slash = '\0';
    return xstrdup(buf);
}

char *path_join(const char *a, const char *b) {
    size_t na = strlen(a), nb = strlen(b);
    char *p = (char *)xmalloc(na + nb + 2);
    memcpy(p, a, na);
    p[na] = '/';
    memcpy(p + na + 1, b, nb + 1);
    return p;
}

/* ------------------------------------------------------------------ */
/* strings                                                             */
/* ------------------------------------------------------------------ */
char *skip_ws(char *s) {
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
    return s;
}

char *trim(char *s) {
    s = skip_ws(s);
    size_t n = strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' ||
                 s[n - 1] == '\n'))
        s[--n] = '\0';
    return s;
}

int parse_ll(const char *s, long long *out) {
    if (!s || !*s) return 0;
    char *end = NULL;
    errno = 0;
    long long v = strtoll(s, &end, 0);
    if (errno != 0 || end == s) return 0;
    while (*end == ' ' || *end == '\t') end++;
    if (*end && *end != ',' && *end != ')') return 0;
    *out = v;
    return 1;
}

int parse_ull(const char *s, unsigned long long *out) {
    if (!s || !*s) return 0;
    char *end = NULL;
    errno = 0;
    unsigned long long v = strtoull(s, &end, 0);
    if (errno != 0 || end == s) return 0;
    while (*end == ' ' || *end == '\t') end++;
    if (*end && *end != ',' && *end != ')') return 0;
    *out = v;
    return 1;
}

int starts_with(const char *s, const char *pfx) {
    return strncmp(s, pfx, strlen(pfx)) == 0;
}

int ends_with(const char *s, const char *sfx) {
    size_t a = strlen(s), b = strlen(sfx);
    return a >= b && strcmp(s + a - b, sfx) == 0;
}

int split_operands(const char *s, char out[][128], int max) {
    int n = 0;
    int depth = 0;
    const char *start = s;
    for (const char *p = s;; p++) {
        int c = (unsigned char)*p;
        if (c == '[' || c == '(') depth++;
        else if (c == ']' || c == ')') depth--;
        if ((c == ',' && depth == 0) || c == '\0') {
            if (n >= max) return -1;
            size_t len = (size_t)(p - start);
            while (len && (start[0] == ' ' || start[0] == '\t')) { start++; len--; }
            while (len && (start[len - 1] == ' ' || start[len - 1] == '\t')) len--;
            if (len >= 128) return -1;
            memcpy(out[n], start, len);
            out[n][len] = '\0';
            n++;
            start = p + 1;
            if (c == '\0') break;
        }
    }
    return n;
}
