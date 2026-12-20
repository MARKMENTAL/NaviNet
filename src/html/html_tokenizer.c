#include "html/html_tokenizer.h"

#include "html/html_entities.h"
#include "platform/dmfm.h"

#include <ctype.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>

static bool html_space(unsigned char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

size_t html_utf8_encode(uint32_t cp, char out[4])
{
    if (cp <= 0x7Fu) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp <= 0x7FFu) {
        out[0] = (char)(0xC0u | (cp >> 6));
        out[1] = (char)(0x80u | (cp & 0x3Fu));
        return 2;
    }
    if (cp <= 0xFFFFu) {
        out[0] = (char)(0xE0u | (cp >> 12));
        out[1] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        out[2] = (char)(0x80u | (cp & 0x3Fu));
        return 3;
    }
    if (cp <= 0x10FFFFu) {
        out[0] = (char)(0xF0u | (cp >> 18));
        out[1] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
        out[2] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        out[3] = (char)(0x80u | (cp & 0x3Fu));
        return 4;
    }
    out[0] = (char)0xEF;
    out[1] = (char)0xBF;
    out[2] = (char)0xBD;
    return 3;
}

static uint32_t html_numeric_entity(uint32_t cp)
{
    /* HTML numeric references in the C1 range map to Windows-1252. */
    static const uint16_t win1252[32] = {
        0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
        0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
        0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
        0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178,
    };
    if (cp == 0 || cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu)) {
        return 0xFFFDu;
    }
    if (cp >= 0x80u && cp <= 0x9Fu) {
        return win1252[cp - 0x80u];
    }
    return cp;
}

/* Returns input bytes consumed. If out_len is zero, the ampersand is a
 * literal that should be kept as text/attribute data. */
static size_t scan_entity(const char *s, size_t len, size_t pos,
                          char out[32], size_t *out_len)
{
    *out_len = 0;
    if (pos >= len || s[pos] != '&') {
        return 0;
    }
    size_t p = pos + 1u;
    if (p >= len) {
        return 1;
    }
    if (s[p] == '#') {
        p++;
        bool hex = false;
        if (p < len && (s[p] == 'x' || s[p] == 'X')) {
            hex = true;
            p++;
        }
        size_t digits = p;
        uint32_t value = 0;
        unsigned count = 0;
        while (p < len && count < 8) {
            unsigned d;
            unsigned char c = (unsigned char)s[p];
            if (c >= '0' && c <= '9') {
                d = (unsigned)(c - '0');
            } else if (hex && c >= 'a' && c <= 'f') {
                d = (unsigned)(c - 'a' + 10);
            } else if (hex && c >= 'A' && c <= 'F') {
                d = (unsigned)(c - 'A' + 10);
            } else {
                break;
            }
            value = value * (hex ? 16u : 10u) + d;
            if (value > 0x10FFFFu) {
                value = 0x110000u;
            }
            p++;
            count++;
        }
        if (p == digits || count == 0) {
            return 1;
        }
        if (p < len && s[p] == ';') {
            p++;
        }
        *out_len = html_utf8_encode(html_numeric_entity(value), out);
        return p - pos;
    }
    size_t name_start = p;
    while (p < len && p - name_start < 40u &&
           (isalnum((unsigned char)s[p]) != 0)) {
        p++;
    }
    size_t name_len = p - name_start;
    if (name_len == 0) {
        return 1;
    }
    bool semi = p < len && s[p] == ';';
    const char *utf8 = NULL;
    size_t utf8_len = 0;
    if (!html_entity_lookup(s + name_start, name_len, semi, &utf8, &utf8_len)) {
        return 1;
    }
    if (utf8_len > 30u) {
        utf8_len = 30u;
    }
    dmfm_memcpy(out, utf8, utf8_len);
    *out_len = utf8_len;
    return (p - pos) + (semi ? 1u : 0u);
}

size_t html_decode_entities(const char *in, size_t len, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return 0;
    }
    size_t used = 0;
    size_t i = 0;
    while (i < len && used + 1u < cap) {
        if (in[i] == '&') {
            char ent[32];
            size_t ent_len = 0;
            size_t consumed = scan_entity(in, len, i, ent, &ent_len);
            if (consumed > 1u && ent_len > 0) {
                if (used + ent_len >= cap) {
                    break;
                }
                dmfm_memcpy(out + used, ent, ent_len);
                used += ent_len;
                i += consumed;
                continue;
            }
            if (consumed == 0) {
                consumed = 1;
            }
            if (used + consumed >= cap) {
                break;
            }
            dmfm_memcpy(out + used, in + i, consumed);
            used += consumed;
            i += consumed;
            continue;
        }
        if (used + 1u >= cap) {
            break;
        }
        out[used++] = in[i++];
    }
    out[used] = '\0';
    return used;
}

void html_tok_init(struct html_tokenizer *tok, const char *input, size_t len)
{
    dmfm_memset(tok, 0, sizeof(*tok));
    tok->input = input != NULL ? input : "";
    tok->len = input != NULL ? len : 0;
    tok->text_cap = HTML_TOK_TEXT_CHUNK;
    tok->text_buf = dmfm_malloc(tok->text_cap);
    if (tok->text_buf == NULL) {
        tok->text_cap = 0;
    }
    tok->attr_cap = 4096;
    tok->attr_pool = dmfm_malloc(tok->attr_cap);
    if (tok->attr_pool == NULL) {
        tok->attr_cap = 0;
    }
    tok->raw_mode = HTML_RAW_NONE;
}

void html_tok_free(struct html_tokenizer *tok)
{
    if (tok == NULL) {
        return;
    }
    DMFM_FREE(tok->text_buf);
    DMFM_FREE(tok->attr_pool);
    dmfm_memset(tok, 0, sizeof(*tok));
}

void html_tok_set_raw(struct html_tokenizer *tok, const char *tag)
{
    if (tok == NULL || tag == NULL) {
        return;
    }
    if (strcasecmp(tag, "script") == 0) {
        tok->raw_mode = HTML_RAW_SCRIPT;
    } else if (strcasecmp(tag, "style") == 0) {
        tok->raw_mode = HTML_RAW_STYLE;
    } else if (strcasecmp(tag, "title") == 0) {
        tok->raw_mode = HTML_RAW_TITLE;
    } else if (strcasecmp(tag, "textarea") == 0) {
        tok->raw_mode = HTML_RAW_TEXTAREA;
    } else {
        tok->raw_mode = HTML_RAW_NONE;
    }
}

const char *html_tok_attr(const struct html_token *tok, const char *name)
{
    if (tok == NULL || name == NULL) {
        return NULL;
    }
    for (int i = 0; i < tok->nattrs; i++) {
        if (strcmp(tok->attrs[i].name, name) == 0) {
            return tok->attrs[i].value;
        }
    }
    return NULL;
}

bool html_tok_has_attr(const struct html_token *tok, const char *name)
{
    return html_tok_attr(tok, name) != NULL;
}

static bool raw_close_at(const char *input, size_t len, size_t pos, const char *tag)
{
    if (pos + 2u > len || input[pos] != '<' || input[pos + 1u] != '/') {
        return false;
    }
    size_t tlen = strlen(tag);
    if (pos + 2u + tlen > len) {
        return false;
    }
    for (size_t i = 0; i < tlen; i++) {
        unsigned char a = (unsigned char)input[pos + 2u + i];
        unsigned char b = (unsigned char)tag[i];
        if (tolower(a) != tolower(b)) {
            return false;
        }
    }
    if (pos + 2u + tlen >= len) {
        return true;
    }
    unsigned char next = (unsigned char)input[pos + 2u + tlen];
    return html_space(next) || next == '>' || next == '/';
}

static const char *raw_tag_name(enum html_raw_mode mode)
{
    switch (mode) {
    case HTML_RAW_SCRIPT:
        return "script";
    case HTML_RAW_STYLE:
        return "style";
    case HTML_RAW_TITLE:
        return "title";
    case HTML_RAW_TEXTAREA:
        return "textarea";
    default:
        return "";
    }
}

static void append_lower_name(char *dst, size_t cap, const char *src, size_t len)
{
    size_t n = 0;
    for (size_t i = 0; i < len && n + 1u < cap; i++) {
        dst[n++] = (char)tolower((unsigned char)src[i]);
    }
    dst[n] = '\0';
}

static bool attr_name_exists(const struct html_token *out, const char *name)
{
    for (int i = 0; i < out->nattrs; i++) {
        if (strcmp(out->attrs[i].name, name) == 0) {
            return true;
        }
    }
    return false;
}

static bool attr_pool_ensure(struct html_tokenizer *tok, size_t extra)
{
    if (tok->attr_pool == NULL) {
        return false;
    }
    if (tok->attr_used + extra + 1u <= tok->attr_cap) {
        return true;
    }
    size_t need = tok->attr_used + extra + 1u;
    if (need > 65536u) {
        return false;
    }
    size_t cap = tok->attr_cap;
    while (cap < need) {
        cap *= 2u;
    }
    if (cap > 65536u) {
        cap = 65536u;
    }
    char *pool = dmfm_realloc(tok->attr_pool, cap);
    if (pool == NULL) {
        return false;
    }
    tok->attr_pool = pool;
    tok->attr_cap = cap;
    return true;
}

static bool attr_pool_put(struct html_tokenizer *tok, char c)
{
    if (!attr_pool_ensure(tok, 1u)) {
        return false;
    }
    tok->attr_pool[tok->attr_used++] = c;
    return true;
}

static bool attr_pool_put_bytes(struct html_tokenizer *tok, const char *data, size_t len)
{
    if (!attr_pool_ensure(tok, len)) {
        return false;
    }
    dmfm_memcpy(tok->attr_pool + tok->attr_used, data, len);
    tok->attr_used += len;
    return true;
}

static bool parse_attr_value(struct html_tokenizer *tok, struct html_token *out,
                             int idx, bool store)
{
    if (tok->pos >= tok->len) {
        return false;
    }
    size_t start = tok->attr_used;
    unsigned char c = (unsigned char)tok->input[tok->pos];
    if (c == '"' || c == '\'') {
        char quote = (char)c;
        tok->pos++;
        while (tok->pos < tok->len && tok->input[tok->pos] != quote) {
            char ch = tok->input[tok->pos];
            if (ch == '&') {
                char ent[32];
                size_t ent_len = 0;
                size_t consumed = scan_entity(tok->input, tok->len, tok->pos, ent, &ent_len);
                if (consumed > 1u && ent_len > 0) {
                    if (store) {
                        attr_pool_put_bytes(tok, ent, ent_len);
                    }
                    tok->pos += consumed;
                } else {
                    if (store) {
                        attr_pool_put(tok, '&');
                    }
                    tok->pos++;
                }
            } else {
                if (store) {
                    attr_pool_put(tok, ch);
                }
                tok->pos++;
            }
        }
        if (tok->pos < tok->len && tok->input[tok->pos] == quote) {
            tok->pos++;
        }
    } else {
        while (tok->pos < tok->len) {
            char ch = tok->input[tok->pos];
            if (html_space((unsigned char)ch) || ch == '>') {
                break;
            }
            if (ch == '&') {
                char ent[32];
                size_t ent_len = 0;
                size_t consumed = scan_entity(tok->input, tok->len, tok->pos, ent, &ent_len);
                if (consumed > 1u && ent_len > 0) {
                    if (store) {
                        attr_pool_put_bytes(tok, ent, ent_len);
                    }
                    tok->pos += consumed;
                } else {
                    if (store) {
                        attr_pool_put(tok, '&');
                    }
                    tok->pos++;
                }
            } else {
                if (store) {
                    attr_pool_put(tok, ch);
                }
                tok->pos++;
            }
        }
    }
    if (store && idx >= 0) {
        if (attr_pool_ensure(tok, 0)) {
            tok->attr_pool[tok->attr_used++] = '\0';
            out->attrs[idx].value = tok->attr_pool + start;
        } else {
            out->attrs[idx].value = "";
        }
    }
    return true;
}

static bool parse_start_tag(struct html_tokenizer *tok, struct html_token *out)
{
    tok->attr_used = 0;
    out->nattrs = 0;
    out->self_closing = false;
    size_t name_start = tok->pos;
    while (tok->pos < tok->len && !html_space((unsigned char)tok->input[tok->pos]) &&
           tok->input[tok->pos] != '>' && tok->input[tok->pos] != '/') {
        tok->pos++;
    }
    append_lower_name(out->name, sizeof(out->name), tok->input + name_start,
                      tok->pos - name_start);
    for (;;) {
        while (tok->pos < tok->len && html_space((unsigned char)tok->input[tok->pos])) {
            tok->pos++;
        }
        if (tok->pos >= tok->len) {
            out->type = HTML_TOK_START;
            return true;
        }
        char c = tok->input[tok->pos];
        if (c == '>') {
            tok->pos++;
            out->type = HTML_TOK_START;
            return true;
        }
        if (c == '/') {
            tok->pos++;
            if (tok->pos < tok->len && tok->input[tok->pos] == '>') {
                tok->pos++;
                out->self_closing = true;
                out->type = HTML_TOK_START;
                return true;
            }
            continue;
        }
        size_t attr_start = tok->pos;
        while (tok->pos < tok->len) {
            char a = tok->input[tok->pos];
            if (html_space((unsigned char)a) || a == '=' || a == '>' || a == '/') {
                break;
            }
            tok->pos++;
        }
        if (tok->pos == attr_start) {
            tok->pos++;
            continue;
        }
        char attr_name[HTML_TOK_NAME_MAX];
        append_lower_name(attr_name, sizeof(attr_name), tok->input + attr_start,
                          tok->pos - attr_start);
        while (tok->pos < tok->len && html_space((unsigned char)tok->input[tok->pos])) {
            tok->pos++;
        }
        const char *value = "";
        if (tok->pos < tok->len && tok->input[tok->pos] == '=') {
            tok->pos++;
            while (tok->pos < tok->len &&
                   html_space((unsigned char)tok->input[tok->pos])) {
                tok->pos++;
            }
            int store_idx = -1;
            if (out->nattrs < HTML_TOK_MAX_ATTRS &&
                !attr_name_exists(out, attr_name)) {
                store_idx = out->nattrs;
            }
            size_t value_start = tok->attr_used;
            if (!parse_attr_value(tok, out, store_idx, store_idx >= 0)) {
                return false;
            }
            if (store_idx >= 0) {
                int idx = out->nattrs++;
                if (out->attrs[idx].value == NULL) {
                    out->attrs[idx].value = "";
                }
                dmfm_memcpy(out->attrs[idx].name, attr_name, sizeof(attr_name));
                if (out->attrs[idx].value == NULL) {
                    out->attrs[idx].value = tok->attr_pool + value_start;
                }
                value = out->attrs[idx].value;
            }
        } else if (out->nattrs < HTML_TOK_MAX_ATTRS &&
                   !attr_name_exists(out, attr_name)) {
            int idx = out->nattrs++;
            dmfm_memcpy(out->attrs[idx].name, attr_name, sizeof(attr_name));
            out->attrs[idx].value = "";
        }
        (void)value;
    }
}

static bool parse_end_tag(struct html_tokenizer *tok, struct html_token *out)
{
    tok->pos += 2u; /* </ */
    while (tok->pos < tok->len && html_space((unsigned char)tok->input[tok->pos])) {
        tok->pos++;
    }
    size_t start = tok->pos;
    while (tok->pos < tok->len && !html_space((unsigned char)tok->input[tok->pos]) &&
           tok->input[tok->pos] != '>') {
        tok->pos++;
    }
    append_lower_name(out->name, sizeof(out->name), tok->input + start,
                      tok->pos - start);
    while (tok->pos < tok->len) {
        char c = tok->input[tok->pos++];
        if (c == '>') {
            break;
        }
    }
    out->type = HTML_TOK_END;
    return out->name[0] != '\0';
}

static bool emit_raw(struct html_tokenizer *tok, struct html_token *out)
{
    const char *tag = raw_tag_name(tok->raw_mode);
    size_t start = tok->pos;
    size_t p = start;
    while (p < tok->len) {
        if (p + 2u <= tok->len && raw_close_at(tok->input, tok->len, p, tag)) {
            break;
        }
        p++;
    }
    out->type = HTML_TOK_RAW;
    out->text = tok->input + start;
    out->text_len = p - start;
    tok->pos = p;
    tok->raw_mode = HTML_RAW_NONE;
    return true;
}

static bool emit_text(struct html_tokenizer *tok, struct html_token *out)
{
    if (tok->text_buf == NULL || tok->text_cap < 32u) {
        return false;
    }
    size_t used = 0;
    size_t cap = tok->text_cap - 1u;
    while (tok->pos < tok->len) {
        char c = tok->input[tok->pos];
        if (c == '<' && tok->pos + 1u < tok->len) {
            unsigned char next = (unsigned char)tok->input[tok->pos + 1u];
            if (isalpha(next) != 0 || next == '/' || next == '!' || next == '?') {
                break;
            }
        }
        if (c == '&') {
            char ent[32];
            size_t ent_len = 0;
            size_t consumed = scan_entity(tok->input, tok->len, tok->pos, ent, &ent_len);
            if (consumed > 1u && ent_len > 0) {
                if (used + ent_len > cap) {
                    break;
                }
                dmfm_memcpy(tok->text_buf + used, ent, ent_len);
                used += ent_len;
                tok->pos += consumed;
                continue;
            }
            if (used + 2u > cap) {
                break;
            }
            tok->text_buf[used++] = '&';
            tok->pos++;
        } else {
            if (used + 1u > cap) {
                break;
            }
            tok->text_buf[used++] = c;
            tok->pos++;
        }
    }
    if (used == 0 && tok->pos < tok->len) {
        tok->text_buf[used++] = tok->input[tok->pos++];
    }
    tok->text_buf[used] = '\0';
    out->type = HTML_TOK_TEXT;
    out->text = tok->text_buf;
    out->text_len = used;
    return true;
}

bool html_tok_next(struct html_tokenizer *tok, struct html_token *out)
{
    if (tok == NULL || out == NULL) {
        return false;
    }
    dmfm_memset(out, 0, sizeof(*out));
    if (tok->raw_mode != HTML_RAW_NONE) {
        return emit_raw(tok, out);
    }
    for (;;) {
        if (tok->pos >= tok->len) {
            out->type = HTML_TOK_EOF;
            return false;
        }
        if (tok->input[tok->pos] == '<' && tok->pos + 1u < tok->len) {
            char next = tok->input[tok->pos + 1u];
            if (next == '!') {
                if (tok->pos + 3u < tok->len && tok->input[tok->pos + 2] == '-' &&
                    tok->input[tok->pos + 3] == '-') {
                    tok->pos += 4u;
                    while (tok->pos + 2u < tok->len) {
                        if (tok->input[tok->pos] == '-' &&
                            tok->input[tok->pos + 1] == '-' &&
                            tok->input[tok->pos + 2] == '>') {
                            tok->pos += 3u;
                            break;
                        }
                        tok->pos++;
                    }
                    if (tok->pos + 2u >= tok->len) {
                        tok->pos = tok->len;
                    }
                } else {
                    while (tok->pos < tok->len && tok->input[tok->pos] != '>') {
                        tok->pos++;
                    }
                    if (tok->pos < tok->len) {
                        tok->pos++;
                    }
                }
                continue;
            }
            if (next == '?') {
                while (tok->pos < tok->len && tok->input[tok->pos] != '>') {
                    tok->pos++;
                }
                if (tok->pos < tok->len) {
                    tok->pos++;
                }
                continue;
            }
            if (next == '/' && tok->pos + 2u < tok->len &&
                isalpha((unsigned char)tok->input[tok->pos + 2u]) != 0) {
                if (parse_end_tag(tok, out)) {
                    return true;
                }
                continue;
            }
            if (isalpha((unsigned char)next) != 0) {
                tok->pos++;
                if (!parse_start_tag(tok, out)) {
                    out->type = HTML_TOK_EOF;
                    return false;
                }
                return true;
            }
            if (next == '/') {
                /* Bogus comment-like close tag: skip through '>'. */
                while (tok->pos < tok->len && tok->input[tok->pos] != '>') {
                    tok->pos++;
                }
                if (tok->pos < tok->len) {
                    tok->pos++;
                }
                continue;
            }
        }
        if (!emit_text(tok, out)) {
            out->type = HTML_TOK_EOF;
            return false;
        }
        if (out->text_len == 0) {
            continue;
        }
        return true;
    }
}
