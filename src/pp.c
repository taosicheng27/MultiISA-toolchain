/* SPDX-License-Identifier: BSD-3-Clause */
/* pp.c - C preprocessor implementation and mycpp command. */
#include "pp.h"

#include <ctype.h>

typedef struct {
    char name[128];
    char *body;
    int is_func;
    int variadic; /* last parameter is "..." */
    int nparams;
    char params[16][64];
} Macro;

typedef struct {
    int parent; /* parent active state */
    int active; /* this branch active */
    int taken;  /* a branch has been taken */
    int seen_else;
} Cond;

struct PP {
    Macro *m;
    int nm, capm;
    char **inc;
    int ninc, capinc;
    Cond cond[128];
    int cdepth;
    char **once;
    int nonce, caponce;
    int errors;
    int depth;
    const char *file;
    int line;
};

/* ------------------------------------------------------------------ */
/* macro table                                                         */
/* ------------------------------------------------------------------ */
static Macro *find_macro(PP *pp, const char *name) {
    for (int i = 0; i < pp->nm; i++)
        if (!strcmp(pp->m[i].name, name)) return &pp->m[i];
    return NULL;
}

static void set_macro_ex(PP *pp, const char *name, const char *body, int is_func,
                         int variadic, char params[][64], int nparams) {
    Macro *m = find_macro(pp, name);
    if (!m) {
        if (pp->nm == pp->capm) {
            pp->capm = pp->capm ? pp->capm * 2 : 32;
            pp->m = (Macro *)xrealloc(pp->m, (size_t)pp->capm * sizeof *pp->m);
        }
        m = &pp->m[pp->nm++];
        memset(m, 0, sizeof *m);
        snprintf(m->name, sizeof m->name, "%s", name);
    } else if (m->body && body &&
               (strcmp(m->body, body) != 0 || m->is_func != is_func ||
                m->variadic != variadic || m->nparams != nparams)) {
        warnx_("%s:%d: macro '%s' redefined", pp->file ? pp->file : "<cmdline>",
               pp->line, name);
    }
    free(m->body);
    m->body = xstrdup(body ? body : "");
    m->is_func = is_func;
    m->variadic = variadic;
    m->nparams = nparams;
    for (int i = 0; i < nparams; i++)
        snprintf(m->params[i], sizeof m->params[i], "%s", params[i]);
}

static void set_macro(PP *pp, const char *name, const char *body) {
    set_macro_ex(pp, name, body, 0, 0, NULL, 0);
}

static void del_macro(PP *pp, const char *name) {
    for (int i = 0; i < pp->nm; i++) {
        if (!strcmp(pp->m[i].name, name)) {
            free(pp->m[i].body);
            memmove(&pp->m[i], &pp->m[i + 1],
                    (size_t)(pp->nm - i - 1) * sizeof *pp->m);
            pp->nm--;
            return;
        }
    }
}

PP *pp_new(void) {
    PP *pp = (PP *)xcalloc(1, sizeof *pp);
    return pp;
}

void pp_free(PP *pp) {
    if (!pp) return;
    for (int i = 0; i < pp->nm; i++) free(pp->m[i].body);
    for (int i = 0; i < pp->ninc; i++) free(pp->inc[i]);
    for (int i = 0; i < pp->nonce; i++) free(pp->once[i]);
    free(pp->m);
    free(pp->inc);
    free(pp->once);
    free(pp);
}

void pp_add_include_dir(PP *pp, const char *dir) {
    if (pp->ninc == pp->capinc) {
        pp->capinc = pp->capinc ? pp->capinc * 2 : 8;
        pp->inc = (char **)xrealloc(pp->inc, (size_t)pp->capinc * sizeof(char *));
    }
    pp->inc[pp->ninc++] = xstrdup(dir);
}

int pp_define(PP *pp, const char *def) {
    char tmp[512];
    snprintf(tmp, sizeof tmp, "%s", def);
    char *eq = strchr(tmp, '=');
    if (eq) {
        *eq = 0;
        set_macro(pp, trim(tmp), trim(eq + 1));
    } else {
        set_macro(pp, trim(tmp), "1");
    }
    LOG("command-line define %s", def);
    return 0;
}

int pp_undef(PP *pp, const char *name) {
    del_macro(pp, trim((char *)name));
    LOG("command-line undef %s", name);
    return 0;
}

int pp_error_count(const PP *pp) { return pp->errors; }

static void pp_error(PP *pp, const char *fmt, ...) {
    char msg[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    fprintf(stderr, "%s:%d: error: %s\n", pp->file ? pp->file : "<pp>",
            pp->line, msg);
    LOG("error %s:%d: %s", pp->file ? pp->file : "<pp>", pp->line, msg);
    pp->errors++;
}

static void pp_warn(PP *pp, const char *fmt, ...) {
    char msg[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    fprintf(stderr, "%s:%d: warning: %s\n", pp->file ? pp->file : "<pp>",
            pp->line, msg);
    LOG("warning %s:%d: %s", pp->file ? pp->file : "<pp>", pp->line, msg);
}

/* ------------------------------------------------------------------ */
/* text utilities                                                      */
/* ------------------------------------------------------------------ */
static void splice_lines(const char *src, Buf *out) {
    for (size_t i = 0; src[i]; i++) {
        if (src[i] == '\\' && src[i + 1] == '\n') { i++; continue; }
        if (src[i] == '\\' && src[i + 1] == '\r' && src[i + 2] == '\n') {
            i += 2;
            continue;
        }
        buf_putc(out, src[i]);
    }
}

static void strip_comments(const char *src, Buf *out) {
    enum { NORMAL, STR, CHR, LINE, BLOCK } st = NORMAL;
    for (size_t i = 0; src[i]; i++) {
        int c = (unsigned char)src[i];
        if (st == NORMAL) {
            if (c == '"') { st = STR; buf_putc(out, c); }
            else if (c == '\'') { st = CHR; buf_putc(out, c); }
            else if (c == '/' && src[i + 1] == '/') { st = LINE; i++; buf_putc(out, ' '); }
            else if (c == '/' && src[i + 1] == '*') { st = BLOCK; i++; buf_putc(out, ' '); }
            else buf_putc(out, c);
        } else if (st == STR || st == CHR) {
            buf_putc(out, c);
            if (c == '\\' && src[i + 1]) { buf_putc(out, src[++i]); continue; }
            if ((st == STR && c == '"') || (st == CHR && c == '\'')) st = NORMAL;
        } else if (st == LINE) {
            if (c == '\n') { st = NORMAL; buf_putc(out, c); }
        } else { /* BLOCK */
            if (c == '*' && src[i + 1] == '/') { st = NORMAL; i++; buf_putc(out, ' '); }
            else if (c == '\n') buf_putc(out, c);
            else buf_putc(out, ' ');
        }
    }
}

static char *dir_of(const char *path) {
    char *d = xstrdup(path);
    char *slash = strrchr(d, '/');
    if (slash) *slash = 0;
    else { free(d); d = xstrdup("."); }
    return d;
}

/* ------------------------------------------------------------------ */
/* macro expansion                                                     */
/* ------------------------------------------------------------------ */
static void expand(PP *pp, const char *s, Buf *out, int depth);

static void copy_arg(char *dst, const char *s, size_t n) {
    while (n && (s[0] == ' ' || s[0] == '\t')) { s++; n--; }
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t')) n--;
    if (n > 1023) n = 1023;
    memcpy(dst, s, n);
    dst[n] = 0;
}

/* Parse "(a, (b,c), "x,y")" starting at *pos. Returns argument count,
 * or -1 on malformed input. Arguments are stored verbatim (trimmed). */
static int parse_args(const char *s, size_t *pos, char args[][1024], int max) {
    size_t k = *pos;
    if (s[k] != '(') return -1;
    k++;
    while (s[k] == ' ' || s[k] == '\t') k++;
    if (s[k] == ')') { *pos = k + 1; return 0; }
    int n = 0;
    size_t start = k;
    int nest = 0;
    for (; s[k]; k++) {
        int c = (unsigned char)s[k];
        if (c == '"' || c == '\'') {
            int q = c;
            k++;
            while (s[k]) {
                if (s[k] == '\\' && s[k + 1]) { k += 2; continue; }
                if (s[k] == q) break;
                k++;
            }
            if (!s[k]) return -1;
            continue;
        }
        if (c == '(') nest++;
        else if (c == ')') {
            if (nest == 0) {
                if (n >= max) return -1;
                copy_arg(args[n], s + start, k - start);
                n++;
                *pos = k + 1;
                return n;
            }
            nest--;
        } else if (c == ',' && nest == 0) {
            if (n >= max) return -1;
            copy_arg(args[n], s + start, k - start);
            n++;
            start = k + 1;
        }
    }
    return -1;
}

static void substitute(PP *pp, const Macro *m, char args[][1024], Buf *out) {
    const char *s = m->body;
    for (size_t i = 0; s[i];) {
        int c = (unsigned char)s[i];
        if (c == '"' || c == '\'') {
            int q = c;
            buf_putc(out, c);
            i++;
            while (s[i]) {
                buf_putc(out, s[i]);
                if (s[i] == '\\' && s[i + 1]) {
                    buf_putc(out, s[i + 1]);
                    i += 2;
                    continue;
                }
                if (s[i] == q) { i++; break; }
                i++;
            }
            continue;
        }
        if (isalpha(c) || c == '_') {
            size_t j = i;
            while (isalnum((unsigned char)s[j]) || s[j] == '_') j++;
            size_t n = j - i;
            if (m->variadic && n == 11 && !strncmp(s + i, "__VA_ARGS__", 11)) {
                buf_puts(out, args[m->nparams]);
                i = j;
                continue;
            }
            int done = 0;
            for (int k = 0; k < m->nparams; k++) {
                if (strlen(m->params[k]) == n && !strncmp(s + i, m->params[k], n)) {
                    buf_puts(out, args[k]);
                    done = 1;
                    break;
                }
            }
            if (!done) buf_add(out, s + i, n);
            i = j;
            continue;
        }
        buf_putc(out, c);
        i++;
    }
    (void)pp;
}

static void expand(PP *pp, const char *s, Buf *out, int depth) {
    for (size_t i = 0; s[i];) {
        int c = (unsigned char)s[i];
        if (c == '"' || c == '\'') {
            int q = c;
            buf_putc(out, c);
            i++;
            while (s[i]) {
                buf_putc(out, s[i]);
                if (s[i] == '\\' && s[i + 1]) {
                    buf_putc(out, s[i + 1]);
                    i += 2;
                    continue;
                }
                if (s[i] == q) { i++; break; }
                i++;
            }
            continue;
        }
        if (isalpha(c) || c == '_') {
            size_t j = i;
            while (isalnum((unsigned char)s[j]) || s[j] == '_') j++;
            char name[128];
            size_t n = j - i;
            if (n >= sizeof name) n = sizeof name - 1;
            memcpy(name, s + i, n);
            name[n] = 0;
            if (!strcmp(name, "__LINE__")) {
                buf_printf(out, "%d", pp->line);
                i = j;
                continue;
            }
            if (!strcmp(name, "__FILE__")) {
                buf_putc(out, '"');
                for (const char *f = pp->file ? pp->file : ""; *f; f++) {
                    if (*f == '\\' || *f == '"') buf_putc(out, '\\');
                    buf_putc(out, *f);
                }
                buf_putc(out, '"');
                i = j;
                continue;
            }
            Macro *m = find_macro(pp, name);
            if (m && m->is_func && depth < 64) {
                size_t k = j;
                while (s[k] == ' ' || s[k] == '\t') k++;
                if (s[k] != '(') {
                    buf_add(out, s + i, j - i);
                    i = j;
                    continue;
                }
                char args[16][1024];
                int nargs = parse_args(s, &k, args, 16);
                if (nargs < 0) {
                    pp_error(pp, "bad invocation of macro '%s'", name);
                    buf_add(out, s + i, j - i);
                    i = j;
                    continue;
                }
                if (m->variadic ? nargs < m->nparams : nargs != m->nparams) {
                    pp_error(pp, "macro '%s' expects %d%s arguments, got %d", name,
                             m->nparams, m->variadic ? "+" : "", nargs);
                    buf_add(out, s + i, j - i);
                    i = j;
                    continue;
                }
                char eargs[16][1024];
                memset(eargs, 0, sizeof eargs);
                for (int a = 0; a < m->nparams; a++) {
                    Buf eb;
                    buf_init(&eb);
                    expand(pp, args[a], &eb, depth + 1);
                    buf_putc(&eb, 0);
                    snprintf(eargs[a], sizeof eargs[a], "%s", (char *)eb.data);
                    buf_free(&eb);
                }
                if (m->variadic) {
                    Buf vb;
                    buf_init(&vb);
                    for (int a = m->nparams; a < nargs; a++) {
                        if (a > m->nparams) buf_puts(&vb, ", ");
                        buf_puts(&vb, args[a]);
                    }
                    buf_putc(&vb, 0);
                    snprintf(eargs[m->nparams], sizeof eargs[0], "%s",
                             (char *)vb.data);
                    buf_free(&vb);
                }
                Buf sub;
                buf_init(&sub);
                substitute(pp, m, eargs, &sub);
                buf_putc(&sub, 0);
                expand(pp, (char *)sub.data, out, depth + 1);
                buf_free(&sub);
                i = k;
                continue;
            }
            if (m && !m->is_func && depth < 64) {
                expand(pp, m->body, out, depth + 1);
            } else {
                buf_add(out, s + i, j - i);
            }
            i = j;
            continue;
        }
        buf_putc(out, c);
        i++;
    }
}

static void replace_defined(PP *pp, const char *s, Buf *out) {
    for (size_t i = 0; s[i];) {
        if (isalpha((unsigned char)s[i]) || s[i] == '_') {
            size_t j = i;
            while (isalnum((unsigned char)s[j]) || s[j] == '_') j++;
            size_t n = j - i;
            if (n == 7 && !strncmp(s + i, "defined", 7)) {
                size_t k = j;
                while (isspace((unsigned char)s[k])) k++;
                int paren = 0;
                if (s[k] == '(') { paren = 1; k++; while (isspace((unsigned char)s[k])) k++; }
                size_t a = k;
                while (isalnum((unsigned char)s[k]) || s[k] == '_') k++;
                char name[128];
                size_t len = k - a;
                if (len >= sizeof name) len = sizeof name - 1;
                memcpy(name, s + a, len);
                name[len] = 0;
                while (isspace((unsigned char)s[k])) k++;
                if (paren && s[k] == ')') k++;
                buf_puts(out, find_macro(pp, name) ? "1" : "0");
                i = k;
                continue;
            }
            buf_add(out, s + i, j - i);
            i = j;
            continue;
        }
        buf_putc(out, s[i]);
        i++;
    }
}

/* ------------------------------------------------------------------ */
/* #if expression evaluator                                            */
/* ------------------------------------------------------------------ */
typedef struct {
    const char *s;
    size_t i;
    PP *pp;
    int err;
} EP;

static void ews(EP *e) { while (isspace((unsigned char)e->s[e->i])) e->i++; }
static int econsume(EP *e, const char *op) {
    ews(e);
    size_t n = strlen(op);
    if (!strncmp(e->s + e->i, op, n)) { e->i += n; return 1; }
    return 0;
}
static long long e_lor(EP *e);
static long long e_unary(EP *e) {
    if (econsume(e, "!")) return !e_unary(e);
    if (econsume(e, "-")) return -e_unary(e);
    if (econsume(e, "+")) return e_unary(e);
    ews(e);
    if (e->s[e->i] == '(') {
        e->i++;
        long long v = e_lor(e);
        if (!econsume(e, ")")) { e->err = 1; return 0; }
        return v;
    }
    if (isdigit((unsigned char)e->s[e->i])) {
        char *end = NULL;
        long long v = strtoll(e->s + e->i, &end, 0);
        if (end == e->s + e->i) { e->err = 1; return 0; }
        e->i = (size_t)(end - e->s);
        while (e->s[e->i] == 'u' || e->s[e->i] == 'U' || e->s[e->i] == 'l' ||
               e->s[e->i] == 'L')
            e->i++;
        return v;
    }
    if (isalpha((unsigned char)e->s[e->i]) || e->s[e->i] == '_') {
        while (isalnum((unsigned char)e->s[e->i]) || e->s[e->i] == '_') e->i++;
        return 0; /* undefined identifiers evaluate to 0 */
    }
    e->err = 1;
    return 0;
}
static long long e_mul(EP *e) {
    long long v = e_unary(e);
    for (;;) {
        if (econsume(e, "*")) v *= e_unary(e);
        else if (econsume(e, "/")) {
            long long r = e_unary(e);
            if (!r) { e->err = 1; return 0; }
            v /= r;
        } else if (econsume(e, "%")) {
            long long r = e_unary(e);
            if (!r) { e->err = 1; return 0; }
            v %= r;
        } else return v;
    }
}
static long long e_add(EP *e) {
    long long v = e_mul(e);
    for (;;) {
        if (econsume(e, "+")) v += e_mul(e);
        else if (econsume(e, "-")) v -= e_mul(e);
        else return v;
    }
}
static long long e_rel(EP *e) {
    long long v = e_add(e);
    for (;;) {
        if (econsume(e, "<=")) v = v <= e_add(e);
        else if (econsume(e, ">=")) v = v >= e_add(e);
        else if (econsume(e, "<")) v = v < e_add(e);
        else if (econsume(e, ">")) v = v > e_add(e);
        else return v;
    }
}
static long long e_eq(EP *e) {
    long long v = e_rel(e);
    for (;;) {
        if (econsume(e, "==")) v = v == e_rel(e);
        else if (econsume(e, "!=")) v = v != e_rel(e);
        else return v;
    }
}
static long long e_land(EP *e) {
    long long v = e_eq(e);
    while (econsume(e, "&&")) v = v && e_eq(e);
    return v;
}
static long long e_lor(EP *e) {
    long long v = e_land(e);
    while (econsume(e, "||")) v = v || e_land(e);
    return v;
}

static int eval_if(PP *pp, const char *expr) {
    Buf a, b;
    buf_init(&a);
    buf_init(&b);
    replace_defined(pp, expr, &a);
    buf_putc(&a, 0);
    expand(pp, (char *)a.data, &b, 0);
    buf_putc(&b, 0);
    EP e;
    memset(&e, 0, sizeof e);
    e.s = (const char *)b.data;
    e.pp = pp;
    long long v = e_lor(&e);
    ews(&e);
    if (e.err || (e.s[e.i] && e.s[e.i] != '\n')) {
        pp_error(pp, "invalid #if expression: %s", (char *)b.data);
        v = 0;
    }
    LOG("#if %s -> %lld", (char *)b.data, v);
    buf_free(&a);
    buf_free(&b);
    return v != 0;
}

/* ------------------------------------------------------------------ */
/* conditionals / directives                                           */
/* ------------------------------------------------------------------ */
static int active(PP *pp) {
    if (pp->cdepth == 0) return 1;
    return pp->cond[pp->cdepth - 1].parent && pp->cond[pp->cdepth - 1].active;
}

static int include_once(PP *pp, const char *rp) {
    for (int i = 0; i < pp->nonce; i++)
        if (!strcmp(pp->once[i], rp)) return 1;
    return 0;
}
static void mark_once(PP *pp, const char *rp) {
    if (pp->nonce == pp->caponce) {
        pp->caponce = pp->caponce ? pp->caponce * 2 : 8;
        pp->once = (char **)xrealloc(pp->once, (size_t)pp->caponce * sizeof(char *));
    }
    pp->once[pp->nonce++] = xstrdup(rp);
}

static int resolve_include(PP *pp, const char *cur, const char *name, int angle,
                           char *out, size_t outsz) {
    if (name[0] == '/') {
        if (file_exists(name)) { snprintf(out, outsz, "%s", name); return 0; }
        return -1;
    }
    if (!angle) {
        char *d = dir_of(cur);
        char *p = path_join(d, name);
        if (file_exists(p)) { snprintf(out, outsz, "%s", p); free(d); free(p); return 0; }
        free(d);
        free(p);
    }
    for (int i = 0; i < pp->ninc; i++) {
        char *p = path_join(pp->inc[i], name);
        if (file_exists(p)) { snprintf(out, outsz, "%s", p); free(p); return 0; }
        free(p);
    }
    return -1;
}

static void handle_directive(PP *pp, const char *path, const char *rp, char *line,
                             Buf *out) {
    char *p = skip_ws(line);
    char name[64];
    size_t n = 0;
    while (p[n] && (isalnum((unsigned char)p[n]) || p[n] == '_') &&
           n < sizeof name - 1)
        n++;
    memcpy(name, p, n);
    name[n] = 0;
    char *rest = trim(p + n);

    if (!strcmp(name, "include")) {
        if (!active(pp)) return;
        char fname[512];
        int angle = 0;
        char *q = skip_ws(rest);
        if (*q == '"') {
            q++;
            char *e = strchr(q, '"');
            if (!e) { pp_error(pp, "bad #include"); return; }
            size_t len = (size_t)(e - q);
            if (len >= sizeof fname) len = sizeof fname - 1;
            memcpy(fname, q, len);
            fname[len] = 0;
        } else if (*q == '<') {
            angle = 1;
            q++;
            char *e = strchr(q, '>');
            if (!e) { pp_error(pp, "bad #include"); return; }
            size_t len = (size_t)(e - q);
            if (len >= sizeof fname) len = sizeof fname - 1;
            memcpy(fname, q, len);
            fname[len] = 0;
        } else {
            pp_error(pp, "bad #include");
            return;
        }
        char resolved[1024];
        if (resolve_include(pp, path, fname, angle, resolved, sizeof resolved) != 0) {
            pp_error(pp, "cannot find include file '%s'", fname);
            return;
        }
        LOG("include %s (from %s:%d)", resolved, path, pp->line);
        pp_process_file(pp, resolved, out);
        buf_putc(out, '\n');
        return;
    }
    if (!strcmp(name, "define")) {
        if (!active(pp)) return;
        char *q = skip_ws(rest);
        char *nm = q;
        while (*q && (isalnum((unsigned char)*q) || *q == '_')) q++;
        if (q == nm) { pp_error(pp, "bad #define"); return; }
        char mname[128];
        size_t len = (size_t)(q - nm);
        if (len >= sizeof mname) len = sizeof mname - 1;
        memcpy(mname, nm, len);
        mname[len] = 0;
        int is_func = 0, nparams = 0, variadic = 0;
        char params[16][64];
        if (*q == '(') {
            is_func = 1;
            q++;
            q = skip_ws(q);
            if (*q == ')') {
                q++;
            } else {
                for (;;) {
                    q = skip_ws(q);
                    if (q[0] == '.' && q[1] == '.' && q[2] == '.') {
                        if (nparams >= 16) {
                            pp_error(pp, "too many macro parameters");
                            return;
                        }
                        variadic = 1;
                        q += 3;
                        q = skip_ws(q);
                        if (*q != ')') {
                            pp_error(pp, "bad macro parameter list");
                            return;
                        }
                        q++;
                        break;
                    }
                    char *ps = q;
                    while (*q && (isalnum((unsigned char)*q) || *q == '_')) q++;
                    if (q == ps) { pp_error(pp, "bad macro parameter"); return; }
                    if (nparams >= 16) { pp_error(pp, "too many macro parameters"); return; }
                    size_t pl = (size_t)(q - ps);
                    if (pl >= sizeof params[0]) pl = sizeof params[0] - 1;
                    memcpy(params[nparams], ps, pl);
                    params[nparams][pl] = 0;
                    nparams++;
                    q = skip_ws(q);
                    if (*q == ',') { q++; continue; }
                    if (*q == ')') { q++; break; }
                    pp_error(pp, "bad macro parameter list");
                    return;
                }
            }
        }
        char *body = trim(q);
        pp->file = path;
        set_macro_ex(pp, mname, body, is_func, variadic, params, nparams);
        LOG("define %s%s%s = %s", mname, is_func ? "(" : "",
            is_func ? ") " : "", body);
        return;
    }
    if (!strcmp(name, "undef")) {
        if (!active(pp)) return;
        char *q = trim(rest);
        char *e = q;
        while (*e && (isalnum((unsigned char)*e) || *e == '_')) e++;
        char save = *e;
        *e = 0;
        if (*q) { del_macro(pp, q); LOG("undef %s", q); }
        *e = save;
        return;
    }
    if (!strcmp(name, "ifdef") || !strcmp(name, "ifndef")) {
        int parent = active(pp);
        char *q = trim(rest);
        char *e = q;
        while (*e && (isalnum((unsigned char)*e) || *e == '_')) e++;
        char save = *e;
        *e = 0;
        int has = *q && find_macro(pp, q) != NULL;
        *e = save;
        int v = parent ? (name[2] == 'n' ? !has : has) : 0;
        if (pp->cdepth >= 128) { pp_error(pp, "conditional nesting too deep"); return; }
        Cond *c = &pp->cond[pp->cdepth++];
        c->parent = parent;
        c->active = v;
        c->taken = v;
        c->seen_else = 0;
        LOG("#%s %s -> %d", name, q, v);
        return;
    }
    if (!strcmp(name, "if")) {
        int parent = active(pp);
        int v = parent ? eval_if(pp, rest) : 0;
        if (pp->cdepth >= 128) { pp_error(pp, "conditional nesting too deep"); return; }
        Cond *c = &pp->cond[pp->cdepth++];
        c->parent = parent;
        c->active = v;
        c->taken = v;
        c->seen_else = 0;
        return;
    }
    if (!strcmp(name, "elif")) {
        if (pp->cdepth == 0) { pp_error(pp, "#elif without #if"); return; }
        Cond *c = &pp->cond[pp->cdepth - 1];
        if (c->seen_else) { pp_error(pp, "#elif after #else"); return; }
        if (!c->parent || c->taken) {
            c->active = 0;
        } else {
            int v = eval_if(pp, rest);
            c->active = v;
            if (v) c->taken = 1;
        }
        return;
    }
    if (!strcmp(name, "else")) {
        if (pp->cdepth == 0) { pp_error(pp, "#else without #if"); return; }
        Cond *c = &pp->cond[pp->cdepth - 1];
        if (c->seen_else) { pp_error(pp, "duplicate #else"); return; }
        c->seen_else = 1;
        c->active = c->parent && !c->taken;
        c->taken = 1;
        return;
    }
    if (!strcmp(name, "endif")) {
        if (pp->cdepth == 0) { pp_error(pp, "#endif without #if"); return; }
        pp->cdepth--;
        return;
    }
    if (!strcmp(name, "error")) {
        if (active(pp)) pp_error(pp, "#error %s", rest);
        return;
    }
    if (!strcmp(name, "warning")) {
        if (active(pp)) pp_warn(pp, "#warning %s", rest);
        return;
    }
    if (!strcmp(name, "pragma")) {
        if (active(pp) && starts_with(skip_ws(rest), "once")) mark_once(pp, rp);
        return;
    }
    if (!strcmp(name, "line") || name[0] == 0) return;
    if (active(pp)) pp_warn(pp, "unknown directive '#%s' ignored", name);
}

/* ------------------------------------------------------------------ */
/* file processing                                                     */
/* ------------------------------------------------------------------ */
int pp_process_file(PP *pp, const char *path, Buf *out) {
    if (pp->depth > 64) {
        pp_error(pp, "#include nesting too deep at '%s'", path);
        return -1;
    }
    char *real = realpath(path, NULL);
    if (!real) real = xstrdup(path);
    if (include_once(pp, real)) { free(real); return 0; }
    size_t len = 0;
    char *src = read_file(path, &len);
    if (!src) {
        pp_error(pp, "cannot read '%s'", path);
        free(real);
        return -1;
    }
    Buf spl, clean;
    buf_init(&spl);
    buf_init(&clean);
    splice_lines(src, &spl);
    buf_putc(&spl, 0);
    strip_comments((char *)spl.data, &clean);
    free(src);
    buf_free(&spl);
    buf_putc(&clean, 0); /* NUL terminate for xstrdup/string APIs */
    LOG("process %s (%zu bytes)", path, clean.len);

    pp->depth++;
    const char *saved_file = pp->file;
    int saved_line = pp->line;
    int saved_cdepth = pp->cdepth;
    char *text = xstrdup((char *)clean.data);
    int lineno = 0;
    /* Iterate newline-delimited lines manually: strtok_r collapses blank
     * lines, which would make __LINE__ and diagnostics drift. */
    for (char *line = text;;) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        lineno++;
        pp->file = path;
        pp->line = lineno;
        char *p = skip_ws(line);
        if (*p == '#') {
            handle_directive(pp, path, real, p + 1, out);
        } else if (active(pp)) {
            Buf ex;
            buf_init(&ex);
            expand(pp, line, &ex, 0);
            buf_add(out, ex.data, ex.len);
            buf_free(&ex);
        }
        buf_putc(out, '\n');
        if (!nl) break;
        line = nl + 1;
        if (!*line) break; /* trailing newline at end of file */
    }
    free(text);
    pp->file = saved_file;
    pp->line = saved_line;
    pp->depth--;
    if (pp->cdepth != saved_cdepth) {
        pp_error(pp, "unterminated conditional in '%s'", path);
        pp->cdepth = saved_cdepth;
    }
    buf_free(&clean);
    free(real);
    return 0;
}

/* ------------------------------------------------------------------ */
/* command line                                                        */
/* ------------------------------------------------------------------ */
int main(int argc, char **argv) {
    PP *pp = pp_new();
    const char *out = NULL;
    const char *in = NULL;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "-o") && i + 1 < argc) out = argv[++i];
        else if (!strcmp(a, "-E") || !strcmp(a, "-P") || !strcmp(a, "-C")) {
            /* output-only mode is the default */
        } else if (!strcmp(a, "-I") && i + 1 < argc) pp_add_include_dir(pp, argv[++i]);
        else if (starts_with(a, "-I") && a[2]) pp_add_include_dir(pp, a + 2);
        else if (!strcmp(a, "-D") && i + 1 < argc) pp_define(pp, argv[++i]);
        else if (starts_with(a, "-D") && a[2]) pp_define(pp, a + 2);
        else if (!strcmp(a, "-U") && i + 1 < argc) pp_undef(pp, argv[++i]);
        else if (starts_with(a, "-U") && a[2]) pp_undef(pp, a + 2);
        else if (!strcmp(a, "--version")) {
            printf("mycpp (%s %s)\n", MYTOOL_NAME, MYTOOL_VERSION);
            return 0;
        } else if (!strcmp(a, "--help")) {
            printf("usage: mycpp [-E] [-o out.i] [-I dir] [-D name[=val]] "
                   "[-U name] file.c\n");
            return 0;
        } else if (a[0] == '-' && a[1]) {
            fprintf(stderr, "mycpp: unknown option %s\n", a);
            return 1;
        } else in = a;
    }
    if (!in) {
        fprintf(stderr, "usage: mycpp [-o out.i] [-I dir] [-D name] file.c\n");
        return 1;
    }
    log_open("mycpp", NULL);
    LOG("command line: mycpp %s", in);
    Buf b;
    buf_init(&b);
    pp_process_file(pp, in, &b);
    int rc = pp_error_count(pp) ? 1 : 0;
    if (out) {
        if (write_file(out, b.data, b.len) != 0) {
            fprintf(stderr, "mycpp: cannot write %s\n", out);
            rc = 1;
        } else LOG("wrote %s (%zu bytes)", out, b.len);
    } else {
        fwrite(b.data, 1, b.len, stdout);
    }
    buf_free(&b);
    pp_free(pp);
    log_close();
    return rc;
}
