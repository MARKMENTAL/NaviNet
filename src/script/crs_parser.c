#include "script/crs_parser.h"

#include "script/crs_lexer.h"
#include "script/crs_value.h"

#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CRS_MAX_ARGS 16

struct parser {
    struct crs_lexer lx;
    struct crs_token tok;
    struct dmfm_arena *arena;
    struct crs_diag *diag;
    bool failed;
};

static void parser_fail_at(struct parser *p, int line, int col, const char *fmt, ...)
    __attribute__((format(printf, 4, 5)));

static void parser_fail_at(struct parser *p, int line, int col, const char *fmt, ...)
{
    if (p->failed) {
        return;
    }
    p->failed = true;
    if (p->diag != NULL) {
        p->diag->line = line;
        p->diag->col = col;
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(p->diag->message, sizeof(p->diag->message), fmt, ap);
        va_end(ap);
    }
}

static void parser_advance(struct parser *p)
{
    p->tok = crs_lexer_next(&p->lx);
    if (p->tok.kind == CRS_TOK_ERROR && !p->failed) {
        const char *msg = p->lx.error[0] != '\0' ? p->lx.error : "lexical error";
        parser_fail_at(p, p->tok.line, p->tok.col, "%s", msg);
    }
}

static void *ast_alloc(struct parser *p, size_t size)
{
    void *mem = dmfm_arena_calloc(p->arena, 1, size);
    if (mem == NULL) {
        parser_fail_at(p, p->tok.line, p->tok.col, "out of memory");
    }
    return mem;
}

static char *ast_strdup_len(struct parser *p, const char *s, size_t len)
{
    char *copy = crs_arena_strdup_len(p->arena, s, len);
    if (copy == NULL) {
        parser_fail_at(p, p->tok.line, p->tok.col, "out of memory");
    }
    return copy;
}

static bool token_is(const struct parser *p, enum crs_token_kind kind)
{
    return p->tok.kind == kind;
}

static void parser_expect(struct parser *p, enum crs_token_kind kind, const char *what)
{
    if (p->failed) {
        return;
    }
    if (p->tok.kind != kind) {
        parser_fail_at(p, p->tok.line, p->tok.col, "expected %s", what);
        return;
    }
    parser_advance(p);
}

static const struct crs_type *parse_type(struct parser *p)
{
    if (p->failed) {
        return crs_type_of(CRS_TYPE_ERROR);
    }
    if (p->tok.kind == CRS_TOK_LPAREN) {
        parser_advance(p);
        parser_expect(p, CRS_TOK_RPAREN, "')' in unit type");
        return crs_type_of(CRS_TYPE_UNIT);
    }
    if (p->tok.kind == CRS_TOK_FN) {
        parser_advance(p);
        parser_expect(p, CRS_TOK_LPAREN, "'(' in function type");
        const struct crs_type *params[CRS_MAX_FN_PARAMS];
        int nparams = 0;
        if (!token_is(p, CRS_TOK_RPAREN)) {
            while (!p->failed) {
                if (nparams >= CRS_MAX_FN_PARAMS) {
                    parser_fail_at(p, p->tok.line, p->tok.col, "too many function type parameters");
                    return crs_type_of(CRS_TYPE_ERROR);
                }
                params[nparams] = parse_type(p);
                if (p->failed) {
                    return crs_type_of(CRS_TYPE_ERROR);
                }
                nparams++;
                if (token_is(p, CRS_TOK_COMMA)) {
                    parser_advance(p);
                    continue;
                }
                break;
            }
        }
        parser_expect(p, CRS_TOK_RPAREN, "')' in function type");
        const struct crs_type *ret = crs_type_of(CRS_TYPE_UNIT);
        if (token_is(p, CRS_TOK_ARROW)) {
            parser_advance(p);
            ret = parse_type(p);
        }
        return crs_type_fn(p->arena, params, nparams, ret);
    }
    if (p->tok.kind != CRS_TOK_IDENT) {
        parser_fail_at(p, p->tok.line, p->tok.col, "expected type name");
        return crs_type_of(CRS_TYPE_ERROR);
    }
    const char *s = p->tok.start;
    size_t len = p->tok.len;
    enum crs_type_kind type = CRS_TYPE_ERROR;
    if (len == 4 && memcmp(s, "bool", 4) == 0) {
        type = CRS_TYPE_BOOL;
    } else if (len == 3 && memcmp(s, "i32", 3) == 0) {
        type = CRS_TYPE_I32;
    } else if (len == 3 && memcmp(s, "f64", 3) == 0) {
        type = CRS_TYPE_F64;
    } else if (len == 6 && memcmp(s, "String", 6) == 0) {
        type = CRS_TYPE_STRING;
    } else if (len == 4 && memcmp(s, "char", 4) == 0) {
        type = CRS_TYPE_CHAR;
    } else if (len == 7 && memcmp(s, "Element", 7) == 0) {
        type = CRS_TYPE_ELEMENT;
    } else {
        char name[40];
        size_t n = len < sizeof(name) - 1 ? len : sizeof(name) - 1;
        memcpy(name, s, n);
        name[n] = '\0';
        parser_fail_at(p, p->tok.line, p->tok.col, "unknown type '%s'", name);
        return crs_type_of(CRS_TYPE_ERROR);
    }
    parser_advance(p);
    return crs_type_of(type);
}

static char *decode_string(struct parser *p, const struct crs_token *tok, size_t *out_len)
{
    char *buf = dmfm_arena_alloc(p->arena, tok->len + 1);
    if (buf == NULL) {
        parser_fail_at(p, tok->line, tok->col, "out of memory");
        return NULL;
    }
    size_t n = 0;
    for (size_t i = 0; i < tok->len; i++) {
        char c = tok->start[i];
        if (c == '\\' && i + 1 < tok->len) {
            i++;
            char e = tok->start[i];
            switch (e) {
            case 'n':
                buf[n++] = '\n';
                break;
            case 'r':
                buf[n++] = '\r';
                break;
            case 't':
                buf[n++] = '\t';
                break;
            case '0':
                buf[n++] = '\0';
                break;
            case '\\':
                buf[n++] = '\\';
                break;
            case '"':
                buf[n++] = '"';
                break;
            case '\'':
                buf[n++] = '\'';
                break;
            default:
                parser_fail_at(p, tok->line, tok->col, "unknown escape sequence '\\%c'", e);
                return NULL;
            }
        } else {
            buf[n++] = c;
        }
    }
    buf[n] = '\0';
    if (out_len != NULL) {
        *out_len = n;
    }
    return buf;
}

static int decode_utf8_one(const char *s, size_t len, uint32_t *out)
{
    if (len == 0) {
        return -1;
    }
    unsigned char c0 = (unsigned char)s[0];
    if (c0 < 0x80) {
        *out = c0;
        return 1;
    }
    int extra = 0;
    uint32_t cp = 0;
    if ((c0 & 0xE0) == 0xC0) {
        extra = 1;
        cp = c0 & 0x1F;
    } else if ((c0 & 0xF0) == 0xE0) {
        extra = 2;
        cp = c0 & 0x0F;
    } else if ((c0 & 0xF8) == 0xF0) {
        extra = 3;
        cp = c0 & 0x07;
    } else {
        return -1;
    }
    if ((size_t)extra + 1 > len) {
        return -1;
    }
    for (int i = 1; i <= extra; i++) {
        unsigned char ci = (unsigned char)s[i];
        if ((ci & 0xC0) != 0x80) {
            return -1;
        }
        cp = (cp << 6) | (ci & 0x3F);
    }
    if ((extra == 1 && cp < 0x80) || (extra == 2 && cp < 0x800) ||
        (extra == 3 && cp < 0x10000) || cp > 0x10FFFF ||
        (cp >= 0xD800 && cp <= 0xDFFF)) {
        return -1;
    }
    *out = cp;
    return extra + 1;
}

static uint32_t decode_char(struct parser *p, const struct crs_token *tok)
{
    if (tok->len == 0) {
        parser_fail_at(p, tok->line, tok->col, "empty character literal");
        return 0;
    }
    if (tok->start[0] == '\\') {
        if (tok->len != 2) {
            parser_fail_at(p, tok->line, tok->col, "invalid character escape");
            return 0;
        }
        switch (tok->start[1]) {
        case 'n':
            return '\n';
        case 'r':
            return '\r';
        case 't':
            return '\t';
        case '0':
            return 0;
        case '\\':
            return '\\';
        case '\'':
            return '\'';
        case '"':
            return '"';
        default:
            parser_fail_at(p, tok->line, tok->col, "unknown character escape");
            return 0;
        }
    }
    uint32_t cp = 0;
    int used = decode_utf8_one(tok->start, tok->len, &cp);
    if (used <= 0 || (size_t)used != tok->len) {
        parser_fail_at(p, tok->line, tok->col, "character literal must contain one character");
        return 0;
    }
    return cp;
}

static int parse_int_token(struct parser *p, const struct crs_token *tok)
{
    if (tok->len >= 32) {
        parser_fail_at(p, tok->line, tok->col, "integer literal is too long");
        return 0;
    }
    char buf[32];
    memcpy(buf, tok->start, tok->len);
    buf[tok->len] = '\0';
    errno = 0;
    char *end = NULL;
    long long v = strtoll(buf, &end, 10);
    if (errno != 0 || end == buf || *end != '\0' || v < 0 || v > INT32_MAX) {
        parser_fail_at(p, tok->line, tok->col, "integer literal out of i32 range");
        return 0;
    }
    return (int)v;
}

static double parse_float_token(struct parser *p, const struct crs_token *tok)
{
    if (tok->len >= 63) {
        parser_fail_at(p, tok->line, tok->col, "float literal is too long");
        return 0.0;
    }
    char buf[64];
    memcpy(buf, tok->start, tok->len);
    buf[tok->len] = '\0';
    errno = 0;
    char *end = NULL;
    double v = strtod(buf, &end);
    if (errno != 0 || end == buf || *end != '\0') {
        parser_fail_at(p, tok->line, tok->col, "invalid float literal");
        return 0.0;
    }
    return v;
}

static struct crs_expr *parse_expr(struct parser *p, int min_prec);
static struct crs_block *parse_block(struct parser *p);
static struct crs_stmt *parse_statement(struct parser *p);
static struct crs_expr *parse_closure(struct parser *p);

static void append_expr(struct parser *p, struct crs_expr_list **head,
                        struct crs_expr_list **tail, struct crs_expr *expr)
{
    struct crs_expr_list *node = ast_alloc(p, sizeof(*node));
    if (node == NULL) {
        return;
    }
    node->expr = expr;
    node->next = NULL;
    if (*tail != NULL) {
        (*tail)->next = node;
    } else {
        *head = node;
    }
    *tail = node;
}

static void append_stmt(struct parser *p, struct crs_stmt_list **head,
                        struct crs_stmt_list **tail, struct crs_stmt *stmt)
{
    struct crs_stmt_list *node = ast_alloc(p, sizeof(*node));
    if (node == NULL) {
        return;
    }
    node->stmt = stmt;
    node->next = NULL;
    if (*tail != NULL) {
        (*tail)->next = node;
    } else {
        *head = node;
    }
    *tail = node;
}

static void parse_args(struct parser *p, struct crs_expr_list **out_args, int *out_nargs)
{
    *out_args = NULL;
    *out_nargs = 0;
    struct crs_expr_list *tail = NULL;
    parser_expect(p, CRS_TOK_LPAREN, "'('");
    if (token_is(p, CRS_TOK_RPAREN)) {
        parser_advance(p);
        return;
    }
    while (!p->failed) {
        if (*out_nargs >= CRS_MAX_ARGS) {
            parser_fail_at(p, p->tok.line, p->tok.col, "too many arguments");
            return;
        }
        struct crs_expr *arg = parse_expr(p, 0);
        if (p->failed) {
            return;
        }
        append_expr(p, out_args, &tail, arg);
        (*out_nargs)++;
        if (token_is(p, CRS_TOK_COMMA)) {
            parser_advance(p);
            continue;
        }
        break;
    }
    parser_expect(p, CRS_TOK_RPAREN, "')'");
}

static struct crs_expr *parse_primary(struct parser *p)
{
    if (p->failed) {
        return NULL;
    }
    int line = p->tok.line;
    int col = p->tok.col;
    switch (p->tok.kind) {
    case CRS_TOK_INT: {
        struct crs_expr *e = ast_alloc(p, sizeof(*e));
        if (e == NULL) {
            return NULL;
        }
        int v = parse_int_token(p, &p->tok);
        parser_advance(p);
        if (p->failed) {
            return NULL;
        }
        e->kind = CRS_EXPR_INT;
        e->line = line;
        e->col = col;
        e->as.int_value = v;
        return e;
    }
    case CRS_TOK_FLOAT: {
        struct crs_expr *e = ast_alloc(p, sizeof(*e));
        if (e == NULL) {
            return NULL;
        }
        double v = parse_float_token(p, &p->tok);
        parser_advance(p);
        if (p->failed) {
            return NULL;
        }
        e->kind = CRS_EXPR_FLOAT;
        e->line = line;
        e->col = col;
        e->as.float_value = v;
        return e;
    }
    case CRS_TOK_STRING: {
        size_t len = 0;
        char *s = decode_string(p, &p->tok, &len);
        (void)len;
        parser_advance(p);
        if (p->failed) {
            return NULL;
        }
        struct crs_expr *e = ast_alloc(p, sizeof(*e));
        if (e == NULL) {
            return NULL;
        }
        e->kind = CRS_EXPR_STRING;
        e->line = line;
        e->col = col;
        e->as.string_value = s;
        return e;
    }
    case CRS_TOK_CHAR: {
        uint32_t cp = decode_char(p, &p->tok);
        parser_advance(p);
        if (p->failed) {
            return NULL;
        }
        struct crs_expr *e = ast_alloc(p, sizeof(*e));
        if (e == NULL) {
            return NULL;
        }
        e->kind = CRS_EXPR_CHAR;
        e->line = line;
        e->col = col;
        e->as.char_value = cp;
        return e;
    }
    case CRS_TOK_TRUE:
    case CRS_TOK_FALSE: {
        bool b = p->tok.kind == CRS_TOK_TRUE;
        parser_advance(p);
        struct crs_expr *e = ast_alloc(p, sizeof(*e));
        if (e == NULL) {
            return NULL;
        }
        e->kind = CRS_EXPR_BOOL;
        e->line = line;
        e->col = col;
        e->as.bool_value = b;
        return e;
    }
    case CRS_TOK_LPAREN: {
        parser_advance(p);
        if (token_is(p, CRS_TOK_RPAREN)) {
            parser_advance(p);
            struct crs_expr *e = ast_alloc(p, sizeof(*e));
            if (e == NULL) {
                return NULL;
            }
            e->kind = CRS_EXPR_UNIT;
            e->line = line;
            e->col = col;
            return e;
        }
        struct crs_expr *e = parse_expr(p, 0);
        parser_expect(p, CRS_TOK_RPAREN, "')'");
        return e;
    }
    case CRS_TOK_IDENT: {
        char *name = ast_strdup_len(p, p->tok.start, p->tok.len);
        parser_advance(p);
        if (p->failed) {
            return NULL;
        }
        struct crs_expr *e = ast_alloc(p, sizeof(*e));
        if (e == NULL) {
            return NULL;
        }
        e->kind = CRS_EXPR_IDENT;
        e->line = line;
        e->col = col;
        e->as.ident.name = name;
        e->as.ident.slot = -1;
        e->as.ident.is_mutable = false;
        e->as.ident.is_function_ref = false;
        e->as.ident.function_index = -1;
        e->as.ident.intrinsic = 0;
        return e;
    }
    case CRS_TOK_PIPE:
    case CRS_TOK_OROR:
        return parse_closure(p);
    default:
        parser_fail_at(p, line, col, "expected expression");
        return NULL;
    }
}

static struct crs_expr *parse_closure(struct parser *p)
{
    if (p->failed) {
        return NULL;
    }
    int line = p->tok.line;
    int col = p->tok.col;
    struct crs_param *params_head = NULL;
    struct crs_param *params_tail = NULL;
    int nparams = 0;
    if (token_is(p, CRS_TOK_OROR)) {
        parser_advance(p);
    } else {
        parser_expect(p, CRS_TOK_PIPE, "'|'");
        if (!token_is(p, CRS_TOK_PIPE)) {
            while (!p->failed) {
                if (nparams >= CRS_MAX_FN_PARAMS) {
                    parser_fail_at(p, p->tok.line, p->tok.col, "too many closure parameters");
                    return NULL;
                }
                if (!token_is(p, CRS_TOK_IDENT)) {
                    parser_fail_at(p, p->tok.line, p->tok.col, "expected closure parameter name");
                    return NULL;
                }
                struct crs_param *param = ast_alloc(p, sizeof(*param));
                if (param == NULL) {
                    return NULL;
                }
                param->line = p->tok.line;
                param->col = p->tok.col;
                param->name = ast_strdup_len(p, p->tok.start, p->tok.len);
                param->type = NULL;
                param->has_type = false;
                parser_advance(p);
                if (token_is(p, CRS_TOK_COLON)) {
                    parser_advance(p);
                    param->type = parse_type(p);
                    param->has_type = true;
                    if (p->failed) {
                        return NULL;
                    }
                }
                if (params_tail != NULL) {
                    params_tail->next = param;
                } else {
                    params_head = param;
                }
                params_tail = param;
                nparams++;
                if (token_is(p, CRS_TOK_COMMA)) {
                    parser_advance(p);
                    continue;
                }
                break;
            }
        }
        parser_expect(p, CRS_TOK_PIPE, "'|'");
        if (p->failed) {
            return NULL;
        }
    }
    struct crs_block *body = ast_alloc(p, sizeof(*body));
    if (body == NULL) {
        return NULL;
    }
    if (token_is(p, CRS_TOK_LBRACE)) {
        struct crs_block *parsed = parse_block(p);
        if (parsed == NULL || p->failed) {
            return NULL;
        }
        *body = *parsed;
    } else {
        body->tail = parse_expr(p, 0);
        if (p->failed) {
            return NULL;
        }
    }
    struct crs_expr *e = ast_alloc(p, sizeof(*e));
    if (e == NULL) {
        return NULL;
    }
    e->kind = CRS_EXPR_CLOSURE;
    e->line = line;
    e->col = col;
    e->as.closure.params = params_head;
    e->as.closure.nparams = nparams;
    e->as.closure.body = body;
    e->as.closure.function_index = -1;
    return e;
}

static struct crs_expr *parse_postfix(struct parser *p)
{
    struct crs_expr *e = parse_primary(p);
    while (!p->failed) {
        if (token_is(p, CRS_TOK_LPAREN)) {
            int line = p->tok.line;
            int col = p->tok.col;
            struct crs_expr_list *args = NULL;
            int nargs = 0;
            parse_args(p, &args, &nargs);
            if (p->failed) {
                return NULL;
            }
            struct crs_expr *call = ast_alloc(p, sizeof(*call));
            if (call == NULL) {
                return NULL;
            }
            call->kind = CRS_EXPR_CALL;
            call->line = line;
            call->col = col;
            call->as.call.callee = e;
            call->as.call.args = args;
            call->as.call.nargs = nargs;
            e = call;
            continue;
        }
        if (token_is(p, CRS_TOK_DOT)) {
            int line = p->tok.line;
            int col = p->tok.col;
            parser_advance(p);
            if (!token_is(p, CRS_TOK_IDENT)) {
                parser_fail_at(p, p->tok.line, p->tok.col, "expected method name after '.'");
                return NULL;
            }
            char *name = ast_strdup_len(p, p->tok.start, p->tok.len);
            parser_advance(p);
            struct crs_expr_list *args = NULL;
            int nargs = 0;
            parse_args(p, &args, &nargs);
            if (p->failed) {
                return NULL;
            }
            struct crs_expr *m = ast_alloc(p, sizeof(*m));
            if (m == NULL) {
                return NULL;
            }
            m->kind = CRS_EXPR_METHOD;
            m->line = line;
            m->col = col;
            m->as.method.receiver = e;
            m->as.method.name = name;
            m->as.method.args = args;
            m->as.method.nargs = nargs;
            m->as.method.host_method = -1;
            m->as.method.document_receiver = false;
            e = m;
            continue;
        }
        break;
    }
    return e;
}

static struct crs_expr *parse_unary(struct parser *p)
{
    if (p->failed) {
        return NULL;
    }
    if (p->tok.kind == CRS_TOK_MINUS || p->tok.kind == CRS_TOK_BANG) {
        enum crs_unop op = p->tok.kind == CRS_TOK_MINUS ? CRS_UNOP_NEG : CRS_UNOP_NOT;
        int line = p->tok.line;
        int col = p->tok.col;
        parser_advance(p);
        struct crs_expr *operand = parse_unary(p);
        if (p->failed) {
            return NULL;
        }
        struct crs_expr *e = ast_alloc(p, sizeof(*e));
        if (e == NULL) {
            return NULL;
        }
        e->kind = CRS_EXPR_UNARY;
        e->line = line;
        e->col = col;
        e->as.unary.op = op;
        e->as.unary.operand = operand;
        return e;
    }
    return parse_postfix(p);
}

static int binary_precedence(enum crs_token_kind kind)
{
    switch (kind) {
    case CRS_TOK_OROR:
        return 1;
    case CRS_TOK_ANDAND:
        return 2;
    case CRS_TOK_EQ:
    case CRS_TOK_NE:
        return 3;
    case CRS_TOK_LT:
    case CRS_TOK_LE:
    case CRS_TOK_GT:
    case CRS_TOK_GE:
        return 4;
    case CRS_TOK_PLUS:
    case CRS_TOK_MINUS:
        return 5;
    case CRS_TOK_STAR:
    case CRS_TOK_SLASH:
    case CRS_TOK_PERCENT:
        return 6;
    default:
        return -1;
    }
}

static enum crs_binop token_to_binop(enum crs_token_kind kind)
{
    switch (kind) {
    case CRS_TOK_EQ:
        return CRS_BINOP_EQ;
    case CRS_TOK_NE:
        return CRS_BINOP_NE;
    case CRS_TOK_LT:
        return CRS_BINOP_LT;
    case CRS_TOK_LE:
        return CRS_BINOP_LE;
    case CRS_TOK_GT:
        return CRS_BINOP_GT;
    case CRS_TOK_GE:
        return CRS_BINOP_GE;
    case CRS_TOK_ANDAND:
        return CRS_BINOP_AND;
    case CRS_TOK_OROR:
        return CRS_BINOP_OR;
    case CRS_TOK_PLUS:
        return CRS_BINOP_ADD;
    case CRS_TOK_MINUS:
        return CRS_BINOP_SUB;
    case CRS_TOK_STAR:
        return CRS_BINOP_MUL;
    case CRS_TOK_SLASH:
        return CRS_BINOP_DIV;
    case CRS_TOK_PERCENT:
        return CRS_BINOP_MOD;
    default:
        return CRS_BINOP_ADD;
    }
}

static struct crs_expr *parse_expr(struct parser *p, int min_prec)
{
    struct crs_expr *left = parse_unary(p);
    if (p->failed) {
        return NULL;
    }
    for (;;) {
        int prec = binary_precedence(p->tok.kind);
        if (prec < min_prec) {
            break;
        }
        enum crs_token_kind tk = p->tok.kind;
        int line = p->tok.line;
        int col = p->tok.col;
        parser_advance(p);
        struct crs_expr *right = parse_expr(p, prec + 1);
        if (p->failed) {
            return NULL;
        }
        struct crs_expr *b = ast_alloc(p, sizeof(*b));
        if (b == NULL) {
            return NULL;
        }
        b->kind = CRS_EXPR_BINARY;
        b->line = line;
        b->col = col;
        b->as.binary.op = token_to_binop(tk);
        b->as.binary.left = left;
        b->as.binary.right = right;
        left = b;
    }
    return left;
}

static struct crs_block *parse_block(struct parser *p)
{
    struct crs_block *block = ast_alloc(p, sizeof(*block));
    if (block == NULL) {
        return NULL;
    }
    parser_expect(p, CRS_TOK_LBRACE, "'{'");
    struct crs_stmt_list *tail = NULL;
    while (!p->failed && !token_is(p, CRS_TOK_RBRACE) && !token_is(p, CRS_TOK_EOF)) {
        if (token_is(p, CRS_TOK_LET) || token_is(p, CRS_TOK_MUT) ||
            token_is(p, CRS_TOK_RETURN) || token_is(p, CRS_TOK_IF) ||
            token_is(p, CRS_TOK_WHILE)) {
            struct crs_stmt *stmt = parse_statement(p);
            if (p->failed) {
                return NULL;
            }
            append_stmt(p, &block->stmts, &tail, stmt);
            continue;
        }
        int line = p->tok.line;
        int col = p->tok.col;
        struct crs_expr *expr = parse_expr(p, 0);
        if (p->failed) {
            return NULL;
        }
        if (token_is(p, CRS_TOK_ASSIGN)) {
            if (expr->kind != CRS_EXPR_IDENT) {
                parser_fail_at(p, line, col, "assignment target must be a variable");
                return NULL;
            }
            parser_advance(p);
            struct crs_expr *value = parse_expr(p, 0);
            if (p->failed) {
                return NULL;
            }
            parser_expect(p, CRS_TOK_SEMI, "';'");
            if (p->failed) {
                return NULL;
            }
            struct crs_stmt *stmt = ast_alloc(p, sizeof(*stmt));
            if (stmt == NULL) {
                return NULL;
            }
            stmt->kind = CRS_STMT_ASSIGN;
            stmt->line = line;
            stmt->col = col;
            stmt->as.assign.name = expr->as.ident.name;
            stmt->as.assign.value = value;
            stmt->as.assign.slot = -1;
            stmt->as.assign.type = crs_type_of(CRS_TYPE_ERROR);
            append_stmt(p, &block->stmts, &tail, stmt);
        } else if (token_is(p, CRS_TOK_SEMI)) {
            parser_advance(p);
            struct crs_stmt *stmt = ast_alloc(p, sizeof(*stmt));
            if (stmt == NULL) {
                return NULL;
            }
            stmt->kind = CRS_STMT_EXPR;
            stmt->line = line;
            stmt->col = col;
            stmt->as.expr.expr = expr;
            append_stmt(p, &block->stmts, &tail, stmt);
        } else if (token_is(p, CRS_TOK_RBRACE)) {
            block->tail = expr;
            break;
        } else {
            parser_fail_at(p, p->tok.line, p->tok.col, "expected ';' or '}'");
            return NULL;
        }
    }
    if (p->failed) {
        return NULL;
    }
    parser_expect(p, CRS_TOK_RBRACE, "'}'");
    return block;
}

static struct crs_stmt *parse_if_statement(struct parser *p)
{
    int line = p->tok.line;
    int col = p->tok.col;
    parser_advance(p); /* if */
    struct crs_expr *cond = parse_expr(p, 0);
    if (p->failed) {
        return NULL;
    }
    struct crs_block *then_block = parse_block(p);
    if (p->failed) {
        return NULL;
    }
    struct crs_block *else_block = NULL;
    if (token_is(p, CRS_TOK_ELSE)) {
        parser_advance(p);
        if (token_is(p, CRS_TOK_IF)) {
            else_block = ast_alloc(p, sizeof(*else_block));
            if (else_block == NULL) {
                return NULL;
            }
            struct crs_stmt *nested = parse_if_statement(p);
            if (p->failed) {
                return NULL;
            }
            struct crs_stmt_list *node = ast_alloc(p, sizeof(*node));
            if (node == NULL) {
                return NULL;
            }
            node->stmt = nested;
            else_block->stmts = node;
        } else {
            else_block = parse_block(p);
            if (p->failed) {
                return NULL;
            }
        }
    }
    struct crs_stmt *stmt = ast_alloc(p, sizeof(*stmt));
    if (stmt == NULL) {
        return NULL;
    }
    stmt->kind = CRS_STMT_IF;
    stmt->line = line;
    stmt->col = col;
    stmt->as.ifs.cond = cond;
    stmt->as.ifs.then_block = then_block;
    stmt->as.ifs.else_block = else_block;
    return stmt;
}

static struct crs_stmt *parse_statement(struct parser *p)
{
    int line = p->tok.line;
    int col = p->tok.col;
    if (token_is(p, CRS_TOK_LET) || token_is(p, CRS_TOK_MUT)) {
        bool is_mut = token_is(p, CRS_TOK_MUT);
        parser_advance(p);
        if (!token_is(p, CRS_TOK_IDENT)) {
            parser_fail_at(p, p->tok.line, p->tok.col, "expected variable name");
            return NULL;
        }
        char *name = ast_strdup_len(p, p->tok.start, p->tok.len);
        parser_advance(p);
        bool has_type = false;
        const struct crs_type *decl_type = crs_type_of(CRS_TYPE_ERROR);
        if (token_is(p, CRS_TOK_COLON)) {
            parser_advance(p);
            has_type = true;
            decl_type = parse_type(p);
        }
        parser_expect(p, CRS_TOK_ASSIGN, "'='");
        struct crs_expr *init = parse_expr(p, 0);
        if (p->failed) {
            return NULL;
        }
        parser_expect(p, CRS_TOK_SEMI, "';'");
        if (p->failed) {
            return NULL;
        }
        struct crs_stmt *stmt = ast_alloc(p, sizeof(*stmt));
        if (stmt == NULL) {
            return NULL;
        }
        stmt->kind = CRS_STMT_LET;
        stmt->line = line;
        stmt->col = col;
        stmt->as.let.name = name;
        stmt->as.let.is_mut = is_mut;
        stmt->as.let.has_type = has_type;
        stmt->as.let.decl_type = decl_type;
        stmt->as.let.type = decl_type;
        stmt->as.let.slot = -1;
        stmt->as.let.init = init;
        return stmt;
    }
    if (token_is(p, CRS_TOK_RETURN)) {
        parser_advance(p);
        struct crs_expr *value = NULL;
        if (!token_is(p, CRS_TOK_SEMI)) {
            value = parse_expr(p, 0);
            if (p->failed) {
                return NULL;
            }
        }
        parser_expect(p, CRS_TOK_SEMI, "';'");
        if (p->failed) {
            return NULL;
        }
        struct crs_stmt *stmt = ast_alloc(p, sizeof(*stmt));
        if (stmt == NULL) {
            return NULL;
        }
        stmt->kind = CRS_STMT_RETURN;
        stmt->line = line;
        stmt->col = col;
        stmt->as.ret.value = value;
        return stmt;
    }
    if (token_is(p, CRS_TOK_IF)) {
        return parse_if_statement(p);
    }
    if (token_is(p, CRS_TOK_WHILE)) {
        parser_advance(p);
        struct crs_expr *cond = parse_expr(p, 0);
        if (p->failed) {
            return NULL;
        }
        struct crs_block *body = parse_block(p);
        if (p->failed) {
            return NULL;
        }
        struct crs_stmt *stmt = ast_alloc(p, sizeof(*stmt));
        if (stmt == NULL) {
            return NULL;
        }
        stmt->kind = CRS_STMT_WHILE;
        stmt->line = line;
        stmt->col = col;
        stmt->as.whiles.cond = cond;
        stmt->as.whiles.body = body;
        return stmt;
    }
    /* Expression or assignment statement (top level). */
    struct crs_expr *expr = parse_expr(p, 0);
    if (p->failed) {
        return NULL;
    }
    if (token_is(p, CRS_TOK_ASSIGN)) {
        if (expr->kind != CRS_EXPR_IDENT) {
            parser_fail_at(p, line, col, "assignment target must be a variable");
            return NULL;
        }
        parser_advance(p);
        struct crs_expr *value = parse_expr(p, 0);
        if (p->failed) {
            return NULL;
        }
        parser_expect(p, CRS_TOK_SEMI, "';'");
        if (p->failed) {
            return NULL;
        }
        struct crs_stmt *stmt = ast_alloc(p, sizeof(*stmt));
        if (stmt == NULL) {
            return NULL;
        }
        stmt->kind = CRS_STMT_ASSIGN;
        stmt->line = line;
        stmt->col = col;
        stmt->as.assign.name = expr->as.ident.name;
        stmt->as.assign.value = value;
        stmt->as.assign.slot = -1;
        stmt->as.assign.type = crs_type_of(CRS_TYPE_ERROR);
        return stmt;
    }
    parser_expect(p, CRS_TOK_SEMI, "';'");
    if (p->failed) {
        return NULL;
    }
    struct crs_stmt *stmt = ast_alloc(p, sizeof(*stmt));
    if (stmt == NULL) {
        return NULL;
    }
    stmt->kind = CRS_STMT_EXPR;
    stmt->line = line;
    stmt->col = col;
    stmt->as.expr.expr = expr;
    return stmt;
}

static struct crs_fn *parse_function(struct parser *p)
{
    int line = p->tok.line;
    int col = p->tok.col;
    parser_advance(p); /* fn */
    if (!token_is(p, CRS_TOK_IDENT)) {
        parser_fail_at(p, p->tok.line, p->tok.col, "expected function name");
        return NULL;
    }
    char *name = ast_strdup_len(p, p->tok.start, p->tok.len);
    parser_advance(p);
    parser_expect(p, CRS_TOK_LPAREN, "'('");
    struct crs_param *params_head = NULL;
    struct crs_param *params_tail = NULL;
    int nparams = 0;
    if (!token_is(p, CRS_TOK_RPAREN)) {
        while (!p->failed) {
            if (nparams >= CRS_MAX_ARGS) {
                parser_fail_at(p, p->tok.line, p->tok.col, "too many parameters");
                return NULL;
            }
            if (!token_is(p, CRS_TOK_IDENT)) {
                parser_fail_at(p, p->tok.line, p->tok.col, "expected parameter name");
                return NULL;
            }
            struct crs_param *param = ast_alloc(p, sizeof(*param));
            if (param == NULL) {
                return NULL;
            }
            param->line = p->tok.line;
            param->col = p->tok.col;
            param->name = ast_strdup_len(p, p->tok.start, p->tok.len);
            param->slot = nparams;
            param->type = NULL;
            param->has_type = false;
            parser_advance(p);
            parser_expect(p, CRS_TOK_COLON, "':'");
            param->type = parse_type(p);
            param->has_type = true;
            if (p->failed) {
                return NULL;
            }
            if (params_tail != NULL) {
                params_tail->next = param;
            } else {
                params_head = param;
            }
            params_tail = param;
            nparams++;
            if (token_is(p, CRS_TOK_COMMA)) {
                parser_advance(p);
                continue;
            }
            break;
        }
    }
    parser_expect(p, CRS_TOK_RPAREN, "')'");
    bool has_return_type = false;
    const struct crs_type *return_type = crs_type_of(CRS_TYPE_UNIT);
    if (token_is(p, CRS_TOK_ARROW)) {
        parser_advance(p);
        has_return_type = true;
        return_type = parse_type(p);
    }
    if (p->failed) {
        return NULL;
    }
    struct crs_fn *fn = ast_alloc(p, sizeof(*fn));
    if (fn == NULL) {
        return NULL;
    }
    fn->name = name;
    fn->params = params_head;
    fn->nparams = nparams;
    fn->has_return_type = has_return_type;
    fn->return_type = return_type;
    fn->line = line;
    fn->col = col;
    fn->index = -1;
    struct crs_block *body = parse_block(p);
    if (p->failed) {
        return NULL;
    }
    fn->body = *body;
    return fn;
}

int crs_parse(const char *source, struct dmfm_arena *arena, struct crs_ast **out,
              struct crs_diag *diag)
{
    if (out == NULL || arena == NULL) {
        return -1;
    }
    *out = NULL;
    if (diag != NULL) {
        dmfm_memset(diag, 0, sizeof(*diag));
    }
    struct parser p;
    dmfm_memset(&p, 0, sizeof(p));
    crs_lexer_init(&p.lx, source != NULL ? source : "");
    p.arena = arena;
    p.diag = diag;
    parser_advance(&p);
    struct crs_ast *ast = ast_alloc(&p, sizeof(*ast));
    if (ast == NULL) {
        return -1;
    }
    struct crs_fn *fn_tail = NULL;
    struct crs_stmt_list *main_tail = NULL;
    while (!p.failed && !token_is(&p, CRS_TOK_EOF)) {
        if (token_is(&p, CRS_TOK_FN)) {
            struct crs_fn *fn = parse_function(&p);
            if (p.failed) {
                break;
            }
            fn->index = ast->nfunctions;
            if (fn_tail != NULL) {
                fn_tail->next = fn;
            } else {
                ast->functions = fn;
            }
            fn_tail = fn;
            ast->nfunctions++;
        } else {
            struct crs_stmt *stmt = parse_statement(&p);
            if (p.failed) {
                break;
            }
            append_stmt(&p, &ast->main_block.stmts, &main_tail, stmt);
        }
    }
    if (p.failed) {
        return -1;
    }
    *out = ast;
    return 0;
}
