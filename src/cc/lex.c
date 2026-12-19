/* SPDX-License-Identifier: BSD-3-Clause */
/* lex.c - hand written lexer for the mycc C subset. */
#include "cc.h"

typedef struct {
    const char *s;
    size_t i;
    int line;
} Lex;

static int peekc(Lex *l) { return (unsigned char)l->s[l->i]; }
static int getc_(Lex *l) {
    int c = (unsigned char)l->s[l->i];
    if (c) l->i++;
    if (c == '\n') l->line++;
    return c;
}

static Token *push(Token **arr, int *n, int *cap, int kind, int line) {
    if (*n == *cap) {
        *cap = *cap ? *cap * 2 : 64;
        *arr = (Token *)xrealloc(*arr, (size_t)*cap * sizeof **arr);
    }
    Token *t = &(*arr)[(*n)++];
    memset(t, 0, sizeof *t);
    t->kind = kind;
    t->line = line;
    return t;
}

static int kw(const char *s) {
    if (!strcmp(s, "int")) return TK_INT;
    if (!strcmp(s, "char")) return TK_CHAR;
    if (!strcmp(s, "float")) return TK_FLOAT_KW;
    if (!strcmp(s, "double")) return TK_DOUBLE;
    if (!strcmp(s, "void")) return TK_VOID;
    if (!strcmp(s, "const")) return TK_CONST;
    if (!strcmp(s, "static")) return TK_STATIC;
    if (!strcmp(s, "extern")) return TK_EXTERN;
    if (!strcmp(s, "inline") || !strcmp(s, "__inline") ||
        !strcmp(s, "__inline__")) return TK_INLINE;
    if (!strcmp(s, "register")) return TK_REGISTER;
    if (!strcmp(s, "auto")) return TK_AUTO;
    if (!strcmp(s, "volatile")) return TK_VOLATILE;
    if (!strcmp(s, "restrict") || !strcmp(s, "__restrict") ||
        !strcmp(s, "__restrict__")) return TK_RESTRICT;
    if (!strcmp(s, "long")) return TK_LONG;
    if (!strcmp(s, "short")) return TK_SHORT;
    if (!strcmp(s, "unsigned")) return TK_UNSIGNED;
    if (!strcmp(s, "signed")) return TK_SIGNED;
    if (!strcmp(s, "struct")) return TK_STRUCT;
    if (!strcmp(s, "union")) return TK_UNION;
    if (!strcmp(s, "enum")) return TK_ENUM;
    if (!strcmp(s, "typedef")) return TK_TYPEDEF;
    if (!strcmp(s, "if")) return TK_IF;
    if (!strcmp(s, "else")) return TK_ELSE;
    if (!strcmp(s, "while")) return TK_WHILE;
    if (!strcmp(s, "for")) return TK_FOR;
    if (!strcmp(s, "do")) return TK_DO;
    if (!strcmp(s, "switch")) return TK_SWITCH;
    if (!strcmp(s, "case")) return TK_CASE;
    if (!strcmp(s, "default")) return TK_DEFAULT;
    if (!strcmp(s, "goto")) return TK_GOTO;
    if (!strcmp(s, "return")) return TK_RETURN;
    if (!strcmp(s, "break")) return TK_BREAK;
    if (!strcmp(s, "continue")) return TK_CONTINUE;
    if (!strcmp(s, "sizeof")) return TK_SIZEOF;
    return TK_IDENT;
}

static void escape(Lex *l, Buf *b) {
    int c = getc_(l);
    switch (c) {
    case 'n': buf_putc(b, '\n'); break;
    case 't': buf_putc(b, '\t'); break;
    case 'r': buf_putc(b, '\r'); break;
    case 'a': buf_putc(b, '\a'); break;
    case 'b': buf_putc(b, '\b'); break;
    case 'f': buf_putc(b, '\f'); break;
    case 'v': buf_putc(b, '\v'); break;
    case 'e': buf_putc(b, 27); break; /* GNU ESC */
    case '\\': buf_putc(b, '\\'); break;
    case '"': buf_putc(b, '"'); break;
    case '\'': buf_putc(b, '\''); break;
    case '0': case '1': case '2': case '3':
    case '4': case '5': case '6': case '7': {
        unsigned v = (unsigned)(c - '0');
        int n = 1;
        while (n < 3 && peekc(l) >= '0' && peekc(l) <= '7') {
            v = v * 8 + (unsigned)(getc_(l) - '0');
            n++;
        }
        buf_putc(b, (int)v);
        break;
    }
    case 'x': {
        unsigned v = 0;
        int n = 0;
        while (n < 2) {
            int d = peekc(l);
            int val;
            if (d >= '0' && d <= '9') val = d - '0';
            else if (d >= 'a' && d <= 'f') val = d - 'a' + 10;
            else if (d >= 'A' && d <= 'F') val = d - 'A' + 10;
            else break;
            v = v * 16 + (unsigned)val;
            getc_(l);
            n++;
        }
        buf_putc(b, (int)v);
        break;
    }
    default: buf_putc(b, c); break;
    }
}

Token *lex_file(const char *src, const char *file, int *ntok_out) {
    (void)file;
    Lex l = {src, 0, 1};
    Token *arr = NULL;
    int n = 0, cap = 0;
    for (;;) {
        int c = peekc(&l);
        if (!c) {
            push(&arr, &n, &cap, TK_EOF, l.line);
            break;
        }
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') { getc_(&l); continue; }
        if (c == '/' && l.s[l.i + 1] == '/') {
            while (peekc(&l) && getc_(&l) != '\n') {}
            continue;
        }
        if (c == '/' && l.s[l.i + 1] == '*') {
            getc_(&l);
            getc_(&l);
            while (peekc(&l) && !(peekc(&l) == '*' && l.s[l.i + 1] == '/'))
                getc_(&l);
            if (peekc(&l)) { getc_(&l); getc_(&l); }
            continue;
        }
        if (c == '#') { /* preprocessor line: ignored, logged */
            Buf b;
            buf_init(&b);
            while (peekc(&l) && peekc(&l) != '\n') buf_putc(&b, getc_(&l));
            LOG("ignored preprocessor line %d: %s", l.line, (char *)b.data);
            buf_free(&b);
            continue;
        }
        int line = l.line;
        if (c == '"' || c == '\'') {
            int q = getc_(&l);
            Buf b;
            buf_init(&b);
            while (peekc(&l) && peekc(&l) != q) {
                if (peekc(&l) == '\\') { getc_(&l); escape(&l, &b); }
                else buf_putc(&b, getc_(&l));
            }
            if (peekc(&l) == q) getc_(&l);
            if (q == '"') {
                Token *t = push(&arr, &n, &cap, TK_STR, line);
                t->text = (char *)b.data;
                t->len = (int)b.len;
                if (!t->text) t->text = (char *)xcalloc(1, 1);
            } else {
                Token *t = push(&arr, &n, &cap, TK_CHARLIT, line);
                t->num = b.len ? (unsigned char)b.data[0] : 0;
                buf_free(&b);
            }
            continue;
        }
        if ((c >= '0' && c <= '9')) {
            size_t start = l.i;
            unsigned long long v = 0;
            if (c == '0' && (l.s[l.i + 1] == 'x' || l.s[l.i + 1] == 'X')) {
                getc_(&l); getc_(&l);
                while (1) {
                    int d = peekc(&l);
                    int x;
                    if (d >= '0' && d <= '9') x = d - '0';
                    else if (d >= 'a' && d <= 'f') x = d - 'a' + 10;
                    else if (d >= 'A' && d <= 'F') x = d - 'A' + 10;
                    else break;
                    v = v * 16 + x;
                    getc_(&l);
                }
            } else if (c == '0' && peekc(&l) >= '0' && peekc(&l) <= '7') {
                while (peekc(&l) >= '0' && peekc(&l) <= '7')
                    v = v * 8 + (getc_(&l) - '0');
            } else {
                while (peekc(&l) >= '0' && peekc(&l) <= '9')
                    v = v * 10 + (getc_(&l) - '0');
            }
            if (c != '0' || (l.s[start + 1] != 'x' && l.s[start + 1] != 'X')) {
                int is_float = (peekc(&l) == '.');
                size_t q = l.i;
                if (is_float) {
                    getc_(&l);
                    while (peekc(&l) >= '0' && peekc(&l) <= '9') getc_(&l);
                }
                if (peekc(&l) == 'e' || peekc(&l) == 'E') {
                    is_float = 1;
                    getc_(&l);
                    if (peekc(&l) == '+' || peekc(&l) == '-') getc_(&l);
                    while (peekc(&l) >= '0' && peekc(&l) <= '9') getc_(&l);
                }
                if (is_float) {
                    char tmp[128];
                    size_t flen = l.i - start;
                    if (flen >= sizeof tmp) flen = sizeof tmp - 1;
                    memcpy(tmp, l.s + start, flen);
                    tmp[flen] = 0;
                    double dv = strtod(tmp, NULL);
                    uint64_t bits = 0;
                    memcpy(&bits, &dv, 8);
                    Token *ft = push(&arr, &n, &cap, TK_FLOAT, line);
                    ft->num = (long long)bits;
                    (void)q;
                    continue;
                }
            }
            while (peekc(&l) == 'u' || peekc(&l) == 'U' || peekc(&l) == 'l' ||
                   peekc(&l) == 'L')
                getc_(&l);
            (void)start;
            Token *t = push(&arr, &n, &cap, TK_NUM, line);
            t->num = (long long)v;
            continue;
        }
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_') {
            Buf b;
            buf_init(&b);
            while (1) {
                int d = peekc(&l);
                if ((d >= 'a' && d <= 'z') || (d >= 'A' && d <= 'Z') ||
                    (d >= '0' && d <= '9') || d == '_')
                    buf_putc(&b, getc_(&l));
                else break;
            }
            buf_putc(&b, 0);
            int k = kw((char *)b.data);
            Token *t = push(&arr, &n, &cap, k, line);
            t->text = (char *)b.data;
            continue;
        }
        getc_(&l);
        switch (c) {
        case '(': push(&arr, &n, &cap, TK_LP, line); break;
        case ')': push(&arr, &n, &cap, TK_RP, line); break;
        case '[': push(&arr, &n, &cap, TK_LB, line); break;
        case ']': push(&arr, &n, &cap, TK_RB, line); break;
        case '{': push(&arr, &n, &cap, TK_LC, line); break;
        case '}': push(&arr, &n, &cap, TK_RC, line); break;
        case ';': push(&arr, &n, &cap, TK_SEMI, line); break;
        case ',': push(&arr, &n, &cap, TK_COMMA, line); break;
        case '?': push(&arr, &n, &cap, TK_QUESTION, line); break;
        case '+':
            if (peekc(&l) == '+') { getc_(&l); push(&arr, &n, &cap, TK_INC, line); }
            else if (peekc(&l) == '=') { getc_(&l); push(&arr, &n, &cap, TK_PLUS_ASSIGN, line); }
            else push(&arr, &n, &cap, TK_PLUS, line);
            break;
        case '-':
            if (peekc(&l) == '>') { getc_(&l); push(&arr, &n, &cap, TK_ARROW, line); }
            else if (peekc(&l) == '-') { getc_(&l); push(&arr, &n, &cap, TK_DEC, line); }
            else if (peekc(&l) == '=') { getc_(&l); push(&arr, &n, &cap, TK_MINUS_ASSIGN, line); }
            else push(&arr, &n, &cap, TK_MINUS, line);
            break;
        case '.':
            if (peekc(&l) == '.' && l.s[l.i + 1] == '.') {
                getc_(&l);
                getc_(&l);
                push(&arr, &n, &cap, TK_ELLIPSIS, line);
            } else {
                push(&arr, &n, &cap, TK_DOT, line);
            }
            break;
        case ':': push(&arr, &n, &cap, TK_COLON, line); break;
        case '~': push(&arr, &n, &cap, TK_TILDE, line); break;
        case '*':
            if (peekc(&l) == '=') { getc_(&l); push(&arr, &n, &cap, TK_STAR_ASSIGN, line); }
            else push(&arr, &n, &cap, TK_STAR, line);
            break;
        case '/':
            if (peekc(&l) == '=') { getc_(&l); push(&arr, &n, &cap, TK_SLASH_ASSIGN, line); }
            else push(&arr, &n, &cap, TK_SLASH, line);
            break;
        case '%':
            if (peekc(&l) == '=') { getc_(&l); push(&arr, &n, &cap, TK_PERCENT_ASSIGN, line); }
            else push(&arr, &n, &cap, TK_PERCENT, line);
            break;
        case '&':
            if (peekc(&l) == '&') { getc_(&l); push(&arr, &n, &cap, TK_ANDAND, line); }
            else if (peekc(&l) == '=') { getc_(&l); push(&arr, &n, &cap, TK_AMP_ASSIGN, line); }
            else push(&arr, &n, &cap, TK_AMP, line);
            break;
        case '|':
            if (peekc(&l) == '|') { getc_(&l); push(&arr, &n, &cap, TK_OROR, line); }
            else if (peekc(&l) == '=') { getc_(&l); push(&arr, &n, &cap, TK_PIPE_ASSIGN, line); }
            else push(&arr, &n, &cap, TK_PIPE, line);
            break;
        case '^':
            if (peekc(&l) == '=') { getc_(&l); push(&arr, &n, &cap, TK_CARET_ASSIGN, line); }
            else push(&arr, &n, &cap, TK_CARET, line);
            break;
        case '!':
            if (peekc(&l) == '=') { getc_(&l); push(&arr, &n, &cap, TK_NE, line); }
            else push(&arr, &n, &cap, TK_NOT, line);
            break;
        case '=':
            if (peekc(&l) == '=') { getc_(&l); push(&arr, &n, &cap, TK_EQ, line); }
            else push(&arr, &n, &cap, TK_ASSIGN, line);
            break;
        case '<':
            if (peekc(&l) == '=') { getc_(&l); push(&arr, &n, &cap, TK_LE, line); }
            else if (peekc(&l) == '<') {
                getc_(&l);
                if (peekc(&l) == '=') { getc_(&l); push(&arr, &n, &cap, TK_SHL_ASSIGN, line); }
                else push(&arr, &n, &cap, TK_SHL, line);
            } else push(&arr, &n, &cap, TK_LT, line);
            break;
        case '>':
            if (peekc(&l) == '=') { getc_(&l); push(&arr, &n, &cap, TK_GE, line); }
            else if (peekc(&l) == '>') {
                getc_(&l);
                if (peekc(&l) == '=') { getc_(&l); push(&arr, &n, &cap, TK_SHR_ASSIGN, line); }
                else push(&arr, &n, &cap, TK_SHR, line);
            } else push(&arr, &n, &cap, TK_GT, line);
            break;
        default:
            fprintf(stderr, "lex: unexpected character '%c' on line %d\n", c, line);
            break;
        }
    }
    *ntok_out = n;
    return arr;
}

const char *token_name(int kind) {
    switch (kind) {
    case TK_EOF: return "end of file";
    case TK_IDENT: return "identifier";
    case TK_NUM: return "number";
    case TK_FLOAT: return "float literal";
    case TK_FLOAT_KW: return "float";
    case TK_DOUBLE: return "double";
    case TK_STR: return "string";
    case TK_CHARLIT: return "char literal";
    case TK_INT: return "int";
    case TK_CHAR: return "char";
    case TK_VOID: return "void";
    case TK_CONST: return "const";
    case TK_LONG: return "long";
    case TK_SHORT: return "short";
    case TK_UNSIGNED: return "unsigned";
    case TK_SIGNED: return "signed";
    case TK_STRUCT: return "struct";
    case TK_UNION: return "union";
    case TK_ENUM: return "enum";
    case TK_TYPEDEF: return "typedef";
    case TK_IF: return "if";
    case TK_ELSE: return "else";
    case TK_WHILE: return "while";
    case TK_FOR: return "for";
    case TK_DO: return "do";
    case TK_SWITCH: return "switch";
    case TK_CASE: return "case";
    case TK_DEFAULT: return "default";
    case TK_GOTO: return "goto";
    case TK_RETURN: return "return";
    case TK_BREAK: return "break";
    case TK_CONTINUE: return "continue";
    case TK_SIZEOF: return "sizeof";
    case TK_STATIC: return "static";
    case TK_EXTERN: return "extern";
    case TK_INLINE: return "inline";
    case TK_REGISTER: return "register";
    case TK_AUTO: return "auto";
    case TK_VOLATILE: return "volatile";
    case TK_RESTRICT: return "restrict";
    case TK_LP: return "(";
    case TK_RP: return ")";
    case TK_LB: return "[";
    case TK_RB: return "]";
    case TK_LC: return "{";
    case TK_RC: return "}";
    case TK_SEMI: return ";";
    case TK_COMMA: return ",";
    case TK_COLON: return ":";
    case TK_ELLIPSIS: return "...";
    case TK_DOT: return ".";
    case TK_ARROW: return "->";
    case TK_STAR: return "*";
    case TK_AMP: return "&";
    case TK_PLUS: return "+";
    case TK_MINUS: return "-";
    case TK_SLASH: return "/";
    case TK_PERCENT: return "%";
    case TK_ASSIGN: return "=";
    case TK_PLUS_ASSIGN: return "+=";
    case TK_MINUS_ASSIGN: return "-=";
    case TK_STAR_ASSIGN: return "*=";
    case TK_SLASH_ASSIGN: return "/=";
    case TK_PERCENT_ASSIGN: return "%=";
    case TK_AMP_ASSIGN: return "&=";
    case TK_PIPE_ASSIGN: return "|=";
    case TK_CARET_ASSIGN: return "^=";
    case TK_SHL_ASSIGN: return "<<=";
    case TK_SHR_ASSIGN: return ">>=";
    case TK_EQ: return "==";
    case TK_NE: return "!=";
    case TK_LT: return "<";
    case TK_LE: return "<=";
    case TK_GT: return ">";
    case TK_GE: return ">=";
    case TK_ANDAND: return "&&";
    case TK_OROR: return "||";
    case TK_NOT: return "!";
    case TK_TILDE: return "~";
    case TK_PIPE: return "|";
    case TK_CARET: return "^";
    case TK_SHL: return "<<";
    case TK_SHR: return ">>";
    case TK_QUESTION: return "?";
    case TK_INC: return "++";
    case TK_DEC: return "--";
    default: return "?";
    }
}
