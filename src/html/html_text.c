#include "html/html_text.h"

#include "html/entities.h"
#include "platform/log.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct parser {
    struct document *doc;
    const char *s;
    size_t len;
    size_t pos;

    char *buf;
    size_t buflen;
    size_t bufcap;

    char *title;
    size_t titlelen;
    size_t titlecap;

    enum block_kind pending_kind;
    struct block *cur;

    int bold;
    int link;
    int small;
    int code;

    bool in_head;
    bool in_title;
    bool in_pre;
    bool in_skip;
    char skip_tag[24];
};

static void *grow_buf(char **buf, size_t *cap, size_t need)
{
    if (need <= *cap) {
        return *buf;
    }
    size_t new_cap = *cap ? *cap * 2 : 256;
    while (new_cap < need) {
        new_cap *= 2;
    }
    char *p = realloc(*buf, new_cap);
    if (p == NULL) {
        return NULL;
    }
    *buf = p;
    *cap = new_cap;
    return p;
}

static void buf_append(struct parser *p, const char *data, size_t len)
{
    if (len == 0) {
        return;
    }
    if (grow_buf(&p->buf, &p->bufcap, p->buflen + len + 1) == NULL) {
        return;
    }
    memcpy(p->buf + p->buflen, data, len);
    p->buflen += len;
    p->buf[p->buflen] = '\0';
}

static void title_append(struct parser *p, const char *data, size_t len)
{
    if (len == 0) {
        return;
    }
    if (grow_buf(&p->title, &p->titlecap, p->titlelen + len + 1) == NULL) {
        return;
    }
    memcpy(p->title + p->titlelen, data, len);
    p->titlelen += len;
    p->title[p->titlelen] = '\0';
}

/* Append decoded text, stripping CR and expanding tabs. HTML whitespace is
 * collapsed to spaces outside <pre> (titles included); <pre> keeps newlines. */
static void append_clean(struct parser *p, const char *data, size_t len, bool to_title)
{
    bool preserve_newlines = !to_title && p->in_pre;
    for (size_t i = 0; i < len; i++) {
        char c = data[i];
        if (c == '\r') {
            continue;
        }
        if (c == '\n' && !preserve_newlines) {
            c = ' ';
        }
        if (c == '\t') {
            static const char spaces[] = "    ";
            if (to_title) {
                title_append(p, spaces, 4);
            } else {
                buf_append(p, spaces, 4);
            }
            continue;
        }
        if (to_title) {
            title_append(p, &c, 1);
        } else {
            buf_append(p, &c, 1);
        }
    }
}

static void append_text(struct parser *p, const char *data, size_t len)
{
    if (p->in_skip || len == 0) {
        return;
    }
    if (p->in_head && !p->in_title) {
        return;
    }
    char *decoded = malloc(len + 1);
    if (decoded == NULL) {
        return;
    }
    size_t dlen = html_decode_entities(data, len, decoded, len + 1);
    append_clean(p, decoded, dlen, p->in_title);
    free(decoded);
}

static enum text_style current_style(const struct parser *p)
{
    if (p->link > 0) {
        return STYLE_LINK;
    }
    if (p->bold > 0) {
        return STYLE_BOLD;
    }
    if (p->small > 0) {
        return STYLE_SMALL;
    }
    if (p->code > 0) {
        return STYLE_CODE;
    }
    return STYLE_BODY;
}

static bool buf_is_blank(const struct parser *p)
{
    for (size_t i = 0; i < p->buflen; i++) {
        unsigned char c = (unsigned char)p->buf[i];
        if (c != ' ' && c != '\n' && c != '\t') {
            return false;
        }
    }
    return true;
}

static struct block *ensure_block(struct parser *p)
{
    if (p->cur == NULL) {
        p->cur = doc_add_block(p->doc, p->pending_kind);
        p->pending_kind = BLOCK_P;
    }
    return p->cur;
}

static void flush_text(struct parser *p)
{
    if (p->buflen == 0) {
        return;
    }
    if (p->cur == NULL && !p->in_pre && buf_is_blank(p)) {
        p->buflen = 0;
        p->buf[0] = '\0';
        return;
    }
    struct block *b = ensure_block(p);
    if (b != NULL) {
        const char *copy = doc_strdup_len(p->doc, p->buf, p->buflen);
        if (copy != NULL) {
            block_add_run(b, copy, current_style(p));
        }
    }
    p->buflen = 0;
    if (p->buf != NULL) {
        p->buf[0] = '\0';
    }
}

static void finish_block(struct parser *p)
{
    flush_text(p);
    p->cur = NULL;
}

static bool tag_is(const char *name, const char *want)
{
    return strcmp(name, want) == 0;
}

static bool is_inline_style_start(const char *name)
{
    return tag_is(name, "a") || tag_is(name, "b") || tag_is(name, "strong") ||
           tag_is(name, "small") || tag_is(name, "code") || tag_is(name, "tt") ||
           tag_is(name, "kbd") || tag_is(name, "samp") || tag_is(name, "var");
}

static bool is_inline_style_end(const char *name)
{
    return is_inline_style_start(name);
}

static void extract_attr_ci(const char *attrs, size_t len, const char *wanted,
                            char *out, size_t cap)
{
    out[0] = '\0';
    size_t wlen = strlen(wanted);
    size_t i = 0;
    while (i < len) {
        size_t iter_start = i;
        while (i < len && isspace((unsigned char)attrs[i])) {
            i++;
        }
        size_t ns = i;
        while (i < len && attrs[i] != '=' && !isspace((unsigned char)attrs[i]) &&
               attrs[i] != '/' && attrs[i] != '>') {
            i++;
        }
        size_t nlen = i - ns;
        while (i < len && isspace((unsigned char)attrs[i])) {
            i++;
        }
        const char *val = NULL;
        size_t vlen = 0;
        if (i < len && attrs[i] == '=') {
            i++;
            while (i < len && isspace((unsigned char)attrs[i])) {
                i++;
            }
            if (i < len && (attrs[i] == '"' || attrs[i] == '\'')) {
                char q = attrs[i++];
                size_t vs = i;
                while (i < len && attrs[i] != q) {
                    i++;
                }
                val = attrs + vs;
                vlen = i - vs;
                if (i < len) {
                    i++;
                }
            } else {
                size_t vs = i;
                while (i < len && !isspace((unsigned char)attrs[i]) && attrs[i] != '>') {
                    i++;
                }
                val = attrs + vs;
                vlen = i - vs;
            }
        }
        if (i == iter_start) {
            i++;
        }
        if (nlen == wlen) {
            bool match = true;
            for (size_t k = 0; k < wlen; k++) {
                if (tolower((unsigned char)attrs[ns + k]) != wanted[k]) {
                    match = false;
                    break;
                }
            }
            if (match && val != NULL) {
                size_t copy = vlen < cap - 1 ? vlen : cap - 1;
                char *decoded = malloc(copy * 2 + 1);
                if (decoded != NULL) {
                    size_t dlen = html_decode_entities(val, copy, decoded, copy * 2 + 1);
                    size_t outlen = dlen < cap - 1 ? dlen : cap - 1;
                    memcpy(out, decoded, outlen);
                    out[outlen] = '\0';
                    free(decoded);
                }
                return;
            }
        }
    }
}

static void handle_start(struct parser *p, const char *name, const char *attrs,
                         size_t attr_len)
{
    if (tag_is(name, "head")) {
        p->in_head = true;
        return;
    }
    if (tag_is(name, "body")) {
        p->in_head = false;
        return;
    }
    if (tag_is(name, "title")) {
        p->in_title = true;
        p->titlelen = 0;
        if (p->title != NULL) {
            p->title[0] = '\0';
        }
        return;
    }
    if (tag_is(name, "script") || tag_is(name, "style")) {
        p->in_skip = true;
        snprintf(p->skip_tag, sizeof(p->skip_tag), "%s", name);
        return;
    }
    if (p->in_head) {
        return;
    }

    if (tag_is(name, "p") || tag_is(name, "div") || tag_is(name, "blockquote") ||
        tag_is(name, "address") || tag_is(name, "dt") || tag_is(name, "dd")) {
        finish_block(p);
        p->pending_kind = BLOCK_P;
        return;
    }
    if (tag_is(name, "h1") || tag_is(name, "h2") || tag_is(name, "h3") ||
        tag_is(name, "h4") || tag_is(name, "h5") || tag_is(name, "h6")) {
        finish_block(p);
        if (name[1] == '1') {
            p->pending_kind = BLOCK_H1;
        } else if (name[1] == '2') {
            p->pending_kind = BLOCK_H2;
        } else {
            p->pending_kind = BLOCK_H3;
        }
        return;
    }
    if (tag_is(name, "center")) {
        finish_block(p);
        p->pending_kind = BLOCK_CENTER;
        return;
    }
    if (tag_is(name, "pre")) {
        finish_block(p);
        p->pending_kind = BLOCK_PRE;
        p->in_pre = true;
        return;
    }
    if (tag_is(name, "li")) {
        finish_block(p);
        p->pending_kind = BLOCK_LIST;
        return;
    }
    if (tag_is(name, "ul") || tag_is(name, "ol") || tag_is(name, "dl") ||
        tag_is(name, "table") || tag_is(name, "thead") || tag_is(name, "tbody") ||
        tag_is(name, "tfoot")) {
        finish_block(p);
        p->pending_kind = BLOCK_P;
        return;
    }
    if (tag_is(name, "tr")) {
        finish_block(p);
        p->pending_kind = BLOCK_P;
        return;
    }
    if (tag_is(name, "td") || tag_is(name, "th")) {
        flush_text(p);
        struct block *b = ensure_block(p);
        if (b != NULL && b->nruns > 0) {
            block_add_run(b, "  ", STYLE_BODY);
        }
        if (tag_is(name, "th")) {
            p->bold++;
        }
        return;
    }
    if (tag_is(name, "hr")) {
        finish_block(p);
        doc_add_block(p->doc, BLOCK_HR);
        p->pending_kind = BLOCK_P;
        return;
    }
    if (tag_is(name, "br")) {
        flush_text(p);
        struct block *b = ensure_block(p);
        if (b != NULL) {
            block_add_run(b, "\n", current_style(p));
        }
        return;
    }
    if (tag_is(name, "img")) {
        char alt[160];
        extract_attr_ci(attrs, attr_len, "alt", alt, sizeof(alt));
        if (alt[0] != '\0') {
            buf_append(p, "[", 1);
            buf_append(p, alt, strlen(alt));
            buf_append(p, "]", 1);
        }
        return;
    }
    if (tag_is(name, "input")) {
        buf_append(p, "[input]", 7);
        return;
    }

    if (is_inline_style_start(name)) {
        flush_text(p);
        if (tag_is(name, "a")) {
            p->link++;
        } else if (tag_is(name, "b") || tag_is(name, "strong")) {
            p->bold++;
        } else if (tag_is(name, "small")) {
            p->small++;
        } else {
            p->code++;
        }
        return;
    }
}

static void handle_end(struct parser *p, const char *name)
{
    if (tag_is(name, "head")) {
        p->in_head = false;
        return;
    }
    if (tag_is(name, "title")) {
        if (p->titlelen > 0) {
            const char *copy = doc_strdup_len(p->doc, p->title, p->titlelen);
            if (copy != NULL) {
                p->doc->title = copy;
            }
        }
        p->in_title = false;
        p->titlelen = 0;
        return;
    }
    if (p->in_head) {
        return;
    }
    if (tag_is(name, "p") || tag_is(name, "div") || tag_is(name, "blockquote") ||
        tag_is(name, "address") || tag_is(name, "center") || tag_is(name, "tr") ||
        tag_is(name, "dt") || tag_is(name, "dd") || tag_is(name, "li") ||
        tag_is(name, "h1") || tag_is(name, "h2") || tag_is(name, "h3") ||
        tag_is(name, "h4") || tag_is(name, "h5") || tag_is(name, "h6")) {
        finish_block(p);
        p->pending_kind = BLOCK_P;
        return;
    }
    if (tag_is(name, "pre")) {
        finish_block(p);
        p->in_pre = false;
        p->pending_kind = BLOCK_P;
        return;
    }
    if (tag_is(name, "td") || tag_is(name, "th")) {
        flush_text(p);
        if (tag_is(name, "th") && p->bold > 0) {
            p->bold--;
        }
        return;
    }
    if (tag_is(name, "ul") || tag_is(name, "ol") || tag_is(name, "table")) {
        finish_block(p);
        p->pending_kind = BLOCK_P;
        return;
    }
    if (is_inline_style_end(name)) {
        flush_text(p);
        if (tag_is(name, "a")) {
            if (p->link > 0) {
                p->link--;
            }
        } else if (tag_is(name, "b") || tag_is(name, "strong")) {
            if (p->bold > 0) {
                p->bold--;
            }
        } else if (tag_is(name, "small")) {
            if (p->small > 0) {
                p->small--;
            }
        } else {
            if (p->code > 0) {
                p->code--;
            }
        }
    }
}

struct document *html_to_document(const char *html, size_t len, const char *url,
                                  const char *fallback_title)
{
    struct document *doc = doc_create("", url != NULL ? url : "");
    if (doc == NULL) {
        return NULL;
    }
    if (url != NULL) {
        const char *u = doc_strdup_len(doc, url, strlen(url));
        if (u != NULL) {
            doc->url = u;
        }
    }
    if (fallback_title != NULL && fallback_title[0] != '\0') {
        const char *t = doc_strdup_len(doc, fallback_title, strlen(fallback_title));
        if (t != NULL) {
            doc->title = t;
        }
    }

    struct parser p;
    memset(&p, 0, sizeof(p));
    p.doc = doc;
    p.s = html != NULL ? html : "";
    p.len = html != NULL ? len : 0;
    p.pending_kind = BLOCK_P;

    while (p.pos < p.len) {
        const char *lt = memchr(p.s + p.pos, '<', p.len - p.pos);
        if (lt == NULL) {
            append_text(&p, p.s + p.pos, p.len - p.pos);
            p.pos = p.len;
            break;
        }
        size_t lt_pos = (size_t)(lt - p.s);
        if (lt_pos > p.pos) {
            append_text(&p, p.s + p.pos, lt_pos - p.pos);
        }
        p.pos = lt_pos;

        if (p.pos + 4 <= p.len && memcmp(p.s + p.pos, "<!--", 4) == 0) {
            const char *end = strstr(p.s + p.pos + 4, "-->");
            if (end == NULL) {
                p.pos = p.len;
            } else {
                p.pos = (size_t)(end - p.s) + 3;
            }
            continue;
        }
        if (p.pos + 2 <= p.len && (p.s[p.pos + 1] == '!' || p.s[p.pos + 1] == '?')) {
            const char *end = memchr(p.s + p.pos, '>', p.len - p.pos);
            p.pos = end == NULL ? p.len : (size_t)(end - p.s) + 1;
            continue;
        }

        size_t cursor = p.pos + 1;
        bool closing = false;
        if (cursor < p.len && p.s[cursor] == '/') {
            closing = true;
            cursor++;
        }
        if (cursor >= p.len || !isalpha((unsigned char)p.s[cursor])) {
            append_text(&p, "<", 1);
            p.pos++;
            continue;
        }
        char name[24];
        size_t nlen = 0;
        while (cursor < p.len && (isalnum((unsigned char)p.s[cursor]) || p.s[cursor] == '-')) {
            if (nlen + 1 < sizeof(name)) {
                name[nlen++] = (char)tolower((unsigned char)p.s[cursor]);
            }
            cursor++;
        }
        name[nlen] = '\0';
        size_t name_end = cursor;

        char quote = 0;
        while (cursor < p.len) {
            char c = p.s[cursor];
            if (quote != 0) {
                if (c == quote) {
                    quote = 0;
                }
            } else if (c == '"' || c == '\'') {
                quote = c;
            } else if (c == '>') {
                break;
            }
            cursor++;
        }
        if (cursor >= p.len) {
            append_text(&p, p.s + p.pos, p.len - p.pos);
            p.pos = p.len;
            break;
        }

        const char *attrs = p.s + name_end;
        size_t attr_len = (size_t)(p.s + cursor - attrs);
        p.pos = cursor + 1;

        if (p.in_title) {
            if (closing && tag_is(name, "title")) {
                handle_end(&p, name);
            }
            continue;
        }
        if (p.in_skip) {
            if (closing && tag_is(name, p.skip_tag)) {
                p.in_skip = false;
                p.skip_tag[0] = '\0';
            }
            continue;
        }
        if (closing) {
            handle_end(&p, name);
        } else {
            handle_start(&p, name, attrs, attr_len);
        }
    }

    if (p.in_title) {
        handle_end(&p, "title");
    }
    finish_block(&p);

    if (doc->nblocks == 0) {
        const char *empty = doc_strdup_len(doc, "(empty page)", 12);
        if (empty != NULL) {
            doc_add_text(doc, BLOCK_P, STYLE_MUTED, empty);
        }
    }

    free(p.buf);
    free(p.title);
    return doc;
}
