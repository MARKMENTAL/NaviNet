#ifndef NAVINET_SCRIPT_CRS_LEXER_H
#define NAVINET_SCRIPT_CRS_LEXER_H

#include <stdbool.h>
#include <stddef.h>

enum crs_token_kind {
    CRS_TOK_EOF = 0,
    CRS_TOK_ERROR,
    CRS_TOK_IDENT,
    CRS_TOK_INT,
    CRS_TOK_FLOAT,
    CRS_TOK_STRING,
    CRS_TOK_CHAR,
    CRS_TOK_LET,
    CRS_TOK_MUT,
    CRS_TOK_FN,
    CRS_TOK_RETURN,
    CRS_TOK_IF,
    CRS_TOK_ELSE,
    CRS_TOK_WHILE,
    CRS_TOK_MATCH,
    CRS_TOK_TRUE,
    CRS_TOK_FALSE,
    CRS_TOK_LPAREN,
    CRS_TOK_RPAREN,
    CRS_TOK_LBRACE,
    CRS_TOK_RBRACE,
    CRS_TOK_LBRACKET,
    CRS_TOK_RBRACKET,
    CRS_TOK_SEMI,
    CRS_TOK_COLON,
    CRS_TOK_COLONCOLON,
    CRS_TOK_COMMA,
    CRS_TOK_DOT,
    CRS_TOK_DOTDOT,
    CRS_TOK_DOTDOTEQ,
    CRS_TOK_PLUS,
    CRS_TOK_MINUS,
    CRS_TOK_STAR,
    CRS_TOK_SLASH,
    CRS_TOK_PERCENT,
    CRS_TOK_ASSIGN,
    CRS_TOK_ARROW,
    CRS_TOK_FATARROW,
    CRS_TOK_EQ,
    CRS_TOK_NE,
    CRS_TOK_LT,
    CRS_TOK_LE,
    CRS_TOK_GT,
    CRS_TOK_GE,
    CRS_TOK_ANDAND,
    CRS_TOK_OROR,
    CRS_TOK_PIPE,
    CRS_TOK_BANG,
};

struct crs_token {
    enum crs_token_kind kind;
    const char *start;
    size_t len;
    int line;
    int col;
};

struct crs_lexer {
    const char *src;
    size_t len;
    size_t pos;
    int line;
    int col;
    char error[160];
    bool failed;
};

void crs_lexer_init(struct crs_lexer *lx, const char *src);
struct crs_token crs_lexer_next(struct crs_lexer *lx);

#endif
