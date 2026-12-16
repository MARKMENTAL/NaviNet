#include "script/crs_lexer.h"

#include <stdio.h>
#include <string.h>

static bool is_alpha(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static bool is_digit(char c)
{
    return c >= '0' && c <= '9';
}

static bool is_alnum(char c)
{
    return is_alpha(c) || is_digit(c);
}

static void lx_fail(struct crs_lexer *lx, int line, int col, const char *msg)
{
    if (!lx->failed) {
        lx->failed = true;
        snprintf(lx->error, sizeof(lx->error), "%s", msg);
    }
    (void)line;
    (void)col;
}

static char lx_peek(const struct crs_lexer *lx, size_t ahead)
{
    if (lx->pos + ahead >= lx->len) {
        return '\0';
    }
    return lx->src[lx->pos + ahead];
}

static char lx_advance(struct crs_lexer *lx)
{
    if (lx->pos >= lx->len) {
        return '\0';
    }
    char c = lx->src[lx->pos++];
    if (c == '\n') {
        lx->line++;
        lx->col = 1;
    } else {
        lx->col++;
    }
    return c;
}

void crs_lexer_init(struct crs_lexer *lx, const char *src)
{
    memset(lx, 0, sizeof(*lx));
    lx->src = src != NULL ? src : "";
    lx->len = strlen(lx->src);
    lx->line = 1;
    lx->col = 1;
}

static void skip_space_and_comments(struct crs_lexer *lx)
{
    for (;;) {
        char c = lx_peek(lx, 0);
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f') {
            lx_advance(lx);
            continue;
        }
        if (c == '/' && lx_peek(lx, 1) == '/') {
            while (lx_peek(lx, 0) != '\0' && lx_peek(lx, 0) != '\n') {
                lx_advance(lx);
            }
            continue;
        }
        if (c == '/' && lx_peek(lx, 1) == '*') {
            int line = lx->line;
            int col = lx->col;
            lx_advance(lx);
            lx_advance(lx);
            bool closed = false;
            while (lx_peek(lx, 0) != '\0') {
                if (lx_peek(lx, 0) == '*' && lx_peek(lx, 1) == '/') {
                    lx_advance(lx);
                    lx_advance(lx);
                    closed = true;
                    break;
                }
                lx_advance(lx);
            }
            if (!closed) {
                lx_fail(lx, line, col, "unterminated block comment");
                return;
            }
            continue;
        }
        break;
    }
}

static enum crs_token_kind keyword_kind(const char *s, size_t len)
{
    if (len == 3 && memcmp(s, "let", 3) == 0) {
        return CRS_TOK_LET;
    }
    if (len == 3 && memcmp(s, "mut", 3) == 0) {
        return CRS_TOK_MUT;
    }
    if (len == 2 && memcmp(s, "fn", 2) == 0) {
        return CRS_TOK_FN;
    }
    if (len == 6 && memcmp(s, "return", 6) == 0) {
        return CRS_TOK_RETURN;
    }
    if (len == 2 && memcmp(s, "if", 2) == 0) {
        return CRS_TOK_IF;
    }
    if (len == 4 && memcmp(s, "else", 4) == 0) {
        return CRS_TOK_ELSE;
    }
    if (len == 5 && memcmp(s, "while", 5) == 0) {
        return CRS_TOK_WHILE;
    }
    if (len == 5 && memcmp(s, "match", 5) == 0) {
        return CRS_TOK_MATCH;
    }
    if (len == 4 && memcmp(s, "true", 4) == 0) {
        return CRS_TOK_TRUE;
    }
    if (len == 5 && memcmp(s, "false", 5) == 0) {
        return CRS_TOK_FALSE;
    }
    return CRS_TOK_IDENT;
}

static enum crs_token_kind punct_kind(const char *s, size_t len, size_t *used)
{
    *used = 1;
    if (len >= 3 && s[0] == '.' && s[1] == '.' && s[2] == '=') {
        *used = 3;
        return CRS_TOK_DOTDOTEQ;
    }
    if (len >= 2 && s[0] == '.' && s[1] == '.') {
        *used = 2;
        return CRS_TOK_DOTDOT;
    }
    if (len >= 2) {
        if (s[0] == '-' && s[1] == '>') {
            *used = 2;
            return CRS_TOK_ARROW;
        }
        if (s[0] == ':' && s[1] == ':') {
            *used = 2;
            return CRS_TOK_COLONCOLON;
        }
        if (s[0] == '=' && s[1] == '>') {
            *used = 2;
            return CRS_TOK_FATARROW;
        }
        if (s[0] == '=' && s[1] == '=') {
            *used = 2;
            return CRS_TOK_EQ;
        }
        if (s[0] == '!' && s[1] == '=') {
            *used = 2;
            return CRS_TOK_NE;
        }
        if (s[0] == '<' && s[1] == '=') {
            *used = 2;
            return CRS_TOK_LE;
        }
        if (s[0] == '>' && s[1] == '=') {
            *used = 2;
            return CRS_TOK_GE;
        }
        if (s[0] == '&' && s[1] == '&') {
            *used = 2;
            return CRS_TOK_ANDAND;
        }
        if (s[0] == '|' && s[1] == '|') {
            *used = 2;
            return CRS_TOK_OROR;
        }
    }
    switch (s[0]) {
    case '(':
        return CRS_TOK_LPAREN;
    case ')':
        return CRS_TOK_RPAREN;
    case '{':
        return CRS_TOK_LBRACE;
    case '}':
        return CRS_TOK_RBRACE;
    case '[':
        return CRS_TOK_LBRACKET;
    case ']':
        return CRS_TOK_RBRACKET;
    case ';':
        return CRS_TOK_SEMI;
    case ':':
        return CRS_TOK_COLON;
    case ',':
        return CRS_TOK_COMMA;
    case '.':
        return CRS_TOK_DOT;
    case '+':
        return CRS_TOK_PLUS;
    case '-':
        return CRS_TOK_MINUS;
    case '*':
        return CRS_TOK_STAR;
    case '/':
        return CRS_TOK_SLASH;
    case '%':
        return CRS_TOK_PERCENT;
    case '=':
        return CRS_TOK_ASSIGN;
    case '<':
        return CRS_TOK_LT;
    case '>':
        return CRS_TOK_GT;
    case '!':
        return CRS_TOK_BANG;
    case '|':
        return CRS_TOK_PIPE;
    default:
        return CRS_TOK_ERROR;
    }
}

struct crs_token crs_lexer_next(struct crs_lexer *lx)
{
    struct crs_token tok;
    memset(&tok, 0, sizeof(tok));
    skip_space_and_comments(lx);
    if (lx->failed) {
        tok.kind = CRS_TOK_ERROR;
        tok.line = lx->line;
        tok.col = lx->col;
        return tok;
    }
    tok.line = lx->line;
    tok.col = lx->col;
    tok.start = lx->src + lx->pos;
    if (lx->pos >= lx->len) {
        tok.kind = CRS_TOK_EOF;
        return tok;
    }
    char c = lx_peek(lx, 0);

    if (is_alpha(c)) {
        size_t start = lx->pos;
        while (is_alnum(lx_peek(lx, 0))) {
            lx_advance(lx);
        }
        tok.start = lx->src + start;
        tok.len = lx->pos - start;
        tok.kind = keyword_kind(tok.start, tok.len);
        return tok;
    }

    if (is_digit(c)) {
        size_t start = lx->pos;
        while (is_digit(lx_peek(lx, 0))) {
            lx_advance(lx);
        }
        bool is_float = false;
        if (lx_peek(lx, 0) == '.' && is_digit(lx_peek(lx, 1))) {
            is_float = true;
            lx_advance(lx);
            while (is_digit(lx_peek(lx, 0))) {
                lx_advance(lx);
            }
        }
        if (lx_peek(lx, 0) == 'e' || lx_peek(lx, 0) == 'E') {
            is_float = true;
            lx_advance(lx);
            if (lx_peek(lx, 0) == '+' || lx_peek(lx, 0) == '-') {
                lx_advance(lx);
            }
            if (!is_digit(lx_peek(lx, 0))) {
                lx_fail(lx, tok.line, tok.col, "invalid exponent in number");
                tok.kind = CRS_TOK_ERROR;
                return tok;
            }
            while (is_digit(lx_peek(lx, 0))) {
                lx_advance(lx);
            }
        }
        tok.start = lx->src + start;
        tok.len = lx->pos - start;
        tok.kind = is_float ? CRS_TOK_FLOAT : CRS_TOK_INT;
        return tok;
    }

    if (c == '"') {
        int line = lx->line;
        int col = lx->col;
        lx_advance(lx);
        size_t start = lx->pos;
        bool closed = false;
        while (lx_peek(lx, 0) != '\0') {
            char ch = lx_peek(lx, 0);
            if (ch == '\n') {
                break;
            }
            if (ch == '\\') {
                lx_advance(lx);
                if (lx_peek(lx, 0) == '\0') {
                    break;
                }
                lx_advance(lx);
                continue;
            }
            if (ch == '"') {
                lx_advance(lx);
                closed = true;
                break;
            }
            lx_advance(lx);
        }
        if (!closed) {
            lx_fail(lx, line, col, "unterminated string literal");
            tok.kind = CRS_TOK_ERROR;
            return tok;
        }
        tok.kind = CRS_TOK_STRING;
        tok.start = lx->src + start;
        tok.len = lx->pos - 1 - start;
        tok.line = line;
        tok.col = col;
        return tok;
    }

    if (c == '\'') {
        int line = lx->line;
        int col = lx->col;
        lx_advance(lx);
        size_t start = lx->pos;
        bool closed = false;
        while (lx_peek(lx, 0) != '\0') {
            char ch = lx_peek(lx, 0);
            if (ch == '\n') {
                break;
            }
            if (ch == '\\') {
                lx_advance(lx);
                if (lx_peek(lx, 0) == '\0') {
                    break;
                }
                lx_advance(lx);
                continue;
            }
            if (ch == '\'') {
                lx_advance(lx);
                closed = true;
                break;
            }
            lx_advance(lx);
        }
        if (!closed) {
            lx_fail(lx, line, col, "unterminated character literal");
            tok.kind = CRS_TOK_ERROR;
            return tok;
        }
        tok.kind = CRS_TOK_CHAR;
        tok.start = lx->src + start;
        tok.len = lx->pos - 1 - start;
        tok.line = line;
        tok.col = col;
        return tok;
    }

    size_t used = 1;
    enum crs_token_kind pk = punct_kind(lx->src + lx->pos, lx->len - lx->pos, &used);
    if (pk == CRS_TOK_ERROR) {
        char msg[80];
        snprintf(msg, sizeof(msg), "unexpected character '%c'", c >= 32 && c < 127 ? c : '?');
        lx_fail(lx, tok.line, tok.col, msg);
        tok.kind = CRS_TOK_ERROR;
        return tok;
    }
    for (size_t i = 0; i < used; i++) {
        lx_advance(lx);
    }
    tok.kind = pk;
    tok.len = used;
    return tok;
}
