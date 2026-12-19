/* SPDX-License-Identifier: BSD-3-Clause */
/* printf.c - stack-argument printf for the mycc teaching runtime.
 *
 * The compiler lowers printf(fmt, ...) into my_vprintf(argbase, nargs):
 * argbase points at the last pushed argument; arguments are contiguous
 * 8-byte slots in reverse order and the format string is slots[nargs-1].
 *
 * Supported: %d %i %u %o %x %X %p %s %c %% with '-'/'0' flags, decimal
 * width, and an ignored 'l' length modifier.  Returns the output count.
 */
#include <stdarg.h>

int my_write(int fd, char *buf, int len);
int my_ftoa(unsigned long bits, char *buf, int prec);

int my_put_c(char c) { return my_write(1, &c, 1); }

int my_put_s(char *s) {
    int n = 0;
    if (!s) s = "(null)";
    while (s[n]) n++;
    return my_write(1, s, n);
}

int my_padchar(int zero) { if (zero) return '0'; return ' '; }

int my_pad(int n, char c) {
    int i = 0;
    while (i < n) {
        my_put_c(c);
        i++;
    }
    return n;
}

int my_put_udec(unsigned long v, int width, int zero, int left) {
    char b[32];
    int n = 0;
    int total = 0;
    if (v == 0) {
        b[n] = '0';
        n++;
    }
    while (v) {
        b[n] = (char)('0' + (int)(v % 10));
        n++;
        v = v / 10;
    }
    if (!left && width > n) total += my_pad(width - n, my_padchar(zero));
    {
        int i = n;
        while (i) {
            i--;
            my_put_c(b[i]);
            total++;
        }
    }
    if (left && width > n) total += my_pad(width - n, ' ');
    return total;
}

int my_put_base(unsigned long v, int base, int upper, int prefix,
                int width, int zero, int left) {
    char b[32];
    int n = 0;
    int total = 0;
    int plen = 0;
    if (prefix) plen = 2;
    if (v == 0) {
        b[n] = '0';
        n++;
    }
    while (v) {
        int d = (int)(v % (unsigned long)base);
        if (d < 10) b[n] = (char)('0' + d);
        else if (upper) b[n] = (char)('A' + d - 10);
        else b[n] = (char)('a' + d - 10);
        n++;
        v = v / (unsigned long)base;
    }
    if (prefix) {
        my_put_c('0');
        if (upper) my_put_c('X');
        else my_put_c('x');
        total += 2;
    }
    if (!left && width > n + plen)
        total += my_pad(width - n - plen, my_padchar(zero));
    {
        int i = n;
        while (i) {
            i--;
            my_put_c(b[i]);
            total++;
        }
    }
    if (left && width > n + plen) total += my_pad(width - n - plen, ' ');
    return total;
}

int my_put_dec(long v, int width, int zero, int left) {
    char b[32];
    int n = 0;
    int neg = 0;
    int total = 0;
    unsigned long mag;
    if (v < 0) {
        neg = 1;
        mag = (unsigned long)0 - (unsigned long)v;
    } else {
        mag = (unsigned long)v;
    }
    if (mag == 0) {
        b[n] = '0';
        n++;
    }
    while (mag) {
        b[n] = (char)('0' + (int)(mag % 10));
        n++;
        mag = mag / 10;
    }
    if (!left && width > n + neg) {
        if (zero) {
            if (neg) {
                my_put_c('-');
                total++;
            }
            total += my_pad(width - n - neg, '0');
        } else {
            total += my_pad(width - n - neg, ' ');
            if (neg) {
                my_put_c('-');
                total++;
            }
        }
    } else if (neg) {
        my_put_c('-');
        total++;
    }
    {
        int i = n;
        while (i) {
            i--;
            my_put_c(b[i]);
            total++;
        }
    }
    if (left && width > n + neg) total += my_pad(width - n - neg, ' ');
    return total;
}

typedef struct {
    long *slots; /* printf lowering: reversed stack argument slots */
    long nargs;
    long ai;
    va_list ap;  /* vprintf: caller-provided varargs cursor */
    int use_va;
} ArgSrc;

static long src_arg(ArgSrc *s) {
    if (s->use_va) return va_arg(s->ap, long);
    long v = 0;
    if (s->ai < s->nargs) v = s->slots[s->nargs - 1 - s->ai];
    s->ai++;
    return v;
}

static int my_format(const char *fmt, ArgSrc *src) {
    int total = 0;
    while (*fmt) {
        if (*fmt != '%') {
            my_put_c(*fmt);
            total++;
            fmt++;
            continue;
        }
        fmt++;
        if (*fmt == '%') {
            my_put_c('%');
            total++;
            fmt++;
            continue;
        }
        int left = 0;
        int zero = 0;
        while (*fmt == '-' || *fmt == '0') {
            if (*fmt == '-') left = 1;
            else zero = 1;
            fmt++;
        }
        int width = 0;
        while (*fmt >= '0' && *fmt <= '9') {
            width = width * 10 + (int)(*fmt - '0');
            fmt++;
        }
        int prec = -1;
        if (*fmt == '.') {
            fmt++;
            prec = 0;
            while (*fmt >= '0' && *fmt <= '9') {
                prec = prec * 10 + (int)(*fmt - '0');
                fmt++;
            }
        }
        while (*fmt == 'l' || *fmt == 'h') fmt++;
        char spec = *fmt;
        if (spec) fmt++;
        long val = src_arg(src);
        if (spec == 's') {
            char *s = (char *)val;
            int n = 0;
            if (!s) s = "(null)";
            while (s[n]) n++;
            if (!left && width > n) total += my_pad(width - n, ' ');
            total += my_put_s(s);
            if (left && width > n) total += my_pad(width - n, ' ');
        } else if (spec == 'd' || spec == 'i') {
            total += my_put_dec(val, width, zero, left);
        } else if (spec == 'u') {
            total += my_put_udec((unsigned long)val, width, zero, left);
        } else if (spec == 'o') {
            total += my_put_base((unsigned long)val, 8, 0, 0, width, zero, left);
        } else if (spec == 'x') {
            total += my_put_base((unsigned long)val, 16, 0, 0, width, zero, left);
        } else if (spec == 'X') {
            total += my_put_base((unsigned long)val, 16, 1, 0, width, zero, left);
        } else if (spec == 'p') {
            total += my_put_base((unsigned long)val, 16, 0, 1, width, zero, left);
        } else if (spec == 'c') {
            my_put_c((char)val);
            total++;
        } else if (spec == 'f') {
            char fb[64];
            my_ftoa((unsigned long)val, fb, prec < 0 ? 6 : prec);
            total += my_put_s(fb);
        } else {
            my_put_c('%');
            total++;
            if (spec) {
                my_put_c(spec);
                total++;
            }
        }
    }
    return total;
}

int my_vprintf(char *argbase, long nargs) {
    ArgSrc src;
    src.slots = (long *)argbase;
    src.nargs = nargs;
    src.ai = 1;
    src.use_va = 0;
    return my_format((const char *)src.slots[nargs - 1], &src);
}

int vprintf(const char *fmt, va_list ap) {
    ArgSrc src;
    src.slots = 0;
    src.nargs = 0;
    src.ai = 0;
    src.use_va = 1;
    src.ap = ap;
    return my_format(fmt, &src);
}
