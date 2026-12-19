/* SPDX-License-Identifier: BSD-3-Clause */
/* stdlib.c - malloc/free, conversions and process helpers for libmyc. */
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

unsigned long my_brk(unsigned long addr);
int my_exit(int code);

unsigned long rt_heap_cur;
unsigned long rt_heap_ready;
unsigned long rt_seed = 1;

#define RT_ALIGN 16UL
#define RT_HDR 32UL
#define RT_MIN_BLOCK (RT_HDR + RT_ALIGN)
#define RT_SIZE_MAX (~(unsigned long)0)

#define RT_W_SIZE 0
#define RT_W_PREV 1
#define RT_W_NEXT 2
#define RT_W_MAGIC 3
#define RT_USED 1UL
#define RT_MAGIC 0x4d59414c4c4f4331UL

#define RT_HDRP(base) ((unsigned long *)(base))

static unsigned long rt_heap_start;
static unsigned long rt_last_size;
static unsigned long rt_free_head;

static void rt_free_add(unsigned long b) {
    RT_HDRP(b)[RT_W_NEXT] = rt_free_head;
    rt_free_head = b;
}

static void rt_free_remove(unsigned long b) {
    unsigned long prev = 0;
    unsigned long cur = rt_free_head;
    while (cur != 0) {
        if (cur == b) {
            if (prev != 0)
                RT_HDRP(prev)[RT_W_NEXT] = RT_HDRP(cur)[RT_W_NEXT];
            else
                rt_free_head = RT_HDRP(cur)[RT_W_NEXT];
            return;
        }
        prev = cur;
        cur = RT_HDRP(cur)[RT_W_NEXT];
    }
}

static int rt_block_ok(unsigned long b) {
    unsigned long raw;
    unsigned long sz;
    if (b < rt_heap_start || b >= rt_heap_cur) return 0;
    if (((b - rt_heap_start) & (RT_ALIGN - 1)) != 0) return 0;
    if (rt_heap_cur - b < RT_MIN_BLOCK) return 0;
    if (RT_HDRP(b)[RT_W_MAGIC] != RT_MAGIC) return 0;
    raw = RT_HDRP(b)[RT_W_SIZE];
    if ((raw & (RT_ALIGN - 1)) != 0 && (raw & (RT_ALIGN - 1)) != RT_USED)
        return 0;
    sz = raw & ~RT_USED;
    if (sz < RT_MIN_BLOCK || sz > rt_heap_cur - b) return 0;
    if ((sz & (RT_ALIGN - 1)) != 0) return 0;
    return 1;
}

static int rt_heap_init(void) {
    if (rt_heap_ready) return 1;
    rt_heap_start = my_brk(0);
    if (rt_heap_start == 0) return 0;
    rt_heap_cur = rt_heap_start;
    rt_last_size = 0;
    rt_free_head = 0;
    rt_heap_ready = 1;
    return 1;
}

static unsigned long rt_extend(unsigned long total) {
    unsigned long base = rt_heap_cur;
    unsigned long got;
    if (base > RT_SIZE_MAX - total) return 0;
    got = my_brk(base + total);
    if (got != base + total) return 0;
    RT_HDRP(base)[RT_W_SIZE] = total | RT_USED;
    RT_HDRP(base)[RT_W_PREV] = rt_last_size;
    RT_HDRP(base)[RT_W_NEXT] = 0;
    RT_HDRP(base)[RT_W_MAGIC] = RT_MAGIC;
    rt_last_size = total;
    rt_heap_cur = base + total;
    return base;
}

/* Split an allocated block at b (total size old_total) to keep `need`
 * bytes and return the remainder to the free list. */
static void rt_split_block(unsigned long b, unsigned long old_total,
                           unsigned long need) {
    unsigned long rem = b + need;
    unsigned long rem_total = old_total - need;
    unsigned long end = b + old_total;
    RT_HDRP(b)[RT_W_SIZE] = need | RT_USED;
    RT_HDRP(b)[RT_W_NEXT] = 0;
    RT_HDRP(rem)[RT_W_SIZE] = rem_total;
    RT_HDRP(rem)[RT_W_PREV] = need;
    RT_HDRP(rem)[RT_W_NEXT] = 0;
    RT_HDRP(rem)[RT_W_MAGIC] = RT_MAGIC;
    if (end < rt_heap_cur)
        RT_HDRP(end)[RT_W_PREV] = rem_total;
    else if (end == rt_heap_cur)
        rt_last_size = rem_total;
    rt_free_add(rem);
}

void *malloc(size_t n) {
    unsigned long need;
    unsigned long prev;
    unsigned long cur;
    if (!rt_heap_init()) return (void *)0;
    if (n == 0) n = 1;
    if (n > RT_SIZE_MAX - RT_HDR - (RT_ALIGN - 1)) return (void *)0;
    need = (n + RT_HDR + (RT_ALIGN - 1)) & ~(RT_ALIGN - 1);
    prev = 0;
    cur = rt_free_head;
    while (cur != 0) {
        unsigned long bsize = RT_HDRP(cur)[RT_W_SIZE] & ~RT_USED;
        if (bsize >= need) {
            if (prev != 0)
                RT_HDRP(prev)[RT_W_NEXT] = RT_HDRP(cur)[RT_W_NEXT];
            else
                rt_free_head = RT_HDRP(cur)[RT_W_NEXT];
            if (bsize - need >= RT_MIN_BLOCK)
                rt_split_block(cur, bsize, need);
            else {
                RT_HDRP(cur)[RT_W_SIZE] = bsize | RT_USED;
                RT_HDRP(cur)[RT_W_NEXT] = 0;
            }
            return (void *)(cur + RT_HDR);
        }
        prev = cur;
        cur = RT_HDRP(cur)[RT_W_NEXT];
    }
    cur = rt_extend(need);
    if (cur == 0) return (void *)0;
    return (void *)(cur + RT_HDR);
}

void free(void *p) {
    unsigned long b;
    unsigned long sz;
    unsigned long next;
    unsigned long prev_sz;
    if (p == (void *)0) return;
    b = (unsigned long)p - RT_HDR;
    if (!rt_block_ok(b)) return;
    if ((RT_HDRP(b)[RT_W_SIZE] & RT_USED) == 0) return;
    sz = RT_HDRP(b)[RT_W_SIZE] & ~RT_USED;
    RT_HDRP(b)[RT_W_SIZE] = sz;
    RT_HDRP(b)[RT_W_NEXT] = 0;
    next = b + sz;
    if (next < rt_heap_cur && rt_block_ok(next) &&
        (RT_HDRP(next)[RT_W_SIZE] & RT_USED) == 0) {
        rt_free_remove(next);
        sz += RT_HDRP(next)[RT_W_SIZE] & ~RT_USED;
    }
    prev_sz = RT_HDRP(b)[RT_W_PREV];
    if (prev_sz >= RT_MIN_BLOCK && prev_sz <= b - rt_heap_start) {
        unsigned long prev = b - prev_sz;
        if (rt_block_ok(prev) && (RT_HDRP(prev)[RT_W_SIZE] & RT_USED) == 0 &&
            prev + (RT_HDRP(prev)[RT_W_SIZE] & ~RT_USED) == b) {
            rt_free_remove(prev);
            sz += RT_HDRP(prev)[RT_W_SIZE] & ~RT_USED;
            b = prev;
        }
    }
    RT_HDRP(b)[RT_W_SIZE] = sz;
    next = b + sz;
    if (next < rt_heap_cur)
        RT_HDRP(next)[RT_W_PREV] = sz;
    else if (next == rt_heap_cur)
        rt_last_size = sz;
    rt_free_add(b);
}

void *calloc(size_t n, size_t size) {
    size_t bytes;
    void *p;
    if (size != 0 && n > RT_SIZE_MAX / size) return (void *)0;
    bytes = n * size;
    p = malloc(bytes);
    if (!p) return (void *)0;
    memset(p, 0, bytes);
    return p;
}

void *realloc(void *p, size_t n) {
    unsigned long b;
    unsigned long old_total;
    unsigned long need;
    unsigned long next;
    void *q;
    if (p == (void *)0) return malloc(n);
    if (!rt_heap_ready) return (void *)0;
    if (n == 0) {
        free(p);
        return (void *)0;
    }
    b = (unsigned long)p - RT_HDR;
    if (!rt_block_ok(b)) return (void *)0;
    if ((RT_HDRP(b)[RT_W_SIZE] & RT_USED) == 0) return (void *)0;
    if (n > RT_SIZE_MAX - RT_HDR - (RT_ALIGN - 1)) return (void *)0;
    need = (n + RT_HDR + (RT_ALIGN - 1)) & ~(RT_ALIGN - 1);
    old_total = RT_HDRP(b)[RT_W_SIZE] & ~RT_USED;

    if (need <= old_total) {
        if (old_total - need >= RT_MIN_BLOCK)
            rt_split_block(b, old_total, need);
        return p;
    }

    next = b + old_total;
    if (next < rt_heap_cur && rt_block_ok(next) &&
        (RT_HDRP(next)[RT_W_SIZE] & RT_USED) == 0) {
        unsigned long next_total = RT_HDRP(next)[RT_W_SIZE] & ~RT_USED;
        unsigned long combined = old_total + next_total;
        if (combined >= need) {
            rt_free_remove(next);
            if (combined - need >= RT_MIN_BLOCK)
                rt_split_block(b, combined, need);
            else {
                unsigned long end = b + combined;
                RT_HDRP(b)[RT_W_SIZE] = combined | RT_USED;
                RT_HDRP(b)[RT_W_NEXT] = 0;
                if (end < rt_heap_cur)
                    RT_HDRP(end)[RT_W_PREV] = combined;
                else if (end == rt_heap_cur)
                    rt_last_size = combined;
            }
            return p;
        }
        if (b + combined == rt_heap_cur) {
            unsigned long want = b + need;
            if (my_brk(want) == want) {
                rt_free_remove(next);
                RT_HDRP(b)[RT_W_SIZE] = need | RT_USED;
                RT_HDRP(b)[RT_W_NEXT] = 0;
                rt_heap_cur = want;
                rt_last_size = need;
                return p;
            }
        }
    }
    if (b + old_total == rt_heap_cur) {
        unsigned long want = b + need;
        if (my_brk(want) == want) {
            RT_HDRP(b)[RT_W_SIZE] = need | RT_USED;
            RT_HDRP(b)[RT_W_NEXT] = 0;
            rt_heap_cur = want;
            rt_last_size = need;
            return p;
        }
    }

    q = malloc(n);
    if (q == (void *)0) return (void *)0;
    {
        unsigned long old_payload = old_total - RT_HDR;
        unsigned long cpy = n;
        if (old_payload < cpy) cpy = old_payload;
        memcpy(q, p, (size_t)cpy);
    }
    free(p);
    return q;
}

void _fini(void);

/* glibc-style exit(): run the .fini chain (destructors) before terminating.
 * __libc_start_main only calls _fini when main returns normally, so there
 * is no double execution. */
void exit(int code) {
    _fini();
    my_exit(code);
}

void abort(void) { my_exit(134); }

int abs(int v) { if (v < 0) return -v; return v; }
long labs(long v) { if (v < 0) return -v; return v; }

long rt_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'z') return c - 'a' + 10;
    if (c >= 'A' && c <= 'Z') return c - 'A' + 10;
    return -1;
}

long strtol(const char *s, char **endptr, int base) {
    unsigned long v = 0;
    int neg = 0;
    int any = 0;
    while (isspace((int)*s)) s++;
    if (*s == '-') { neg = 1; s++; }
    else if (*s == '+') s++;
    if (base == 0) {
        if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { base = 16; s += 2; }
        else if (s[0] == '0') { base = 8; s++; }
        else base = 10;
    } else if (base == 16 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s += 2;
    }
    while (*s) {
        long d = rt_digit(*s);
        if (d < 0 || d >= base) break;
        v = v * (unsigned long)base + (unsigned long)d;
        s++;
        any = 1;
    }
    if (endptr) *endptr = (char *)s;
    if (!any) return 0;
    if (neg) return -(long)v;
    return (long)v;
}

int atoi(const char *s) { return (int)strtol(s, (char **)0, 10); }

int rand(void) {
    rt_seed = rt_seed * 1103515245 + 12345;
    return (int)((rt_seed >> 16) & 0x7fff);
}

void srand(unsigned int seed) { rt_seed = (unsigned long)seed; }
