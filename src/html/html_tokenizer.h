#ifndef NAVINET_HTML_HTML_TOKENIZER_H
#define NAVINET_HTML_HTML_TOKENIZER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define HTML_TOK_MAX_ATTRS 64
#define HTML_TOK_NAME_MAX 48
#define HTML_TOK_TEXT_CHUNK 8192

enum html_tok_type {
    HTML_TOK_EOF = 0,
    HTML_TOK_TEXT,
    HTML_TOK_START,
    HTML_TOK_END,
    HTML_TOK_RAW,
};

struct html_attr {
    char name[HTML_TOK_NAME_MAX];
    const char *value;
};

struct html_token {
    enum html_tok_type type;
    char name[HTML_TOK_NAME_MAX];
    struct html_attr attrs[HTML_TOK_MAX_ATTRS];
    int nattrs;
    bool self_closing;
    const char *text;
    size_t text_len;
};

enum html_raw_mode {
    HTML_RAW_NONE = 0,
    HTML_RAW_SCRIPT,
    HTML_RAW_STYLE,
    HTML_RAW_TITLE,
    HTML_RAW_TEXTAREA,
};

struct html_tokenizer {
    const char *input;
    size_t len;
    size_t pos;
    char *text_buf;
    size_t text_cap;
    char *attr_pool;
    size_t attr_cap;
    size_t attr_used;
    enum html_raw_mode raw_mode;
};

void html_tok_init(struct html_tokenizer *tok, const char *input, size_t len);
void html_tok_free(struct html_tokenizer *tok);
void html_tok_set_raw(struct html_tokenizer *tok, const char *tag);
bool html_tok_next(struct html_tokenizer *tok, struct html_token *out);
const char *html_tok_attr(const struct html_token *tok, const char *name);
bool html_tok_has_attr(const struct html_token *tok, const char *name);
size_t html_utf8_encode(uint32_t cp, char out[4]);
size_t html_decode_entities(const char *in, size_t len, char *out, size_t cap);

#endif
