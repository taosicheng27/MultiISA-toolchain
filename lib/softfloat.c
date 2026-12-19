/* SPDX-License-Identifier: BSD-3-Clause */
/* softfloat.c - small software IEEE-754 double helpers for libmyc.
 *
 * The teaching compiler represents double/float values as 64-bit IEEE-754
 * bit patterns in ordinary integer registers.  Arithmetic and conversions
 * call these helpers, so the same binaries run on all five simulators
 * without requiring native FP instructions.  Rounding is truncating
 * (round-toward-zero); exact binary-fraction test values are unaffected.
 */
#define SIGNMASK 0x8000000000000000UL
#define ABSMASK  0x7fffffffffffffffUL
#define FRACMASK 0x000fffffffffffffUL
#define IMPBIT   0x0010000000000000UL

static int fsign(unsigned long b) { return (int)(b >> 63); }
static int fexp(unsigned long b) { return (int)((b >> 52) & 0x7ff); }
static unsigned long ffrac(unsigned long b) { return b & FRACMASK; }

static int bitlen(unsigned long x) {
    int n = 0;
    while (x) { x = x >> 1; n++; }
    return n;
}

static unsigned long packd(int sign, int exp, unsigned long frac) {
    return ((unsigned long)sign << 63) | ((unsigned long)(exp & 0x7ff) << 52) |
           (frac & FRACMASK);
}

unsigned long __my_i2d(long v) {
    int sign = v < 0;
    unsigned long u = sign ? (unsigned long)(-v) : (unsigned long)v;
    if (u == 0) return sign ? SIGNMASK : 0;
    int n = bitlen(u) - 1;
    int e = n + 1023;
    unsigned long m = (n <= 52) ? (u << (52 - n)) : (u >> (n - 52));
    return packd(sign, e, m);
}

long __my_d2i(unsigned long b) {
    int e = fexp(b);
    if (e == 0x7ff) return fsign(b) ? (-9223372036854775807L - 1)
                                    : 9223372036854775807L;
    int x = e - 1023;
    if (x < 0) return 0;
    unsigned long m = ffrac(b) | IMPBIT;
    if (x > 62) return fsign(b) ? (-9223372036854775807L - 1)
                                : 9223372036854775807L;
    unsigned long v = (x >= 52) ? (m << (x - 52)) : (m >> (52 - x));
    return fsign(b) ? -(long)v : (long)v;
}

static unsigned long faddsub(unsigned long a, unsigned long b, int negb) {
    int sa = fsign(a);
    int sb = fsign(b) ^ (negb ? 1 : 0);
    int ea = fexp(a), eb = fexp(b);
    unsigned long fa = ffrac(a), fb = ffrac(b);
    if (ea == 0x7ff) return a;
    if (eb == 0x7ff) return (b & ABSMASK) | ((unsigned long)sb << 63);
    if ((ea == 0 && fa == 0) && (eb == 0 && fb == 0))
        return ((unsigned long)(sa & sa & sb) << 63);
    if (ea == 0 && fa == 0) return (b & ABSMASK) | ((unsigned long)sb << 63);
    if (eb == 0 && fb == 0) return a;

    int xa = ea ? ea - 1023 : -1022;
    int xb = eb ? eb - 1023 : -1022;
    unsigned long ma = ea ? (fa | IMPBIT) : fa;
    unsigned long mb = eb ? (fb | IMPBIT) : fb;
    if (xa < xb) {
        int t = xa; xa = xb; xb = t;
        unsigned long tm = ma; ma = mb; mb = tm;
        int ts = sa; sa = sb; sb = ts;
    }
    int d = xa - xb;
    if (d > 63) mb = 0;
    else mb = mb >> d;
    long long sm = (sa ? -(long long)ma : (long long)ma) +
                   (sb ? -(long long)mb : (long long)mb);
    if (sm == 0) return 0;
    int sr = sm < 0;
    unsigned long m = sr ? (unsigned long)(-sm) : (unsigned long)sm;
    int x = xa;
    while (m >> 53) { m = m >> 1; x++; }
    while (m < IMPBIT) { m = m << 1; x--; }
    int e = x + 1023;
    if (e <= 0) return (unsigned long)sr << 63;
    if (e >= 0x7ff) return ((unsigned long)sr << 63) | 0x7ff0000000000000UL;
    return packd(sr, e, m);
}

unsigned long __my_fadd(unsigned long a, unsigned long b) {
    return faddsub(a, b, 0);
}
unsigned long __my_fsub(unsigned long a, unsigned long b) {
    return faddsub(a, b, 1);
}
unsigned long __my_fneg(unsigned long a) { return a ^ SIGNMASK; }

static unsigned long getbits(unsigned long hi, unsigned long lo, int sh) {
    if (sh <= 0) return lo;
    if (sh >= 128) return 0;
    if (sh >= 64) return hi >> (sh - 64);
    if (sh == 0) return lo;
    return (lo >> sh) | (hi << (64 - sh));
}

unsigned long __my_fmul(unsigned long a, unsigned long b) {
    int sa = fsign(a), sb = fsign(b);
    int ea = fexp(a), eb = fexp(b);
    unsigned long fa = ffrac(a), fb = ffrac(b);
    if (ea == 0x7ff || eb == 0x7ff)
        return ((unsigned long)(sa ^ sb) << 63) | 0x7ff0000000000000UL;
    if ((ea == 0 && fa == 0) || (eb == 0 && fb == 0))
        return (unsigned long)(sa ^ sb) << 63;
    int xa = ea ? ea - 1023 : -1022;
    int xb = eb ? eb - 1023 : -1022;
    unsigned long ma = fa | IMPBIT;
    unsigned long mb = fb | IMPBIT;
    unsigned long a0 = ma & 0xffffffffUL, a1 = ma >> 32;
    unsigned long b0 = mb & 0xffffffffUL, b1 = mb >> 32;
    unsigned long p0 = a0 * b0;
    unsigned long p1 = a0 * b1;
    unsigned long p2 = a1 * b0;
    unsigned long p3 = a1 * b1;
    unsigned long mid = (p0 >> 32) + (p1 & 0xffffffffUL) +
                        (p2 & 0xffffffffUL);
    unsigned long lo = (p0 & 0xffffffffUL) | ((mid & 0xffffffffUL) << 32);
    unsigned long hi = p3 + (p1 >> 32) + (p2 >> 32) + (mid >> 32);
    int n = hi ? 64 + bitlen(hi) : bitlen(lo);
    int sh = n - 53;
    unsigned long m = getbits(hi, lo, sh);
    int e = xa + xb + n - 105 + 1023;
    if (e <= 0) return (unsigned long)(sa ^ sb) << 63;
    if (e >= 0x7ff) return ((unsigned long)(sa ^ sb) << 63) | 0x7ff0000000000000UL;
    return packd(sa ^ sb, e, m);
}

unsigned long __my_fdiv(unsigned long a, unsigned long b) {
    int sa = fsign(a), sb = fsign(b);
    int ea = fexp(a), eb = fexp(b);
    unsigned long fa = ffrac(a), fb = ffrac(b);
    if (ea == 0x7ff) return ((unsigned long)(sa ^ sb) << 63) | 0x7ff0000000000000UL;
    if (eb == 0x7ff || (eb == 0 && fb == 0))
        return ((unsigned long)(sa ^ sb) << 63);
    if (ea == 0 && fa == 0) return (unsigned long)(sa ^ sb) << 63;
    int xa = ea ? ea - 1023 : -1022;
    int xb = eb ? eb - 1023 : -1022;
    unsigned long ma = fa | IMPBIT;
    unsigned long mb = fb | IMPBIT;
    unsigned long rem = 0, q = 0;
    for (int i = 0; i < 108; i++) {
        rem = rem << 1;
        if (i < 53) rem = rem | ((ma >> (52 - i)) & 1);
        if (rem >= mb) {
            rem = rem - mb;
            q = q | (1UL << (107 - i));
        }
    }
    int n = bitlen(q);
    int sh = n - 53;
    unsigned long m = q >> sh;
    int e = xa - xb + n - 56 + 1023;
    if (e <= 0) return (unsigned long)(sa ^ sb) << 63;
    if (e >= 0x7ff) return ((unsigned long)(sa ^ sb) << 63) | 0x7ff0000000000000UL;
    return packd(sa ^ sb, e, m);
}

static int fcmp(unsigned long a, unsigned long b) {
    int sa = fsign(a), sb = fsign(b);
    unsigned long aa = a & ABSMASK, bb = b & ABSMASK;
    if (aa == 0 && bb == 0) return 0;
    if (sa != sb) return sa ? -1 : 1;
    int c;
    int ea = fexp(a), eb = fexp(b);
    unsigned long fa = ffrac(a), fb = ffrac(b);
    if (ea != eb) c = ea < eb ? -1 : 1;
    else if (fa != fb) c = fa < fb ? -1 : 1;
    else c = 0;
    return sa ? -c : c;
}
int __my_feq(unsigned long a, unsigned long b) { return fcmp(a, b) == 0; }
int __my_fne(unsigned long a, unsigned long b) { return fcmp(a, b) != 0; }
int __my_flt(unsigned long a, unsigned long b) { return fcmp(a, b) < 0; }
int __my_fle(unsigned long a, unsigned long b) { return fcmp(a, b) <= 0; }
int __my_fgt(unsigned long a, unsigned long b) { return fcmp(a, b) > 0; }
int __my_fge(unsigned long a, unsigned long b) { return fcmp(a, b) >= 0; }

int my_ftoa(unsigned long bits, char *buf, int prec) {
    int p = 0;
    if (fexp(bits) == 0x7ff) {
        char *s = fsign(bits) ? "-inf" : "inf";
        int i = 0;
        while (s[i]) { buf[p++] = s[i++]; }
        buf[p] = 0;
        return p;
    }
    if (fsign(bits)) { buf[p++] = '-'; bits = bits ^ SIGNMASK; }
    unsigned long ip = (unsigned long)__my_d2i(bits);
    char tmp[32];
    int n = 0;
    if (ip == 0) tmp[n++] = '0';
    while (ip) { tmp[n++] = (char)('0' + (int)(ip % 10)); ip = ip / 10; }
    while (n) buf[p++] = tmp[--n];
    if (prec > 0) {
        buf[p++] = '.';
        unsigned long frac = __my_fsub(bits, __my_i2d((long)__my_d2i(bits)));
        for (int k = 0; k < prec; k++) {
            frac = __my_fmul(frac, __my_i2d(10));
            int d = (int)__my_d2i(frac);
            if (d < 0) d = 0;
            if (d > 9) d = 9;
            buf[p++] = (char)('0' + d);
            frac = __my_fsub(frac, __my_i2d(d));
        }
    }
    buf[p] = 0;
    return p;
}
