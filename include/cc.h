/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * cc.h - interface of the mycc educational C compiler.
 *
 * Language supported (documented in docs/LANGUAGE.md):
 *   int/long (64-bit in this prototype), char, unsigned variants,
 *   pointers, arrays, structs/unions, typedef and enum names, functions,
 *   prototypes, globals, locals, if/else, while, for, switch/goto,
 *   break/continue, return, recursion, string literals, sizeof, casts,
 *   and the usual arithmetic/comparison/logical operators.
 *
 * The preprocessor runs before this compiler; mycc can also read .i files.
 */
#ifndef CC_H
#define CC_H

#include "mytool.h"
#include "target.h"

/* ---------------- tokens ---------------- */
enum {
    TK_EOF = 0,
    TK_IDENT,
    TK_NUM,
    TK_FLOAT,
    TK_STR,
    TK_CHARLIT,
    /* keywords */
    TK_INT,
    TK_CHAR,
    TK_VOID,
    TK_FLOAT_KW,
    TK_DOUBLE,
    TK_CONST,
    TK_LONG,
    TK_SHORT,
    TK_UNSIGNED,
    TK_SIGNED,
    TK_STRUCT,
    TK_UNION,
    TK_ENUM,
    TK_TYPEDEF,
    TK_IF,
    TK_ELSE,
    TK_WHILE,
    TK_FOR,
    TK_DO,
    TK_SWITCH,
    TK_CASE,
    TK_DEFAULT,
    TK_GOTO,
    TK_RETURN,
    TK_BREAK,
    TK_CONTINUE,
    TK_SIZEOF,
    TK_STATIC,
    TK_EXTERN,
    TK_INLINE,
    TK_REGISTER,
    TK_AUTO,
    TK_VOLATILE,
    TK_RESTRICT,
    /* punctuation */
    TK_LP,
    TK_RP,
    TK_LB,
    TK_RB,
    TK_LC,
    TK_RC,
    TK_SEMI,
    TK_COMMA,
    TK_COLON,
    TK_ELLIPSIS,
    TK_DOT,
    TK_ARROW,
    TK_STAR,
    TK_AMP,
    TK_PLUS,
    TK_MINUS,
    TK_SLASH,
    TK_PERCENT,
    TK_ASSIGN,
    TK_PLUS_ASSIGN,
    TK_MINUS_ASSIGN,
    TK_STAR_ASSIGN,
    TK_SLASH_ASSIGN,
    TK_PERCENT_ASSIGN,
    TK_AMP_ASSIGN,
    TK_PIPE_ASSIGN,
    TK_CARET_ASSIGN,
    TK_SHL_ASSIGN,
    TK_SHR_ASSIGN,
    TK_EQ,
    TK_NE,
    TK_LT,
    TK_LE,
    TK_GT,
    TK_GE,
    TK_ANDAND,
    TK_OROR,
    TK_NOT,
    TK_TILDE,
    TK_PIPE,
    TK_CARET,
    TK_SHL,
    TK_SHR,
    TK_QUESTION,
    TK_INC,
    TK_DEC
};

typedef struct {
    int kind;
    long long num;
    char *text; /* identifier, decoded string, or char data */
    int len;    /* string length */
    int line;
} Token;

/* ---------------- types / variables ---------------- */
typedef enum {
    TY_VOID,
    TY_INT,
    TY_CHAR,
    TY_PTR,
    TY_ARRAY,
    TY_STRUCT,
    TY_UNION,
    TY_FUNC,
    TY_DOUBLE
} TypeKind;

typedef struct Type Type;
typedef struct Field {
    char *name;
    Type *ty;
    int offset;
} Field;

struct Type {
    TypeKind kind;
    Type *base;      /* pointer / array element type */
    int size;        /* object size in bytes */
    int align;       /* alignment in bytes */
    int len;         /* array length (0 = unknown / flexible) */
    int is_unsigned; /* integer/char signedness */
    Field *fields;   /* struct/union members */
    int nfields;
    int variadic;    /* TY_FUNC: accepts ... */
    int fixed_params;/* TY_FUNC: number of named parameters */
    char *tag;       /* struct/union/enum tag, or NULL */
};

extern Type ty_void, ty_int, ty_char, ty_uint, ty_uchar, ty_ulong, ty_double;

int type_size(const Type *t);
int type_align(const Type *t);
int type_is_integer(const Type *t);
int type_is_pointer(const Type *t);
int type_is_array(const Type *t);
int type_is_aggregate(const Type *t);
int type_is_scalar(const Type *t);
int type_is_unsigned(const Type *t);
Type *type_ptr(Type *base);
Type *type_func(Type *ret);
Type *type_array(Type *base, int len);
Type *type_struct(int is_union, const char *tag);
void type_add_field(Type *st, const char *name, Type *ty);
void type_layout(Type *st);
Field *type_field(Type *st, const char *name);

typedef enum { V_LOCAL, V_PARAM, V_GLOBAL } VarKind;

typedef struct Var {
    char *name;
    char *link_name; /* symbol name when it differs from the source name */
    Type *ty;
    VarKind kind;
    int offset;     /* frame offset (params positive, locals negative) */
    int scope;      /* block scope id for locals (0 = params/globals) */
    int alive;      /* 1 while the declaring block is still active */
    int is_static;  /* internal linkage (no .global) */
    int is_extern;  /* declaration only, no storage */
    int is_variadic;
    int fixed_params;
    int has_init;   /* 0 none, 1 numeric, 2 string, 3 scalar list */
    long long init_num;
    char *init_str;       /* label of a string initializer (char *) */
    char *init_sym;       /* symbol address initializer (function pointer) */
    char *init_bytes;     /* inline bytes for char[] = "..." */
    size_t init_bytes_len;
    long long *init_vals; /* flat scalar initializer list */
    int ninit;
} Var;

typedef struct Expr Expr;
typedef struct Stmt Stmt;

/* ---------------- expressions ---------------- */
enum {
    EX_NUM,
    EX_STR,
    EX_VAR,
    EX_ASSIGN,
    EX_BIN,
    EX_UN,
    EX_CALL,
    EX_ADDR,
    EX_DEREF,
    EX_SUB,    /* base[index] */
    EX_MEMBER, /* base.name / base->name */
    EX_CAST,
    EX_INC,    /* ++/-- */
    EX_COND,   /* ?: */
    EX_FUNC,   /* function designator (address) */
    EX_COMPLIT,/* compound literal (Type){...} */
    EX_VASTART /* __va_start() intrinsic */
};

struct Expr {
    int kind;
    long long num;
    int op;
    char *name; /* variable/function/label name */
    Expr *a, *b, *c;
    Expr *fn;      /* EX_CALL: indirect callee expression */
    int indirect;  /* EX_CALL through a function pointer */
    int slots;     /* EX_CALL: stack slots to clean */
    int variadic;  /* EX_CALL: callee accepts ... */
    int fixed_params;
    Var *tmp;      /* EX_CALL: hidden callee/buffer local */
    Var *retvar;   /* EX_CALL: aggregate return buffer */
    Expr **args;
    int nargs;
    Type *ty;
    Var *var;
    Field *field;    /* EX_MEMBER */
    int prefix;      /* EX_INC: 1 for ++x, 0 for x++ */
    int is_unsigned; /* comparison/arithmetic signedness */
};

/* ---------------- statements ---------------- */
enum {
    ST_EXPR,
    ST_RETURN,
    ST_IF,
    ST_WHILE,
    ST_FOR,
    ST_DO,
    ST_SWITCH,
    ST_CASE,
    ST_DEFAULT,
    ST_GOTO,
    ST_LABEL,
    ST_COMPOUND,
    ST_DECL,
    ST_BREAK,
    ST_CONTINUE,
    ST_EMPTY
};

struct Stmt {
    int kind;
    Expr *expr;
    Expr *cond;
    Expr *init;
    Expr *update;
    Stmt *initstmt; /* for-loop declaration initializer */
    Stmt *then;
    Stmt *els;
    Stmt *body;
    Stmt **list;
    int n;
    Var *var;
    Expr **inits; /* brace initializer list for ST_DECL */
    int ninit;
    char *name;   /* goto/label name */
    long long val; /* case value */
    int lbl;       /* assigned code label for case/default */
};

/* ---------------- functions ---------------- */
typedef struct Func {
    char *name;
    Type *ret;
    Var **params;
    int nparams;
    Stmt *body;
    Var **locals;
    int nlocals;
    int frame;
    int id;
    int is_ctor;   /* __attribute__((constructor)): call from .init */
    int is_dtor;   /* __attribute__((destructor)):  call from .fini */
    int is_static; /* internal linkage: no .global */
    int has_sret;  /* aggregate return: hidden destination pointer */
    int sret_off;  /* frame offset of the hidden pointer */
    int is_variadic;
    int fixed_params;
    int arg_base;  /* target argument base (16 x86/a64, else 0) */
    int fixed_slots; /* stack slots occupied by named parameters */
    char **label_names;
    int *label_ids;
    int nlabels;
} Func;

typedef struct StrLit {
    char *label;
    char *data;
    size_t len;
} StrLit;

typedef struct {
    char *name;
    Type *ty;
} Typedef;

typedef struct {
    char *name;
    long long val;
} EnumConst;

typedef struct {
    Token *tok;
    int nt, pos;
    char *file;
    int line;

    Var **globals;
    int nglobals;
    Func **funcs;
    int nfuncs;
    Var **protos; /* function signatures: name in Var.name, ty = return type */
    int nprotos;

    Typedef *typedefs;
    int ntypedefs;
    EnumConst *enums;
    int nenums;
    Type **tags;
    int ntags;

    StrLit *strs;
    int nstrs, capstrs;
    int nlabels;
    int nstr;
    int nstatic; /* unique names for static locals */
    int opt; /* 0 = -O0, 1 = peephole optimizer */
    int gen_depth; /* recursion guard while lowering AST to IR */
} CC;

/* lex.c */
Token *lex_file(const char *src, const char *file, int *ntok_out);
const char *token_name(int kind);

/* parse.c */
Func **parse_program(CC *cc, int *nfunc_out);
int cc_parse(CC *cc, const char *src, const char *file);
Type *type_ptr(Type *base);
Var *cc_find_global(CC *cc, const char *name);
Var *cc_find_proto(CC *cc, const char *name);
Var *cc_add_global(CC *cc, const char *name, Type *ty);
char *cc_intern_string(CC *cc, const char *data, size_t len);
Type *cc_find_typedef(CC *cc, const char *name);
Type *cc_find_tag(CC *cc, const char *name);
int cc_find_enum(CC *cc, const char *name, long long *val);

/* emit.c */
int cc_emit_assembly(CC *cc, const Target *t, const char *path);

/* main.c helper */
int cc_compile_file(CC *cc, const char *path);

#endif /* CC_H */
