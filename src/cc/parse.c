/* SPDX-License-Identifier: BSD-3-Clause */
/* parse.c - recursive descent parser building the mycc AST. */
#include "cc.h"

Type ty_void = {.kind = TY_VOID, .size = 0, .align = 1};
Type ty_int = {.kind = TY_INT, .size = 8, .align = 8};
Type ty_char = {.kind = TY_CHAR, .size = 1, .align = 1};
Type ty_uint = {.kind = TY_INT, .size = 8, .align = 8, .is_unsigned = 1};
Type ty_uchar = {.kind = TY_CHAR, .size = 1, .align = 1, .is_unsigned = 1};
Type ty_ulong = {.kind = TY_INT, .size = 8, .align = 8, .is_unsigned = 1};
Type ty_double = {.kind = TY_DOUBLE, .size = 8, .align = 8};

typedef struct {
    CC *cc;
    Func *fn;
    int depth; /* recursive-descent nesting guard */
    int cur_scope;
    int next_scope;
    int nscope;
    struct { int scope; int local_mark; } scope_stack[128];
} P;

/* ---------------- type helpers ---------------- */
int type_size(const Type *t) { return t ? t->size : 8; }
int type_align(const Type *t) { return t && t->align ? t->align : 1; }
int type_is_integer(const Type *t) {
    return t && (t->kind == TY_INT || t->kind == TY_CHAR);
}
int type_is_pointer(const Type *t) { return t && t->kind == TY_PTR; }
int type_is_array(const Type *t) { return t && t->kind == TY_ARRAY; }
int type_is_aggregate(const Type *t) {
    return t && (t->kind == TY_STRUCT || t->kind == TY_UNION ||
                 t->kind == TY_ARRAY);
}
int type_is_scalar(const Type *t) { return !type_is_aggregate(t) && t; }
/* C integer promotion: unsigned char promotes to signed int. */
int type_is_unsigned(const Type *t) {
    return t && t->kind == TY_INT && t->is_unsigned;
}

Type *type_ptr(Type *base) {
    Type *t = (Type *)xcalloc(1, sizeof *t);
    t->kind = TY_PTR;
    t->base = base;
    t->size = 8;
    t->align = 8;
    return t;
}

Type *type_func(Type *ret) {
    Type *t = (Type *)xcalloc(1, sizeof *t);
    t->kind = TY_FUNC;
    t->base = ret;
    t->size = 0;
    t->align = 1;
    return t;
}

Type *type_array(Type *base, int len) {
    Type *t = (Type *)xcalloc(1, sizeof *t);
    t->kind = TY_ARRAY;
    t->base = base;
    t->len = len;
    t->size = len * (base ? base->size : 8);
    t->align = base ? type_align(base) : 1;
    return t;
}

Type *type_struct(int is_union, const char *tag) {
    Type *t = (Type *)xcalloc(1, sizeof *t);
    t->kind = is_union ? TY_UNION : TY_STRUCT;
    t->tag = tag ? xstrdup(tag) : NULL;
    t->size = 0;
    t->align = 1;
    return t;
}

void type_add_field(Type *st, const char *name, Type *ty) {
    st->fields = (Field *)xrealloc(st->fields,
                                   (size_t)(st->nfields + 1) * sizeof(Field));
    Field *f = &st->fields[st->nfields++];
    f->name = xstrdup(name);
    f->ty = ty;
    f->offset = 0;
}

void type_layout(Type *st) {
    if (!st || (st->kind != TY_STRUCT && st->kind != TY_UNION)) return;
    int off = 0, maxsz = 0, align = 1;
    for (int i = 0; i < st->nfields; i++) {
        Field *f = &st->fields[i];
        int a = type_align(f->ty);
        int s = type_size(f->ty);
        if (a < 1) a = 1;
        if (a > align) align = a;
        if (st->kind == TY_UNION) {
            f->offset = 0;
            if (s > maxsz) maxsz = s;
        } else {
            off = (int)align_up((uint64_t)off, (uint64_t)a);
            f->offset = off;
            off += s;
        }
    }
    st->align = align;
    st->size = st->kind == TY_UNION ? maxsz : (int)align_up((uint64_t)off,
                                                           (uint64_t)align);
    if (st->size == 0) st->size = 1;
}

Field *type_field(Type *st, const char *name) {
    if (!st || (st->kind != TY_STRUCT && st->kind != TY_UNION)) return NULL;
    for (int i = 0; i < st->nfields; i++)
        if (!strcmp(st->fields[i].name, name)) return &st->fields[i];
    return NULL;
}

/* ---------------- token helpers ---------------- */
static Token *peek(P *p) { return &p->cc->tok[p->cc->pos]; }
static Token *peek2(P *p) { return &p->cc->tok[p->cc->pos + 1]; }
static Token *next(P *p) { return &p->cc->tok[p->cc->pos++]; }
static int at(P *p, int k) { return peek(p)->kind == k; }
static int accept(P *p, int k) {
    if (at(p, k)) { p->cc->pos++; return 1; }
    return 0;
}
static Token *expect(P *p, int k) {
    if (!at(p, k))
        die("%s:%d: expected %s, got %s", p->cc->file, peek(p)->line,
            token_name(k), token_name(peek(p)->kind));
    return next(p);
}

/* Bound recursive-descent nesting so malformed or adversarial input
 * reports an error instead of exhausting the host stack. */
#define PARSE_MAX_DEPTH 256
static void parse_enter(P *p) {
    if (++p->depth > PARSE_MAX_DEPTH)
        die("%s:%d: nesting too deep", p->cc->file, peek(p)->line);
}
static void parse_leave(P *p) { p->depth--; }

/* Block scopes: locals stay in fn->locals for frame allocation, but a
 * local is only visible while its declaring block is on the parser
 * stack.  This allows the usual C shadowing and sibling-scope reuse
 * while still rejecting duplicate names in the same block. */
static void scope_enter(P *p) {
    if (p->nscope >= (int)(sizeof p->scope_stack / sizeof p->scope_stack[0]))
        die("%s:%d: block nesting too deep", p->cc->file, peek(p)->line);
    p->scope_stack[p->nscope].scope = p->cur_scope;
    p->scope_stack[p->nscope].local_mark = p->fn ? p->fn->nlocals : 0;
    p->nscope++;
    p->cur_scope = ++p->next_scope;
}

static void scope_leave(P *p) {
    if (p->nscope == 0) return;
    p->nscope--;
    int mark = p->scope_stack[p->nscope].local_mark;
    if (p->fn)
        for (int i = mark; i < p->fn->nlocals; i++)
            p->fn->locals[i]->alive = 0;
    p->cur_scope = p->scope_stack[p->nscope].scope;
}

/* ---------------- symbol lookup ---------------- */
Type *cc_find_typedef(CC *cc, const char *name) {
    for (int i = 0; i < cc->ntypedefs; i++)
        if (!strcmp(cc->typedefs[i].name, name)) return cc->typedefs[i].ty;
    return NULL;
}

Type *cc_find_tag(CC *cc, const char *name) {
    for (int i = 0; i < cc->ntags; i++)
        if (cc->tags[i]->tag && !strcmp(cc->tags[i]->tag, name))
            return cc->tags[i];
    return NULL;
}

int cc_find_enum(CC *cc, const char *name, long long *val) {
    for (int i = 0; i < cc->nenums; i++)
        if (!strcmp(cc->enums[i].name, name)) {
            if (val) *val = cc->enums[i].val;
            return 1;
        }
    return 0;
}

static void register_tag(CC *cc, Type *t) {
    cc->tags = (Type **)xrealloc(cc->tags,
                                 (size_t)(cc->ntags + 1) * sizeof(Type *));
    cc->tags[cc->ntags++] = t;
}

static void add_typedef(CC *cc, const char *name, Type *ty) {
    cc->typedefs = (Typedef *)xrealloc(cc->typedefs,
                                       (size_t)(cc->ntypedefs + 1) * sizeof *cc->typedefs);
    cc->typedefs[cc->ntypedefs].name = xstrdup(name);
    cc->typedefs[cc->ntypedefs].ty = ty;
    cc->ntypedefs++;
}

static void add_enum(CC *cc, const char *name, long long val) {
    cc->enums = (EnumConst *)xrealloc(cc->enums,
                                      (size_t)(cc->nenums + 1) * sizeof *cc->enums);
    cc->enums[cc->nenums].name = xstrdup(name);
    cc->enums[cc->nenums].val = val;
    cc->nenums++;
}

static Var *find_var(P *p, const char *name) {
    if (p->fn) {
        for (int i = p->fn->nlocals - 1; i >= 0; i--)
            if (p->fn->locals[i]->alive &&
                !strcmp(p->fn->locals[i]->name, name))
                return p->fn->locals[i];
        for (int i = 0; i < p->fn->nparams; i++)
            if (!strcmp(p->fn->params[i]->name, name)) return p->fn->params[i];
    }
    return cc_find_global(p->cc, name);
}

Var *cc_find_global(CC *cc, const char *name) {
    for (int i = 0; i < cc->nglobals; i++)
        if (!cc->globals[i]->link_name && !strcmp(cc->globals[i]->name, name))
            return cc->globals[i];
    return NULL;
}

Var *cc_find_proto(CC *cc, const char *name) {
    for (int i = 0; i < cc->nprotos; i++)
        if (!strcmp(cc->protos[i]->name, name)) return cc->protos[i];
    return NULL;
}

Var *cc_add_global(CC *cc, const char *name, Type *ty) {
    Var *v = cc_find_global(cc, name);
    if (v) { v->ty = ty; return v; }
    v = (Var *)xcalloc(1, sizeof *v);
    v->name = xstrdup(name);
    v->ty = ty;
    v->kind = V_GLOBAL;
    cc->globals = (Var **)xrealloc(cc->globals,
                                   (size_t)(cc->nglobals + 1) * sizeof(Var *));
    cc->globals[cc->nglobals++] = v;
    return v;
}

static Var *add_proto(CC *cc, const char *name, Type *ret, int variadic,
                      int fixed_params) {
    Var *v = cc_find_proto(cc, name);
    if (v) {
        v->ty = ret;
        v->is_variadic = variadic;
        v->fixed_params = fixed_params;
        return v;
    }
    v = (Var *)xcalloc(1, sizeof *v);
    v->name = xstrdup(name);
    v->ty = ret;
    v->kind = V_GLOBAL;
    v->is_variadic = variadic;
    v->fixed_params = fixed_params;
    cc->protos = (Var **)xrealloc(cc->protos,
                                  (size_t)(cc->nprotos + 1) * sizeof(Var *));
    cc->protos[cc->nprotos++] = v;
    return v;
}

char *cc_intern_string(CC *cc, const char *data, size_t len) {
    if (cc->nstrs == cc->capstrs) {
        cc->capstrs = cc->capstrs ? cc->capstrs * 2 : 8;
        cc->strs = (StrLit *)xrealloc(cc->strs,
                                      (size_t)cc->capstrs * sizeof *cc->strs);
    }
    StrLit *s = &cc->strs[cc->nstrs];
    char label[64];
    snprintf(label, sizeof label, ".Lstr%d", cc->nstr++);
    s->label = xstrdup(label);
    s->data = (char *)xcalloc(1, len + 1);
    if (len) memcpy(s->data, data, len);
    s->len = len;
    cc->nstrs++;
    return s->label;
}

/* ---------------- type-name parsing ---------------- */
static Type *parse_declspec(P *p);
static long long const_expr(P *p);
static void parse_global_init(P *p, Var *v);
static void parse_storage(P *p, int *is_static, int *is_extern);

static int is_typedef_name(P *p, Token *t) {
    return t->kind == TK_IDENT && cc_find_typedef(p->cc, t->text) != NULL;
}

static int tok_starts_type(P *p, Token *t) {
    switch (t->kind) {
    case TK_INT: case TK_CHAR: case TK_VOID: case TK_LONG: case TK_SHORT:
    case TK_UNSIGNED: case TK_SIGNED: case TK_STRUCT: case TK_UNION:
    case TK_ENUM: case TK_CONST: case TK_VOLATILE: case TK_RESTRICT:
    case TK_STATIC: case TK_EXTERN: case TK_REGISTER: case TK_AUTO:
    case TK_FLOAT_KW: case TK_DOUBLE:
        return 1;
    case TK_IDENT:
        return is_typedef_name(p, t);
    default:
        return 0;
    }
}

static int at_type(P *p, int off) {
    return tok_starts_type(p, &p->cc->tok[p->cc->pos + off]);
}

static Type *parse_struct_union(P *p) {
    int is_union = accept(p, TK_UNION);
    if (!is_union) expect(p, TK_STRUCT);
    char *tag = NULL;
    if (at(p, TK_IDENT)) tag = next(p)->text;
    if (accept(p, TK_LC)) {
        Type *st = NULL;
        if (tag) {
            st = cc_find_tag(p->cc, tag);
            if (st && st->kind != (is_union ? TY_UNION : TY_STRUCT))
                die("%s:%d: tag '%s' redefined with different kind", p->cc->file,
                    peek(p)->line, tag);
        }
        if (!st) {
            st = type_struct(is_union, tag);
            if (tag) register_tag(p->cc, st);
        }
        st->nfields = 0;
        st->fields = NULL;
        while (!at(p, TK_RC) && !at(p, TK_EOF)) {
            Type *base = parse_declspec(p);
            for (;;) {
                Type *ty = base;
                while (accept(p, TK_STAR)) ty = type_ptr(ty);
                if (!at(p, TK_IDENT))
                    die("%s:%d: expected field name", p->cc->file, peek(p)->line);
                char *fname = next(p)->text;
                int lens[16], nl = 0;
                while (accept(p, TK_LB)) {
                    long long n = 0;
                    if (!at(p, TK_RB)) n = const_expr(p);
                    expect(p, TK_RB);
                    if (nl < 16) lens[nl++] = (int)n;
                }
                for (int k = nl - 1; k >= 0; k--) ty = type_array(ty, lens[k]);
                type_add_field(st, fname, ty);
                if (!accept(p, TK_COMMA)) break;
            }
            expect(p, TK_SEMI);
        }
        expect(p, TK_RC);
        type_layout(st);
        return st;
    }
    if (!tag)
        die("%s:%d: expected struct/union tag or body", p->cc->file,
            peek(p)->line);
    Type *st = cc_find_tag(p->cc, tag);
    if (!st) {
        st = type_struct(is_union, tag);
        register_tag(p->cc, st);
    }
    return st;
}

static Type *parse_enum(P *p) {
    expect(p, TK_ENUM);
    if (at(p, TK_IDENT)) next(p); /* enum tag: not needed for layout */
    if (accept(p, TK_LC)) {
        long long val = 0;
        while (!at(p, TK_RC) && !at(p, TK_EOF)) {
            Token *nm = expect(p, TK_IDENT);
            if (accept(p, TK_ASSIGN)) val = const_expr(p);
            add_enum(p->cc, nm->text, val);
            val++;
            if (!accept(p, TK_COMMA)) break;
        }
        expect(p, TK_RC);
    }
    return &ty_int;
}

static Type *parse_declspec(P *p) {
    while (accept(p, TK_CONST) || accept(p, TK_VOLATILE) ||
           accept(p, TK_RESTRICT) || accept(p, TK_STATIC) ||
           accept(p, TK_EXTERN) || accept(p, TK_REGISTER) ||
           accept(p, TK_AUTO) || accept(p, TK_INLINE)) {}
    if (at(p, TK_STRUCT) || at(p, TK_UNION)) return parse_struct_union(p);
    if (at(p, TK_ENUM)) return parse_enum(p);
    if (is_typedef_name(p, peek(p))) return cc_find_typedef(p->cc, next(p)->text);

    int uns = 0, ischar = 0, isvoid = 0, any = 0, isdouble = 0;
    for (;;) {
        if (accept(p, TK_CONST) || accept(p, TK_VOLATILE) ||
            accept(p, TK_RESTRICT)) { any = 1; continue; }
        if (accept(p, TK_FLOAT_KW) || accept(p, TK_DOUBLE)) {
            isdouble = 1; any = 1; continue;
        }
        if (accept(p, TK_UNSIGNED)) { uns = 1; any = 1; continue; }
        if (accept(p, TK_SIGNED)) { any = 1; continue; }
        if (accept(p, TK_LONG)) { any = 1; continue; }
        if (accept(p, TK_SHORT)) { any = 1; continue; }
        if (accept(p, TK_INT)) { any = 1; continue; }
        if (accept(p, TK_CHAR)) { ischar = 1; any = 1; continue; }
        if (accept(p, TK_VOID)) { isvoid = 1; any = 1; continue; }
        break;
    }
    if (!any)
        die("%s:%d: expected a type, got %s", p->cc->file, peek(p)->line,
            token_name(peek(p)->kind));
    if (isvoid) return &ty_void;
    if (isdouble) return &ty_double;
    if (ischar) return uns ? &ty_uchar : &ty_char;
    return uns ? &ty_uint : &ty_int;
}

typedef struct {
    char *name;
    Type *ty;
} Decl;

/* Parse '*'s, an optional name, and array suffixes. */
static void skip_paren_group(P *p) {
    if (!accept(p, TK_LP)) return;
    int depth = 1;
    while (!at(p, TK_EOF) && depth > 0) {
        Token *t = next(p);
        if (t->kind == TK_LP) depth++;
        else if (t->kind == TK_RP) depth--;
    }
}

/* Parse a function-parameter suffix only to record fixed parameter count
 * and whether it is variadic (used for function-pointer types). */
static void parse_func_suffix(P *p, Type *fty) {
    if (!at(p, TK_LP)) return;
    next(p);
    int depth = 0, params = 0, variadic = 0, empty = 0;
    if (at(p, TK_RP)) empty = 1;
    else {
        int first = 1;
        while (!at(p, TK_EOF)) {
            Token *t = peek(p);
            if (depth == 0 && t->kind == TK_RP) break;
            if (t->kind == TK_LP) depth++;
            else if (t->kind == TK_RP) depth--;
            else if (depth == 0 && t->kind == TK_ELLIPSIS) { variadic = 1; }
            else if (depth == 0 && t->kind == TK_COMMA) params++;
            else if (depth == 0 && first && t->kind == TK_VOID &&
                     peek2(p)->kind == TK_RP) empty = 1;
            first = 0;
            next(p);
        }
        if (!variadic && !empty) params++;
    }
    if (at(p, TK_RP)) next(p);
    fty->fixed_params = empty ? 0 : params;
    fty->variadic = variadic;
}

static void parse_declarator(P *p, Type *base, int abstract, Decl *out) {
    Type *ty = base;
    /* int (*fp)(int): pointer to function. */
    if (at(p, TK_LP) && peek2(p)->kind == TK_STAR) {
        next(p);
        next(p);
        while (accept(p, TK_STAR)) {}
        while (accept(p, TK_CONST) || accept(p, TK_VOLATILE) ||
               accept(p, TK_RESTRICT)) {}
        out->name = NULL;
        if (at(p, TK_IDENT)) out->name = next(p)->text;
        else if (!abstract)
            die("%s:%d: expected a declarator name", p->cc->file, peek(p)->line);
        expect(p, TK_RP);
        if (at(p, TK_LP)) {
            Type *fty = type_func(base);
            parse_func_suffix(p, fty);
            ty = type_ptr(fty);
        } else {
            ty = type_ptr(base);
        }
        out->ty = ty;
        return;
    }
    while (accept(p, TK_STAR)) {
        ty = type_ptr(ty);
        while (accept(p, TK_CONST) || accept(p, TK_VOLATILE) ||
               accept(p, TK_RESTRICT)) {}
    }
    while (accept(p, TK_CONST) || accept(p, TK_VOLATILE) ||
           accept(p, TK_RESTRICT)) {}
    out->name = NULL;
    if (at(p, TK_IDENT)) out->name = next(p)->text;
    else if (!abstract)
        die("%s:%d: expected a declarator name", p->cc->file, peek(p)->line);
    int lens[16], nl = 0;
    while (accept(p, TK_LB)) {
        long long n = 0;
        if (!at(p, TK_RB)) n = const_expr(p);
        expect(p, TK_RB);
        if (nl < 16) lens[nl++] = (int)n;
    }
    /* int m[2][3] is an array of 2 arrays of 3 ints: wrap right to left. */
    for (int i = nl - 1; i >= 0; i--) ty = type_array(ty, lens[i]);
    out->ty = ty;
}

/* Cast / sizeof type name: declspec plus pointer stars (no arrays). */
static Type *parse_typename(P *p) {
    Type *ty = parse_declspec(p);
    if (at(p, TK_LP) && peek2(p)->kind == TK_STAR) {
        next(p);
        next(p);
        while (accept(p, TK_STAR)) {}
        expect(p, TK_RP);
        if (at(p, TK_LP)) {
            Type *fty = type_func(ty);
            parse_func_suffix(p, fty);
            return type_ptr(fty);
        }
        return type_ptr(ty);
    }
    while (accept(p, TK_STAR)) ty = type_ptr(ty);
    return ty;
}

/* ---------------- expressions ---------------- */
static Expr *new_expr(int kind, int line) {
    Expr *e = (Expr *)xcalloc(1, sizeof *e);
    e->kind = kind;
    (void)line;
    return e;
}

static Expr *parse_expr(P *p);
static Stmt *parse_stmt(P *p);
static Expr *num_expr(long long v);
static Expr **parse_brace_items(P *p, Type *ty, int *nout);

static Type *func_ret_type(Type *t) {
    if (t && t->kind == TY_PTR && t->base && t->base->kind == TY_FUNC)
        return t->base->base;
    return &ty_int;
}

/* Allocate a hidden local slot (function-pointer target, struct return
 * buffer).  It is known at parse time so frame layout can include it. */
static Var *add_hidden_local(P *p, Type *ty, const char *prefix) {
    char nm[128];
    snprintf(nm, sizeof nm, ".%s.%d.%d", prefix, p->fn ? p->fn->id : 0,
             p->cc->nstatic++);
    Var *v = (Var *)xcalloc(1, sizeof *v);
    v->name = xstrdup(nm);
    v->ty = ty;
    v->kind = V_LOCAL;
    if (p->fn) {
        v->scope = p->cur_scope;
        v->alive = 1;
        p->fn->locals = (Var **)xrealloc(
            p->fn->locals, (size_t)(p->fn->nlocals + 1) * sizeof(Var *));
        p->fn->locals[p->fn->nlocals++] = v;
    }
    return v;
}

static int type_slots(Type *t) {
    if (t && (t->kind == TY_STRUCT || t->kind == TY_UNION)) {
        int sz = type_size(t);
        return (sz + 7) / 8;
    }
    return 1; /* scalars, pointers and decayed arrays */
}

static void finish_call(P *p, Expr *e, Type *ret, int variadic, int fixed) {
    e->ty = ret ? ret : &ty_int;
    e->variadic = variadic;
    e->fixed_params = fixed;
    e->slots = 0;
    if (ret && (ret->kind == TY_STRUCT || ret->kind == TY_UNION)) {
        e->retvar = add_hidden_local(p, ret, "sret");
        e->slots += 1;
    }
    for (int i = 0; i < e->nargs; i++)
        e->slots += type_slots(e->args[i]->ty);
}

/* Concatenate one or more adjacent string-literal tokens. */
static char *parse_concat_string(P *p, size_t *len_out) {
    size_t total = 0;
    int count = 0;
    for (Token *q = peek(p); q->kind == TK_STR; q++) {
        total += (size_t)q->len;
        count++;
    }
    char *buf = (char *)xmalloc(total + 1);
    size_t off = 0;
    for (int i = 0; i < count; i++) {
        Token *q = next(p);
        if (q->len) memcpy(buf + off, q->text, (size_t)q->len);
        off += (size_t)q->len;
    }
    buf[off] = 0;
    *len_out = off;
    return buf;
}

static Expr *parse_primary(P *p) {
    Token *t = peek(p);
    if (t->kind == TK_NUM || t->kind == TK_CHARLIT) {
        next(p);
        Expr *e = new_expr(EX_NUM, t->line);
        e->num = t->num;
        e->ty = &ty_int;
        return e;
    }
    if (t->kind == TK_FLOAT) {
        next(p);
        Expr *e = new_expr(EX_NUM, t->line);
        e->num = t->num;
        e->ty = &ty_double;
        return e;
    }
    if (t->kind == TK_STR) {
        size_t len = 0;
        char *buf = parse_concat_string(p, &len);
        Expr *e = new_expr(EX_STR, t->line);
        e->name = cc_intern_string(p->cc, buf, len);
        e->ty = type_ptr(&ty_char);
        free(buf);
        return e;
    }
    if (t->kind == TK_IDENT) {
        if (!strcmp(t->text, "__func__") || !strcmp(t->text, "__FUNCTION__")) {
            next(p);
            const char *fn = (p->fn && p->fn->name) ? p->fn->name : "";
            Expr *e = new_expr(EX_STR, t->line);
            e->name = cc_intern_string(p->cc, fn, strlen(fn));
            e->ty = type_ptr(&ty_char);
            return e;
        }
        Var *v = find_var(p, t->text);
        /* A variable holding a function pointer is called through the
         * postfix '(' handler below, not as a direct symbol call. */
        if (peek2(p)->kind == TK_LP && v) {
            next(p);
            Expr *e = new_expr(EX_VAR, t->line);
            e->name = v->name;
            e->var = v;
            e->ty = v->ty;
            return e;
        }
        if (!strcmp(t->text, "__va_start") && peek2(p)->kind == TK_LP) {
            next(p);
            next(p);
            expect(p, TK_RP);
            Expr *e = new_expr(EX_VASTART, t->line);
            e->ty = type_ptr(&ty_char);
            return e;
        }
        /* direct function call */
        if (peek2(p)->kind == TK_LP) {
            next(p);
            expect(p, TK_LP);
            Expr *e = new_expr(EX_CALL, t->line);
            e->name = xstrdup(t->text);
            int cap = 0;
            if (!at(p, TK_RP)) {
                for (;;) {
                    if (e->nargs == cap) {
                        cap = cap ? cap * 2 : 4;
                        e->args = (Expr **)xrealloc(
                            e->args, (size_t)cap * sizeof(Expr *));
                    }
                    e->args[e->nargs++] = parse_expr(p);
                    if (!accept(p, TK_COMMA)) break;
                }
            }
            expect(p, TK_RP);
            Var *pr = cc_find_proto(p->cc, e->name);
            finish_call(p, e, pr ? pr->ty : &ty_int,
                        pr ? pr->is_variadic : 0,
                        pr ? pr->fixed_params : 0);
            return e;
        }
        if (v) {
            next(p);
            Expr *e = new_expr(EX_VAR, t->line);
            e->name = v->name;
            e->var = v;
            e->ty = v->ty;
            return e;
        }
        if (cc_find_proto(p->cc, t->text)) {
            next(p);
            Expr *e = new_expr(EX_FUNC, t->line);
            e->name = xstrdup(t->text);
            Var *pr = cc_find_proto(p->cc, e->name);
            e->ty = type_ptr(type_func(pr ? pr->ty : &ty_int));
            return e;
        }
        long long cval;
        if (cc_find_enum(p->cc, t->text, &cval)) {
            next(p);
            Expr *e = new_expr(EX_NUM, t->line);
            e->num = cval;
            e->ty = &ty_int;
            return e;
        }
        die("%s:%d: undeclared identifier '%s'", p->cc->file, t->line, t->text);
    }
    if (accept(p, TK_LP)) {
        Expr *e = parse_expr(p);
        expect(p, TK_RP);
        return e;
    }
    die("%s:%d: unexpected %s in expression", p->cc->file, t->line,
        token_name(t->kind));
}

static Expr *parse_unary(P *p);
static Expr *parse_postfix(P *p);
static Expr *parse_postfix_tail(P *p, Expr *e);

static Expr *parse_unary_impl(P *p);

static Expr *parse_unary(P *p) {
    parse_enter(p);
    Expr *e = parse_unary_impl(p);
    parse_leave(p);
    return e;
}

static Expr *parse_unary_impl(P *p) {
    Token *t = peek(p);
    if (accept(p, TK_SIZEOF)) {
        long long n;
        if (at(p, TK_LP) && at_type(p, 1)) {
            next(p);
            Type *ty = parse_typename(p);
            expect(p, TK_RP);
            n = type_size(ty);
        } else {
            Expr *x = parse_unary(p);
            n = type_size(x->ty);
        }
        Expr *e = new_expr(EX_NUM, t->line);
        e->num = n;
        e->ty = &ty_int;
        return e;
    }
    if (at(p, TK_LP) && at_type(p, 1)) {
        next(p);
        Type *ty = parse_typename(p);
        expect(p, TK_RP);
        if (at(p, TK_LC)) {
            next(p);
            int ni = 0;
            Expr **vals = parse_brace_items(p, ty, &ni);
            Var *tmp = add_hidden_local(p, ty, "clit");
            Expr *e = new_expr(EX_COMPLIT, t->line);
            e->ty = ty;
            e->var = tmp;
            e->args = vals;
            e->nargs = ni;
            return parse_postfix_tail(p, e);
        }
        Expr *e = new_expr(EX_CAST, t->line);
        e->a = parse_unary(p);
        e->ty = ty;
        return e;
    }
    if (accept(p, TK_INC) || accept(p, TK_DEC)) {
        Expr *e = new_expr(EX_INC, t->line);
        e->op = p->cc->tok[p->cc->pos - 1].kind;
        e->prefix = 1;
        e->a = parse_unary(p);
        if (!(e->a->kind == EX_VAR || e->a->kind == EX_DEREF ||
              e->a->kind == EX_SUB || e->a->kind == EX_MEMBER) ||
            type_is_aggregate(e->a->ty))
            die("%s:%d: ++/-- operand is not a scalar lvalue", p->cc->file,
                t->line);
        e->ty = e->a->ty;
        return e;
    }
    if (accept(p, TK_MINUS) || accept(p, TK_NOT) || accept(p, TK_TILDE) ||
        accept(p, TK_STAR) || accept(p, TK_AMP) || accept(p, TK_PLUS)) {
        Expr *e = new_expr(EX_UN, t->line);
        e->op = t->kind;
        e->a = parse_unary(p);
        if (t->kind == TK_STAR) {
            Type *bt = e->a->ty;
            if (!bt || (bt->kind != TY_PTR && bt->kind != TY_ARRAY))
                die("%s:%d: cannot dereference non-pointer", p->cc->file,
                    t->line);
            e->kind = EX_DEREF;
            e->ty = bt->base;
        } else if (t->kind == TK_AMP) {
            e->kind = EX_ADDR;
            e->ty = (e->a->kind == EX_FUNC) ? e->a->ty : type_ptr(e->a->ty);
        } else if (t->kind == TK_TILDE) {
            e->ty = e->a->ty;
        } else if (t->kind == TK_NOT) {
            e->ty = &ty_int;
        } else {
            e->ty = (e->a->ty && type_is_unsigned(e->a->ty)) ? &ty_uint : &ty_int;
        }
        return e;
    }
    return parse_postfix(p);
}

static Expr *parse_postfix(P *p) {
    return parse_postfix_tail(p, parse_primary(p));
}

static Expr *parse_postfix_tail(P *p, Expr *e) {
    for (;;) {
        if (accept(p, TK_LP)) {
            /* Indirect call through a function-pointer expression. */
            Expr *target = e;
            Type *ft = e->ty;
            if (ft && ft->kind == TY_FUNC && e->kind == EX_DEREF)
                target = e->a;
            else if (ft && ft->kind == TY_FUNC)
                ; /* function designator */
            else if (!ft || ft->kind != TY_PTR)
                die("%s:%d: called object is not a function pointer",
                    p->cc->file, peek(p)->line);
            Expr *c = new_expr(EX_CALL, 0);
            c->indirect = 1;
            c->fn = target;
            int cap = 0;
            if (!at(p, TK_RP)) {
                for (;;) {
                    if (c->nargs == cap) {
                        cap = cap ? cap * 2 : 4;
                        c->args = (Expr **)xrealloc(
                            c->args, (size_t)cap * sizeof(Expr *));
                    }
                    c->args[c->nargs++] = parse_expr(p);
                    if (!accept(p, TK_COMMA)) break;
                }
            }
            expect(p, TK_RP);
            Type *fty = (ft && ft->kind == TY_FUNC) ? ft
                        : (ft && ft->kind == TY_PTR && ft->base &&
                           ft->base->kind == TY_FUNC) ? ft->base : NULL;
            Type *rt = fty ? fty->base : func_ret_type(ft);
            finish_call(p, c, rt ? rt : &ty_int,
                        fty ? fty->variadic : 0,
                        fty ? fty->fixed_params : 0);
            c->tmp = add_hidden_local(p, type_ptr(&ty_void), "fptmp");
            e = c;
            continue;
        }
        if (accept(p, TK_LB)) {
            Expr *idx = parse_expr(p);
            expect(p, TK_RB);
            Type *bt = e->ty;
            Type *elem;
            if (bt && bt->kind == TY_ARRAY) elem = bt->base;
            else if (bt && bt->kind == TY_PTR) elem = bt->base;
            else die("%s:%d: subscript on non-array/pointer", p->cc->file,
                     peek(p)->line);
            Expr *s = new_expr(EX_SUB, 0);
            s->a = e;
            s->b = idx;
            s->ty = elem;
            e = s;
            continue;
        }
        if (accept(p, TK_DOT) || accept(p, TK_ARROW)) {
            int arrow = p->cc->tok[p->cc->pos - 1].kind == TK_ARROW;
            Token *nm = expect(p, TK_IDENT);
            Type *st = e->ty;
            if (arrow) {
                if (!st || st->kind != TY_PTR || !st->base)
                    die("%s:%d: '->' on non-pointer", p->cc->file, nm->line);
                st = st->base;
                Expr *d = new_expr(EX_DEREF, 0);
                d->a = e;
                d->ty = st;
                e = d;
            }
            if (!st || (st->kind != TY_STRUCT && st->kind != TY_UNION))
                die("%s:%d: member access on non-struct", p->cc->file, nm->line);
            Field *f = type_field(st, nm->text);
            if (!f)
                die("%s:%d: no member '%s'", p->cc->file, nm->line, nm->text);
            Expr *m = new_expr(EX_MEMBER, nm->line);
            m->a = e;
            m->field = f;
            m->ty = f->ty;
            e = m;
            continue;
        }
        if (accept(p, TK_INC) || accept(p, TK_DEC)) {
            int op = p->cc->tok[p->cc->pos - 1].kind;
            if (!(e->kind == EX_VAR || e->kind == EX_DEREF || e->kind == EX_SUB ||
                  e->kind == EX_MEMBER) || type_is_aggregate(e->ty))
                die("%s:%d: ++/-- operand is not a scalar lvalue", p->cc->file,
                    peek(p)->line);
            Expr *n = new_expr(EX_INC, 0);
            n->op = op;
            n->prefix = 0;
            n->a = e;
            n->ty = e->ty;
            e = n;
            continue;
        }
        break;
    }
    return e;
}

static Expr *bin(int op, Expr *a, Expr *b) {
    Expr *e = new_expr(EX_BIN, 0);
    e->op = op;
    e->a = a;
    e->b = b;
    e->ty = &ty_int;
    int au = a->ty && type_is_unsigned(a->ty);
    int bu = b->ty && type_is_unsigned(b->ty);
    int is_cmp = op == TK_EQ || op == TK_NE || op == TK_LT || op == TK_LE ||
                 op == TK_GT || op == TK_GE || op == TK_ANDAND || op == TK_OROR;
    int is_shift = op == TK_SHL || op == TK_SHR;
    int ad = a->ty && a->ty->kind == TY_DOUBLE;
    int bd = b->ty && b->ty->kind == TY_DOUBLE;
    if (ad || bd) {
        if (is_cmp) {
            e->ty = &ty_int;
        } else {
            e->ty = &ty_double;
            e->is_unsigned = 0;
        }
        return e;
    }
    /* pointer arithmetic keeps the pointer type */
    if ((op == TK_PLUS || op == TK_MINUS) && a->ty &&
        (a->ty->kind == TY_PTR || a->ty->kind == TY_ARRAY)) {
        if (b->ty && type_is_integer(b->ty)) e->ty = a->ty;
        e->is_unsigned = 0;
    } else if (op == TK_PLUS && b->ty &&
               (b->ty->kind == TY_PTR || b->ty->kind == TY_ARRAY) &&
               a->ty && type_is_integer(a->ty)) {
        e->ty = b->ty;
        e->is_unsigned = 0;
    } else if (is_cmp) {
        e->ty = &ty_int;
        e->is_unsigned = au || bu;
    } else if (is_shift) {
        /* C shifts take the left operand's promoted type only. */
        e->is_unsigned = au;
        e->ty = au ? &ty_uint : &ty_int;
    } else {
        e->is_unsigned = au || bu;
        e->ty = e->is_unsigned ? &ty_uint : &ty_int;
    }
    return e;
}

static Expr *parse_mul(P *p) {
    Expr *e = parse_unary(p);
    while (at(p, TK_STAR) || at(p, TK_SLASH) || at(p, TK_PERCENT)) {
        int op = next(p)->kind;
        e = bin(op, e, parse_unary(p));
    }
    return e;
}
static Expr *parse_add(P *p) {
    Expr *e = parse_mul(p);
    while (at(p, TK_PLUS) || at(p, TK_MINUS)) {
        int op = next(p)->kind;
        e = bin(op, e, parse_mul(p));
    }
    return e;
}
static Expr *parse_shift(P *p) {
    Expr *e = parse_add(p);
    while (at(p, TK_SHL) || at(p, TK_SHR)) {
        int op = next(p)->kind;
        e = bin(op, e, parse_add(p));
    }
    return e;
}
static Expr *parse_rel(P *p) {
    Expr *e = parse_shift(p);
    while (at(p, TK_LT) || at(p, TK_LE) || at(p, TK_GT) || at(p, TK_GE)) {
        int op = next(p)->kind;
        e = bin(op, e, parse_shift(p));
    }
    return e;
}
static Expr *parse_eq(P *p) {
    Expr *e = parse_rel(p);
    while (at(p, TK_EQ) || at(p, TK_NE)) {
        int op = next(p)->kind;
        e = bin(op, e, parse_rel(p));
    }
    return e;
}
static Expr *parse_bitand(P *p) {
    Expr *e = parse_eq(p);
    while (at(p, TK_AMP)) { next(p); e = bin(TK_AMP, e, parse_eq(p)); }
    return e;
}
static Expr *parse_bitxor(P *p) {
    Expr *e = parse_bitand(p);
    while (at(p, TK_CARET)) { next(p); e = bin(TK_CARET, e, parse_bitand(p)); }
    return e;
}
static Expr *parse_bitor(P *p) {
    Expr *e = parse_bitxor(p);
    while (at(p, TK_PIPE)) { next(p); e = bin(TK_PIPE, e, parse_bitxor(p)); }
    return e;
}
static Expr *parse_land(P *p) {
    Expr *e = parse_bitor(p);
    while (at(p, TK_ANDAND)) { next(p); e = bin(TK_ANDAND, e, parse_bitor(p)); }
    return e;
}
static Expr *parse_lor(P *p) {
    Expr *e = parse_land(p);
    while (at(p, TK_OROR)) { next(p); e = bin(TK_OROR, e, parse_land(p)); }
    return e;
}

static int is_lvalue(Expr *e) {
    return e->kind == EX_VAR || e->kind == EX_DEREF || e->kind == EX_SUB ||
           e->kind == EX_MEMBER;
}

static int compound_base(int k) {
    switch (k) {
    case TK_PLUS_ASSIGN: return TK_PLUS;
    case TK_MINUS_ASSIGN: return TK_MINUS;
    case TK_STAR_ASSIGN: return TK_STAR;
    case TK_SLASH_ASSIGN: return TK_SLASH;
    case TK_PERCENT_ASSIGN: return TK_PERCENT;
    case TK_AMP_ASSIGN: return TK_AMP;
    case TK_PIPE_ASSIGN: return TK_PIPE;
    case TK_CARET_ASSIGN: return TK_CARET;
    case TK_SHL_ASSIGN: return TK_SHL;
    case TK_SHR_ASSIGN: return TK_SHR;
    default: return 0;
    }
}

static Expr *parse_cond(P *p);

static Expr *parse_cond_impl(P *p) {
    Expr *c = parse_lor(p);
    if (!accept(p, TK_QUESTION)) return c;
    Expr *t = parse_expr(p);
    expect(p, TK_COLON);
    Expr *f = parse_cond(p);
    Expr *e = new_expr(EX_COND, 0);
    e->a = c;
    e->b = t;
    e->c = f;
    if (t->ty && t->ty->kind == TY_PTR) e->ty = t->ty;
    else if (f->ty && f->ty->kind == TY_PTR) e->ty = f->ty;
    else {
        int u = (t->ty && type_is_unsigned(t->ty)) ||
                (f->ty && type_is_unsigned(f->ty));
        e->is_unsigned = u;
        e->ty = u ? &ty_uint : &ty_int;
    }
    return e;
}

static Expr *parse_cond(P *p) {
    parse_enter(p);
    Expr *e = parse_cond_impl(p);
    parse_leave(p);
    return e;
}

static Expr *parse_expr_impl(P *p);

static Expr *parse_expr(P *p) {
    parse_enter(p);
    Expr *e = parse_expr_impl(p);
    parse_leave(p);
    return e;
}

static Expr *parse_expr_impl(P *p) {
    Expr *e = parse_cond(p);
    int cbase = compound_base(peek(p)->kind);
    if (at(p, TK_ASSIGN) || cbase) {
        next(p);
        Expr *rhs = parse_expr(p);
        if (!is_lvalue(e))
            die("%s:%d: left side of assignment is not an lvalue", p->cc->file,
                peek(p)->line);
        Expr *a = new_expr(EX_ASSIGN, 0);
        a->a = e;
        a->b = cbase ? bin(cbase, e, rhs) : rhs;
        a->ty = e->ty;
        return a;
    }
    return e;
}

/* ---------------- statements ---------------- */
static int at_type_start(P *p) { return tok_starts_type(p, peek(p)); }

static Var *add_local(P *p, const char *name, Type *ty) {
    Func *fn = p->fn;
    for (int i = 0; i < fn->nlocals; i++)
        if (fn->locals[i]->alive && fn->locals[i]->scope == p->cur_scope &&
            !strcmp(fn->locals[i]->name, name))
            die("duplicate local variable '%s'", name);
    Var *v = (Var *)xcalloc(1, sizeof *v);
    v->name = xstrdup(name);
    v->ty = ty;
    v->kind = V_LOCAL;
    v->scope = p->cur_scope;
    v->alive = 1;
    fn->locals = (Var **)xrealloc(fn->locals,
                                  (size_t)(fn->nlocals + 1) * sizeof(Var *));
    fn->locals[fn->nlocals++] = v;
    return v;
}

static Expr *num_expr(long long v) {
    Expr *e = new_expr(EX_NUM, 0);
    e->num = v;
    e->ty = &ty_int;
    return e;
}

static void append_init(Stmt *d, Expr *e) {
    d->inits = (Expr **)xrealloc(d->inits, (size_t)(d->ninit + 1) * sizeof(Expr *));
    d->inits[d->ninit++] = e;
}

/* Parse a braced initializer into an ordered array for a struct/union or
 * array type.  Supports C99 designated `.field=` and `[index]=` items. */
static Expr **parse_brace_items(P *p, Type *ty, int *nout) {
    if (ty && (ty->kind == TY_STRUCT || ty->kind == TY_UNION)) {
        int nf = ty->nfields;
        Expr **vals = (Expr **)xcalloc((size_t)(nf ? nf : 1), sizeof(Expr *));
        int idx = 0;
        while (!at(p, TK_RC) && !at(p, TK_EOF)) {
            int pos = idx;
            if (accept(p, TK_DOT)) {
                Token *nm = expect(p, TK_IDENT);
                Field *f = type_field(ty, nm->text);
                if (!f) die("%s:%d: no member '%s'", p->cc->file, nm->line,
                            nm->text);
                for (int k = 0; k < nf; k++)
                    if (&ty->fields[k] == f) pos = k;
                expect(p, TK_ASSIGN);
            }
            if (pos >= nf) die("%s:%d: too many initializers", p->cc->file,
                               peek(p)->line);
            vals[pos] = parse_expr(p);
            idx = pos + 1;
            if (!accept(p, TK_COMMA)) break;
        }
        expect(p, TK_RC);
        for (int i = 0; i < nf; i++)
            if (!vals[i]) vals[i] = num_expr(0);
        *nout = nf;
        return vals;
    }
    if (ty && ty->kind == TY_ARRAY) {
        int n = ty->len;
        int cap = n ? n : 8;
        Expr **vals = (Expr **)xcalloc((size_t)cap, sizeof(Expr *));
        int idx = 0, max = 0;
        while (!at(p, TK_RC) && !at(p, TK_EOF)) {
            int pos = idx;
            if (accept(p, TK_LB)) {
                pos = (int)const_expr(p);
                expect(p, TK_RB);
                expect(p, TK_ASSIGN);
            }
            if (pos < 0) die("%s:%d: negative array designator", p->cc->file,
                             peek(p)->line);
            if (pos >= cap) {
                int nc = cap;
                while (pos >= nc) nc *= 2;
                vals = (Expr **)xrealloc(vals, (size_t)nc * sizeof(Expr *));
                memset(vals + cap, 0, (size_t)(nc - cap) * sizeof(Expr *));
                cap = nc;
            }
            vals[pos] = parse_expr(p);
            if (pos + 1 > max) max = pos + 1;
            idx = pos + 1;
            if (!accept(p, TK_COMMA)) break;
        }
        expect(p, TK_RC);
        if (ty->len == 0) {
            ty->len = max;
            ty->size = max * (ty->base ? ty->base->size : 1);
        }
        int total = ty->len;
        if (total > cap) {
            vals = (Expr **)xrealloc(vals, (size_t)total * sizeof(Expr *));
            memset(vals + cap, 0, (size_t)(total - cap) * sizeof(Expr *));
        }
        for (int i = 0; i < total; i++)
            if (!vals[i]) vals[i] = num_expr(0);
        *nout = total;
        return vals;
    }
    /* scalar braced initializer */
    Expr **vals = (Expr **)xcalloc(1, sizeof(Expr *));
    vals[0] = parse_expr(p);
    while (accept(p, TK_COMMA)) { if (at(p, TK_RC)) break; (void)parse_expr(p); }
    expect(p, TK_RC);
    *nout = 1;
    return vals;
}

/* Expand a string literal into byte elements for char[] initialization. */
static void string_init_items(Stmt *d, const char *data, size_t len, Type *arr,
                              int line) {
    int need = (int)len + 1;
    int n = arr->len ? arr->len : need;
    if (arr->len == 0) {
        arr->len = need;
        arr->size = need * (arr->base ? arr->base->size : 1);
    }
    if (n < need)
        die("%s:%d: initializer string too long for array", "mycc", line);
    for (int i = 0; i < n; i++) {
        int ch = i < (int)len ? (unsigned char)data[i] : 0;
        append_init(d, num_expr(ch));
    }
}

static void append_local(Func *fn, Var *v) {
    fn->locals = (Var **)xrealloc(fn->locals,
                                  (size_t)(fn->nlocals + 1) * sizeof(Var *));
    fn->locals[fn->nlocals++] = v;
}
static void append_global(CC *cc, Var *v) {
    cc->globals = (Var **)xrealloc(cc->globals,
                                   (size_t)(cc->nglobals + 1) * sizeof(Var *));
    cc->globals[cc->nglobals++] = v;
}

static Stmt *parse_local_decl(P *p, Type *base, int is_static, int is_extern) {
    Stmt **arr = NULL;
    int n = 0, cap = 0;
    for (;;) {
        Decl d;
        parse_declarator(p, base, 0, &d);
        Stmt *s = (Stmt *)xcalloc(1, sizeof *s);
        if (is_static) {
            /* Static locals are lifted to internal-linkage globals with a
             * unique assembler name; the source name is kept for lookup. */
            char link[256];
            snprintf(link, sizeof link, ".Lstatic.%d.%d.%s", p->fn->id,
                     p->cc->nstatic++, d.name);
            Var *v = (Var *)xcalloc(1, sizeof *v);
            v->name = xstrdup(d.name);
            v->link_name = xstrdup(link);
            v->ty = d.ty;
            v->kind = V_GLOBAL;
            v->is_static = 1;
            v->scope = p->cur_scope;
            v->alive = 1;
            append_global(p->cc, v);
            append_local(p->fn, v);
            parse_global_init(p, v);
            s->kind = ST_EMPTY;
        } else if (is_extern) {
            Var *v = cc_add_global(p->cc, d.name, d.ty);
            v->is_extern = 1;
            int seen = 0;
            for (int i = 0; i < p->fn->nlocals; i++)
                if (p->fn->locals[i]->alive &&
                    !strcmp(p->fn->locals[i]->name, d.name))
                    seen = 1;
            if (!seen) {
                v->scope = p->cur_scope;
                v->alive = 1;
                append_local(p->fn, v);
            }
            parse_global_init(p, v);
            if (v->has_init) v->is_extern = 0;
            s->kind = ST_EMPTY;
        } else {
            Var *v = add_local(p, d.name, d.ty);
            s->kind = ST_DECL;
            s->var = v;
            if (accept(p, TK_ASSIGN)) {
                if (at(p, TK_LC)) {
                    next(p);
                    int ni = 0;
                    Expr **vals = parse_brace_items(p, d.ty, &ni);
                    for (int k = 0; k < ni; k++) append_init(s, vals[k]);
                    free(vals);
                } else if (at(p, TK_STR) && d.ty->kind == TY_ARRAY) {
                    int line = peek(p)->line;
                    size_t slen = 0;
                    char *sbuf = parse_concat_string(p, &slen);
                    string_init_items(s, sbuf, slen, d.ty, line);
                    free(sbuf);
                } else {
                    s->expr = parse_expr(p);
                }
            }
        }
        if (n == cap) {
            cap = cap ? cap * 2 : 4;
            arr = (Stmt **)xrealloc(arr, (size_t)cap * sizeof *arr);
        }
        arr[n++] = s;
        if (!accept(p, TK_COMMA)) break;
    }
    expect(p, TK_SEMI);
    if (n == 1) {
        Stmt *s = arr[0];
        free(arr);
        return s;
    }
    Stmt *c = (Stmt *)xcalloc(1, sizeof *c);
    c->kind = ST_COMPOUND;
    c->list = arr;
    c->n = n;
    return c;
}

static Stmt *parse_compound(P *p) {
    expect(p, TK_LC);
    Stmt *s = (Stmt *)xcalloc(1, sizeof *s);
    s->kind = ST_COMPOUND;
    scope_enter(p);
    while (!at(p, TK_RC) && !at(p, TK_EOF)) {
        Stmt *st = parse_stmt(p);
        s->list = (Stmt **)xrealloc(s->list, (size_t)(s->n + 1) * sizeof(Stmt *));
        s->list[s->n++] = st;
    }
    expect(p, TK_RC);
    scope_leave(p);
    return s;
}

static Stmt *parse_stmt_impl(P *p);

static Stmt *parse_stmt(P *p) {
    parse_enter(p);
    Stmt *s = parse_stmt_impl(p);
    parse_leave(p);
    return s;
}

static Stmt *parse_stmt_impl(P *p) {
    if (at_type_start(p)) {
        int is_static = 0, is_extern = 0;
        parse_storage(p, &is_static, &is_extern);
        Type *ty = parse_declspec(p);
        if (accept(p, TK_SEMI)) {
            Stmt *s = (Stmt *)xcalloc(1, sizeof *s);
            s->kind = ST_EMPTY;
            return s;
        }
        return parse_local_decl(p, ty, is_static, is_extern);
    }
    if (at(p, TK_LC)) return parse_compound(p);
    if (accept(p, TK_CASE)) {
        Stmt *s = (Stmt *)xcalloc(1, sizeof *s);
        s->kind = ST_CASE;
        s->val = const_expr(p);
        expect(p, TK_COLON);
        s->body = parse_stmt(p);
        return s;
    }
    if (accept(p, TK_DEFAULT)) {
        Stmt *s = (Stmt *)xcalloc(1, sizeof *s);
        s->kind = ST_DEFAULT;
        expect(p, TK_COLON);
        s->body = parse_stmt(p);
        return s;
    }
    if (at(p, TK_IDENT) && peek2(p)->kind == TK_COLON) {
        Stmt *s = (Stmt *)xcalloc(1, sizeof *s);
        s->kind = ST_LABEL;
        s->name = next(p)->text;
        expect(p, TK_COLON);
        s->body = parse_stmt(p);
        return s;
    }
    if (accept(p, TK_IF)) {
        Stmt *s = (Stmt *)xcalloc(1, sizeof *s);
        s->kind = ST_IF;
        expect(p, TK_LP);
        s->cond = parse_expr(p);
        expect(p, TK_RP);
        s->then = parse_stmt(p);
        if (accept(p, TK_ELSE)) s->els = parse_stmt(p);
        return s;
    }
    if (accept(p, TK_WHILE)) {
        Stmt *s = (Stmt *)xcalloc(1, sizeof *s);
        s->kind = ST_WHILE;
        expect(p, TK_LP);
        s->cond = parse_expr(p);
        expect(p, TK_RP);
        s->body = parse_stmt(p);
        return s;
    }
    if (accept(p, TK_DO)) {
        Stmt *s = (Stmt *)xcalloc(1, sizeof *s);
        s->kind = ST_DO;
        s->body = parse_stmt(p);
        expect(p, TK_WHILE);
        expect(p, TK_LP);
        s->cond = parse_expr(p);
        expect(p, TK_RP);
        expect(p, TK_SEMI);
        return s;
    }
    if (accept(p, TK_FOR)) {
        Stmt *s = (Stmt *)xcalloc(1, sizeof *s);
        s->kind = ST_FOR;
        scope_enter(p);
        expect(p, TK_LP);
        if (at_type_start(p)) {
            int is_static = 0, is_extern = 0;
            parse_storage(p, &is_static, &is_extern);
            Type *ty = parse_declspec(p);
            s->initstmt = parse_local_decl(p, ty, is_static, is_extern);
        } else if (accept(p, TK_SEMI)) {
        } else {
            s->init = parse_expr(p);
            expect(p, TK_SEMI);
        }
        if (!at(p, TK_RP)) s->cond = parse_expr(p);
        expect(p, TK_SEMI);
        if (!at(p, TK_RP)) s->update = parse_expr(p);
        expect(p, TK_RP);
        s->body = parse_stmt(p);
        scope_leave(p);
        return s;
    }
    if (accept(p, TK_SWITCH)) {
        Stmt *s = (Stmt *)xcalloc(1, sizeof *s);
        s->kind = ST_SWITCH;
        expect(p, TK_LP);
        s->cond = parse_expr(p);
        expect(p, TK_RP);
        s->body = parse_stmt(p);
        return s;
    }
    if (accept(p, TK_GOTO)) {
        Token *nm = expect(p, TK_IDENT);
        Stmt *s = (Stmt *)xcalloc(1, sizeof *s);
        s->kind = ST_GOTO;
        s->name = nm->text;
        expect(p, TK_SEMI);
        return s;
    }
    if (accept(p, TK_RETURN)) {
        Stmt *s = (Stmt *)xcalloc(1, sizeof *s);
        s->kind = ST_RETURN;
        if (!at(p, TK_SEMI)) s->expr = parse_expr(p);
        expect(p, TK_SEMI);
        return s;
    }
    if (accept(p, TK_BREAK)) {
        Stmt *s = (Stmt *)xcalloc(1, sizeof *s);
        s->kind = ST_BREAK;
        expect(p, TK_SEMI);
        return s;
    }
    if (accept(p, TK_CONTINUE)) {
        Stmt *s = (Stmt *)xcalloc(1, sizeof *s);
        s->kind = ST_CONTINUE;
        expect(p, TK_SEMI);
        return s;
    }
    if (accept(p, TK_SEMI)) {
        Stmt *s = (Stmt *)xcalloc(1, sizeof *s);
        s->kind = ST_EMPTY;
        return s;
    }
    Stmt *s = (Stmt *)xcalloc(1, sizeof *s);
    s->kind = ST_EXPR;
    s->expr = parse_expr(p);
    expect(p, TK_SEMI);
    return s;
}

/* ---------------- functions ---------------- */
static void parse_params(P *p, Func *fn) {
    expect(p, TK_LP);
    if (at(p, TK_RP)) { next(p); return; }
    if (at(p, TK_VOID) && peek2(p)->kind == TK_RP) { next(p); next(p); return; }
    for (;;) {
        if (accept(p, TK_ELLIPSIS)) {
            fn->is_variadic = 1;
            fn->fixed_params = fn->nparams;
            expect(p, TK_RP);
            return;
        }
        Type *base = parse_declspec(p);
        Decl d;
        parse_declarator(p, base, 1, &d);
        Type *ty = d.ty;
        if (ty->kind == TY_ARRAY) ty = type_ptr(ty->base); /* decay */
        Var *v = (Var *)xcalloc(1, sizeof *v);
        v->name = xstrdup(d.name ? d.name : "");
        v->ty = ty;
        v->kind = V_PARAM;
        fn->params = (Var **)xrealloc(fn->params,
                                      (size_t)(fn->nparams + 1) * sizeof(Var *));
        fn->params[fn->nparams++] = v;
        if (!accept(p, TK_COMMA)) break;
        if (accept(p, TK_ELLIPSIS)) {
            fn->is_variadic = 1;
            fn->fixed_params = fn->nparams;
            expect(p, TK_RP);
            return;
        }
    }
    fn->fixed_params = fn->nparams;
    expect(p, TK_RP);
}

/* __attribute__((...)) at a declaration boundary.  Only the constructor
 * and destructor attributes change code generation; everything else is
 * parsed and ignored so ordinary GNU-style sources still compile. */
static void parse_attributes(P *p, int *ctor, int *dtor) {
    while (at(p, TK_IDENT) && !strcmp(peek(p)->text, "__attribute__")) {
        next(p);
        if (!accept(p, TK_LP)) return;
        int depth = 1;
        while (!at(p, TK_EOF) && depth > 0) {
            Token *t = next(p);
            if (t->kind == TK_LP) depth++;
            else if (t->kind == TK_RP) depth--;
            else if (t->kind == TK_IDENT) {
                if (!strcmp(t->text, "constructor")) *ctor = 1;
                else if (!strcmp(t->text, "destructor")) *dtor = 1;
            }
        }
    }
}

static Func *parse_function(P *p, const char *name, Type *ret, int is_ctor,
                            int is_dtor, int is_static) {
    Func *fn = (Func *)xcalloc(1, sizeof *fn);
    fn->name = xstrdup(name);
    fn->ret = ret;
    fn->id = p->cc->nfuncs;
    fn->is_ctor = is_ctor;
    fn->is_dtor = is_dtor;
    fn->is_static = is_static;
    fn->has_sret = type_is_aggregate(ret);
    parse_params(p, fn);
    parse_attributes(p, &fn->is_ctor, &fn->is_dtor);
    if (accept(p, TK_SEMI)) {
        add_proto(p->cc, name, ret, fn->is_variadic, fn->fixed_params);
        return NULL;
    }
    for (int i = 0; i < fn->nparams; i++)
        if (!fn->params[i]->name[0])
            die("%s:%d: parameter name required in a definition", p->cc->file,
                peek(p)->line);
    p->fn = fn;
    fn->body = parse_compound(p);
    p->fn = NULL;
    p->cc->funcs = (Func **)xrealloc(
        p->cc->funcs, (size_t)(p->cc->nfuncs + 1) * sizeof(Func *));
    p->cc->funcs[p->cc->nfuncs++] = fn;
    add_proto(p->cc, name, ret, fn->is_variadic, fn->fixed_params);
    LOG("parsed function %s: %d params, %d locals", fn->name, fn->nparams,
        fn->nlocals);
    return fn;
}

static long long const_expr(P *p) {
    int neg = 0;
    if (accept(p, TK_MINUS)) return -const_expr(p);
    if (accept(p, TK_PLUS)) return const_expr(p);
    if (accept(p, TK_TILDE)) return ~const_expr(p);
    (void)neg;
    if (at(p, TK_NUM) || at(p, TK_CHARLIT) || at(p, TK_FLOAT))
        return next(p)->num;
    if (at(p, TK_IDENT)) {
        long long v;
        if (cc_find_enum(p->cc, peek(p)->text, &v)) { next(p); return v; }
    }
    if (accept(p, TK_LP)) {
        long long v = const_expr(p);
        expect(p, TK_RP);
        return v;
    }
    die("%s:%d: expected a constant expression", p->cc->file, peek(p)->line);
    return 0;
}

/* ---------------- top level ---------------- */
static void parse_global_init(P *p, Var *v) {
    if (accept(p, TK_ASSIGN)) {
        if (at(p, TK_STR) && v->ty->kind == TY_ARRAY) {
            size_t slen = 0;
            char *sbuf = parse_concat_string(p, &slen);
            int need = (int)slen + 1;
            int n = v->ty->len ? v->ty->len : need;
            if (v->ty->len == 0) {
                v->ty->len = need;
                v->ty->size = need * (v->ty->base ? v->ty->base->size : 1);
            }
            if (n < need)
                die("%s:%d: initializer string too long", p->cc->file,
                    peek(p)->line);
            v->has_init = 2;
            v->init_bytes = (char *)xcalloc(1, (size_t)n);
            for (int i = 0; i < n; i++)
                v->init_bytes[i] = i < (int)slen ? sbuf[i] : 0;
            v->init_bytes_len = (size_t)n;
            v->ninit = n;
            free(sbuf);
        } else if (at(p, TK_STR)) {
            size_t slen = 0;
            char *sbuf = parse_concat_string(p, &slen);
            v->has_init = 2;
            v->init_str = cc_intern_string(p->cc, sbuf, slen);
            free(sbuf);
        } else if (at(p, TK_LC)) {
            next(p);
            if (v->ty && (v->ty->kind == TY_STRUCT || v->ty->kind == TY_UNION)) {
                int nf = v->ty->nfields;
                long long *vals = (long long *)xcalloc((size_t)(nf ? nf : 1),
                                                       sizeof(long long));
                int idx = 0;
                while (!at(p, TK_RC) && !at(p, TK_EOF)) {
                    int pos = idx;
                    if (accept(p, TK_DOT)) {
                        Token *nm = expect(p, TK_IDENT);
                        Field *f = type_field(v->ty, nm->text);
                        if (!f) die("%s:%d: no member '%s'", p->cc->file,
                                    nm->line, nm->text);
                        for (int k = 0; k < nf; k++)
                            if (&v->ty->fields[k] == f) pos = k;
                        expect(p, TK_ASSIGN);
                    }
                    if (pos >= nf) die("%s:%d: too many initializers",
                                       p->cc->file, peek(p)->line);
                    vals[pos] = const_expr(p);
                    idx = pos + 1;
                    if (!accept(p, TK_COMMA)) break;
                }
                expect(p, TK_RC);
                v->init_vals = vals;
                v->ninit = nf;
            } else if (v->ty && v->ty->kind == TY_ARRAY) {
                int len = v->ty->len;
                int cap = len ? len : 8;
                long long *vals = (long long *)xcalloc((size_t)cap,
                                                       sizeof(long long));
                int idx = 0, max = 0;
                while (!at(p, TK_RC) && !at(p, TK_EOF)) {
                    int pos = idx;
                    if (accept(p, TK_LB)) {
                        pos = (int)const_expr(p);
                        expect(p, TK_RB);
                        expect(p, TK_ASSIGN);
                    }
                    if (pos < 0) die("%s:%d: negative array designator",
                                     p->cc->file, peek(p)->line);
                    if (pos >= cap) {
                        int nc = cap;
                        while (pos >= nc) nc *= 2;
                        vals = (long long *)xrealloc(vals,
                                                    (size_t)nc * sizeof(long long));
                        memset(vals + cap, 0,
                               (size_t)(nc - cap) * sizeof(long long));
                        cap = nc;
                    }
                    vals[pos] = const_expr(p);
                    if (pos + 1 > max) max = pos + 1;
                    idx = pos + 1;
                    if (!accept(p, TK_COMMA)) break;
                }
                expect(p, TK_RC);
                if (v->ty->len == 0) {
                    v->ty->len = max;
                    v->ty->size = max * (v->ty->base ? v->ty->base->size : 1);
                }
                int total = v->ty->len;
                if (total > cap) {
                    vals = (long long *)xrealloc(vals,
                                                (size_t)total * sizeof(long long));
                    memset(vals + cap, 0,
                           (size_t)(total - cap) * sizeof(long long));
                }
                v->init_vals = vals;
                v->ninit = total;
            } else {
                int cap = 0;
                while (!at(p, TK_RC) && !at(p, TK_EOF)) {
                    if (v->ninit == cap) {
                        cap = cap ? cap * 2 : 8;
                        v->init_vals = (long long *)xrealloc(
                            v->init_vals, (size_t)cap * sizeof(long long));
                    }
                    v->init_vals[v->ninit++] = const_expr(p);
                    if (!accept(p, TK_COMMA)) break;
                }
                expect(p, TK_RC);
            }
            v->has_init = 3;
        } else if (at(p, TK_AMP) && peek2(p)->kind == TK_IDENT) {
            next(p);
            v->has_init = 4;
            v->init_sym = xstrdup(next(p)->text);
        } else if (at(p, TK_IDENT) && !cc_find_enum(p->cc, peek(p)->text, NULL)) {
            v->has_init = 4;
            v->init_sym = xstrdup(next(p)->text);
        } else {
            v->has_init = 1;
            v->init_num = const_expr(p);
        }
    }
}

/* Consume storage-class specifiers.  static/extern affect linkage and
 * storage; register/auto/inline are accepted and otherwise ignored. */
static void parse_storage(P *p, int *is_static, int *is_extern) {
    for (;;) {
        if (accept(p, TK_STATIC)) { *is_static = 1; continue; }
        if (accept(p, TK_EXTERN)) { *is_extern = 1; continue; }
        if (accept(p, TK_REGISTER) || accept(p, TK_AUTO) ||
            accept(p, TK_INLINE)) continue;
        break;
    }
}

int cc_parse(CC *cc, const char *src, const char *file) {
    cc->tok = lex_file(src, file, &cc->nt);
    cc->pos = 0;
    cc->file = xstrdup(file);
    P p;
    memset(&p, 0, sizeof p);
    p.cc = cc;
    while (!at(&p, TK_EOF)) {
        if (accept(&p, TK_TYPEDEF)) {
            Type *base = parse_declspec(&p);
            Decl d;
            parse_declarator(&p, base, 0, &d);
            add_typedef(cc, d.name, d.ty);
            expect(&p, TK_SEMI);
            continue;
        }
        int ctor = 0, dtor = 0, is_static = 0, is_extern = 0;
        parse_storage(&p, &is_static, &is_extern);
        parse_attributes(&p, &ctor, &dtor);
        parse_storage(&p, &is_static, &is_extern);
        Type *base = parse_declspec(&p);
        parse_attributes(&p, &ctor, &dtor);
        if (accept(&p, TK_SEMI)) continue; /* struct/union/enum definition */
        Decl d;
        parse_declarator(&p, base, 0, &d);
        parse_attributes(&p, &ctor, &dtor);
        if (at(&p, TK_LP)) {
            parse_function(&p, d.name, d.ty, ctor, dtor, is_static);
            continue;
        }
        for (;;) {
            Var *v = cc_add_global(cc, d.name, d.ty);
            v->is_static = is_static;
            parse_global_init(&p, v);
            v->is_extern = is_extern && !v->has_init;
            if (!accept(&p, TK_COMMA)) break;
            parse_declarator(&p, base, 0, &d);
        }
        expect(&p, TK_SEMI);
        LOG("parsed global %s", cc->globals[cc->nglobals - 1]->name);
    }
    return 0;
}

Func **parse_program(CC *cc, int *nfunc_out) {
    *nfunc_out = cc->nfuncs;
    return cc->funcs;
}
