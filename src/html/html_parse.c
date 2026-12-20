#include "platform/dmfm.h"
#include "html/html_parse.h"

#include "doc/arena.h"
#include "form/form.h"
#include "html/color.h"
#include "html/html_tokenizer.h"
#include "image/image.h"
#include "net/offline_pages.h"
#include "net/url.h"
#include "platform/log.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define HTML_MAX_DEPTH 160
#define HTML_MAX_BLOCKS 32768
#define HTML_MAX_TABLE_ROWS 4096
#define HTML_MAX_TABLE_CELLS 32768
#define HTML_MAX_IMAGES 256
#define HTML_MAX_FORMS 256
#define HTML_MAX_ELEMENTS 4096
#define HTML_MAX_SCRIPTS 128
#define HTML_MAX_ATTR_VALUE 65535

struct style_state {
    bool bold;
    bool link;
    bool small;
    bool code;
    bool underline;
    uint32_t color;
    int font_size;
    const char *href;
};

struct builder {
    struct document *doc;
    const char *base_url;
    enum block_kind pending_kind;
    struct block *cur;
    struct block_list *target;
    struct form *form;
    bool in_pre;
    uint32_t current_parent_element;
    struct dom_element *pending_element;
    int blocks_created;
    int table_cells_created;
};

enum frame_kind {
    FRAME_TRANSPARENT = 0,
    FRAME_STYLE,
    FRAME_BLOCK,
    FRAME_BLOCK_GROUP,
    FRAME_PRE,
    FRAME_FORM,
    FRAME_TABLE,
    FRAME_TABLE_SECTION,
    FRAME_TABLE_ROW,
    FRAME_TABLE_CELL,
    FRAME_TABLE_CAPTION,
    FRAME_SELECT,
    FRAME_OPTION,
    FRAME_SELECT_MARK,
    FRAME_BUTTON,
    FRAME_BUTTON_MARK,
    FRAME_TEXTAREA,
    FRAME_SCRIPT,
    FRAME_TITLE,
    FRAME_SUPPRESS,
    FRAME_HEAD,
    FRAME_TERMINAL,
    FRAME_TERMINAL_BAR,
    FRAME_TERMINAL_TITLE,
    FRAME_TERMINAL_IGNORE,
    FRAME_TERMINAL_BODY,
};

struct parse_frame {
    char tag[HTML_TOK_NAME_MAX];
    enum frame_kind kind;
    struct style_state saved_style;
    struct dom_element *dom;
    uint32_t prev_parent;
    struct dom_element *prev_pending;
    struct block_list *saved_target;
    struct block *saved_cur;
    enum block_kind saved_pending;
    bool saved_in_pre;
    bool restore_layout;
    struct form *saved_form;
    struct table *table;
    struct table_row *row;
    struct table_cell *cell;
    struct form_control *control;
    struct block *terminal;
    char *aux;
    bool flag;
};

struct parser {
    struct document *doc;
    struct builder b;
    struct html_tokenizer tok;
    struct style_state style;
    struct parse_frame frames[HTML_MAX_DEPTH];
    int nframes;
    int suppress_depth;
    int overflow_depth;
    bool head_active;
    bool body_seen;
    bool title_seen;
    char title_buf[256];
    size_t title_len;
    char option_buf[512];
    size_t option_len;
    bool option_pending;
    char button_buf[512];
    size_t button_len;
    bool button_pending;
    char textarea_buf[2048];
    size_t textarea_len;
    char terminal_title[512];
    size_t terminal_title_len;
    bool terminal_title_pending;
};

static void pop_frame(struct parser *p);
static struct dom_element *create_dom_element(struct builder *b,
                                               const struct html_token *tok);
static void attach_control_dom(struct builder *b, const struct html_token *tok,
                               struct form_control *control);
static void attach_form_dom(struct builder *b, const struct html_token *tok,
                            struct form *form);

static struct block *parser_add_block(struct builder *b, struct block_list *list,
                                      enum block_kind kind)
{
    if (list == NULL || b->blocks_created >= HTML_MAX_BLOCKS) {
        return NULL;
    }
    struct block *block = block_list_add(list, kind);
    if (block != NULL) {
        b->blocks_created++;
    }
    return block;
}

static struct block *ensure_block(struct builder *b)
{
    if (b->cur == NULL) {
        b->cur = parser_add_block(b, b->target, b->pending_kind);
        if (b->cur != NULL && b->pending_element != NULL) {
            doc_block_assign_element(b->cur, b->pending_element);
            b->pending_element = NULL;
        }
        b->pending_kind = BLOCK_P;
    }
    return b->cur;
}

static void finish_block(struct builder *b)
{
    b->cur = NULL;
    b->pending_kind = BLOCK_P;
}

static enum text_style current_style(const struct style_state *st)
{
    if (st->link) {
        return STYLE_LINK;
    }
    if (st->bold || st->font_size >= 5) {
        return STYLE_BOLD;
    }
    if (st->small || (st->font_size >= 1 && st->font_size <= 3)) {
        return STYLE_SMALL;
    }
    if (st->code) {
        return STYLE_CODE;
    }
    return STYLE_BODY;
}

static void add_text(struct builder *b, const char *text, size_t len,
                     const struct style_state *st)
{
    if (text == NULL || len == 0) {
        return;
    }
    if (len > 65535u) {
        len = 65535u;
    }
    size_t cap = b->in_pre ? len * 4 + 1 : len + 1;
    char *buf = dmfm_malloc(cap);
    if (buf == NULL) {
        return;
    }
    size_t n = 0;
    bool only_space = true;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)text[i];
        if (c == '\r') {
            continue;
        }
        if (c == '\t') {
            if (b->in_pre) {
                for (int k = 0; k < 4; k++) {
                    buf[n++] = ' ';
                }
            } else {
                buf[n++] = ' ';
            }
            continue;
        }
        if (!b->in_pre && (c == '\n' || c == '\v' || c == '\f')) {
            c = ' ';
        }
        if (c != ' ' && c != '\n' && c != '\t') {
            only_space = false;
        }
        buf[n++] = (char)c;
    }
    buf[n] = '\0';
    if (n == 0 || (!b->in_pre && only_space && b->cur == NULL)) {
        DMFM_FREE(buf);
        return;
    }
    struct block *block = ensure_block(b);
    if (block != NULL) {
        enum text_style style = current_style(st);
        const char *copy = doc_strdup_len(b->doc, buf, n);
        if (copy != NULL) {
            block_add_styled_run(block, copy, style, st->color, st->underline, st->href);
        }
    }
    DMFM_FREE(buf);
}

static void add_newline(struct builder *b)
{
    struct block *block = ensure_block(b);
    if (block != NULL) {
        block_add_run(block, "\n", STYLE_BODY);
    }
}

static void add_placeholder(struct builder *b, const char *prefix, const char *value,
                            const char *suffix, const struct style_state *st)
{
    size_t plen = strlen(prefix);
    size_t vlen = value != NULL ? strlen(value) : 0;
    size_t slen = strlen(suffix);
    char *buf = dmfm_malloc(plen + vlen + slen + 1);
    if (buf == NULL) {
        return;
    }
    dmfm_memcpy(buf, prefix, plen);
    if (vlen > 0) {
        dmfm_memcpy(buf + plen, value, vlen);
    }
    dmfm_memcpy(buf + plen + vlen, suffix, slen);
    buf[plen + vlen + slen] = '\0';
    add_text(b, buf, plen + vlen + slen, st);
    DMFM_FREE(buf);
}

static int parse_font_size(const char *s)
{
    if (s == NULL) {
        return 0;
    }
    while (*s == ' ' || *s == '\t') {
        s++;
    }
    int value;
    if (*s == '+' || *s == '-') {
        value = 3 + atoi(s);
    } else {
        value = atoi(s);
    }
    if (value < 1) {
        return 0;
    }
    if (value > 7) {
        value = 7;
    }
    return value;
}

static int parse_dim_attr(const char *value)
{
    if (value == NULL) {
        return 0;
    }
    const char *s = value;
    while (*s == ' ' || *s == '\t') {
        s++;
    }
    if (!isdigit((unsigned char)*s)) {
        return 0;
    }
    char *end = NULL;
    long v = strtol(s, &end, 10);
    if (end != NULL) {
        while (*end == ' ' || *end == '\t') {
            end++;
        }
        if (*end == '%') {
            return 0;
        }
    }
    if (v < 1) {
        return 0;
    }
    if (v > IMAGE_MAX_DIMENSION) {
        v = IMAGE_MAX_DIMENSION;
    }
    return (int)v;
}

static int parse_space_attr(const char *value)
{
    if (value == NULL) {
        return 0;
    }
    const char *s = value;
    while (*s == ' ' || *s == '\t') {
        s++;
    }
    if (!isdigit((unsigned char)*s)) {
        return 0;
    }
    long v = strtol(s, NULL, 10);
    if (v < 0) {
        v = 0;
    }
    if (v > 200) {
        v = 200;
    }
    return (int)v;
}

static char parse_align_attr(const char *value)
{
    if (value == NULL) {
        return 0;
    }
    if (strcasecmp(value, "left") == 0) {
        return 'L';
    }
    if (strcasecmp(value, "right") == 0) {
        return 'R';
    }
    return 0;
}

static void parse_width_attr(const char *value, int *px, int *pct)
{
    *px = 0;
    *pct = 0;
    if (value == NULL) {
        return;
    }
    const char *s = value;
    while (*s == ' ' || *s == '\t') {
        s++;
    }
    if (!isdigit((unsigned char)*s)) {
        return;
    }
    char *end = NULL;
    long v = strtol(s, &end, 10);
    if (end != NULL) {
        while (*end == ' ' || *end == '\t') {
            end++;
        }
        if (*end == '%') {
            if (v < 1) {
                v = 1;
            }
            if (v > 100) {
                v = 100;
            }
            *pct = (int)v;
            return;
        }
    }
    if (v < 1) {
        v = 1;
    }
    if (v > 4096) {
        v = 4096;
    }
    *px = (int)v;
}

static int parse_int_attr(const char *value, int defval, int lo, int hi)
{
    if (value == NULL || value[0] == '\0') {
        return defval;
    }
    char *end = NULL;
    long v = strtol(value, &end, 10);
    if (end == value) {
        return defval;
    }
    if (v < lo) {
        v = lo;
    }
    if (v > hi) {
        v = hi;
    }
    return (int)v;
}

static enum h_align parse_halign_attr(const char *value, enum h_align defval)
{
    if (value == NULL) {
        return defval;
    }
    if (strcasecmp(value, "left") == 0) {
        return HALIGN_LEFT;
    }
    if (strcasecmp(value, "center") == 0) {
        return HALIGN_CENTER;
    }
    if (strcasecmp(value, "right") == 0) {
        return HALIGN_RIGHT;
    }
    return defval;
}

static enum v_align parse_valign_attr(const char *value, enum v_align defval)
{
    if (value == NULL) {
        return defval;
    }
    if (strcasecmp(value, "top") == 0) {
        return VALIGN_TOP;
    }
    if (strcasecmp(value, "middle") == 0) {
        return VALIGN_MIDDLE;
    }
    if (strcasecmp(value, "bottom") == 0) {
        return VALIGN_BOTTOM;
    }
    return defval;
}

static int parse_border_attr(bool present, const char *value)
{
    if (!present) {
        return 0;
    }
    if (value == NULL || value[0] == '\0') {
        return 1;
    }
    int v = atoi(value);
    if (v < 0) {
        v = 0;
    }
    if (v > 20) {
        v = 20;
    }
    return v;
}

static bool class_has_token(const char *class_attr, const char *token)
{
    if (class_attr == NULL || token == NULL || token[0] == '\0') {
        return false;
    }
    size_t tlen = strlen(token);
    const char *p = class_attr;
    while (*p != '\0') {
        while (*p != '\0' && isspace((unsigned char)*p)) {
            p++;
        }
        const char *start = p;
        while (*p != '\0' && !isspace((unsigned char)*p)) {
            p++;
        }
        if ((size_t)(p - start) == tlen && strncasecmp(start, token, tlen) == 0) {
            return true;
        }
    }
    return false;
}

static bool tok_has_class(const struct html_token *tok, const char *token)
{
    return tok != NULL && class_has_token(html_tok_attr(tok, "class"), token);
}

static struct parse_frame *nearest_terminal(struct parser *p)
{
    for (int i = p->nframes - 1; i >= 0; i--) {
        if (p->frames[i].kind == FRAME_TERMINAL) {
            return &p->frames[i];
        }
    }
    return NULL;
}

static bool in_terminal_bar(struct parser *p)
{
    for (int i = p->nframes - 1; i >= 0; i--) {
        if (p->frames[i].kind == FRAME_TERMINAL) {
            return false;
        }
        if (p->frames[i].kind == FRAME_TERMINAL_BAR) {
            return true;
        }
    }
    return false;
}

static bool in_terminal_title(struct parser *p)
{
    for (int i = p->nframes - 1; i >= 0; i--) {
        if (p->frames[i].kind == FRAME_TERMINAL) {
            return false;
        }
        if (p->frames[i].kind == FRAME_TERMINAL_TITLE) {
            return true;
        }
    }
    return false;
}

static void resolve_link(struct builder *b, const struct html_token *tok,
                         struct style_state *s2)
{
    const char *value = html_tok_attr(tok, "href");
    if (value == NULL) {
        return;
    }
    s2->link = true;
    s2->href = NULL;
    if (value[0] == '\0') {
        return;
    }
    struct url u;
    char err[128];
    if (url_resolve(b->base_url, value, &u, err, sizeof(err)) != 0) {
        return;
    }
    if (strcmp(u.scheme, "http") != 0 && strcmp(u.scheme, "https") != 0 &&
        strcmp(u.scheme, "navinet") != 0) {
        return;
    }
    char abs[URL_MAX];
    if (url_to_string(&u, abs, sizeof(abs)) != 0) {
        return;
    }
    const char *copy = doc_strdup_len(b->doc, abs, strlen(abs));
    if (copy != NULL) {
        s2->href = copy;
    }
}

static struct image *find_or_create_image(struct builder *b, const struct html_token *tok,
                                          const char *url, const char *alt, int aw, int ah,
                                          char align, int hspace, int vspace, bool border)
{
    if (url == NULL) {
        return NULL;
    }
    struct document *doc = b->doc;
    for (int i = 0; i < doc->nimages; i++) {
        struct image *img = doc->images[i];
        if (img->url != NULL && strcmp(img->url, url) == 0 &&
            ((img->alt == NULL && alt == NULL) ||
             (img->alt != NULL && alt != NULL && strcmp(img->alt, alt) == 0)) &&
            img->attr_width == aw && img->attr_height == ah &&
            img->align == align && img->hspace == hspace &&
            img->vspace == vspace && img->border == border) {
            return img;
        }
    }
    if (doc->nimages >= HTML_MAX_IMAGES) {
        return NULL;
    }
    struct image *img = doc_add_image(doc);
    if (img == NULL) {
        return NULL;
    }
    image_set_url(img, url);
    image_set_alt(img, alt);
    size_t alen = alt != NULL ? strlen(alt) : 0;
    char *fb = dmfm_malloc(alen + 8u);
    if (fb != NULL) {
        if (alen > 0) {
            snprintf(fb, alen + 8u, "[%s]", alt);
        } else {
            snprintf(fb, alen + 8u, "[image]");
        }
        image_set_fallback(img, fb);
        DMFM_FREE(fb);
    }
    img->attr_width = aw;
    img->attr_height = ah;
    img->align = align;
    img->hspace = hspace;
    img->vspace = vspace;
    img->border = border;
    (void)tok;
    return img;
}

static struct form_control *new_control(struct builder *b, enum form_control_kind kind)
{
    struct form *form = b->form;
    if (form == NULL) {
        if (b->doc->nforms >= HTML_MAX_FORMS) {
            return NULL;
        }
        form = doc_add_form(b->doc);
        if (form == NULL) {
            return NULL;
        }
    }
    return form_add_control(form, kind);
}

static void add_control_run(struct builder *b, const struct form_control *control)
{
    if (control == NULL || control->kind == FC_HIDDEN) {
        return;
    }
    struct block *block = ensure_block(b);
    if (block != NULL) {
        block_add_control_run(block, control);
    }
}

static struct dom_element *create_dom_element(struct builder *b,
                                               const struct html_token *tok)
{
    if (b->doc->nelements >= HTML_MAX_ELEMENTS) {
        return NULL;
    }
    const char *dom_id = html_tok_attr(tok, "id");
    struct dom_element *dom = doc_add_element(b->doc, tok->name, dom_id,
                                              b->current_parent_element);
    if (dom == NULL) {
        return NULL;
    }
    for (int i = 0; i < tok->nattrs; i++) {
        doc_element_set_attribute(dom, tok->attrs[i].name, tok->attrs[i].value);
    }
    return dom;
}

static void attach_control_dom(struct builder *b, const struct html_token *tok,
                               struct form_control *control)
{
    if (control == NULL) {
        return;
    }
    const char *id = html_tok_attr(tok, "id");
    if (id == NULL || id[0] == '\0') {
        return;
    }
    struct dom_element *dom = create_dom_element(b, tok);
    if (dom != NULL) {
        doc_control_assign_element(control, dom);
    }
}

static void attach_form_dom(struct builder *b, const struct html_token *tok,
                            struct form *form)
{
    if (form == NULL) {
        return;
    }
    const char *id = html_tok_attr(tok, "id");
    if (id == NULL || id[0] == '\0') {
        return;
    }
    struct dom_element *dom = create_dom_element(b, tok);
    if (dom != NULL) {
        doc_form_assign_element(form, dom);
    }
}

static bool is_dom_block_tag(const char *tag)
{
    static const char *const tags[] = {
        "h1", "h2", "h3", "h4", "h5", "h6", "center", "pre", "listing",
        "xmp", "plaintext", "hr", "li", "p", "div", "blockquote", "address",
        "article", "section", "nav", "aside", "header", "footer", "main",
        "figure", "figcaption", "details", "summary", "dl", "dt", "dd",
        "hgroup", "table",
    };
    for (size_t i = 0; i < sizeof(tags) / sizeof(tags[0]); i++) {
        if (strcmp(tag, tags[i]) == 0) {
            return true;
        }
    }
    return false;
}

static bool is_block_tag_name(const char *tag)
{
    static const char *const tags[] = {
        "h1", "h2", "h3", "h4", "h5", "h6", "hgroup", "p", "div",
        "blockquote", "address", "article", "section", "nav", "aside",
        "header", "footer", "main", "figure", "figcaption", "details",
        "summary", "form", "fieldset", "legend", "dl", "dt", "dd", "menu",
        "dir", "center", "pre", "listing", "xmp", "plaintext", "hr", "ul",
        "ol", "li", "table", "caption", "thead", "tbody", "tfoot", "tr",
        "td", "th",
    };
    for (size_t i = 0; i < sizeof(tags) / sizeof(tags[0]); i++) {
        if (strcmp(tag, tags[i]) == 0) {
            return true;
        }
    }
    return false;
}

static bool closes_paragraph(const char *tag)
{
    static const char *const tags[] = {
        "address", "article", "aside", "blockquote", "center", "details",
        "dir", "div", "dl", "fieldset", "figcaption", "figure", "footer",
        "form", "h1", "h2", "h3", "h4", "h5", "h6", "header", "hgroup",
        "hr", "main", "menu", "nav", "ol", "p", "pre", "listing", "xmp",
        "plaintext", "section", "table", "ul",
    };
    for (size_t i = 0; i < sizeof(tags) / sizeof(tags[0]); i++) {
        if (strcmp(tag, tags[i]) == 0) {
            return true;
        }
    }
    return false;
}

static bool is_void_tag(const char *tag)
{
    static const char *const tags[] = {
        "area", "base", "br", "col", "embed", "hr", "img", "input", "link",
        "meta", "param", "source", "track", "wbr", "frame", "keygen",
    };
    for (size_t i = 0; i < sizeof(tags) / sizeof(tags[0]); i++) {
        if (strcmp(tag, tags[i]) == 0) {
            return true;
        }
    }
    return false;
}

static bool is_ignored_tag(const char *tag)
{
    static const char *const tags[] = {
        "style", "noscript", "template", "noframes", "iframe", "frameset",
        "embed", "object", "param", "video", "audio", "source", "track",
        "canvas", "svg", "math", "map", "area", "applet", "base", "meta",
        "link",
    };
    for (size_t i = 0; i < sizeof(tags) / sizeof(tags[0]); i++) {
        if (strcmp(tag, tags[i]) == 0) {
            return true;
        }
    }
    return false;
}

static void parse_input_control(struct builder *b, const struct html_token *tok)
{
    const char *ts = html_tok_attr(tok, "type");
    if (ts == NULL || ts[0] == '\0') {
        ts = "text";
    }
    enum form_control_kind kind = FC_TEXT;
    if (strcasecmp(ts, "password") == 0) {
        kind = FC_PASSWORD;
    } else if (strcasecmp(ts, "hidden") == 0) {
        kind = FC_HIDDEN;
    } else if (strcasecmp(ts, "checkbox") == 0) {
        kind = FC_CHECKBOX;
    } else if (strcasecmp(ts, "radio") == 0) {
        kind = FC_RADIO;
    } else if (strcasecmp(ts, "submit") == 0) {
        kind = FC_SUBMIT;
    } else if (strcasecmp(ts, "reset") == 0) {
        kind = FC_RESET;
    } else if (strcasecmp(ts, "button") == 0) {
        kind = FC_BUTTON;
    } else if (strcasecmp(ts, "image") == 0) {
        kind = FC_IMAGE;
    }
    struct form_control *control = new_control(b, kind);
    if (control == NULL) {
        return;
    }
    const char *name = html_tok_attr(tok, "name");
    if (name != NULL) {
        form_control_set_name(control, name);
    }
    const char *value = html_tok_attr(tok, "value");
    const char *v = value != NULL ? value : "";
    const char *size = html_tok_attr(tok, "size");
    control->disabled = html_tok_has_attr(tok, "disabled");
    switch (kind) {
    case FC_TEXT:
    case FC_PASSWORD:
        form_control_set_value(control, v);
        form_control_set_default_value(control, v);
        control->size = parse_int_attr(size, 20, 1, 100);
        break;
    case FC_CHECKBOX:
    case FC_RADIO:
        if (v[0] == '\0') {
            v = "on";
        }
        form_control_set_value(control, v);
        form_control_set_default_value(control, v);
        control->checked = html_tok_has_attr(tok, "checked");
        control->default_checked = control->checked;
        break;
    case FC_SUBMIT:
    case FC_RESET:
    case FC_BUTTON: {
        const char *label = v;
        if (label[0] == '\0') {
            label = kind == FC_SUBMIT ? "Submit" : (kind == FC_RESET ? "Reset" : "Button");
        }
        form_control_set_value(control, label);
        form_control_set_default_value(control, label);
        form_control_set_label(control, label);
        break;
    }
    case FC_IMAGE:
        form_control_set_value(control, v);
        form_control_set_default_value(control, v);
        form_control_set_label(control, "[image]");
        break;
    case FC_HIDDEN:
        form_control_set_value(control, v);
        form_control_set_default_value(control, v);
        break;
    default:
        break;
    }
    attach_control_dom(b, tok, control);
    add_control_run(b, control);
}

struct table_cell *table_row_add_cell(struct table_row *row);

static struct table_cell *parse_create_cell(struct parser *p, const struct html_token *tok,
                                            struct table_row *row)
{
    if (p->b.table_cells_created >= HTML_MAX_TABLE_CELLS) {
        return NULL;
    }
    struct table_cell *cell = table_row_add_cell(row);
    if (cell == NULL) {
        return NULL;
    }
    p->b.table_cells_created++;
    const char *colspan = html_tok_attr(tok, "colspan");
    const char *rowspan = html_tok_attr(tok, "rowspan");
    cell->colspan = parse_int_attr(colspan, 1, 1, 64);
    cell->rowspan = parse_int_attr(rowspan, 1, 1, 200);
    bool th = strcmp(tok->name, "th") == 0;
    cell->align = parse_halign_attr(html_tok_attr(tok, "align"),
                                    th ? HALIGN_CENTER : HALIGN_LEFT);
    cell->valign = parse_valign_attr(html_tok_attr(tok, "valign"), VALIGN_TOP);
    parse_width_attr(html_tok_attr(tok, "width"), &cell->width, &cell->width_pct);
    const char *bg = html_tok_attr(tok, "bgcolor");
    uint32_t rgb = 0;
    if (bg != NULL && bg[0] != '\0' && html_parse_color(bg, &rgb)) {
        cell->bg_color = DOC_COLOR_SET | rgb;
    }
    return cell;
}

static bool is_table_structural(const struct parser *p)
{
    if (p->nframes <= 0) {
        return false;
    }
    enum frame_kind kind = p->frames[p->nframes - 1].kind;
    return kind == FRAME_TABLE || kind == FRAME_TABLE_SECTION || kind == FRAME_TABLE_ROW;
}

static struct parse_frame *current_table_frame(struct parser *p)
{
    for (int i = p->nframes - 1; i >= 0; i--) {
        if (p->frames[i].kind == FRAME_TABLE) {
            return &p->frames[i];
        }
    }
    return NULL;
}

static void pop_until_table_level(struct parser *p)
{
    while (p->nframes > 0) {
        enum frame_kind kind = p->frames[p->nframes - 1].kind;
        if (kind == FRAME_TABLE) {
            break;
        }
        pop_frame(p);
    }
}

static void pop_until_row_level(struct parser *p)
{
    while (p->nframes > 0) {
        enum frame_kind kind = p->frames[p->nframes - 1].kind;
        if (kind == FRAME_TABLE || kind == FRAME_TABLE_SECTION ||
            kind == FRAME_TABLE_ROW) {
            break;
        }
        pop_frame(p);
    }
}

static struct parse_frame *nearest_select(struct parser *p)
{
    for (int i = p->nframes - 1; i >= 0; i--) {
        if (p->frames[i].kind == FRAME_SELECT) {
            return &p->frames[i];
        }
    }
    return NULL;
}

static struct parse_frame *nearest_option(struct parser *p)
{
    for (int i = p->nframes - 1; i >= 0; i--) {
        if (p->frames[i].kind == FRAME_OPTION) {
            return &p->frames[i];
        }
        if (p->frames[i].kind == FRAME_SELECT) {
            return NULL;
        }
    }
    return NULL;
}

static struct parse_frame *nearest_button(struct parser *p)
{
    for (int i = p->nframes - 1; i >= 0; i--) {
        if (p->frames[i].kind == FRAME_BUTTON) {
            return &p->frames[i];
        }
    }
    return NULL;
}

static struct parse_frame *push_frame(struct parser *p, enum frame_kind kind,
                                      const char *tag)
{
    if (p->nframes >= HTML_MAX_DEPTH) {
        return NULL;
    }
    struct parse_frame *fr = &p->frames[p->nframes++];
    dmfm_memset(fr, 0, sizeof(*fr));
    fr->kind = kind;
    fr->saved_style = p->style;
    fr->saved_in_pre = p->b.in_pre;
    fr->prev_parent = p->b.current_parent_element;
    fr->prev_pending = p->b.pending_element;
    fr->saved_form = p->b.form;
    if (tag != NULL) {
        snprintf(fr->tag, sizeof(fr->tag), "%s", tag);
    }
    return fr;
}

static void free_frame_state(struct parser *p, struct parse_frame *fr)
{
    (void)p;
    if (fr->aux != NULL) {
        DMFM_FREE(fr->aux);
    }
}

static void finalize_option(struct parser *p, struct parse_frame *fr)
{
    if (fr->control != NULL) {
        const char *label = p->option_buf;
        const char *value = fr->aux != NULL ? fr->aux : label;
        struct form_option *opt = form_control_add_option(fr->control, label, value);
        if (opt != NULL) {
            opt->selected = fr->flag;
            opt->default_selected = fr->flag;
        }
    }
    p->option_len = 0;
    p->option_pending = false;
    p->option_buf[0] = '\0';
}

static void finalize_select(struct parser *p, struct parse_frame *fr)
{
    struct form_control *control = fr->control;
    if (control == NULL) {
        return;
    }
    if (control->noptions > 0) {
        int selected = -1;
        for (int i = 0; i < control->noptions; i++) {
            if (control->options[i].selected) {
                selected = i;
            }
        }
        if (selected < 0) {
            selected = 0;
        }
        form_control_select_option(control, selected);
        for (int i = 0; i < control->noptions; i++) {
            control->options[i].default_selected = control->options[i].selected;
        }
        const char *val = form_control_selected_value(control);
        form_control_set_value(control, val);
        form_control_set_default_value(control, val);
    }
    add_control_run(&p->b, control);
}

static void finalize_button(struct parser *p, struct parse_frame *fr)
{
    struct form_control *control = fr->control;
    if (control == NULL) {
        return;
    }
    const char *label = p->button_buf;
    const char *v = fr->aux != NULL ? fr->aux : label;
    form_control_set_value(control, v);
    form_control_set_default_value(control, v);
    if (label[0] != '\0') {
        form_control_set_label(control, label);
    } else if (v[0] != '\0') {
        form_control_set_label(control, v);
    }
    add_control_run(&p->b, control);
}

static void finalize_textarea(struct parser *p, struct parse_frame *fr)
{
    if (fr->control == NULL) {
        return;
    }
    p->textarea_buf[p->textarea_len] = '\0';
    form_control_set_value(fr->control, p->textarea_buf);
    form_control_set_default_value(fr->control, p->textarea_buf);
    add_control_run(&p->b, fr->control);
}

static void close_frame(struct parser *p, struct parse_frame *fr)
{
    struct builder *b = &p->b;
    switch (fr->kind) {
    case FRAME_BLOCK:
    case FRAME_BLOCK_GROUP:
    case FRAME_TABLE:
    case FRAME_PRE:
        finish_block(b);
        if (fr->kind == FRAME_PRE) {
            b->in_pre = fr->saved_in_pre;
        }
        break;
    case FRAME_FORM:
        finish_block(b);
        b->form = fr->saved_form;
        break;
    case FRAME_TABLE_CELL:
    case FRAME_TABLE_CAPTION:
        finish_block(b);
        b->target = fr->saved_target;
        b->cur = fr->saved_cur;
        b->pending_kind = fr->saved_pending;
        b->in_pre = fr->saved_in_pre;
        break;
    case FRAME_OPTION:
        finalize_option(p, fr);
        break;
    case FRAME_SELECT:
        finalize_select(p, fr);
        break;
    case FRAME_BUTTON:
        finalize_button(p, fr);
        break;
    case FRAME_TEXTAREA:
        finalize_textarea(p, fr);
        break;
    case FRAME_TITLE:
        if (fr->flag) {
            size_t end = p->title_len;
            while (end > 0 && p->title_buf[end - 1] == ' ') {
                end--;
            }
            p->title_buf[end] = '\0';
            size_t start = 0;
            while (p->title_buf[start] == ' ') {
                start++;
            }
            if (p->title_buf[start] != '\0') {
                const char *t = doc_strdup_len(p->doc, p->title_buf + start,
                                               end - start);
                if (t != NULL) {
                    p->doc->title = t;
                }
            }
        }
        break;
    case FRAME_SUPPRESS:
        if (p->suppress_depth > 0) {
            p->suppress_depth--;
        }
        break;
    case FRAME_HEAD:
        p->head_active = false;
        break;
    case FRAME_TERMINAL:
        finish_block(b);
        if (fr->terminal != NULL && p->terminal_title_len > 0) {
            fr->terminal->terminal_title =
                doc_strdup_len(p->doc, p->terminal_title, p->terminal_title_len);
        }
        b->target = fr->saved_target;
        b->cur = fr->saved_cur;
        b->pending_kind = fr->saved_pending;
        b->in_pre = fr->saved_in_pre;
        p->terminal_title_len = 0;
        p->terminal_title_pending = false;
        p->terminal_title[0] = '\0';
        break;
    case FRAME_TERMINAL_BODY:
        finish_block(b);
        break;
    case FRAME_TERMINAL_BAR:
    case FRAME_TERMINAL_TITLE:
    case FRAME_TERMINAL_IGNORE:
    case FRAME_STYLE:
    default:
        break;
    }
    if (fr->dom != NULL) {
        b->current_parent_element = fr->prev_parent;
        b->pending_element = fr->prev_pending;
    }
    p->style = fr->saved_style;
    free_frame_state(p, fr);
}

static void pop_frame(struct parser *p)
{
    if (p->nframes <= 0) {
        return;
    }
    struct parse_frame *fr = &p->frames[p->nframes - 1];
    p->nframes--;
    close_frame(p, fr);
}

static void close_to_index(struct parser *p, int index)
{
    while (p->nframes > index) {
        pop_frame(p);
    }
}

static void close_all_frames(struct parser *p)
{
    while (p->nframes > 0) {
        pop_frame(p);
    }
}

static void close_tag(struct parser *p, const char *tag)
{
    for (int i = p->nframes - 1; i >= 0; i--) {
        if (strcmp(p->frames[i].tag, tag) == 0) {
            close_to_index(p, i);
            return;
        }
    }
}

static bool find_open_frame_tag(const struct parser *p, const char *tag,
                                enum frame_kind stop_kind, int *out_index)
{
    for (int i = p->nframes - 1; i >= 0; i--) {
        if (p->frames[i].kind == stop_kind) {
            return false;
        }
        if (strcmp(p->frames[i].tag, tag) == 0) {
            *out_index = i;
            return true;
        }
    }
    return false;
}

static void auto_close_tag(struct parser *p, const char *tag)
{
    int index = -1;
    if (!find_open_frame_tag(p, tag, FRAME_TABLE_CELL, &index)) {
        return;
    }
    close_to_index(p, index);
}

static void auto_close_paragraph(struct parser *p)
{
    auto_close_tag(p, "p");
}

static void auto_close_li(struct parser *p)
{
    static const char *const li[] = {"li"};
    int index = -1;
    for (int i = p->nframes - 1; i >= 0; i--) {
        enum frame_kind kind = p->frames[i].kind;
        if (kind == FRAME_TABLE_CELL || kind == FRAME_TABLE_CAPTION) {
            return;
        }
        if (strcmp(p->frames[i].tag, "ul") == 0 ||
            strcmp(p->frames[i].tag, "ol") == 0 ||
            strcmp(p->frames[i].tag, "menu") == 0 ||
            strcmp(p->frames[i].tag, "dir") == 0) {
            return;
        }
        if (strcmp(p->frames[i].tag, "li") == 0) {
            index = i;
            break;
        }
    }
    if (index >= 0) {
        close_to_index(p, index);
    }
    (void)li;
}

static void auto_close_dt_dd(struct parser *p)
{
    for (int i = p->nframes - 1; i >= 0; i--) {
        enum frame_kind kind = p->frames[i].kind;
        if (kind == FRAME_TABLE_CELL || kind == FRAME_TABLE_CAPTION) {
            return;
        }
        const char *tag = p->frames[i].tag;
        if (strcmp(tag, "dl") == 0) {
            return;
        }
        if (strcmp(tag, "dt") == 0 || strcmp(tag, "dd") == 0) {
            close_to_index(p, i);
            return;
        }
    }
}

static void auto_close_heading(struct parser *p)
{
    for (int i = p->nframes - 1; i >= 0; i--) {
        enum frame_kind kind = p->frames[i].kind;
        if (kind == FRAME_TABLE_CELL || kind == FRAME_TABLE_CAPTION ||
            kind == FRAME_BLOCK_GROUP || kind == FRAME_FORM) {
            return;
        }
        const char *tag = p->frames[i].tag;
        if ((tag[0] == 'h' && tag[1] >= '1' && tag[1] <= '6' && tag[2] == '\0')) {
            close_to_index(p, i);
            return;
        }
    }
}


static void begin_block_dom(struct builder *b, struct parse_frame *fr,
                            const struct html_token *tok)
{
    if (fr != NULL && is_dom_block_tag(tok->name)) {
        struct dom_element *dom = create_dom_element(b, tok);
        if (dom != NULL) {
            fr->dom = dom;
            b->current_parent_element = dom->element_id;
            b->pending_element = dom;
        }
    }
}

static void open_terminal(struct parser *p, const struct html_token *tok)
{
    struct builder *b = &p->b;
    auto_close_paragraph(p);
    finish_block(b);
    struct parse_frame *fr = push_frame(p, FRAME_TERMINAL, tok->name);
    if (fr == NULL) {
        return;
    }
    begin_block_dom(b, fr, tok);
    struct block *win = parser_add_block(b, b->target, BLOCK_TERMINAL);
    if (win == NULL) {
        return;
    }
    if (b->pending_element != NULL) {
        doc_block_assign_element(win, b->pending_element);
        b->pending_element = NULL;
    }
    fr->terminal = win;
    fr->saved_target = b->target;
    fr->saved_cur = b->cur;
    fr->saved_pending = b->pending_kind;
    fr->saved_in_pre = b->in_pre;
    fr->restore_layout = true;
    b->target = &win->children;
    b->cur = NULL;
    b->pending_kind = BLOCK_P;
    b->in_pre = false;
    p->terminal_title_len = 0;
    p->terminal_title_pending = false;
    p->terminal_title[0] = '\0';
}

static void open_terminal_bar(struct parser *p, const struct html_token *tok)
{
    auto_close_paragraph(p);
    finish_block(&p->b);
    push_frame(p, FRAME_TERMINAL_BAR, tok->name);
}

static void open_terminal_body(struct parser *p, const struct html_token *tok)
{
    auto_close_paragraph(p);
    finish_block(&p->b);
    push_frame(p, FRAME_TERMINAL_BODY, tok->name);
}

static void open_block_common(struct parser *p, const struct html_token *tok,
                              enum block_kind pending_kind, bool pre,
                              enum frame_kind kind)
{
    struct builder *b = &p->b;
    finish_block(b);
    struct parse_frame *fr = push_frame(p, kind, tok->name);
    if (fr == NULL) {
        return;
    }
    begin_block_dom(b, fr, tok);
    b->pending_kind = pending_kind;
    if (pre) {
        b->in_pre = true;
    }
    ensure_block(b);
}

static void open_hr(struct parser *p, const struct html_token *tok)
{
    struct builder *b = &p->b;
    finish_block(b);
    struct parse_frame fr;
    dmfm_memset(&fr, 0, sizeof(fr));
    fr.saved_style = p->style;
    fr.saved_in_pre = b->in_pre;
    fr.prev_parent = b->current_parent_element;
    fr.prev_pending = b->pending_element;
    begin_block_dom(b, &fr, tok);
    b->pending_kind = BLOCK_HR;
    ensure_block(b);
    finish_block(b);
    if (fr.dom != NULL) {
        b->current_parent_element = fr.prev_parent;
        b->pending_element = fr.prev_pending;
    }
}

static void open_pre(struct parser *p, const struct html_token *tok)
{
    open_block_common(p, tok, BLOCK_PRE, true, FRAME_PRE);
}

static void handle_img(struct parser *p, const struct html_token *tok)
{
    struct builder *b = &p->b;
    const char *alt_val = html_tok_attr(tok, "alt");
    if (alt_val == NULL) {
        alt_val = "";
    }
    const char *src = html_tok_attr(tok, "src");
    if (src == NULL || src[0] == '\0') {
        add_placeholder(b, "[", alt_val[0] != '\0' ? alt_val : "image", "]", &p->style);
        return;
    }
    struct url u;
    char err[128];
    char abs_url[URL_MAX];
    if (url_resolve(b->base_url, src, &u, err, sizeof(err)) != 0 ||
        (strcmp(u.scheme, "http") != 0 && strcmp(u.scheme, "https") != 0 &&
         !offline_url_is_pages(&u)) ||
        url_to_string(&u, abs_url, sizeof(abs_url)) != 0) {
        add_placeholder(b, "[", alt_val[0] != '\0' ? alt_val : "image", "]", &p->style);
        return;
    }
    int aw = parse_dim_attr(html_tok_attr(tok, "width"));
    int ah = parse_dim_attr(html_tok_attr(tok, "height"));
    char align = parse_align_attr(html_tok_attr(tok, "align"));
    int hspace = parse_space_attr(html_tok_attr(tok, "hspace"));
    int vspace = parse_space_attr(html_tok_attr(tok, "vspace"));
    const char *border_attr = html_tok_attr(tok, "border");
    bool border = html_tok_has_attr(tok, "border") &&
                  (border_attr == NULL || border_attr[0] == '\0' ||
                   atoi(border_attr) > 0);
    struct image *img = find_or_create_image(b, tok, abs_url, alt_val, aw, ah, align,
                                             hspace, vspace, border);
    if (img == NULL) {
        add_placeholder(b, "[", alt_val[0] != '\0' ? alt_val : "image", "]", &p->style);
        return;
    }
    struct block *block = ensure_block(b);
    if (block != NULL) {
        block_add_image_run(block, img, p->style.href);
    }
}

static void handle_textarea_start(struct parser *p, const struct html_token *tok)
{
    struct builder *b = &p->b;
    struct form_control *control = new_control(b, FC_TEXTAREA);
    if (control == NULL) {
        push_frame(p, FRAME_SUPPRESS, tok->name);
        p->suppress_depth++;
        html_tok_set_raw(&p->tok, tok->name);
        return;
    }
    const char *name = html_tok_attr(tok, "name");
    if (name != NULL) {
        form_control_set_name(control, name);
    }
    control->rows = parse_int_attr(html_tok_attr(tok, "rows"), 4, 1, 100);
    control->cols = parse_int_attr(html_tok_attr(tok, "cols"), 40, 1, 200);
    control->size = control->cols;
    control->disabled = html_tok_has_attr(tok, "disabled");
    attach_control_dom(b, tok, control);
    struct parse_frame *fr = push_frame(p, FRAME_TEXTAREA, tok->name);
    if (fr == NULL) {
        add_control_run(b, control);
        return;
    }
    fr->control = control;
    p->textarea_len = 0;
    p->textarea_buf[0] = '\0';
    html_tok_set_raw(&p->tok, "textarea");
}

static void handle_select_start(struct parser *p, const struct html_token *tok)
{
    struct builder *b = &p->b;
    struct form_control *control = new_control(b, FC_SELECT);
    if (control == NULL) {
        push_frame(p, FRAME_SELECT_MARK, tok->name);
        return;
    }
    const char *name = html_tok_attr(tok, "name");
    if (name != NULL) {
        form_control_set_name(control, name);
    }
    control->disabled = html_tok_has_attr(tok, "disabled");
    control->size = parse_int_attr(html_tok_attr(tok, "size"), 1, 1, 100);
    attach_control_dom(b, tok, control);
    struct parse_frame *fr = push_frame(p, FRAME_SELECT, tok->name);
    if (fr == NULL) {
        add_control_run(b, control);
        return;
    }
    fr->control = control;
}

static void handle_option_start(struct parser *p, const struct html_token *tok)
{
    int option_index = -1;
    for (int i = p->nframes - 1; i >= 0; i--) {
        if (p->frames[i].kind == FRAME_SELECT) {
            break;
        }
        if (p->frames[i].kind == FRAME_OPTION) {
            option_index = i;
            break;
        }
    }
    if (option_index >= 0) {
        close_to_index(p, option_index);
    }
    struct parse_frame *sel = nearest_select(p);
    if (sel == NULL) {
        return;
    }
    struct parse_frame *fr = push_frame(p, FRAME_OPTION, tok->name);
    if (fr == NULL) {
        return;
    }
    fr->control = sel->control;
    const char *val = html_tok_attr(tok, "value");
    if (val != NULL && val[0] != '\0') {
        fr->aux = dmfm_strdup(val);
    }
    fr->flag = html_tok_has_attr(tok, "selected");
    p->option_len = 0;
    p->option_pending = false;
    p->option_buf[0] = '\0';
}

static void handle_select_mark(struct parser *p, const struct html_token *tok)
{
    if (strcmp(tok->name, "optgroup") == 0) {
        int option_index = -1;
        for (int i = p->nframes - 1; i >= 0; i--) {
            if (p->frames[i].kind == FRAME_SELECT) {
                break;
            }
            if (p->frames[i].kind == FRAME_OPTION) {
                option_index = i;
                break;
            }
        }
        if (option_index >= 0) {
            close_to_index(p, option_index);
        }
    }
    push_frame(p, FRAME_SELECT_MARK, tok->name);
}

static void handle_button_start(struct parser *p, const struct html_token *tok)
{
    struct builder *b = &p->b;
    const char *type = html_tok_attr(tok, "type");
    enum form_control_kind kind = FC_SUBMIT;
    if (type != NULL) {
        if (strcasecmp(type, "reset") == 0) {
            kind = FC_RESET;
        } else if (strcasecmp(type, "button") == 0) {
            kind = FC_BUTTON;
        }
    }
    struct form_control *control = new_control(b, kind);
    if (control == NULL) {
        push_frame(p, FRAME_BUTTON_MARK, tok->name);
        p->button_len = 0;
        return;
    }
    const char *name = html_tok_attr(tok, "name");
    if (name != NULL) {
        form_control_set_name(control, name);
    }
    control->disabled = html_tok_has_attr(tok, "disabled");
    attach_control_dom(b, tok, control);
    struct parse_frame *fr = push_frame(p, FRAME_BUTTON, tok->name);
    if (fr == NULL) {
        add_control_run(b, control);
        return;
    }
    fr->control = control;
    const char *val = html_tok_attr(tok, "value");
    if (val != NULL && val[0] != '\0') {
        fr->aux = dmfm_strdup(val);
    }
    p->button_len = 0;
    p->button_pending = false;
    p->button_buf[0] = '\0';
}

static void start_suppress(struct parser *p, const struct html_token *tok)
{
    if (is_void_tag(tok->name)) {
        return;
    }
    struct parse_frame *fr = push_frame(p, FRAME_SUPPRESS, tok->name);
    if (fr == NULL) {
        return;
    }
    p->suppress_depth++;
    if (strcmp(tok->name, "script") == 0 || strcmp(tok->name, "style") == 0 ||
        strcmp(tok->name, "title") == 0 || strcmp(tok->name, "textarea") == 0) {
        html_tok_set_raw(&p->tok, tok->name);
    }
}

static void handle_script_start(struct parser *p, const struct html_token *tok)
{
    struct builder *b = &p->b;
    const char *type = html_tok_attr(tok, "type");
    bool crust = type != NULL && strcasecmp(type, "text/crustscript") == 0;
    bool collect = false;
    if (crust) {
        const char *src = html_tok_attr(tok, "src");
        if (src != NULL && src[0] != '\0') {
            if (b->doc->nscripts < HTML_MAX_SCRIPTS) {
                struct url u;
                char err[128];
                char abs_url[URL_MAX];
                if (url_resolve(b->base_url, src, &u, err, sizeof(err)) == 0 &&
                    (url_is_http(&u) || offline_url_is_pages(&u)) &&
                    url_to_string(&u, abs_url, sizeof(abs_url)) == 0) {
                    doc_add_external_script(b->doc, abs_url);
                } else {
                    doc_add_external_script(b->doc, src);
                }
            }
        } else {
            collect = true;
        }
    }
    struct parse_frame *fr = push_frame(p, FRAME_SCRIPT, tok->name);
    if (fr != NULL) {
        fr->flag = collect;
    }
    html_tok_set_raw(&p->tok, "script");
}

static void handle_title_start(struct parser *p, const struct html_token *tok)
{
    struct parse_frame *fr = push_frame(p, FRAME_TITLE, tok->name);
    if (fr != NULL) {
        if (!p->title_seen) {
            p->title_seen = true;
            fr->flag = true;
            p->title_len = 0;
            p->title_buf[0] = '\0';
        }
    }
    html_tok_set_raw(&p->tok, "title");
}

static void handle_style_start(struct parser *p, const struct html_token *tok)
{
    start_suppress(p, tok);
}

static void handle_head_start(struct parser *p, const struct html_token *tok)
{
    struct parse_frame *fr = push_frame(p, FRAME_HEAD, tok->name);
    if (fr != NULL) {
        p->head_active = true;
    }
}

static void handle_body_start(struct parser *p, const struct html_token *tok)
{
    struct builder *b = &p->b;
    if (!p->body_seen) {
        p->body_seen = true;
        const char *a = html_tok_attr(tok, "bgcolor");
        uint32_t rgb = 0;
        if (a != NULL && html_parse_color(a, &rgb)) {
            b->doc->bg_color = DOC_COLOR_SET | rgb;
        }
        if ((a = html_tok_attr(tok, "text")) != NULL && html_parse_color(a, &rgb)) {
            b->doc->text_color = DOC_COLOR_SET | rgb;
        }
        if ((a = html_tok_attr(tok, "link")) != NULL && html_parse_color(a, &rgb)) {
            b->doc->link_color = DOC_COLOR_SET | rgb;
        }
        a = html_tok_attr(tok, "onload");
        if (a != NULL && a[0] != '\0') {
            const char *onload = doc_strdup_len(b->doc, a, strlen(a));
            if (onload != NULL) {
                b->doc->body_onload = onload;
            }
        }
    }
    push_frame(p, FRAME_TRANSPARENT, tok->name);
}

static void open_form(struct parser *p, const struct html_token *tok)
{
    struct builder *b = &p->b;
    if (b->form != NULL) {
        push_frame(p, FRAME_TRANSPARENT, tok->name);
        return;
    }
    finish_block(b);
    struct form *form = NULL;
    if (b->doc->nforms < HTML_MAX_FORMS) {
        form = doc_add_form(b->doc);
    }
    if (form != NULL) {
        const char *action = html_tok_attr(tok, "action");
        if (action != NULL) {
            form_set_action(form, action);
        }
        const char *method = html_tok_attr(tok, "method");
        form_set_method(form, method != NULL ? method : "get");
        const char *name = html_tok_attr(tok, "name");
        if (name != NULL) {
            form_set_name(form, name);
        }
        attach_form_dom(b, tok, form);
    }
    struct parse_frame *fr = push_frame(p, FRAME_FORM, tok->name);
    if (fr != NULL) {
        fr->saved_form = b->form;
    }
    if (form != NULL) {
        b->form = form;
    }
    finish_block(b);
}

static void open_table(struct parser *p, const struct html_token *tok)
{
    struct builder *b = &p->b;
    finish_block(b);
    struct parse_frame *fr = push_frame(p, FRAME_TABLE, tok->name);
    if (fr == NULL) {
        return;
    }
    begin_block_dom(b, fr, tok);
    struct block *tb = parser_add_block(b, b->target, BLOCK_TABLE);
    if (tb == NULL) {
        return;
    }
    if (b->pending_element != NULL) {
        doc_block_assign_element(tb, b->pending_element);
        b->pending_element = NULL;
    }
    struct table *table = doc_table_create(b->doc);
    if (table == NULL) {
        return;
    }
    tb->table = table;
    fr->table = table;
    table->border = parse_border_attr(html_tok_has_attr(tok, "border"),
                                      html_tok_attr(tok, "border"));
    if (html_tok_has_attr(tok, "cellpadding")) {
        table->cellpadding = parse_int_attr(html_tok_attr(tok, "cellpadding"), 1, 0, 64);
    }
    if (html_tok_has_attr(tok, "cellspacing")) {
        table->cellspacing = parse_int_attr(html_tok_attr(tok, "cellspacing"), 2, 0, 64);
    }
    parse_width_attr(html_tok_attr(tok, "width"), &table->width, &table->width_pct);
    table->align = parse_halign_attr(html_tok_attr(tok, "align"), HALIGN_LEFT);
    const char *bg = html_tok_attr(tok, "bgcolor");
    uint32_t rgb = 0;
    if (bg != NULL && bg[0] != '\0' && html_parse_color(bg, &rgb)) {
        table->bg_color = DOC_COLOR_SET | rgb;
    }
}

static void open_table_section(struct parser *p, const struct html_token *tok)
{
    pop_until_table_level(p);
    struct parse_frame *table_fr = current_table_frame(p);
    if (table_fr == NULL) {
        return;
    }
    struct parse_frame *fr = push_frame(p, FRAME_TABLE_SECTION, tok->name);
    if (fr != NULL) {
        fr->table = table_fr->table;
    }
}

static void pop_until_section_or_table(struct parser *p)
{
    while (p->nframes > 0) {
        enum frame_kind kind = p->frames[p->nframes - 1].kind;
        if (kind == FRAME_TABLE || kind == FRAME_TABLE_SECTION) {
            break;
        }
        pop_frame(p);
    }
}

static void open_table_row(struct parser *p, const struct html_token *tok)
{
    pop_until_section_or_table(p);
    struct parse_frame *table_fr = current_table_frame(p);
    if (table_fr == NULL || table_fr->table == NULL) {
        return;
    }
    struct table *table = table_fr->table;
    if (table->nrows >= HTML_MAX_TABLE_ROWS) {
        return;
    }
    struct table_row *row = table_add_row(table);
    if (row == NULL) {
        return;
    }
    struct parse_frame *fr = push_frame(p, FRAME_TABLE_ROW, tok->name);
    if (fr != NULL) {
        fr->table = table;
        fr->row = row;
    }
}

static struct parse_frame *ensure_table_row(struct parser *p)
{
    if (p->nframes > 0 && p->frames[p->nframes - 1].kind == FRAME_TABLE_ROW) {
        return &p->frames[p->nframes - 1];
    }
    struct html_token fake;
    dmfm_memset(&fake, 0, sizeof(fake));
    snprintf(fake.name, sizeof(fake.name), "%s", "tr");
    open_table_row(p, &fake);
    if (p->nframes > 0 && p->frames[p->nframes - 1].kind == FRAME_TABLE_ROW) {
        return &p->frames[p->nframes - 1];
    }
    return NULL;
}

static void open_table_cell(struct parser *p, const struct html_token *tok)
{
    pop_until_row_level(p);
    struct parse_frame *row_fr = NULL;
    if (p->nframes > 0 && p->frames[p->nframes - 1].kind == FRAME_TABLE_ROW) {
        row_fr = &p->frames[p->nframes - 1];
    } else {
        row_fr = ensure_table_row(p);
    }
    if (row_fr == NULL || row_fr->row == NULL) {
        return;
    }
    struct table_cell *cell = parse_create_cell(p, tok, row_fr->row);
    if (cell == NULL) {
        return;
    }
    struct builder *b = &p->b;
    struct parse_frame *fr = push_frame(p, FRAME_TABLE_CELL, tok->name);
    if (fr == NULL) {
        return;
    }
    fr->saved_target = b->target;
    fr->saved_cur = b->cur;
    fr->saved_pending = b->pending_kind;
    fr->saved_in_pre = b->in_pre;
    fr->restore_layout = true;
    fr->cell = cell;
    if (row_fr != NULL) {
        fr->table = row_fr->table;
    }
    b->target = &cell->blocks;
    b->cur = NULL;
    b->pending_kind = BLOCK_P;
    b->in_pre = false;
    if (strcmp(tok->name, "th") == 0) {
        p->style.bold = true;
    }
}

static void open_table_caption(struct parser *p, const struct html_token *tok)
{
    pop_until_table_level(p);
    struct parse_frame *table_fr = current_table_frame(p);
    if (table_fr == NULL || table_fr->table == NULL) {
        return;
    }
    struct builder *b = &p->b;
    struct parse_frame *fr = push_frame(p, FRAME_TABLE_CAPTION, tok->name);
    if (fr == NULL) {
        return;
    }
    fr->saved_target = b->target;
    fr->saved_cur = b->cur;
    fr->saved_pending = b->pending_kind;
    fr->saved_in_pre = b->in_pre;
    fr->restore_layout = true;
    fr->table = table_fr->table;
    b->target = &table_fr->table->caption;
    b->cur = NULL;
    b->pending_kind = BLOCK_CENTER;
    b->in_pre = false;
}

static void handle_start_in_select(struct parser *p, const struct html_token *tok)
{
    const char *tag = tok->name;
    if (strcmp(tag, "option") == 0) {
        handle_option_start(p, tok);
        return;
    }
    if (strcmp(tag, "script") == 0 || strcmp(tag, "style") == 0 ||
        strcmp(tag, "template") == 0 || strcmp(tag, "noscript") == 0) {
        start_suppress(p, tok);
        return;
    }
    if (is_void_tag(tag)) {
        return;
    }
    handle_select_mark(p, tok);
    if (strcmp(tag, "title") == 0 || strcmp(tag, "textarea") == 0) {
        html_tok_set_raw(&p->tok, tag);
    }
}

static void handle_start_in_button(struct parser *p, const struct html_token *tok)
{
    const char *tag = tok->name;
    if (strcmp(tag, "script") == 0 || strcmp(tag, "style") == 0 ||
        strcmp(tag, "template") == 0 || strcmp(tag, "noscript") == 0) {
        start_suppress(p, tok);
        return;
    }
    if (is_void_tag(tag)) {
        return;
    }
    push_frame(p, FRAME_BUTTON_MARK, tag);
    if (strcmp(tag, "title") == 0 || strcmp(tag, "textarea") == 0) {
        html_tok_set_raw(&p->tok, tag);
    }
}

static void handle_start_in_suppress(struct parser *p, const struct html_token *tok)
{
    if (is_void_tag(tok->name)) {
        if (strcmp(tok->name, "param") == 0 || strcmp(tok->name, "source") == 0 ||
            strcmp(tok->name, "track") == 0) {
            return;
        }
        return;
    }
    struct parse_frame *fr = push_frame(p, FRAME_SUPPRESS, tok->name);
    if (fr != NULL) {
        p->suppress_depth++;
    }
    if (strcmp(tok->name, "script") == 0 || strcmp(tok->name, "style") == 0 ||
        strcmp(tok->name, "title") == 0 || strcmp(tok->name, "textarea") == 0) {
        html_tok_set_raw(&p->tok, tok->name);
    }
}

static void close_head(struct parser *p)
{
    for (int i = p->nframes - 1; i >= 0; i--) {
        if (p->frames[i].kind == FRAME_HEAD) {
            close_to_index(p, i);
            return;
        }
    }
    p->head_active = false;
}

static bool head_allowed_tag(const char *tag)
{
    return strcmp(tag, "title") == 0 || strcmp(tag, "base") == 0 ||
           strcmp(tag, "script") == 0 || strcmp(tag, "style") == 0 ||
           strcmp(tag, "meta") == 0 || strcmp(tag, "link") == 0 ||
           strcmp(tag, "noscript") == 0 || strcmp(tag, "template") == 0 ||
           strcmp(tag, "head") == 0 || strcmp(tag, "html") == 0;
}

static void handle_style_element_open(struct parser *p, const struct html_token *tok)
{
    struct parse_frame *fr = push_frame(p, FRAME_STYLE, tok->name);
    if (fr == NULL) {
        return;
    }
    struct style_state s2 = p->style;
    const char *tag = tok->name;
    if (strcmp(tag, "a") == 0) {
        resolve_link(&p->b, tok, &s2);
    } else if (strcmp(tag, "b") == 0 || strcmp(tag, "strong") == 0) {
        s2.bold = true;
    } else if (strcmp(tag, "small") == 0 || strcmp(tag, "sub") == 0 ||
               strcmp(tag, "sup") == 0) {
        s2.small = true;
    } else if (strcmp(tag, "code") == 0 || strcmp(tag, "tt") == 0 ||
               strcmp(tag, "kbd") == 0 || strcmp(tag, "samp") == 0 ||
               strcmp(tag, "var") == 0) {
        s2.code = true;
    } else if (strcmp(tag, "u") == 0 || strcmp(tag, "ins") == 0) {
        s2.underline = true;
    } else if (strcmp(tag, "big") == 0) {
        if (s2.font_size < 5) {
            s2.font_size = 5;
        }
    } else if (strcmp(tag, "font") == 0) {
        const char *color = html_tok_attr(tok, "color");
        uint32_t rgb = 0;
        if (color != NULL && color[0] != '\0' && html_parse_color(color, &rgb)) {
            s2.color = DOC_COLOR_SET | rgb;
        }
        const char *size = html_tok_attr(tok, "size");
        if (size != NULL) {
            int fs = parse_font_size(size);
            if (fs > 0) {
                s2.font_size = fs;
            }
        }
    }
    p->style = s2;
}

static void start_style_or_transparent(struct parser *p, const struct html_token *tok)
{
    const char *tag = tok->name;
    bool affects = strcmp(tag, "a") == 0 || strcmp(tag, "b") == 0 ||
                   strcmp(tag, "strong") == 0 || strcmp(tag, "small") == 0 ||
                   strcmp(tag, "sub") == 0 || strcmp(tag, "sup") == 0 ||
                   strcmp(tag, "code") == 0 || strcmp(tag, "tt") == 0 ||
                   strcmp(tag, "kbd") == 0 || strcmp(tag, "samp") == 0 ||
                   strcmp(tag, "var") == 0 || strcmp(tag, "u") == 0 ||
                   strcmp(tag, "ins") == 0 || strcmp(tag, "big") == 0 ||
                   strcmp(tag, "font") == 0;
    if (affects) {
        handle_style_element_open(p, tok);
    } else {
        push_frame(p, FRAME_TRANSPARENT, tag);
    }
}

static void handle_start(struct parser *p, const struct html_token *tok)
{
    struct builder *b = &p->b;
    const char *tag = tok->name;

    if (p->suppress_depth > 0) {
        handle_start_in_suppress(p, tok);
        return;
    }
    if (p->head_active && !head_allowed_tag(tag)) {
        close_head(p);
    }
    if (nearest_select(p) != NULL) {
        handle_start_in_select(p, tok);
        return;
    }
    if (nearest_button(p) != NULL) {
        handle_start_in_button(p, tok);
        return;
    }
    if (in_terminal_bar(p)) {
        if (strcmp(tag, "span") == 0 || strcmp(tag, "div") == 0) {
            if (tok_has_class(tok, "term-title") && !in_terminal_title(p)) {
                push_frame(p, FRAME_TERMINAL_TITLE, tag);
                return;
            }
        }
        if (strcmp(tag, "script") == 0 || strcmp(tag, "style") == 0 ||
            strcmp(tag, "title") == 0 || strcmp(tag, "textarea") == 0) {
            start_suppress(p, tok);
            return;
        }
        if (is_void_tag(tag)) {
            return;
        }
        push_frame(p, FRAME_TERMINAL_IGNORE, tag);
        return;
    }
    if (strcmp(tag, "head") == 0) {
        handle_head_start(p, tok);
        return;
    }
    if (strcmp(tag, "script") == 0) {
        handle_script_start(p, tok);
        return;
    }
    if (strcmp(tag, "style") == 0) {
        handle_style_start(p, tok);
        return;
    }
    if (strcmp(tag, "title") == 0) {
        handle_title_start(p, tok);
        return;
    }
    if (strcmp(tag, "textarea") == 0) {
        handle_textarea_start(p, tok);
        return;
    }
    if (strcmp(tag, "body") == 0) {
        handle_body_start(p, tok);
        return;
    }
    if (strcmp(tag, "html") == 0) {
        push_frame(p, FRAME_TRANSPARENT, tag);
        return;
    }
    if (strcmp(tag, "base") == 0 || strcmp(tag, "meta") == 0 ||
        strcmp(tag, "link") == 0 || strcmp(tag, "wbr") == 0) {
        return;
    }
    if (is_ignored_tag(tag)) {
        start_suppress(p, tok);
        return;
    }
    bool is_table_tag = strcmp(tag, "caption") == 0 || strcmp(tag, "thead") == 0 ||
                        strcmp(tag, "tbody") == 0 || strcmp(tag, "tfoot") == 0 ||
                        strcmp(tag, "tr") == 0 || strcmp(tag, "td") == 0 ||
                        strcmp(tag, "th") == 0;
    if (is_table_tag && current_table_frame(p) != NULL) {
        if (strcmp(tag, "caption") == 0) {
            open_table_caption(p, tok);
            return;
        }
        if (strcmp(tag, "thead") == 0 || strcmp(tag, "tbody") == 0 ||
            strcmp(tag, "tfoot") == 0) {
            open_table_section(p, tok);
            return;
        }
        if (strcmp(tag, "tr") == 0) {
            open_table_row(p, tok);
            return;
        }
        open_table_cell(p, tok);
        return;
    }
    if (strcmp(tag, "table") == 0) {
        if (is_table_structural(p)) {
            start_suppress(p, tok);
            return;
        }
        auto_close_paragraph(p);
        open_table(p, tok);
        return;
    }
    if (is_table_structural(p)) {
        start_suppress(p, tok);
        return;
    }
    if (is_table_tag) {
        auto_close_paragraph(p);
        open_block_common(p, tok, BLOCK_P, false, FRAME_BLOCK);
        return;
    }
    if (strcmp(tag, "br") == 0) {
        add_newline(b);
        return;
    }
    if (strcmp(tag, "img") == 0) {
        handle_img(p, tok);
        return;
    }
    if (strcmp(tag, "input") == 0) {
        parse_input_control(b, tok);
        return;
    }
    if (strcmp(tag, "select") == 0) {
        handle_select_start(p, tok);
        return;
    }
    if (strcmp(tag, "button") == 0) {
        handle_button_start(p, tok);
        return;
    }
    if (strcmp(tag, "form") == 0) {
        auto_close_paragraph(p);
        open_form(p, tok);
        return;
    }
    if (strcmp(tag, "h1") == 0 || strcmp(tag, "h2") == 0 ||
        strcmp(tag, "h3") == 0 || strcmp(tag, "h4") == 0 ||
        strcmp(tag, "h5") == 0 || strcmp(tag, "h6") == 0) {
        auto_close_paragraph(p);
        auto_close_heading(p);
        enum block_kind kind = BLOCK_H3;
        if (strcmp(tag, "h1") == 0) {
            kind = BLOCK_H1;
        } else if (strcmp(tag, "h2") == 0) {
            kind = BLOCK_H2;
        }
        open_block_common(p, tok, kind, false, FRAME_BLOCK);
        return;
    }
    if (strcmp(tag, "center") == 0) {
        auto_close_paragraph(p);
        open_block_common(p, tok, BLOCK_CENTER, false, FRAME_BLOCK);
        return;
    }
    if (strcmp(tag, "pre") == 0 || strcmp(tag, "listing") == 0 ||
        strcmp(tag, "xmp") == 0 || strcmp(tag, "plaintext") == 0) {
        auto_close_paragraph(p);
        open_pre(p, tok);
        return;
    }
    if (strcmp(tag, "hr") == 0) {
        auto_close_paragraph(p);
        open_hr(p, tok);
        return;
    }
    if (strcmp(tag, "ul") == 0 || strcmp(tag, "ol") == 0 ||
        strcmp(tag, "menu") == 0 || strcmp(tag, "dir") == 0) {
        auto_close_paragraph(p);
        finish_block(b);
        push_frame(p, FRAME_BLOCK_GROUP, tag);
        return;
    }
    if (strcmp(tag, "li") == 0) {
        auto_close_li(p);
        auto_close_paragraph(p);
        open_block_common(p, tok, BLOCK_LIST, false, FRAME_BLOCK);
        return;
    }
    if (strcmp(tag, "dt") == 0 || strcmp(tag, "dd") == 0) {
        auto_close_dt_dd(p);
        auto_close_paragraph(p);
        open_block_common(p, tok, BLOCK_P, false, FRAME_BLOCK);
        return;
    }
    if (strcmp(tag, "div") == 0) {
        if (tok_has_class(tok, "terminal")) {
            open_terminal(p, tok);
            return;
        }
        if (nearest_terminal(p) != NULL) {
            if (tok_has_class(tok, "term-bar")) {
                open_terminal_bar(p, tok);
                return;
            }
            if (tok_has_class(tok, "window-body")) {
                open_terminal_body(p, tok);
                return;
            }
        }
    }
    if (closes_paragraph(tag)) {
        auto_close_paragraph(p);
    }
    if (is_block_tag_name(tag)) {
        if (strcmp(tag, "fieldset") == 0 || strcmp(tag, "legend") == 0 ||
            strcmp(tag, "hgroup") == 0 || strcmp(tag, "blockquote") == 0 ||
            strcmp(tag, "address") == 0 || strcmp(tag, "article") == 0 ||
            strcmp(tag, "section") == 0 || strcmp(tag, "nav") == 0 ||
            strcmp(tag, "aside") == 0 || strcmp(tag, "header") == 0 ||
            strcmp(tag, "footer") == 0 || strcmp(tag, "main") == 0 ||
            strcmp(tag, "figure") == 0 || strcmp(tag, "figcaption") == 0 ||
            strcmp(tag, "details") == 0 || strcmp(tag, "summary") == 0 ||
            strcmp(tag, "dl") == 0 || strcmp(tag, "p") == 0 ||
            strcmp(tag, "div") == 0) {
        open_block_common(p, tok, BLOCK_P, false, FRAME_BLOCK);
        return;
    }
    }
    if (is_void_tag(tag)) {
        return;
    }
    start_style_or_transparent(p, tok);
}

static void handle_end(struct parser *p, const struct html_token *tok)
{
    if (p->overflow_depth > 0) {
        p->overflow_depth--;
        return;
    }
    if (strcmp(tok->name, "head") == 0) {
        close_head(p);
        return;
    }
    if (p->suppress_depth > 0) {
        close_tag(p, tok->name);
        return;
    }
    if (nearest_select(p) != NULL) {
        if (strcmp(tok->name, "option") == 0) {
            for (int i = p->nframes - 1; i >= 0; i--) {
                enum frame_kind kind = p->frames[i].kind;
                if (kind == FRAME_SELECT) {
                    break;
                }
                if (kind == FRAME_OPTION) {
                    close_to_index(p, i);
                    break;
                }
            }
            return;
        }
        if (strcmp(tok->name, "select") == 0) {
            for (int i = p->nframes - 1; i >= 0; i--) {
                if (p->frames[i].kind == FRAME_SELECT) {
                    close_to_index(p, i);
                    break;
                }
            }
            return;
        }
        if (strcmp(tok->name, "optgroup") == 0) {
            close_tag(p, tok->name);
            return;
        }
        close_tag(p, tok->name);
        return;
    }
    if (nearest_button(p) != NULL) {
        if (strcmp(tok->name, "button") == 0) {
            for (int i = p->nframes - 1; i >= 0; i--) {
                if (p->frames[i].kind == FRAME_BUTTON) {
                    close_to_index(p, i);
                    break;
                }
            }
            return;
        }
        close_tag(p, tok->name);
        return;
    }
    if (strcmp(tok->name, "p") == 0) {
        int index = -1;
        if (find_open_frame_tag(p, "p", FRAME_TABLE_CELL, &index)) {
            close_to_index(p, index);
        } else {
            struct block *b = ensure_block(&p->b);
            (void)b;
        }
        return;
    }
    if (strcmp(tok->name, "br") == 0) {
        add_newline(&p->b);
        return;
    }
    close_tag(p, tok->name);
}

static void append_flat_bytes(char *buf, size_t cap, size_t *len, bool *pending,
                              const char *text, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)text[i];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v') {
            if (*len > 0) {
                *pending = true;
            }
            continue;
        }
        if (*pending && *len + 1u < cap) {
            buf[(*len)++] = ' ';
        }
        *pending = false;
        if (*len + 1u < cap) {
            buf[(*len)++] = (char)c;
        }
    }
    if (*len < cap) {
        buf[*len] = '\0';
    }
}

static void handle_text(struct parser *p, const char *text, size_t len)
{
    if (p->overflow_depth > 0 || p->suppress_depth > 0) {
        return;
    }
    if (in_terminal_bar(p)) {
        if (in_terminal_title(p)) {
            append_flat_bytes(p->terminal_title, sizeof(p->terminal_title),
                              &p->terminal_title_len, &p->terminal_title_pending,
                              text, len);
        }
        return;
    }
    if (is_table_structural(p)) {
        return;
    }
    struct parse_frame *select = nearest_select(p);
    if (select != NULL) {
        struct parse_frame *opt = nearest_option(p);
        if (opt != NULL) {
            append_flat_bytes(p->option_buf, sizeof(p->option_buf), &p->option_len,
                              &p->option_pending, text, len);
        }
        return;
    }
    struct parse_frame *button = nearest_button(p);
    if (button != NULL) {
        append_flat_bytes(p->button_buf, sizeof(p->button_buf), &p->button_len,
                          &p->button_pending, text, len);
        return;
    }
    if (p->head_active) {
        return;
    }
    add_text(&p->b, text, len, &p->style);
}

static void handle_raw(struct parser *p, const struct html_token *tok)
{
    if (p->suppress_depth > 0 || p->overflow_depth > 0 || p->nframes <= 0) {
        return;
    }
    struct parse_frame *fr = &p->frames[p->nframes - 1];
    if (strcmp(fr->tag, "title") == 0 && fr->kind == FRAME_TITLE) {
        if (fr->flag && tok->text_len > 0) {
            char decoded[1024];
            size_t n = html_decode_entities(tok->text, tok->text_len, decoded,
                                            sizeof(decoded));
            for (size_t i = 0; i < n; i++) {
                unsigned char c = (unsigned char)decoded[i];
                if (c == '\r' || c == '\n' || c == '\t') {
                    c = ' ';
                }
                if (p->title_len + 1u < sizeof(p->title_buf)) {
                    p->title_buf[p->title_len++] = (char)c;
                }
            }
            p->title_buf[p->title_len] = '\0';
        }
        return;
    }
    if (strcmp(fr->tag, "textarea") == 0 && fr->kind == FRAME_TEXTAREA) {
        if (tok->text_len > 0) {
            char decoded[2048];
            size_t n = html_decode_entities(tok->text, tok->text_len, decoded,
                                            sizeof(decoded));
            for (size_t i = 0; i < n; i++) {
                if (decoded[i] == '\r') {
                    continue;
                }
                if (p->textarea_len + 1u < sizeof(p->textarea_buf)) {
                    p->textarea_buf[p->textarea_len++] = decoded[i];
                }
            }
            p->textarea_buf[p->textarea_len] = '\0';
        }
        return;
    }
    if (strcmp(fr->tag, "script") == 0 && fr->kind == FRAME_SCRIPT) {
        if (fr->flag) {
            struct document *doc = p->doc;
            if (doc->nscripts < HTML_MAX_SCRIPTS && tok->text_len > 0) {
                char *buf = dmfm_malloc(tok->text_len + 1u);
                if (buf != NULL) {
                    size_t n = 0;
                    for (size_t i = 0; i < tok->text_len; i++) {
                        if (tok->text[i] != '\r') {
                            buf[n++] = tok->text[i];
                        }
                    }
                    buf[n] = '\0';
                    if (n > 0) {
                        doc_add_script(doc, buf);
                    }
                    DMFM_FREE(buf);
                }
            }
        }
        return;
    }
    if (fr->kind == FRAME_BUTTON_MARK &&
        (strcmp(fr->tag, "title") == 0 || strcmp(fr->tag, "textarea") == 0)) {
        char decoded[512];
        size_t n = html_decode_entities(tok->text, tok->text_len, decoded,
                                        sizeof(decoded));
        struct parse_frame *button = nearest_button(p);
        struct parse_frame *select = nearest_select(p);
        if (select != NULL) {
            if (nearest_option(p) != NULL) {
                append_flat_bytes(p->option_buf, sizeof(p->option_buf), &p->option_len,
                                  &p->option_pending, decoded, n);
            }
        } else if (button != NULL) {
            append_flat_bytes(p->button_buf, sizeof(p->button_buf), &p->button_len,
                              &p->button_pending, decoded, n);
        }
    }
}

static void scan_base_url(const char *html, size_t len, const char *doc_url,
                          char *base_buf, size_t base_cap)
{
    snprintf(base_buf, base_cap, "%s", doc_url != NULL ? doc_url : "");
    struct html_tokenizer tok;
    html_tok_init(&tok, html, len);
    struct html_token t;
    while (html_tok_next(&tok, &t)) {
        if (t.type == HTML_TOK_START) {
            if (strcmp(t.name, "base") == 0) {
                const char *href = html_tok_attr(&t, "href");
                if (href != NULL && href[0] != '\0') {
                    struct url base_url;
                    char err[128];
                    if (url_resolve(base_buf, href, &base_url, err, sizeof(err)) == 0 &&
                        (url_is_http(&base_url) || offline_url_is_pages(&base_url))) {
                        char abs[URL_MAX];
                        if (url_to_string(&base_url, abs, sizeof(abs)) == 0) {
                            snprintf(base_buf, base_cap, "%s", abs);
                        }
                    }
                }
                break;
            }
            if (strcmp(t.name, "script") == 0 || strcmp(t.name, "style") == 0 ||
                strcmp(t.name, "title") == 0 || strcmp(t.name, "textarea") == 0) {
                html_tok_set_raw(&tok, t.name);
            }
        }
    }
    html_tok_free(&tok);
}

struct document *html_parse_document(const char *html, size_t len, const char *url,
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
    if (html == NULL) {
        html = "";
        len = 0;
    }
    char base_buf[URL_MAX];
    scan_base_url(html, len, doc->url, base_buf, sizeof(base_buf));

    struct parser *p = dmfm_calloc(1, sizeof(*p));
    if (p == NULL) {
        return doc;
    }
    p->doc = doc;
    p->b.doc = doc;
    p->b.base_url = base_buf;
    p->b.pending_kind = BLOCK_P;
    p->b.target = &doc->body;
    html_tok_init(&p->tok, html, len);

    struct html_token tok;
    while (html_tok_next(&p->tok, &tok)) {
        if (p->overflow_depth > 0) {
            if (tok.type == HTML_TOK_START) {
                if (strcmp(tok.name, "script") == 0 || strcmp(tok.name, "style") == 0 ||
                    strcmp(tok.name, "title") == 0 || strcmp(tok.name, "textarea") == 0) {
                    html_tok_set_raw(&p->tok, tok.name);
                }
                if (!is_void_tag(tok.name)) {
                    p->overflow_depth++;
                }
            } else if (tok.type == HTML_TOK_END) {
                if (p->overflow_depth > 0) {
                    p->overflow_depth--;
                }
            }
            continue;
        }
        if (tok.type == HTML_TOK_TEXT) {
            handle_text(p, tok.text, tok.text_len);
            continue;
        }
        if (tok.type == HTML_TOK_RAW) {
            handle_raw(p, &tok);
            continue;
        }
        if (tok.type == HTML_TOK_START) {
            if (p->nframes >= HTML_MAX_DEPTH) {
                p->overflow_depth = 1;
                if (strcmp(tok.name, "script") == 0 || strcmp(tok.name, "style") == 0 ||
                    strcmp(tok.name, "title") == 0 || strcmp(tok.name, "textarea") == 0) {
                    html_tok_set_raw(&p->tok, tok.name);
                }
                continue;
            }
            handle_start(p, &tok);
            continue;
        }
        if (tok.type == HTML_TOK_END) {
            handle_end(p, &tok);
            continue;
        }
    }
    close_all_frames(p);
    finish_block(&p->b);
    html_tok_free(&p->tok);
    DMFM_FREE(p);

    if (doc->body.nblocks == 0) {
        const char *empty = doc_strdup_len(doc, "(empty page)", 12);
        if (empty != NULL) {
            doc_add_text(doc, BLOCK_P, STYLE_MUTED, empty);
        }
    }
    return doc;
}
