/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * emit.c - AST -> stack-machine IR -> per-architecture assembly text.
 *
 * The IR is intentionally simple: every expression leaves exactly one
 * 64-bit value on an evaluation stack; values are materialised through
 * the target's native stack using push/pop.  This makes the five back
 * ends small and easy to compare, at the cost of code quality.
 */
#include "cc.h"

#include <limits.h>

enum {
    IR_LABEL = 1,
    IR_IMM,
    IR_LOAD_FP,
    IR_STORE_FP,
    IR_LEA_FP,
    IR_LEA_SYM,
    IR_LOAD_SYM,
    IR_STORE_SYM,
    IR_LOAD_PTR,
    IR_STORE_PTR,
    IR_PUSH_AGG, /* copy an aggregate argument onto the argument stack */
    IR_ADD,
    IR_SUB,
    IR_MUL,
    IR_DIV,
    IR_DIVU,
    IR_MOD,
    IR_MODU,
    IR_AND,
    IR_OR,
    IR_XOR,
    IR_SHL,
    IR_SHR,
    IR_SAR,
    IR_NEG,
    IR_NOT,
    IR_CAST,
    IR_DUP,
    IR_CMP,
    IR_JMP,
    IR_JZ,
    IR_JNZ,
    IR_CALL,
    IR_CALLI, /* indirect call through a function pointer */
    IR_VACALL, /* variadic printf-style call through my_vprintf */
    IR_RET,
    IR_POP
};

typedef struct {
    int op;
    long long a;
    int b;
    int c;
    int d;
    char sym[128];
} IR;

typedef struct {
    IR *v;
    int n, cap;
} IRBuf;

static void ir_add(IRBuf *b, int op, long long a, int extra, const char *sym) {
    if (b->n == b->cap) {
        b->cap = b->cap ? b->cap * 2 : 64;
        b->v = (IR *)xrealloc(b->v, (size_t)b->cap * sizeof *b->v);
    }
    IR *i = &b->v[b->n++];
    memset(i, 0, sizeof *i);
    i->op = op;
    i->a = a;
    i->b = extra;
    if (sym) snprintf(i->sym, sizeof i->sym, "%s", sym);
}

static void ir_add_c(IRBuf *b, int op, long long a, int extra, int c,
                     const char *sym) {
    ir_add(b, op, a, extra, sym);
    b->v[b->n - 1].c = c;
}

typedef struct {
    int brk[64];
    int cont[64];
    int contvalid[64];
    int depth;
} Loop;

static int cmp_op(int tok) {
    switch (tok) {
    case TK_EQ: return 0;
    case TK_NE: return 1;
    case TK_LT: return 2;
    case TK_LE: return 3;
    case TK_GT: return 4;
    case TK_GE: return 5;
    default: return -1;
    }
}

static int arith_op(int tok) {
    switch (tok) {
    case TK_PLUS: return IR_ADD;
    case TK_MINUS: return IR_SUB;
    case TK_STAR: return IR_MUL;
    case TK_SLASH: return IR_DIV;
    case TK_PERCENT: return IR_MOD;
    case TK_AMP: return IR_AND;
    case TK_PIPE: return IR_OR;
    case TK_CARET: return IR_XOR;
    case TK_SHL: return IR_SHL;
    case TK_SHR: return IR_SHR;
    default: return -1;
    }
}

static void gen_expr_impl(CC *cc, Func *fn, Expr *e, IRBuf *b);
static void gen_stmt_impl(CC *cc, Func *fn, Stmt *s, IRBuf *b, Loop *lp);

/* Keep code generation from exhausting the host stack on deeply nested
 * input; the parser applies a similar limit before we get here. */
#define GEN_MAX_DEPTH 512
static void gen_expr(CC *cc, Func *fn, Expr *e, IRBuf *b) {
    if (++cc->gen_depth > GEN_MAX_DEPTH)
        die("expression nesting too deep while generating code");
    gen_expr_impl(cc, fn, e, b);
    cc->gen_depth--;
}

static void gen_stmt(CC *cc, Func *fn, Stmt *s, IRBuf *b, Loop *lp) {
    if (++cc->gen_depth > GEN_MAX_DEPTH)
        die("statement nesting too deep while generating code");
    gen_stmt_impl(cc, fn, s, b, lp);
    cc->gen_depth--;
}

static int type_obj_size(const Type *t) {
    int s = t ? t->size : 8;
    return s > 0 ? s : 8;
}

static int ptr_elem_size(const Type *t) {
    if (t && (t->kind == TY_PTR || t->kind == TY_ARRAY) && t->base)
        return type_obj_size(t->base);
    return 1;
}

static void gen_scale(IRBuf *b, int sz) {
    if (sz > 1) {
        ir_add(b, IR_IMM, sz, 0, NULL);
        ir_add(b, IR_MUL, 0, 0, NULL);
    }
}

static const char *vsym(const Var *v) {
    return (v && v->link_name) ? v->link_name : (v ? v->name : "");
}
static int value_slots(Type *t) {
    if (t && (t->kind == TY_STRUCT || t->kind == TY_UNION)) {
        int sz = type_obj_size(t);
        return (sz + 7) / 8;
    }
    return 1;
}
static void gen_addr(CC *cc, Func *fn, Expr *e, IRBuf *b) {
    switch (e->kind) {
    case EX_VAR: {
        Var *v = e->var;
        if (v->kind == V_GLOBAL) ir_add(b, IR_LEA_SYM, 0, 0, vsym(v));
        else ir_add(b, IR_LEA_FP, v->offset, 0, NULL);
        return;
    }
    case EX_DEREF:
        gen_expr(cc, fn, e->a, b);
        return;
    case EX_FUNC:
        ir_add(b, IR_LEA_SYM, 0, 0, e->name);
        return;
    case EX_CALL:
    case EX_COND:
    case EX_ASSIGN:
    case EX_COMPLIT:
        gen_expr(cc, fn, e, b);
        return;
    case EX_SUB: {
        Type *bt = e->a->ty;
        if (bt && bt->kind == TY_ARRAY) gen_addr(cc, fn, e->a, b);
        else gen_expr(cc, fn, e->a, b);
        gen_expr(cc, fn, e->b, b);
        gen_scale(b, type_obj_size(e->ty));
        ir_add(b, IR_ADD, 0, 0, NULL);
        return;
    }
    case EX_MEMBER: {
        gen_addr(cc, fn, e->a, b);
        int off = e->field ? e->field->offset : 0;
        if (off) {
            ir_add(b, IR_IMM, off, 0, NULL);
            ir_add(b, IR_ADD, 0, 0, NULL);
        }
        return;
    }
    default:
        die("expression is not an lvalue");
    }
}

static void gen_scalar_load(CC *cc, Func *fn, Expr *e, IRBuf *b) {
    Type *t = e->ty;
    int sz = type_obj_size(t);
    int uns = t && t->is_unsigned;
    gen_addr(cc, fn, e, b);
    ir_add_c(b, IR_LOAD_PTR, sz == 1 ? 1 : 8, 0, uns, NULL);
}

static void gen_expr_impl(CC *cc, Func *fn, Expr *e, IRBuf *b) {
    switch (e->kind) {
    case EX_NUM:
        ir_add(b, IR_IMM, e->num, 0, NULL);
        break;
    case EX_STR:
        ir_add(b, IR_LEA_SYM, 0, 0, e->name);
        break;
    case EX_FUNC:
        ir_add(b, IR_LEA_SYM, 0, 0, e->name);
        break;
    case EX_VASTART:
        ir_add(b, IR_LEA_FP, fn->arg_base + fn->fixed_slots * 8, 0, NULL);
        break;
    case EX_VAR: {
        Var *v = e->var;
        if (type_is_aggregate(v->ty)) {
            gen_addr(cc, fn, e, b); /* array decays; struct address */
            break;
        }
        if (v->kind == V_GLOBAL) ir_add(b, IR_LOAD_SYM, 0, 0, vsym(v));
        else ir_add(b, IR_LOAD_FP, v->offset, 0, NULL);
        break;
    }
    case EX_SUB:
    case EX_MEMBER:
        if (type_is_aggregate(e->ty)) gen_addr(cc, fn, e, b);
        else gen_scalar_load(cc, fn, e, b);
        break;
    case EX_DEREF:
        if (e->ty && e->ty->kind == TY_FUNC) {
            gen_expr(cc, fn, e->a, b);
        } else if (type_is_aggregate(e->ty)) gen_expr(cc, fn, e->a, b);
        else {
            gen_expr(cc, fn, e->a, b);
            ir_add_c(b, IR_LOAD_PTR, type_obj_size(e->ty) == 1 ? 1 : 8, 0,
                     e->ty && e->ty->is_unsigned, NULL);
        }
        break;
    case EX_ADDR:
        gen_addr(cc, fn, e->a, b);
        break;
    case EX_CAST:
        gen_expr(cc, fn, e->a, b);
        if (e->ty && e->ty->kind == TY_DOUBLE &&
            !(e->a->ty && e->a->ty->kind == TY_DOUBLE))
            ir_add(b, IR_CALL, 1, 0, "__my_i2d");
        else if (e->ty && e->ty->kind != TY_DOUBLE &&
                 e->a->ty && e->a->ty->kind == TY_DOUBLE)
            ir_add(b, IR_CALL, 1, 0, "__my_d2i");
        if (e->ty && type_obj_size(e->ty) == 1)
            ir_add_c(b, IR_CAST, 1, 0, e->ty->is_unsigned, NULL);
        break;
    case EX_ASSIGN: {
        Type *lt = e->a->ty;
        int objsz = type_obj_size(lt);
        if (type_is_aggregate(lt)) {
            /* Struct/union assignment is a byte copy.  The memcpy return
             * value (the destination address) becomes the expression value. */
            gen_addr(cc, fn, e->a, b);
            gen_expr(cc, fn, e->b, b);
            ir_add(b, IR_IMM, objsz, 0, NULL);
            ir_add(b, IR_CALL, 3, 0, "memcpy");
            break;
        }
        int direct = e->a->kind == EX_VAR;
        int store_sz = direct ? 8 : (objsz == 1 ? 1 : 8);
        gen_addr(cc, fn, e->a, b);
        gen_expr(cc, fn, e->b, b);
        if (objsz == 1)
            ir_add_c(b, IR_CAST, 1, 0, lt && lt->is_unsigned, NULL);
        ir_add(b, IR_STORE_PTR, store_sz, 1, NULL);
        break;
    }
    case EX_COND: {
        int lelse = cc->nlabels++;
        int lend = cc->nlabels++;
        gen_expr(cc, fn, e->a, b);
        ir_add(b, IR_JZ, lelse, 0, NULL);
        gen_expr(cc, fn, e->b, b);
        ir_add(b, IR_JMP, lend, 0, NULL);
        ir_add(b, IR_LABEL, lelse, 0, NULL);
        gen_expr(cc, fn, e->c, b);
        ir_add(b, IR_LABEL, lend, 0, NULL);
        break;
    }
    case EX_COMPLIT: {
        Var *v = e->var;        Type *ty = e->ty;
        if (ty && (ty->kind == TY_STRUCT || ty->kind == TY_UNION)) {
            int nf = ty->kind == TY_UNION ? 1 : ty->nfields;
            for (int i = 0; i < nf; i++) {
                Field *f = &ty->fields[i];
                int es = type_obj_size(f->ty);
                ir_add(b, IR_LEA_FP, v->offset, 0, NULL);
                if (f->offset) {
                    ir_add(b, IR_IMM, f->offset, 0, NULL);
                    ir_add(b, IR_ADD, 0, 0, NULL);
                }
                if (i < e->nargs) gen_expr(cc, fn, e->args[i], b);
                else ir_add(b, IR_IMM, 0, 0, NULL);
                if (es == 1)
                    ir_add_c(b, IR_CAST, 1, 0, f->ty && f->ty->is_unsigned, NULL);
                ir_add(b, IR_STORE_PTR, es == 1 ? 1 : 8, 0, NULL);
            }
        } else if (ty && ty->kind == TY_ARRAY) {
            int es = type_obj_size(ty->base);
            for (int i = 0; i < ty->len; i++) {
                ir_add(b, IR_LEA_FP, v->offset, 0, NULL);
                if (i) {
                    ir_add(b, IR_IMM, (long long)i * es, 0, NULL);
                    ir_add(b, IR_ADD, 0, 0, NULL);
                }
                if (i < e->nargs) gen_expr(cc, fn, e->args[i], b);
                else ir_add(b, IR_IMM, 0, 0, NULL);
                if (es == 1)
                    ir_add_c(b, IR_CAST, 1, 0, ty->base && ty->base->is_unsigned,
                             NULL);
                ir_add(b, IR_STORE_PTR, es == 1 ? 1 : 8, 0, NULL);
            }
        } else {
            if (e->nargs) gen_expr(cc, fn, e->args[0], b);
            else ir_add(b, IR_IMM, 0, 0, NULL);
            ir_add(b, IR_STORE_FP, v->offset, 0, NULL);
        }
        ir_add(b, IR_LEA_FP, v->offset, 0, NULL);
        break;
    }
    case EX_INC: {
        Type *lt = e->a->ty;
        int objsz = type_obj_size(lt);
        int store_sz = (e->a->kind == EX_VAR) ? 8 : (objsz == 1 ? 1 : 8);
        int step = (lt && lt->kind == TY_PTR) ? ptr_elem_size(lt) : 1;
        if (step < 1) step = 1;
        if (e->prefix) {
            gen_addr(cc, fn, e->a, b);
            gen_expr(cc, fn, e->a, b);
            ir_add(b, IR_IMM, step, 0, NULL);
            ir_add(b, e->op == TK_INC ? IR_ADD : IR_SUB, 0, 0, NULL);
            if (objsz == 1)
                ir_add_c(b, IR_CAST, 1, 0, lt && lt->is_unsigned, NULL);
            ir_add(b, IR_STORE_PTR, store_sz, 1, NULL);
        } else {
            gen_expr(cc, fn, e->a, b);
            gen_addr(cc, fn, e->a, b);
            gen_expr(cc, fn, e->a, b);
            ir_add(b, IR_IMM, step, 0, NULL);
            ir_add(b, e->op == TK_INC ? IR_ADD : IR_SUB, 0, 0, NULL);
            if (objsz == 1)
                ir_add_c(b, IR_CAST, 1, 0, lt && lt->is_unsigned, NULL);
            ir_add(b, IR_STORE_PTR, store_sz, 0, NULL);
        }
        break;
    }
    case EX_UN:
        if (e->op == TK_NOT) {
            gen_expr(cc, fn, e->a, b);
            ir_add(b, IR_IMM, 0, 0, NULL);
            ir_add(b, IR_CMP, 0, 0, NULL);
        } else if (e->op == TK_MINUS) {
            gen_expr(cc, fn, e->a, b);
            if (e->a->ty && e->a->ty->kind == TY_DOUBLE) {
                ir_add(b, IR_IMM, (long long)0x8000000000000000ULL, 0, NULL);
                ir_add(b, IR_XOR, 0, 0, NULL);
            } else {
                ir_add(b, IR_NEG, 0, 0, NULL);
            }
        } else if (e->op == TK_TILDE) {
            gen_expr(cc, fn, e->a, b);
            ir_add(b, IR_NOT, 0, 0, NULL);
        } else if (e->op == TK_PLUS) {
            gen_expr(cc, fn, e->a, b);
        } else {
            die("unsupported unary operator");
        }
        break;
    case EX_CALL: {
        int vac = !e->indirect && e->name && !strcmp(e->name, "printf");
        int discard = e->retvar != NULL;
        if (e->indirect) {
            gen_expr(cc, fn, e->fn, b);
            ir_add(b, IR_STORE_FP, e->tmp->offset, 0, NULL);
        }
        if (e->retvar)
            ir_add(b, IR_LEA_FP, e->retvar->offset, 0, NULL);
        if (e->variadic && !vac && e->fixed_params >= 0 &&
            e->fixed_params <= e->nargs) {
            /* Varargs are pushed first (in reverse order), then the named
             * parameters, so the callee's fixed-parameter slots match the
             * normal ABI and va_start points just above them. */
            for (int i = e->nargs - 1; i >= e->fixed_params; i--) {
                gen_expr(cc, fn, e->args[i], b);
                Type *at = e->args[i]->ty;
                if (at && (at->kind == TY_STRUCT || at->kind == TY_UNION))
                    ir_add(b, IR_PUSH_AGG, type_obj_size(at), 0, NULL);
            }
            for (int i = 0; i < e->fixed_params; i++) {
                gen_expr(cc, fn, e->args[i], b);
                Type *at = e->args[i]->ty;
                if (at && (at->kind == TY_STRUCT || at->kind == TY_UNION))
                    ir_add(b, IR_PUSH_AGG, type_obj_size(at), 0, NULL);
            }
        } else {
            for (int i = 0; i < e->nargs; i++) {
                gen_expr(cc, fn, e->args[i], b);
                Type *at = e->args[i]->ty;
                if (at && (at->kind == TY_STRUCT || at->kind == TY_UNION))
                    ir_add(b, IR_PUSH_AGG, type_obj_size(at), 0, NULL);
            }
        }
        if (e->indirect) {
            IR *ci = &b->v[b->n];
            ir_add(b, IR_CALLI, e->slots, discard, NULL);
            ci->d = e->tmp->offset;
        } else if (vac) {
            ir_add(b, IR_VACALL, e->nargs, 0, "my_vprintf");
        } else {
            ir_add(b, IR_CALL, e->slots, discard, e->name);
        }
        if (e->retvar) ir_add(b, IR_LEA_FP, e->retvar->offset, 0, NULL);
        break;
    }
    case EX_BIN: {
        int ad = e->a->ty && e->a->ty->kind == TY_DOUBLE;
        int bd = e->b->ty && e->b->ty->kind == TY_DOUBLE;
        if (ad || bd) {
            const char *hf = NULL;
            switch (e->op) {
            case TK_PLUS: hf = "__my_fadd"; break;
            case TK_MINUS: hf = "__my_fsub"; break;
            case TK_STAR: hf = "__my_fmul"; break;
            case TK_SLASH: hf = "__my_fdiv"; break;
            case TK_EQ: hf = "__my_feq"; break;
            case TK_NE: hf = "__my_fne"; break;
            case TK_LT: hf = "__my_flt"; break;
            case TK_LE: hf = "__my_fle"; break;
            case TK_GT: hf = "__my_fgt"; break;
            case TK_GE: hf = "__my_fge"; break;
            default: break;
            }
            gen_expr(cc, fn, e->a, b);
            if (!ad) ir_add(b, IR_CALL, 1, 0, "__my_i2d");
            gen_expr(cc, fn, e->b, b);
            if (!bd) ir_add(b, IR_CALL, 1, 0, "__my_i2d");
            if (hf) ir_add(b, IR_CALL, 2, 0, hf);
            break;
        }
        if (e->op == TK_ANDAND || e->op == TK_OROR) {
            int lshort = cc->nlabels++;
            int lend = cc->nlabels++;
            int isand = e->op == TK_ANDAND;
            gen_expr(cc, fn, e->a, b);
            ir_add(b, isand ? IR_JZ : IR_JNZ, lshort, 0, NULL);
            gen_expr(cc, fn, e->b, b);
            ir_add(b, isand ? IR_JZ : IR_JNZ, lshort, 0, NULL);
            ir_add(b, IR_IMM, isand ? 1 : 0, 0, NULL);
            ir_add(b, IR_JMP, lend, 0, NULL);
            ir_add(b, IR_LABEL, lshort, 0, NULL);
            ir_add(b, IR_IMM, isand ? 0 : 1, 0, NULL);
            ir_add(b, IR_LABEL, lend, 0, NULL);
            break;
        }
        int cc_ = cmp_op(e->op);
        if (cc_ >= 0) {
            gen_expr(cc, fn, e->a, b);
            gen_expr(cc, fn, e->b, b);
            ir_add_c(b, IR_CMP, cc_, 0, e->is_unsigned, NULL);
            break;
        }
        /* pointer arithmetic scales the integer operand by the element size */
        Type *at = e->a->ty, *bt = e->b->ty;
        int ap = at && (at->kind == TY_PTR || at->kind == TY_ARRAY);
        int bp = bt && (bt->kind == TY_PTR || bt->kind == TY_ARRAY);
        if ((e->op == TK_PLUS || e->op == TK_MINUS) && ap && !bp &&
            type_is_integer(bt)) {
            gen_expr(cc, fn, e->a, b);
            gen_expr(cc, fn, e->b, b);
            gen_scale(b, ptr_elem_size(at));
            ir_add(b, e->op == TK_PLUS ? IR_ADD : IR_SUB, 0, 0, NULL);
            break;
        }
        if (e->op == TK_PLUS && bp && !ap && type_is_integer(at)) {
            gen_expr(cc, fn, e->a, b);
            gen_scale(b, ptr_elem_size(bt));
            gen_expr(cc, fn, e->b, b);
            ir_add(b, IR_ADD, 0, 0, NULL);
            break;
        }
        if (e->op == TK_MINUS && ap && bp) {
            gen_expr(cc, fn, e->a, b);
            gen_expr(cc, fn, e->b, b);
            ir_add(b, IR_SUB, 0, 0, NULL);
            int sz = ptr_elem_size(at);
            if (sz > 1) {
                ir_add(b, IR_IMM, sz, 0, NULL);
                ir_add(b, IR_DIV, 0, 0, NULL);
            }
            break;
        }
        int op = arith_op(e->op);
        if (op < 0) die("unsupported binary operator");
        if (e->op == TK_SLASH && e->is_unsigned) op = IR_DIVU;
        if (e->op == TK_PERCENT && e->is_unsigned) op = IR_MODU;
        if (e->op == TK_SHR) op = e->is_unsigned ? IR_SHR : IR_SAR;
        gen_expr(cc, fn, e->a, b);
        gen_expr(cc, fn, e->b, b);
        ir_add(b, op, 0, 0, NULL);
        break;
    }
    default:
        die("unsupported expression kind %d", e->kind);
    }
}

static int label_id(CC *cc, Func *fn, const char *name) {
    for (int i = 0; i < fn->nlabels; i++)
        if (!strcmp(fn->label_names[i], name)) return fn->label_ids[i];
    fn->label_names = (char **)xrealloc(
        fn->label_names, (size_t)(fn->nlabels + 1) * sizeof(char *));
    fn->label_ids = (int *)xrealloc(fn->label_ids,
                                    (size_t)(fn->nlabels + 1) * sizeof(int));
    fn->label_names[fn->nlabels] = xstrdup(name);
    fn->label_ids[fn->nlabels] = cc->nlabels++;
    return fn->label_ids[fn->nlabels++];
}

static void collect_cases(CC *cc, Stmt *s, Stmt ***arr, int *n, int *cap) {
    if (!s || s->kind == ST_SWITCH) return;
    if (s->kind == ST_CASE || s->kind == ST_DEFAULT) {
        s->lbl = cc->nlabels++;
        if (*n == *cap) {
            *cap = *cap ? *cap * 2 : 8;
            *arr = (Stmt **)xrealloc(*arr, (size_t)*cap * sizeof(Stmt *));
        }
        (*arr)[(*n)++] = s;
    }
    if (s->kind == ST_COMPOUND) {
        for (int i = 0; i < s->n; i++) collect_cases(cc, s->list[i], arr, n, cap);
    } else {
        collect_cases(cc, s->then, arr, n, cap);
        collect_cases(cc, s->els, arr, n, cap);
        collect_cases(cc, s->body, arr, n, cap);
    }
}

static void push_ctx(Loop *lp, int brk, int cont, int contvalid) {
    if (lp->depth < 64) {
        lp->brk[lp->depth] = brk;
        lp->cont[lp->depth] = cont;
        lp->contvalid[lp->depth] = contvalid;
    }
    lp->depth++;
}

static void gen_stmt_impl(CC *cc, Func *fn, Stmt *s, IRBuf *b, Loop *lp) {
    if (!s) return;
    switch (s->kind) {
    case ST_EXPR:
        gen_expr(cc, fn, s->expr, b);
        ir_add(b, IR_POP, 0, 0, NULL);
        break;
    case ST_DECL: {
        Var *v = s->var;
        if (s->ninit > 0) {
            Type *vt = v->ty;
            if (vt && (vt->kind == TY_STRUCT || vt->kind == TY_UNION)) {
                int nf = vt->kind == TY_UNION ? 1 : vt->nfields;
                for (int i = 0; i < nf; i++) {
                    Field *f = &vt->fields[i];
                    int es = type_obj_size(f->ty);
                    ir_add(b, IR_LEA_FP, v->offset, 0, NULL);
                    if (f->offset) {
                        ir_add(b, IR_IMM, f->offset, 0, NULL);
                        ir_add(b, IR_ADD, 0, 0, NULL);
                    }
                    if (i < s->ninit) gen_expr(cc, fn, s->inits[i], b);
                    else ir_add(b, IR_IMM, 0, 0, NULL);
                    if (es == 1)
                        ir_add_c(b, IR_CAST, 1, 0,
                                 f->ty && f->ty->is_unsigned, NULL);
                    ir_add(b, IR_STORE_PTR, es == 1 ? 1 : 8, 0, NULL);
                }
                break;
            }
            Type *arr = vt;
            int es = type_obj_size(arr->base);
            int n = arr->len;
            for (int i = 0; i < n; i++) {
                ir_add(b, IR_LEA_FP, v->offset, 0, NULL);
                if (i) {
                    ir_add(b, IR_IMM, (long long)i * es, 0, NULL);
                    ir_add(b, IR_ADD, 0, 0, NULL);
                }
                if (i < s->ninit) gen_expr(cc, fn, s->inits[i], b);
                else ir_add(b, IR_IMM, 0, 0, NULL);
                if (es == 1)
                    ir_add_c(b, IR_CAST, 1, 0,
                             arr->base && arr->base->is_unsigned, NULL);
                ir_add(b, IR_STORE_PTR, es == 1 ? 1 : 8, 0, NULL);
            }
        } else if (s->expr) {
            if (type_is_aggregate(v->ty)) {
                ir_add(b, IR_LEA_FP, v->offset, 0, NULL);
                gen_expr(cc, fn, s->expr, b);
                ir_add(b, IR_IMM, type_obj_size(v->ty), 0, NULL);
                ir_add(b, IR_CALL, 3, 1, "memcpy");
                break;
            }
            gen_expr(cc, fn, s->expr, b);
            if (type_obj_size(v->ty) == 1)
                ir_add_c(b, IR_CAST, 1, 0,
                         v->ty && v->ty->is_unsigned, NULL);
            ir_add(b, IR_STORE_FP, v->offset, 0, NULL);
        }
        break;
    }
    case ST_RETURN:
        if (fn->has_sret) {
            int sz = type_obj_size(fn->ret);
            ir_add(b, IR_LOAD_FP, fn->sret_off, 0, NULL); /* destination */
            if (s->expr) gen_expr(cc, fn, s->expr, b);
            else ir_add(b, IR_IMM, 0, 0, NULL);
            ir_add(b, IR_IMM, sz, 0, NULL);
            ir_add(b, IR_CALL, 3, 1, "memcpy");
            ir_add(b, IR_IMM, 0, 0, NULL);
            ir_add(b, IR_RET, 0, 0, NULL);
        } else if (s->expr) {
            gen_expr(cc, fn, s->expr, b);
            ir_add(b, IR_RET, 0, 0, NULL);
        } else {
            ir_add(b, IR_IMM, 0, 0, NULL);
            ir_add(b, IR_RET, 0, 0, NULL);
        }
        break;
    case ST_COMPOUND:
        for (int i = 0; i < s->n; i++) gen_stmt(cc, fn, s->list[i], b, lp);
        break;
    case ST_IF: {
        int lelse = cc->nlabels++;
        int lend = cc->nlabels++;
        gen_expr(cc, fn, s->cond, b);
        ir_add(b, IR_JZ, lelse, 0, NULL);
        gen_stmt(cc, fn, s->then, b, lp);
        if (s->els) {
            ir_add(b, IR_JMP, lend, 0, NULL);
            ir_add(b, IR_LABEL, lelse, 0, NULL);
            gen_stmt(cc, fn, s->els, b, lp);
            ir_add(b, IR_LABEL, lend, 0, NULL);
        } else {
            ir_add(b, IR_LABEL, lelse, 0, NULL);
        }
        break;
    }
    case ST_WHILE: {
        int lstart = cc->nlabels++;
        int lend = cc->nlabels++;
        ir_add(b, IR_LABEL, lstart, 0, NULL);
        gen_expr(cc, fn, s->cond, b);
        ir_add(b, IR_JZ, lend, 0, NULL);
        push_ctx(lp, lend, lstart, 1);
        gen_stmt(cc, fn, s->body, b, lp);
        lp->depth--;
        ir_add(b, IR_JMP, lstart, 0, NULL);
        ir_add(b, IR_LABEL, lend, 0, NULL);
        break;
    }
    case ST_DO: {
        int lbody = cc->nlabels++;
        int lcont = cc->nlabels++;
        int lend = cc->nlabels++;
        ir_add(b, IR_LABEL, lbody, 0, NULL);
        push_ctx(lp, lend, lcont, 1);
        gen_stmt(cc, fn, s->body, b, lp);
        lp->depth--;
        ir_add(b, IR_LABEL, lcont, 0, NULL);
        gen_expr(cc, fn, s->cond, b);
        ir_add(b, IR_JNZ, lbody, 0, NULL);
        ir_add(b, IR_LABEL, lend, 0, NULL);
        break;
    }
    case ST_FOR: {
        int lstart = cc->nlabels++;
        int lcont = cc->nlabels++;
        int lend = cc->nlabels++;
        if (s->initstmt) gen_stmt(cc, fn, s->initstmt, b, lp);
        else if (s->init) {
            gen_expr(cc, fn, s->init, b);
            ir_add(b, IR_POP, 0, 0, NULL);
        }
        ir_add(b, IR_LABEL, lstart, 0, NULL);
        if (s->cond) {
            gen_expr(cc, fn, s->cond, b);
            ir_add(b, IR_JZ, lend, 0, NULL);
        }
        push_ctx(lp, lend, lcont, 1);
        gen_stmt(cc, fn, s->body, b, lp);
        lp->depth--;
        ir_add(b, IR_LABEL, lcont, 0, NULL);
        if (s->update) {
            gen_expr(cc, fn, s->update, b);
            ir_add(b, IR_POP, 0, 0, NULL);
        }
        ir_add(b, IR_JMP, lstart, 0, NULL);
        ir_add(b, IR_LABEL, lend, 0, NULL);
        break;
    }
    case ST_SWITCH: {
        Stmt **cases = NULL;
        int ncase = 0, cap = 0;
        collect_cases(cc, s->body, &cases, &ncase, &cap);
        int lend = cc->nlabels++;
        int ldef = lend;
        for (int i = 0; i < ncase; i++)
            if (cases[i]->kind == ST_DEFAULT) ldef = cases[i]->lbl;
        gen_expr(cc, fn, s->cond, b);
        for (int i = 0; i < ncase; i++) {
            if (cases[i]->kind != ST_CASE) continue;
            ir_add(b, IR_DUP, 0, 0, NULL);
            ir_add(b, IR_IMM, cases[i]->val, 0, NULL);
            ir_add(b, IR_CMP, 0, 0, NULL);
            ir_add(b, IR_JNZ, cases[i]->lbl, 0, NULL);
        }
        ir_add(b, IR_POP, 0, 0, NULL);
        ir_add(b, IR_JMP, ldef, 0, NULL);
        push_ctx(lp, lend, 0, 0);
        gen_stmt(cc, fn, s->body, b, lp);
        lp->depth--;
        ir_add(b, IR_LABEL, lend, 0, NULL);
        free(cases);
        break;
    }
    case ST_CASE:
    case ST_DEFAULT:
        ir_add(b, IR_LABEL, s->lbl, 0, NULL);
        gen_stmt(cc, fn, s->body, b, lp);
        break;
    case ST_LABEL:
        ir_add(b, IR_LABEL, label_id(cc, fn, s->name), 0, NULL);
        gen_stmt(cc, fn, s->body, b, lp);
        break;
    case ST_GOTO:
        ir_add(b, IR_JMP, label_id(cc, fn, s->name), 0, NULL);
        break;
    case ST_BREAK:
        if (lp->depth <= 0) die("break outside a loop or switch");
        ir_add(b, IR_JMP, lp->brk[lp->depth - 1], 0, NULL);
        break;
    case ST_CONTINUE: {
        int k = -1;
        for (int i = lp->depth - 1; i >= 0; i--)
            if (lp->contvalid[i]) { k = lp->cont[i]; break; }
        if (k < 0) die("continue outside a loop");
        ir_add(b, IR_JMP, k, 0, NULL);
        break;
    }
    case ST_EMPTY:
        break;
    default:
        die("unsupported statement kind %d", s->kind);
    }
}

/* ------------------------------------------------------------------ */
/* text emission helpers                                               */
/* ------------------------------------------------------------------ */
static void L(Buf *b, const char *fmt, ...) {
    char tmp[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    buf_puts(b, "    ");
    buf_puts(b, tmp);
    buf_puts(b, "\n");
}

static const char *R(const Target *t, int role) {
    switch (t->id) {
    case ARCH_X86_64: return role == 0 ? "rax" : role == 1 ? "rcx" : "rdx";
    case ARCH_AARCH64: return role == 0 ? "x9" : role == 1 ? "x10" : "x11";
    case ARCH_RISCV64: return role == 0 ? "t0" : role == 1 ? "t1" : "t2";
    case ARCH_LOONGARCH64: return role == 0 ? "$t0" : role == 1 ? "$t1" : "$t2";
    case ARCH_LINXISA: return role == 0 ? "x0" : role == 1 ? "x1" : "x2";
    default: return "r0";
    }
}
static const char *RETR(const Target *t) {
    switch (t->id) {
    case ARCH_X86_64: return "rax";
    case ARCH_AARCH64: return "x0";
    case ARCH_RISCV64: return "a0";
    case ARCH_LOONGARCH64: return "$a0";
    case ARCH_LINXISA: return "a0";
    default: return "r0";
    }
}

static void emit_push(Buf *b, const Target *t, int role) {
    const char *r = R(t, role);
    switch (t->id) {
    case ARCH_X86_64: L(b, "push %s", r); break;
    case ARCH_AARCH64: L(b, "sub sp, sp, #8"); L(b, "str %s, [sp, #0]", r); break;
    case ARCH_RISCV64: L(b, "addi sp, sp, -8"); L(b, "sd %s, 0(sp)", r); break;
    case ARCH_LINXISA:
        L(b, "subi sp, 8, ->sp");
        L(b, "sdi.u %s, [sp, 0]", r);
        break;
    case ARCH_LOONGARCH64:
        L(b, "addi.d sp, sp, -8"); L(b, "st.d %s, sp, 0", r); break;
    default: break;
    }
}
static void emit_pop(Buf *b, const Target *t, int role) {
    const char *r = R(t, role);
    switch (t->id) {
    case ARCH_X86_64: L(b, "pop %s", r); break;
    case ARCH_AARCH64: L(b, "ldr %s, [sp, #0]", r); L(b, "add sp, sp, #8"); break;
    case ARCH_RISCV64: L(b, "ld %s, 0(sp)", r); L(b, "addi sp, sp, 8"); break;
    case ARCH_LINXISA:
        L(b, "ldi.u [sp, 0], ->%s", r);
        L(b, "addi sp, 8, ->sp");
        break;
    case ARCH_LOONGARCH64:
        L(b, "ld.d %s, sp, 0", r); L(b, "addi.d sp, sp, 8"); break;
    default: break;
    }
}
static void emit_imm(Buf *b, const Target *t, int role, long long v) {
    const char *r = R(t, role);
    switch (t->id) {
    case ARCH_X86_64: L(b, "mov %s, %lld", r, v); break;
    case ARCH_AARCH64: L(b, "mov %s, %lld", r, v); break;
    case ARCH_RISCV64:
    case ARCH_LINXISA: L(b, "li %s, %lld", r, v); break;
    case ARCH_LOONGARCH64: L(b, "li.d %s, %lld", r, v); break;
    default: break;
    }
}
static void emit_addr_fp(Buf *b, const Target *t, const char *reg, int off) {
    const char *fp = t->id == ARCH_LOONGARCH64 ? "fp" : "s0";
    if (t->id == ARCH_X86_64) L(b, "lea %s, [rbp%+d]", reg, off);
    else if (t->id == ARCH_AARCH64) {
        if (off < 0) L(b, "sub %s, x29, #%d", reg, -off);
        else L(b, "add %s, x29, #%d", reg, off);
    }     else if (t->id == ARCH_LOONGARCH64) L(b, "addi.d %s, fp, %d", reg, off);
    else if (t->id == ARCH_LINXISA) {
        if (off < 0) L(b, "subi s0, %d, ->%s", -off, reg);
        else L(b, "addi s0, %d, ->%s", off, reg);
    } else L(b, "addi %s, %s, %d", reg, fp, off);
}
static void emit_load_fp(Buf *b, const Target *t, int role, int off) {
    const char *r = R(t, role);
    switch (t->id) {
    case ARCH_X86_64: L(b, "mov %s, [rbp%+d]", r, off); break;
    case ARCH_AARCH64:
        emit_addr_fp(b, t, "x11", off);
        L(b, "ldr %s, [x11, #0]", r);
        break;
    case ARCH_RISCV64: L(b, "ld %s, %d(s0)", r, off); break;
    case ARCH_LINXISA: L(b, "ldi.u [s0, %d], ->%s", off, r); break;
    case ARCH_LOONGARCH64: L(b, "ld.d %s, fp, %d", r, off); break;
    default: break;
    }
}
static void emit_store_fp(Buf *b, const Target *t, int role, int off) {
    const char *r = R(t, role);
    switch (t->id) {
    case ARCH_X86_64: L(b, "mov [rbp%+d], %s", off, r); break;
    case ARCH_AARCH64:
        emit_addr_fp(b, t, "x11", off);
        L(b, "str %s, [x11, #0]", r);
        break;
    case ARCH_RISCV64: L(b, "sd %s, %d(s0)", r, off); break;
    case ARCH_LINXISA: L(b, "sdi.u %s, [s0, %d]", r, off); break;
    case ARCH_LOONGARCH64: L(b, "st.d %s, fp, %d", r, off); break;
    default: break;
    }
}
static void emit_lea_sym(Buf *b, const Target *t, int role, const char *sym) {
    const char *r = R(t, role);
    switch (t->id) {
    case ARCH_X86_64:
    case ARCH_AARCH64: L(b, "mov %s, %s", r, sym); break;
    default: L(b, "la %s, %s", r, sym); break;
    }
}
static void emit_load_ind(Buf *b, const Target *t, int role) {
    const char *r = R(t, role);
    switch (t->id) {
    case ARCH_X86_64: L(b, "mov %s, [%s]", r, r); break;
    case ARCH_AARCH64: L(b, "ldr %s, [%s, #0]", r, r); break;
    case ARCH_RISCV64: L(b, "ld %s, 0(%s)", r, r); break;
    case ARCH_LINXISA: L(b, "ldi.u [%s, 0], ->%s", r, r); break;
    case ARCH_LOONGARCH64: L(b, "ld.d %s, %s, 0", r, r); break;
    default: break;
    }
}
static void emit_store_ind(Buf *b, const Target *t, int valrole, int addrrole) {
    const char *v = R(t, valrole), *a = R(t, addrrole);
    switch (t->id) {
    case ARCH_X86_64: L(b, "mov [%s], %s", a, v); break;
    case ARCH_AARCH64: L(b, "str %s, [%s, #0]", v, a); break;
    case ARCH_RISCV64: L(b, "sd %s, 0(%s)", v, a); break;
    case ARCH_LINXISA: L(b, "sdi.u %s, [%s, 0]", v, a); break;
    case ARCH_LOONGARCH64: L(b, "st.d %s, %s, 0", v, a); break;
    default: break;
    }
}
static void emit_load_byte(Buf *b, const Target *t, int role) {
    const char *r = R(t, role);
    switch (t->id) {
    case ARCH_X86_64: L(b, "movsx %s, byte [%s]", r, r); break;
    case ARCH_AARCH64: L(b, "ldrsb %s, [%s, #0]", r, r); break;
    case ARCH_RISCV64: L(b, "lb %s, 0(%s)", r, r); break;
    case ARCH_LINXISA: L(b, "lbi [%s, 0], ->%s", r, r); break;
    case ARCH_LOONGARCH64: L(b, "ld.b %s, %s, 0", r, r); break;
    default: break;
    }
}
static void emit_load_byte_unsigned(Buf *b, const Target *t, int role) {
    const char *r = R(t, role);
    switch (t->id) {
    case ARCH_X86_64: L(b, "movzx %s, byte [%s]", r, r); break;
    case ARCH_AARCH64: L(b, "ldrb %s, [%s, #0]", r, r); break;
    case ARCH_RISCV64: L(b, "lbu %s, 0(%s)", r, r); break;
    case ARCH_LINXISA: L(b, "lbui [%s, 0], ->%s", r, r); break;
    case ARCH_LOONGARCH64: L(b, "ld.bu %s, %s, 0", r, r); break;
    default: break;
    }
}
static void emit_store_byte(Buf *b, const Target *t, int valrole, int addrrole) {
    const char *v = R(t, valrole), *a = R(t, addrrole);
    switch (t->id) {
    case ARCH_X86_64: L(b, "mov [%s], %s", a, valrole == 1 ? "cl" : "al"); break;
    case ARCH_AARCH64: L(b, "strb w%s, [%s, #0]", v + 1, a); break;
    case ARCH_RISCV64: L(b, "sb %s, 0(%s)", v, a); break;
    case ARCH_LINXISA: L(b, "sbi %s, [%s, 0]", v, a); break;
    case ARCH_LOONGARCH64: L(b, "st.b %s, %s, 0", v, a); break;
    default: break;
    }
}

/* Truncate the value in R0 to a byte, sign- or zero-extending to 64 bits. */
static void emit_cast(Buf *b, const Target *t, int size, int uns) {
    if (size != 1) return;
    const char *r0 = R(t, 0);
    switch (t->id) {
    case ARCH_X86_64:
        L(b, "%s %s, al", uns ? "movzx" : "movsx", r0);
        break;
    case ARCH_AARCH64:
        L(b, "lsl %s, %s, #56", r0, r0);
        L(b, "%s %s, %s, #56", uns ? "lsr" : "asr", r0, r0);
        break;
    case ARCH_LOONGARCH64:
        L(b, "slli.d %s, %s, 56", r0, r0);
        L(b, "%s %s, %s, 56", uns ? "srli.d" : "srai.d", r0, r0);
        break;
    case ARCH_LINXISA:
        L(b, "slli %s, 56, ->%s", r0, r0);
        L(b, "%s %s, 56, ->%s", uns ? "srli" : "srai", r0, r0);
        break;
    default: /* RISC-V / LinxISA */
        L(b, "slli %s, %s, 56", r0, r0);
        L(b, "%s %s, %s, 56", uns ? "srli" : "srai", r0, r0);
        break;
    }
}

static void emit_dup(Buf *b, const Target *t) {
    emit_pop(b, t, 0);
    emit_push(b, t, 0);
    emit_push(b, t, 0);
}

static void emit_binop(Buf *b, const Target *t, int op) {
    const char *r0 = R(t, 0), *r1 = R(t, 1);
    if (t->id == ARCH_X86_64) {
        switch (op) {
        case IR_ADD: L(b, "add %s, %s", r0, r1); break;
        case IR_SUB: L(b, "sub %s, %s", r0, r1); break;
        case IR_MUL: L(b, "imul %s, %s", r0, r1); break;
        case IR_DIV: L(b, "cqo"); L(b, "idiv %s", r1); break;
        case IR_DIVU: L(b, "xor rdx, rdx"); L(b, "div %s", r1); break;
        case IR_MOD:
            L(b, "cqo"); L(b, "idiv %s", r1); L(b, "mov %s, rdx", r0); break;
        case IR_MODU:
            L(b, "xor rdx, rdx"); L(b, "div %s", r1);
            L(b, "mov %s, rdx", r0); break;
        case IR_AND: L(b, "and %s, %s", r0, r1); break;
        case IR_OR: L(b, "or %s, %s", r0, r1); break;
        case IR_XOR: L(b, "xor %s, %s", r0, r1); break;
        case IR_SHL: L(b, "shl %s, cl", r0); break;
        case IR_SHR: L(b, "shr %s, cl", r0); break;
        case IR_SAR: L(b, "sar %s, cl", r0); break;
        default: break;
        }
        return;
    }
    if (t->id == ARCH_AARCH64) {
        const char *r2 = R(t, 2);
        switch (op) {
        case IR_ADD: L(b, "add %s, %s, %s", r0, r0, r1); break;
        case IR_SUB: L(b, "sub %s, %s, %s", r0, r0, r1); break;
        case IR_MUL: L(b, "mul %s, %s, %s", r0, r0, r1); break;
        case IR_DIV: L(b, "sdiv %s, %s, %s", r0, r0, r1); break;
        case IR_DIVU: L(b, "udiv %s, %s, %s", r0, r0, r1); break;
        case IR_MOD:
            L(b, "sdiv %s, %s, %s", r2, r0, r1);
            L(b, "msub %s, %s, %s, %s", r0, r2, r1, r0);
            break;
        case IR_MODU:
            L(b, "udiv %s, %s, %s", r2, r0, r1);
            L(b, "msub %s, %s, %s, %s", r0, r2, r1, r0);
            break;
        case IR_AND: L(b, "and %s, %s, %s", r0, r0, r1); break;
        case IR_OR: L(b, "orr %s, %s, %s", r0, r0, r1); break;
        case IR_XOR: L(b, "eor %s, %s, %s", r0, r0, r1); break;
        case IR_SHL: L(b, "lsl %s, %s, %s", r0, r0, r1); break;
        case IR_SHR: L(b, "lsr %s, %s, %s", r0, r0, r1); break;
        case IR_SAR: L(b, "asr %s, %s, %s", r0, r0, r1); break;
        default: break;
        }
        return;
    }
    if (t->id == ARCH_LOONGARCH64) {
        switch (op) {
        case IR_ADD: L(b, "add.d %s, %s, %s", r0, r0, r1); break;
        case IR_SUB: L(b, "sub.d %s, %s, %s", r0, r0, r1); break;
        case IR_MUL: L(b, "mul.d %s, %s, %s", r0, r0, r1); break;
        case IR_DIV: L(b, "div.d %s, %s, %s", r0, r0, r1); break;
        case IR_DIVU: L(b, "div.du %s, %s, %s", r0, r0, r1); break;
        case IR_MOD: L(b, "mod.d %s, %s, %s", r0, r0, r1); break;
        case IR_MODU: L(b, "mod.du %s, %s, %s", r0, r0, r1); break;
        case IR_AND: L(b, "and %s, %s, %s", r0, r0, r1); break;
        case IR_OR: L(b, "or %s, %s, %s", r0, r0, r1); break;
        case IR_XOR: L(b, "xor %s, %s, %s", r0, r0, r1); break;
        case IR_SHL: L(b, "sll.d %s, %s, %s", r0, r0, r1); break;
        case IR_SHR: L(b, "srl.d %s, %s, %s", r0, r0, r1); break;
        case IR_SAR: L(b, "sra.d %s, %s, %s", r0, r0, r1); break;
        default: break;
        }
        return;
    }
    if (t->id == ARCH_LINXISA) {
        const char *mn = NULL;
        switch (op) {
        case IR_ADD: mn = "add"; break;
        case IR_SUB: mn = "sub"; break;
        case IR_MUL: mn = "mul"; break;
        case IR_DIV: mn = "div"; break;
        case IR_DIVU: mn = "divu"; break;
        case IR_MOD: mn = "rem"; break;
        case IR_MODU: mn = "remu"; break;
        case IR_AND: mn = "and"; break;
        case IR_OR: mn = "or"; break;
        case IR_XOR: mn = "xor"; break;
        case IR_SHL: mn = "sll"; break;
        case IR_SHR: mn = "srl"; break;
        case IR_SAR: mn = "sra"; break;
        default: break;
        }
        if (mn) L(b, "%s %s, %s, ->%s", mn, r0, r1, r0);
        return;
    }
    /* RISC-V */
    switch (op) {
    case IR_ADD: L(b, "add %s, %s, %s", r0, r0, r1); break;
    case IR_SUB: L(b, "sub %s, %s, %s", r0, r0, r1); break;
    case IR_MUL: L(b, "mul %s, %s, %s", r0, r0, r1); break;
    case IR_DIV: L(b, "div %s, %s, %s", r0, r0, r1); break;
    case IR_DIVU: L(b, "divu %s, %s, %s", r0, r0, r1); break;
    case IR_MOD: L(b, "rem %s, %s, %s", r0, r0, r1); break;
    case IR_MODU: L(b, "remu %s, %s, %s", r0, r0, r1); break;
    case IR_AND: L(b, "and %s, %s, %s", r0, r0, r1); break;
    case IR_OR: L(b, "or %s, %s, %s", r0, r0, r1); break;
    case IR_XOR: L(b, "xor %s, %s, %s", r0, r0, r1); break;
    case IR_SHL: L(b, "sll %s, %s, %s", r0, r0, r1); break;
    case IR_SHR: L(b, "srl %s, %s, %s", r0, r0, r1); break;
    case IR_SAR: L(b, "sra %s, %s, %s", r0, r0, r1); break;
    default: break;
    }
}

static void emit_cmp(Buf *b, const Target *t, int cc_, int uns) {
    const char *r0 = R(t, 0), *r1 = R(t, 1);
    static const char *xcc_s[] = {"e", "ne", "l", "le", "g", "ge"};
    static const char *xcc_u[] = {"e", "ne", "b", "be", "a", "ae"};
    static const char *acc_s[] = {"eq", "ne", "lt", "le", "gt", "ge"};
    static const char *acc_u[] = {"eq", "ne", "lo", "ls", "hi", "hs"};
    const char *slt = uns ? "sltu" : "slt";
    if (t->id == ARCH_X86_64) {
        L(b, "cmp %s, %s", r0, r1);
        L(b, "set%s al", uns ? xcc_u[cc_] : xcc_s[cc_]);
        L(b, "movzx rax, al");
        return;
    }
    if (t->id == ARCH_AARCH64) {
        L(b, "cmp %s, %s", r0, r1);
        L(b, "cset %s, %s", r0, uns ? acc_u[cc_] : acc_s[cc_]);
        return;
    }
    if (t->id == ARCH_LOONGARCH64) {
        switch (cc_) {
        case 0: L(b, "xor %s, %s, %s", r0, r0, r1);
                L(b, "sltu %s, zero, %s", r0, r0);
                L(b, "xori %s, %s, 1", r0, r0); break;
        case 1: L(b, "xor %s, %s, %s", r0, r0, r1);
                L(b, "sltu %s, zero, %s", r0, r0); break;
        case 2: L(b, "%s %s, %s, %s", slt, r0, r0, r1); break;
        case 3: L(b, "%s %s, %s, %s", slt, r0, r1, r0);
                L(b, "xori %s, %s, 1", r0, r0); break;
        case 4: L(b, "%s %s, %s, %s", slt, r0, r1, r0); break;
        case 5: L(b, "%s %s, %s, %s", slt, r0, r0, r1);
                L(b, "xori %s, %s, 1", r0, r0); break;
        }
        return;
    }
    if (t->id == ARCH_LINXISA) {
        const char *mn = NULL;
        int swap = 0;
        switch (cc_) {
        case 0: mn = "cmp.eq"; break;
        case 1: mn = "cmp.ne"; break;
        case 2: mn = uns ? "cmp.ltu" : "cmp.lt"; break;
        case 3: mn = uns ? "cmp.geu" : "cmp.ge"; swap = 1; break;
        case 4: mn = uns ? "cmp.ltu" : "cmp.lt"; swap = 1; break;
        case 5: mn = uns ? "cmp.geu" : "cmp.ge"; break;
        }
        if (mn) {
            if (swap) L(b, "%s %s, %s, ->%s", mn, r1, r0, r0);
            else L(b, "%s %s, %s, ->%s", mn, r0, r1, r0);
        }
        return;
    }
    /* RISC-V */
    switch (cc_) {
    case 0:
        L(b, "sub %s, %s, %s", r0, r0, r1);
        L(b, "sltiu %s, %s, 1", r0, r0);
        break;
    case 1:
        L(b, "sub %s, %s, %s", r0, r0, r1);
        L(b, "sltiu %s, %s, 1", r0, r0);
        L(b, "xori %s, %s, 1", r0, r0);
        break;
    case 2: L(b, "%s %s, %s, %s", slt, r0, r0, r1); break;
    case 3: L(b, "%s %s, %s, %s", slt, r0, r1, r0);
            L(b, "xori %s, %s, 1", r0, r0); break;
    case 4: L(b, "%s %s, %s, %s", slt, r0, r1, r0); break;
    case 5: L(b, "%s %s, %s, %s", slt, r0, r0, r1);
            L(b, "xori %s, %s, 1", r0, r0); break;
    }
}

static void emit_jz(Buf *b, const Target *t, const char *label, int invert) {
    const char *r0 = R(t, 0);
    if (t->id == ARCH_X86_64) {
        L(b, "test %s, %s", r0, r0);
        L(b, "%s %s", invert ? "jne" : "je", label);
    } else if (t->id == ARCH_AARCH64) {
        L(b, "%s %s, %s", invert ? "cbnz" : "cbz", r0, label);
    } else if (t->id == ARCH_LOONGARCH64) {
        L(b, "%s %s, zero, %s", invert ? "bne" : "beq", r0, label);
    } else if (t->id == ARCH_LINXISA) {
        L(b, "%s %s, 0", invert ? "setc.nei" : "setc.eqi", r0);
        L(b, "bstart.std cond, %s", label);
    } else {
        L(b, "%s %s, zero, %s", invert ? "bne" : "beq", r0, label);
    }
}

static void emit_call(Buf *b, const Target *t, const char *sym, int nargs,
                      int discard) {
    switch (t->id) {
    case ARCH_X86_64:
        L(b, "call %s", sym);
        if (nargs) L(b, "add rsp, %d", nargs * 8);
        if (!discard) emit_push(b, t, 0);
        break;
    case ARCH_AARCH64:
        L(b, "bl %s", sym);
        if (nargs) L(b, "add sp, sp, #%d", nargs * 8);
        if (!discard) {
            L(b, "sub sp, sp, #8");
            L(b, "str x0, [sp, #0]");
        }
        break;
    case ARCH_RISCV64:
        L(b, "jal ra, %s", sym);
        if (nargs) L(b, "addi sp, sp, %d", nargs * 8);
        if (!discard) {
            L(b, "addi sp, sp, -8");
            L(b, "sd a0, 0(sp)");
        }
        break;
    case ARCH_LINXISA:
        L(b, "jal ra, %s", sym);
        if (nargs) L(b, "addi sp, %d, ->sp", nargs * 8);
        if (!discard) {
            L(b, "subi sp, 8, ->sp");
            L(b, "sdi.u a0, [sp, 0]");
        }
        break;
    case ARCH_LOONGARCH64:
        L(b, "bl %s", sym);
        if (nargs) L(b, "addi.d sp, sp, %d", nargs * 8);
        if (!discard) {
            L(b, "addi.d sp, sp, -8");
            L(b, "st.d $a0, sp, 0");
        }
        break;
    }
}

static void emit_load_frame_reg(Buf *b, const Target *t, const char *r,
                                int off) {
    switch (t->id) {
    case ARCH_X86_64: L(b, "mov %s, [rbp%+d]", r, off); break;
    case ARCH_AARCH64:
        emit_addr_fp(b, t, "x11", off);
        L(b, "ldr %s, [x11, #0]", r);
        break;
    case ARCH_RISCV64: L(b, "ld %s, %d(s0)", r, off); break;
    case ARCH_LINXISA: L(b, "ldi.u [s0, %d], ->%s", off, r); break;
    case ARCH_LOONGARCH64: L(b, "ld.d %s, fp, %d", r, off); break;
    default: break;
    }
}

/* Copy an aggregate value (source address on the evaluation stack) into
 * argument slots.  The source slot is replaced by ceil(size/8) data slots. */
static void emit_push_agg(Buf *b, const Target *t, int size) {
    int rounded = ((size + 7) / 8) * 8;
    emit_pop(b, t, 2); /* source address -> scratch */
    const char *src = R(t, 2), *tmp = R(t, 1);
    switch (t->id) {
    case ARCH_X86_64:
        L(b, "sub rsp, %d", rounded);
        for (int i = 0; i < size; i++) {
            L(b, "mov cl, [rdx+%d]", i);
            L(b, "mov [rsp+%d], cl", i);
        }
        break;
    case ARCH_AARCH64:
        L(b, "sub sp, sp, #%d", rounded);
        for (int i = 0; i < size; i++) {
            L(b, "ldrb w10, [%s, #%d]", src, i);
            L(b, "strb w10, [sp, #%d]", i);
        }
        break;
    case ARCH_RISCV64:
        L(b, "addi sp, sp, -%d", rounded);
        for (int i = 0; i < size; i++) {
            L(b, "lbu %s, %d(%s)", tmp, i, src);
            L(b, "sb %s, %d(sp)", tmp, i);
        }
        break;
    case ARCH_LINXISA:
        L(b, "subi sp, %d, ->sp", rounded);
        for (int i = 0; i < size; i++) {
            L(b, "lbui [%s, %d], ->%s", src, i, tmp);
            L(b, "sbi %s, [sp, %d]", tmp, i);
        }
        break;
    case ARCH_LOONGARCH64:
        L(b, "addi.d sp, sp, -%d", rounded);
        for (int i = 0; i < size; i++) {
            L(b, "ld.bu %s, %s, %d", tmp, src, i);
            L(b, "st.b %s, sp, %d", tmp, i);
        }
        break;
    }
}

static void emit_call_indirect(Buf *b, const Target *t, int slots, int offset,
                               int discard) {
    switch (t->id) {
    case ARCH_X86_64:
        emit_load_frame_reg(b, t, "rdx", offset);
        L(b, "call rdx");
        if (slots) L(b, "add rsp, %d", slots * 8);
        if (!discard) emit_push(b, t, 0);
        break;
    case ARCH_AARCH64:
        emit_load_frame_reg(b, t, "x11", offset);
        L(b, "blr x11");
        if (slots) L(b, "add sp, sp, #%d", slots * 8);
        if (!discard) {
            L(b, "sub sp, sp, #8");
            L(b, "str x0, [sp, #0]");
        }
        break;
    case ARCH_RISCV64:
        emit_load_frame_reg(b, t, R(t, 2), offset);
        L(b, "jalr ra, 0(%s)", R(t, 2));
        if (slots) L(b, "addi sp, sp, %d", slots * 8);
        if (!discard) {
            L(b, "addi sp, sp, -8");
            L(b, "sd a0, 0(sp)");
        }
        break;
    case ARCH_LINXISA:
        emit_load_frame_reg(b, t, R(t, 2), offset);
        L(b, "setret 4, ->ra");
        L(b, "jr %s, 0", R(t, 2));
        if (slots) L(b, "addi sp, %d, ->sp", slots * 8);
        if (!discard) {
            L(b, "subi sp, 8, ->sp");
            L(b, "sdi.u a0, [sp, 0]");
        }
        break;
    case ARCH_LOONGARCH64:
        emit_load_frame_reg(b, t, "$t2", offset);
        L(b, "jirl ra, $t2, 0");
        if (slots) L(b, "addi.d sp, sp, %d", slots * 8);
        if (!discard) {
            L(b, "addi.d sp, sp, -8");
            L(b, "st.d $a0, sp, 0");
        }
        break;
    }
}

static void emit_ret(Buf *b, const Target *t) {
    switch (t->id) {
    case ARCH_X86_64:
        L(b, "pop rax");
        L(b, "leave");
        L(b, "ret");
        break;
    case ARCH_AARCH64:
        L(b, "ldr x0, [sp, #0]");
        L(b, "add sp, sp, #8");
        L(b, "mov sp, x29");
        L(b, "ldp x29, x30, [sp, #0]");
        L(b, "add sp, sp, #16");
        L(b, "ret");
        break;
    case ARCH_RISCV64:
        L(b, "ld a0, 0(sp)");
        L(b, "addi sp, sp, 8");
        L(b, "addi sp, s0, -16");
        L(b, "ld ra, 8(sp)");
        L(b, "ld s0, 0(sp)");
        L(b, "addi sp, sp, 16");
        L(b, "ret");
        break;
    case ARCH_LINXISA:
        L(b, "ldi.u [sp, 0], ->a0");
        L(b, "addi sp, 8, ->sp");
        L(b, "subi s0, 16, ->sp");
        L(b, "ldi.u [sp, 8], ->ra");
        L(b, "ldi.u [sp, 0], ->s0");
        L(b, "addi sp, 16, ->sp");
        L(b, "ret");
        break;
    case ARCH_LOONGARCH64:
        L(b, "ld.d $a0, sp, 0");
        L(b, "addi.d sp, sp, 8");
        L(b, "addi.d sp, fp, -16");
        L(b, "ld.d ra, sp, 8");
        L(b, "ld.d fp, sp, 0");
        L(b, "addi.d sp, sp, 16");
        L(b, "ret");
        break;
    }
}

static void emit_prologue(Buf *b, const Target *t, int frame) {
    switch (t->id) {
    case ARCH_X86_64:
        L(b, "push rbp");
        L(b, "mov rbp, rsp");
        L(b, "sub rsp, %d", frame);
        break;
    case ARCH_AARCH64:
        L(b, "sub sp, sp, #16");
        L(b, "stp x29, x30, [sp, #0]");
        L(b, "mov x29, sp");
        L(b, "sub sp, sp, #%d", frame);
        break;
    case ARCH_RISCV64:
        L(b, "addi sp, sp, -16");
        L(b, "sd ra, 8(sp)");
        L(b, "sd s0, 0(sp)");
        L(b, "addi s0, sp, 16");
        L(b, "addi sp, sp, -%d", frame);
        break;
    case ARCH_LINXISA:
        L(b, "subi sp, 16, ->sp");
        L(b, "sdi.u ra, [sp, 8]");
        L(b, "sdi.u s0, [sp, 0]");
        L(b, "addi sp, 16, ->s0");
        L(b, "subi sp, %d, ->sp", frame);
        break;
    case ARCH_LOONGARCH64:
        L(b, "addi.d sp, sp, -16");
        L(b, "st.d ra, sp, 8");
        L(b, "st.d fp, sp, 0");
        L(b, "addi.d fp, sp, 16");
        L(b, "addi.d sp, sp, -%d", frame);
        break;
    }
}

/* ------------------------------------------------------------------ */
/* -O1 peephole passes: constant folding, dead push/pop removal and     */
/* jump-to-next-label elimination.  "b" is repurposed as a discard flag */
/* for value-producing IR nodes; STORE_PTR uses b = keep-value.         */
/* ------------------------------------------------------------------ */
static int ir_produces(const IR *x) {
    switch (x->op) {
    case IR_IMM:
    case IR_LOAD_FP:
    case IR_LEA_FP:
    case IR_LEA_SYM:
    case IR_LOAD_SYM:
    case IR_LOAD_PTR:
    case IR_ADD: case IR_SUB: case IR_MUL: case IR_DIV: case IR_MOD:
    case IR_DIVU: case IR_MODU:
    case IR_AND: case IR_OR: case IR_XOR: case IR_SHL: case IR_SHR: case IR_SAR:
    case IR_NEG: case IR_NOT: case IR_CMP: case IR_CALL: case IR_CALLI:
    case IR_CAST: case IR_DUP:
    case IR_VACALL:
        return 1;
    case IR_STORE_PTR:
        return x->b != 0;
    default:
        return 0;
    }
}

/* Operations that push exactly one value and consume no stack operands.
 * Only these can be deleted together with a following POP; operations with
 * inputs keep executing with the discard flag so the evaluation stack stays
 * balanced. */
static int ir_nullary(const IR *x) {
    switch (x->op) {
    case IR_IMM:
    case IR_LOAD_FP:
    case IR_LEA_FP:
    case IR_LEA_SYM:
    case IR_LOAD_SYM:
        return 1;
    default:
        return 0;
    }
}

static void ir_del(IR *v, int *n, int idx, int cnt) {
    memmove(&v[idx], &v[idx + cnt], (size_t)(*n - idx - cnt) * sizeof *v);
    *n -= cnt;
}

static int fold_bin(int op, long long a, long long b, long long *out) {
    switch (op) {
    case IR_ADD: *out = a + b; return 1;
    case IR_SUB: *out = a - b; return 1;
    case IR_MUL: *out = a * b; return 1;
    case IR_DIV:
        if (!b || (a == LLONG_MIN && b == -1)) return 0;
        *out = a / b;
        return 1;
    case IR_MOD:
        if (!b || (a == LLONG_MIN && b == -1)) return 0;
        *out = a % b;
        return 1;
    case IR_AND: *out = a & b; return 1;
    case IR_OR: *out = a | b; return 1;
    case IR_XOR: *out = a ^ b; return 1;
    case IR_SHL:
        if (b < 0 || b > 63) return 0;
        *out = (long long)((unsigned long long)a << b);
        return 1;
    case IR_SHR:
        if (b < 0 || b > 63) return 0;
        *out = (long long)((unsigned long long)a >> b);
        return 1;
    default: return 0;
    }
}

static void ir_optimize(IRBuf *b) {
    int n = b->n;
    IR *v = b->v;
    int total = 0;
    for (int pass = 0; pass < 8; pass++) {
        int changed = 0;
        /* constant folding */
        for (int i = 0; i + 2 < n;) {
            if (v[i].op == IR_IMM && v[i + 1].op == IR_IMM) {
                long long r = 0;
                int ok = 0;
                if (v[i + 2].op == IR_CMP) {
                    long long a = v[i].a, c = v[i + 1].a;
                    int uns = v[i + 2].c;
                    unsigned long long ua = (unsigned long long)a;
                    unsigned long long uc = (unsigned long long)c;
                    switch ((int)v[i + 2].a) {
                    case 0: r = a == c; break;
                    case 1: r = a != c; break;
                    case 2: r = uns ? ua < uc : a < c; break;
                    case 3: r = uns ? ua <= uc : a <= c; break;
                    case 4: r = uns ? ua > uc : a > c; break;
                    case 5: r = uns ? ua >= uc : a >= c; break;
                    default: ok = 0; break;
                    }
                    ok = 1;
                } else {
                    ok = fold_bin(v[i + 2].op, v[i].a, v[i + 1].a, &r);
                }
                if (ok) {
                    int discard = v[i + 2].b;
                    v[i].op = IR_IMM;
                    v[i].a = r;
                    v[i].b = discard;
                    ir_del(v, &n, i + 1, 2);
                    changed = 1;
                    total++;
                    continue;
                }
            }
            i++;
        }
        /* algebraic identities and strength reduction */
        for (int i = 2; i < n;) {
            if (!ir_produces(&v[i - 2]) || v[i - 1].op != IR_IMM) {
                i++;
                continue;
            }
            long long c = v[i - 1].a;
            int keep = v[i].b;
            int op = v[i].op;
            int ident = 0;
            if ((op == IR_ADD || op == IR_SUB || op == IR_OR || op == IR_XOR ||
                 op == IR_SHL || op == IR_SHR || op == IR_SAR) && c == 0)
                ident = 1;
            if ((op == IR_MUL || op == IR_DIV || op == IR_DIVU) && c == 1)
                ident = 1;
            if (ident) {
                v[i - 2].b = keep;
                ir_del(v, &n, i - 1, 2);
                i = i > 2 ? i - 2 : 2;
                changed = 1;
                total++;
                continue;
            }
            /* x * 2^k -> x << k (modulo 2^64, valid for signed and un-
             * signed values). */
            if (op == IR_MUL && c > 1 && (c & (c - 1)) == 0) {
                int sh = 0;
                while ((1LL << sh) != c) sh++;
                v[i - 1].a = sh;
                v[i].op = IR_SHL;
                changed = 1;
                total++;
                continue;
            }
            i++;
        }
        /* constant conditional branch */
        for (int i = 0; i + 1 < n;) {
            if (v[i].op == IR_IMM &&
                (v[i + 1].op == IR_JZ || v[i + 1].op == IR_JNZ)) {
                int take = v[i + 1].op == IR_JZ ? (v[i].a == 0)
                                                 : (v[i].a != 0);
                if (take) {
                    v[i].op = IR_JMP;
                    v[i].a = v[i + 1].a;
                    v[i].b = 0;
                    ir_del(v, &n, i + 1, 1);
                } else {
                    ir_del(v, &n, i, 2);
                    if (i > 0) i--;
                }
                changed = 1;
                total++;
                continue;
            }
            i++;
        }
        /* drop code made unreachable by an unconditional transfer */
        for (int i = 0; i < n;) {
            if (v[i].op != IR_JMP && v[i].op != IR_RET) { i++; continue; }
            int j = i + 1;
            while (j < n && v[j].op != IR_LABEL) j++;
            if (j > i + 1) {
                ir_del(v, &n, i + 1, j - i - 1);
                changed = 1;
                total++;
            }
            i = j;
        }
        /* dead value + POP */
        for (int i = 0; i + 1 < n;) {
            if (v[i + 1].op == IR_POP && ir_produces(&v[i])) {
                if (v[i].op == IR_STORE_PTR) {
                    v[i].b = 0;
                    ir_del(v, &n, i + 1, 1);
                } else if (ir_nullary(&v[i])) {
                    ir_del(v, &n, i, 2);
                    if (i > 0) i--;
                } else {
                    v[i].b = 1;
                    ir_del(v, &n, i + 1, 1);
                }
                changed = 1;
                total++;
                continue;
            }
            i++;
        }
        /* jump to the immediately following label */
        for (int i = 0; i + 1 < n;) {
            if (v[i].op == IR_JMP && v[i + 1].op == IR_LABEL &&
                v[i + 1].a == v[i].a) {
                ir_del(v, &n, i, 1);
                changed = 1;
                total++;
                continue;
            }
            i++;
        }
        if (!changed) break;
    }
    if (total)
        LOG("optimizer: %d -> %d IR nodes (%d changes)", b->n, n, total);
    b->n = n;
}

static void lower_function(Buf *b, CC *cc, const Target *t, Func *fn,
                           IR *ir, int nir) {
    emit_prologue(b, t, fn->frame);
    for (int i = 0; i < nir; i++) {
        IR *x = &ir[i];
        switch (x->op) {
        case IR_LABEL:
            buf_printf(b, ".L%d_%lld:\n", fn->id, x->a);
            break;
        case IR_IMM:
            emit_imm(b, t, 0, x->a);
            if (!x->b) emit_push(b, t, 0);
            break;
        case IR_LOAD_FP:
            emit_load_fp(b, t, 0, (int)x->a);
            if (!x->b) emit_push(b, t, 0);
            break;
        case IR_STORE_FP:
            emit_pop(b, t, 0);
            emit_store_fp(b, t, 0, (int)x->a);
            break;
        case IR_LEA_FP:
            emit_addr_fp(b, t, R(t, 0), (int)x->a);
            if (!x->b) emit_push(b, t, 0);
            break;
        case IR_LEA_SYM:
            emit_lea_sym(b, t, 0, x->sym);
            if (!x->b) emit_push(b, t, 0);
            break;
        case IR_LOAD_SYM:
            emit_lea_sym(b, t, 0, x->sym);
            emit_load_ind(b, t, 0);
            if (!x->b) emit_push(b, t, 0);
            break;
        case IR_STORE_SYM:
            emit_pop(b, t, 1);
            emit_lea_sym(b, t, 0, x->sym);
            emit_store_ind(b, t, 1, 0);
            break;
        case IR_LOAD_PTR:
            emit_pop(b, t, 0);
            if (x->a == 1) {
                if (x->c) emit_load_byte_unsigned(b, t, 0);
                else emit_load_byte(b, t, 0);
            } else {
                emit_load_ind(b, t, 0);
            }
            if (!x->b) emit_push(b, t, 0);
            break;
        case IR_STORE_PTR:
            emit_pop(b, t, 1);
            emit_pop(b, t, 0);
            if (x->a == 1) emit_store_byte(b, t, 1, 0);
            else emit_store_ind(b, t, 1, 0);
            if (x->b) emit_push(b, t, 1);
            break;
        case IR_PUSH_AGG:
            emit_push_agg(b, t, (int)x->a);
            break;
        case IR_ADD: case IR_SUB: case IR_MUL: case IR_DIV: case IR_MOD:
        case IR_DIVU: case IR_MODU:
        case IR_AND: case IR_OR: case IR_XOR: case IR_SHL: case IR_SHR:
        case IR_SAR:
            emit_pop(b, t, 1);
            emit_pop(b, t, 0);
            emit_binop(b, t, x->op);
            if (!x->b) emit_push(b, t, 0);
            break;
        case IR_NEG:
            emit_pop(b, t, 0);
            if (t->id == ARCH_X86_64) L(b, "neg rax");
            else if (t->id == ARCH_AARCH64) L(b, "neg x9, x9");
            else if (t->id == ARCH_LOONGARCH64) L(b, "sub.d $t0, zero, $t0");
            else if (t->id == ARCH_LINXISA) L(b, "neg x0, x0");
            else L(b, "sub t0, zero, t0");
            if (!x->b) emit_push(b, t, 0);
            break;
        case IR_NOT:
            emit_pop(b, t, 0);
            if (t->id == ARCH_X86_64) L(b, "not rax");
            else if (t->id == ARCH_AARCH64) {
                L(b, "mov x11, -1");
                L(b, "eor x9, x9, x11");
            } else if (t->id == ARCH_LOONGARCH64) {
                /* xori's immediate is unsigned 12-bit, so ~x = -x-1. */
                L(b, "sub.d $t0, zero, $t0");
                L(b, "addi.d $t0, $t0, -1");
            } else if (t->id == ARCH_LINXISA) {
                L(b, "xori x0, -1, ->x0");
            } else L(b, "xori t0, t0, -1");
            if (!x->b) emit_push(b, t, 0);
            break;
        case IR_CAST:
            emit_pop(b, t, 0);
            emit_cast(b, t, (int)x->a, x->c);
            if (!x->b) emit_push(b, t, 0);
            break;
        case IR_DUP:
            emit_dup(b, t);
            break;
        case IR_CMP:
            emit_pop(b, t, 1);
            emit_pop(b, t, 0);
            emit_cmp(b, t, (int)x->a, x->c);
            if (!x->b) emit_push(b, t, 0);
            break;
        case IR_JMP:
            if (t->id == ARCH_X86_64) L(b, "jmp .L%d_%lld", fn->id, x->a);
            else if (t->id == ARCH_AARCH64) L(b, "b .L%d_%lld", fn->id, x->a);
            else if (t->id == ARCH_LINXISA)
                L(b, "bstart.std direct, .L%d_%lld", fn->id, x->a);
            else if (t->id == ARCH_RISCV64)
                L(b, "j .L%d_%lld", fn->id, x->a);
            else L(b, "b .L%d_%lld", fn->id, x->a);
            break;
        case IR_JZ:
            emit_pop(b, t, 0);
            if (t->id == ARCH_RISCV64) {
                /* RISC-V conditional branches reach only +-4 KiB; use
                 * an inverted short branch over a JAL for large bodies. */
                char skip[64];
                snprintf(skip, sizeof skip, ".Lj%d_%d", fn->id, i);
                L(b, "bne t0, zero, %s", skip);
                L(b, "j .L%d_%lld", fn->id, x->a);
                buf_printf(b, "%s:\n", skip);
            } else {
                char lbl[64];
                snprintf(lbl, sizeof lbl, ".L%d_%lld", fn->id, x->a);
                emit_jz(b, t, lbl, 0);
            }
            break;
        case IR_JNZ:
            emit_pop(b, t, 0);
            if (t->id == ARCH_RISCV64) {
                char skip[64];
                snprintf(skip, sizeof skip, ".Lj%d_%d", fn->id, i);
                L(b, "beq t0, zero, %s", skip);
                L(b, "j .L%d_%lld", fn->id, x->a);
                buf_printf(b, "%s:\n", skip);
            } else {
                char lbl[64];
                snprintf(lbl, sizeof lbl, ".L%d_%lld", fn->id, x->a);
                emit_jz(b, t, lbl, 1);
            }
            break;
        case IR_CALL:
            emit_call(b, t, x->sym, (int)x->a, x->b);
            break;
        case IR_CALLI:
            emit_call_indirect(b, t, (int)x->a, x->d, x->b);
            break;
        case IR_VACALL: {
            int n = (int)x->a;
            int keep = !x->b;
            /* Arguments are already on the evaluation stack.  Pass the
             * address of the last one plus the total count to my_vprintf,
             * then discard the original argument slots. */
            if (t->id == ARCH_X86_64) {
                L(b, "mov rax, rsp");
                L(b, "push rax");
                L(b, "mov rax, %d", n);
                L(b, "push rax");
                L(b, "call %s", x->sym);
                L(b, "add rsp, 16");
                if (n) L(b, "add rsp, %d", n * 8);
                if (keep) L(b, "push rax");
            } else if (t->id == ARCH_AARCH64) {
                L(b, "mov x9, sp");
                L(b, "sub sp, sp, #8");
                L(b, "str x9, [sp, #0]");
                L(b, "mov x9, #%d", n);
                L(b, "sub sp, sp, #8");
                L(b, "str x9, [sp, #0]");
                L(b, "bl %s", x->sym);
                L(b, "add sp, sp, #16");
                if (n) L(b, "add sp, sp, #%d", n * 8);
                if (keep) {
                    L(b, "sub sp, sp, #8");
                    L(b, "str x0, [sp, #0]");
                }
            } else if (t->id == ARCH_LOONGARCH64) {
                L(b, "addi.d $t0, sp, 0");
                L(b, "addi.d sp, sp, -8");
                L(b, "st.d $t0, sp, 0");
                L(b, "li.d $t0, %d", n);
                L(b, "addi.d sp, sp, -8");
                L(b, "st.d $t0, sp, 0");
                L(b, "bl %s", x->sym);
                L(b, "addi.d sp, sp, 16");
                if (n) L(b, "addi.d sp, sp, %d", n * 8);
                if (keep) {
                    L(b, "addi.d sp, sp, -8");
                    L(b, "st.d $a0, sp, 0");
                }
            } else if (t->id == ARCH_LINXISA) {
                L(b, "addi sp, 0, ->x0");
                L(b, "subi sp, 8, ->sp");
                L(b, "sdi.u x0, [sp, 0]");
                L(b, "li x0, %d", n);
                L(b, "subi sp, 8, ->sp");
                L(b, "sdi.u x0, [sp, 0]");
                L(b, "jal ra, %s", x->sym);
                L(b, "addi sp, 16, ->sp");
                if (n) L(b, "addi sp, %d, ->sp", n * 8);
                if (keep) {
                    L(b, "subi sp, 8, ->sp");
                    L(b, "sdi.u a0, [sp, 0]");
                }
            } else { /* RISC-V */
                L(b, "addi t0, sp, 0");
                L(b, "addi sp, sp, -8");
                L(b, "sd t0, 0(sp)");
                L(b, "li t0, %d", n);
                L(b, "addi sp, sp, -8");
                L(b, "sd t0, 0(sp)");
                L(b, "jal ra, %s", x->sym);
                L(b, "addi sp, sp, 16");
                if (n) L(b, "addi sp, sp, %d", n * 8);
                if (keep) {
                    L(b, "addi sp, sp, -8");
                    L(b, "sd a0, 0(sp)");
                }
            }
            break;
        }
        case IR_RET:
            emit_ret(b, t);
            break;
        case IR_POP:
            emit_pop(b, t, 0);
            break;
        default:
            die("bad IR op %d", x->op);
        }
    }
    /* Defensive tail: a function that falls off the end returns 0. */
    emit_imm(b, t, 0, 0);
    emit_push(b, t, 0);
    emit_ret(b, t);
    (void)cc;
}

/* A call emitted into .init/.fini: no arguments, no return value.  The
 * x86 call is padded to 8 bytes with nops so every input .init fragment
 * stays a multiple of 4 bytes and the linker can concatenate fragments
 * without inserting zero-filled gaps. */
static void emit_startup_call(Buf *out, const Target *t, const char *fn) {
    switch (t->id) {
    case ARCH_X86_64:
        L(out, "call %s", fn);
        L(out, "nop");
        L(out, "nop");
        L(out, "nop");
        break;
    case ARCH_AARCH64:
    case ARCH_LOONGARCH64: L(out, "bl %s", fn); break;
    case ARCH_RISCV64:
    case ARCH_LINXISA: L(out, "jal ra, %s", fn); break;
    default: break;
    }
}

int cc_emit_assembly(CC *cc, const Target *t, const char *path) {
    Buf out;
    buf_init(&out);
    buf_printf(&out, "// generated by mycc %s for %s\n", MYTOOL_VERSION, t->name);
    buf_puts(&out, ".text\n");
    char **dtors = NULL;
    int ndtors = 0;
    for (int fi = 0; fi < cc->nfuncs; fi++) {
        Func *fn = cc->funcs[fi];
        int arg_base = (t->id == ARCH_X86_64 || t->id == ARCH_AARCH64) ? 16 : 0;
        int total = fn->has_sret ? 1 : 0;
        for (int i = 0; i < fn->nparams; i++)
            total += value_slots(fn->params[i]->ty);
        /* The C runtime calls main(argc, argv, envp) with three slots. */
        if (!strcmp(fn->name, "main") && !fn->has_sret && total < 3) total = 3;
        if (fn->has_sret) fn->sret_off = arg_base + 8 * (total - 1);
        int before = fn->has_sret ? 1 : 0;
        int fixed_slots = 0;
        for (int i = 0; i < fn->nparams; i++) {
            int s = value_slots(fn->params[i]->ty);
            fn->params[i]->offset = arg_base + 8 * (total - before - s);
            before += s;
            fixed_slots += s;
        }
        fn->arg_base = arg_base;
        fn->fixed_slots = fixed_slots;
        int used = 0;
        for (int i = 0; i < fn->nlocals; i++) {
            if (fn->locals[i]->kind != V_LOCAL) continue;
            int sz = type_obj_size(fn->locals[i]->ty);
            if (sz < 8) sz = 8;
            sz = (int)align_up((uint64_t)sz, 8);
            /* Objects grow downward from the first safe slot; the low
             * address is stored so positive indexing stays in-frame. */
            fn->locals[i]->offset = -t->local_base + 8 - used - sz;
            used += sz;
        }
        fn->frame = (int)align_up((uint64_t)(t->local_base + used), 16);
        if (fn->frame < 16) fn->frame = 16;

        if (!fn->is_static) buf_printf(&out, "\n.global %s\n", fn->name);
        buf_printf(&out, ".type %s, @function\n", fn->name);
        buf_printf(&out, "%s:\n", fn->name);
        IRBuf irb;
        memset(&irb, 0, sizeof irb);
        Loop lp;
        memset(&lp, 0, sizeof lp);
        gen_stmt(cc, fn, fn->body, &irb, &lp);
        int ir_before = irb.n;
        if (cc->opt) ir_optimize(&irb);
        lower_function(&out, cc, t, fn, irb.v, irb.n);
        buf_printf(&out, ".size %s, .-%s\n", fn->name, fn->name);
        if (fn->is_ctor) {
            buf_puts(&out, "\n.section .init\n");
            emit_startup_call(&out, t, fn->name);
            buf_puts(&out, "\n.text\n");
        }
        if (fn->is_dtor) {
            /* glibc runs .fini_array backwards: record and emit later. */
            dtors = (char **)xrealloc(dtors, (size_t)(ndtors + 1) * sizeof *dtors);
            dtors[ndtors++] = fn->name;
        }
        LOG("function %s: frame=%d params=%d locals=%d ir=%d opt=%d", fn->name,
            fn->frame, fn->nparams, fn->nlocals, ir_before, irb.n);
        free(irb.v);
    }
    if (ndtors) {
        buf_puts(&out, "\n.section .fini\n");
        for (int i = ndtors - 1; i >= 0; i--)
            emit_startup_call(&out, t, dtors[i]);
        buf_puts(&out, "\n.text\n");
        free(dtors);
    }
    if (cc->nstrs) {
        buf_puts(&out, "\n.rodata\n");
        for (int i = 0; i < cc->nstrs; i++) {
            StrLit *s = &cc->strs[i];
            buf_printf(&out, "%s:\n", s->label);
            buf_puts(&out, "    .byte ");
            for (size_t j = 0; j < s->len; j++)
                buf_printf(&out, "%u,", (unsigned char)s->data[j]);
            buf_puts(&out, "0\n");
        }
    }
    int any_data = 0, any_bss = 0;
    for (int i = 0; i < cc->nglobals; i++) {
        if (cc->globals[i]->is_extern) continue;
        if (cc->globals[i]->has_init) any_data = 1;
        else any_bss = 1;
    }
    if (any_data) {
        buf_puts(&out, "\n.data\n");
        for (int i = 0; i < cc->nglobals; i++) {
            Var *v = cc->globals[i];
            if (v->is_extern || !v->has_init) continue;
            Type *ty = v->ty;
            int sz = type_obj_size(ty);
            int al = ty ? type_align(ty) : 8;
            if (al < 1) al = 1;
            if (v->is_static) buf_printf(&out, ".align %d\n", al);
            else buf_printf(&out, ".global %s\n.align %d\n", vsym(v), al);
            buf_printf(&out, "%s:\n", vsym(v));
            if (ty && ty->kind == TY_ARRAY) {
                if (v->has_init == 2 && v->init_bytes) {
                    buf_puts(&out, "    .byte ");
                    for (size_t j = 0; j < v->init_bytes_len; j++)
                        buf_printf(&out, "%u%s", (unsigned char)v->init_bytes[j],
                                   j + 1 == v->init_bytes_len ? "\n" : ",");
                    if (v->init_bytes_len == 0) buf_puts(&out, "0\n");
                } else if (v->has_init == 3) {
                    int es = type_obj_size(ty->base);
                    int n = ty->len;
                    for (int k = 0; k < n; k++) {
                        long long val = k < v->ninit ? v->init_vals[k] : 0;
                        if (es == 1) buf_printf(&out, "    .byte %lld\n", val);
                        else buf_printf(&out, "    .quad %lld\n", val);
                    }
                } else {
                    buf_printf(&out, "    .space %d\n", sz);
                }
            } else if (ty && (ty->kind == TY_STRUCT || ty->kind == TY_UNION)) {
                if (v->has_init == 3 && v->ninit > 0) {
                    int cur = 0;
                    int nf = ty->kind == TY_UNION ? 1 : ty->nfields;
                    for (int k = 0; k < nf; k++) {
                        Field *f = &ty->fields[k];
                        int fs = type_obj_size(f->ty);
                        if (f->offset > cur)
                            buf_printf(&out, "    .zero %d\n", f->offset - cur);
                        long long val = k < v->ninit ? v->init_vals[k] : 0;
                        if (fs == 1) buf_printf(&out, "    .byte %lld\n", val);
                        else if (fs <= 8) buf_printf(&out, "    .quad %lld\n", val);
                        else buf_printf(&out, "    .space %d\n", fs);
                        cur = f->offset + fs;
                    }
                    if (cur < sz) buf_printf(&out, "    .zero %d\n", sz - cur);
                } else {
                    buf_printf(&out, "    .space %d\n", sz);
                }
            } else if (v->has_init == 2) {
                buf_printf(&out, "    .quad %s\n", v->init_str);
            } else if (v->has_init == 4) {
                buf_printf(&out, "    .quad %s\n", v->init_sym);
            } else {
                buf_printf(&out, "    .quad %lld\n", v->init_num);
            }
        }
    }
    if (any_bss) {
        buf_puts(&out, "\n.bss\n");
        for (int i = 0; i < cc->nglobals; i++) {
            Var *v = cc->globals[i];
            if (v->is_extern || v->has_init) continue;
            Type *ty = v->ty;
            int sz = type_obj_size(ty);
            int al = ty ? type_align(ty) : 8;
            if (al < 1) al = 1;
            if (!type_is_aggregate(ty) && sz < 8) sz = 8;
            if (v->is_static) buf_printf(&out, ".align %d\n", al);
            else buf_printf(&out, ".global %s\n.align %d\n", vsym(v), al);
            buf_printf(&out, "%s:\n", vsym(v));
            buf_printf(&out, "    .space %d\n", sz);
        }
    }
    int rc = write_file(path, out.data, out.len);
    if (rc == 0)
        LOG("wrote assembly %s for %s (%zu bytes)", path, t->name, out.len);
    else
        fprintf(stderr, "mycc: cannot write %s\n", path);
    buf_free(&out);
    return rc;
}
