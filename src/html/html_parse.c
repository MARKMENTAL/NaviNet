#include "html/html_parse.h"

#include "gumbo.h"
#include "html/color.h"
#include "image/image.h"
#include "net/url.h"
#include "platform/log.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define MAX_DEPTH 160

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
    bool in_pre;
};

static struct block *ensure_block(struct builder *b)
{
    if (b->cur == NULL) {
        b->cur = block_list_add(b->target, b->pending_kind);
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
    size_t cap = b->in_pre ? len * 4 + 1 : len + 1;
    char *buf = malloc(cap);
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
        free(buf);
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
    free(buf);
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
    char *buf = malloc(plen + vlen + slen + 1);
    if (buf == NULL) {
        return;
    }
    memcpy(buf, prefix, plen);
    if (vlen > 0) {
        memcpy(buf + plen, value, vlen);
    }
    memcpy(buf + plen + vlen, suffix, slen);
    buf[plen + vlen + slen] = '\0';
    add_text(b, buf, plen + vlen + slen, st);
    free(buf);
}

static bool is_block_tag(GumboTag tag)
{
    switch (tag) {
    case GUMBO_TAG_H1:
    case GUMBO_TAG_H2:
    case GUMBO_TAG_H3:
    case GUMBO_TAG_H4:
    case GUMBO_TAG_H5:
    case GUMBO_TAG_H6:
    case GUMBO_TAG_HGROUP:
    case GUMBO_TAG_P:
    case GUMBO_TAG_DIV:
    case GUMBO_TAG_BLOCKQUOTE:
    case GUMBO_TAG_ADDRESS:
    case GUMBO_TAG_ARTICLE:
    case GUMBO_TAG_SECTION:
    case GUMBO_TAG_NAV:
    case GUMBO_TAG_ASIDE:
    case GUMBO_TAG_HEADER:
    case GUMBO_TAG_FOOTER:
    case GUMBO_TAG_MAIN:
    case GUMBO_TAG_FIGURE:
    case GUMBO_TAG_FIGCAPTION:
    case GUMBO_TAG_DETAILS:
    case GUMBO_TAG_SUMMARY:
    case GUMBO_TAG_FORM:
    case GUMBO_TAG_FIELDSET:
    case GUMBO_TAG_LEGEND:
    case GUMBO_TAG_DL:
    case GUMBO_TAG_DT:
    case GUMBO_TAG_DD:
    case GUMBO_TAG_MENU:
    case GUMBO_TAG_DIR:
    case GUMBO_TAG_CENTER:
    case GUMBO_TAG_PRE:
    case GUMBO_TAG_LISTING:
    case GUMBO_TAG_XMP:
    case GUMBO_TAG_PLAINTEXT:
    case GUMBO_TAG_HR:
    case GUMBO_TAG_UL:
    case GUMBO_TAG_OL:
    case GUMBO_TAG_LI:
    case GUMBO_TAG_TABLE:
    case GUMBO_TAG_CAPTION:
    case GUMBO_TAG_THEAD:
    case GUMBO_TAG_TBODY:
    case GUMBO_TAG_TFOOT:
    case GUMBO_TAG_TR:
    case GUMBO_TAG_TD:
    case GUMBO_TAG_TH:
        return true;
    default:
        return false;
    }
}

static void walk_node(struct builder *b, GumboNode *node, const struct style_state *st,
                      int depth);

static void walk_children(struct builder *b, GumboNode *node, const struct style_state *st,
                          int depth)
{
    if (depth > MAX_DEPTH) {
        return;
    }
    GumboElement *el = &node->v.element;
    for (unsigned int i = 0; i < el->children.length; i++) {
        walk_node(b, (GumboNode *)el->children.data[i], st, depth + 1);
    }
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

static void resolve_link(struct builder *b, GumboElement *el,
                         const struct style_state *st, struct style_state *s2)
{
    GumboAttribute *href = gumbo_get_attribute(&el->attributes, "href");
    if (href == NULL) {
        return;
    }
    s2->link = true;
    s2->href = NULL;
    if (href->value == NULL || href->value[0] == '\0') {
        return;
    }
    struct url u;
    char err[128];
    if (url_resolve(b->base_url, href->value, &u, err, sizeof(err)) != 0) {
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
    (void)st;
}


static int parse_dim_attr(const GumboAttribute *attr)
{
    if (attr == NULL || attr->value == NULL) {
        return 0;
    }
    const char *s = attr->value;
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

static int parse_space_attr(const GumboAttribute *attr)
{
    if (attr == NULL || attr->value == NULL) {
        return 0;
    }
    const char *s = attr->value;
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

static char parse_align_attr(const GumboAttribute *attr)
{
    if (attr == NULL || attr->value == NULL) {
        return 0;
    }
    if (strcasecmp(attr->value, "left") == 0) {
        return 'L';
    }
    if (strcasecmp(attr->value, "right") == 0) {
        return 'R';
    }
    return 0;
}

static struct image *find_or_create_image(struct document *doc, const char *url,
                                          const char *alt, int aw, int ah, char align,
                                          int hspace, int vspace, bool border)
{
    if (url == NULL) {
        return NULL;
    }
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
    struct image *img = doc_add_image(doc);
    if (img == NULL) {
        return NULL;
    }
    image_set_url(img, url);
    image_set_alt(img, alt);
    size_t alen = alt != NULL ? strlen(alt) : 0;
    char *fb = malloc(alen + 8);
    if (fb != NULL) {
        if (alen > 0) {
            snprintf(fb, alen + 8, "[%s]", alt);
        } else {
            snprintf(fb, alen + 8, "[image]");
        }
        image_set_fallback(img, fb);
        free(fb);
    }
    img->attr_width = aw;
    img->attr_height = ah;
    img->align = align;
    img->hspace = hspace;
    img->vspace = vspace;
    img->border = border;
    return img;
}


static void parse_width_attr(const GumboAttribute *attr, int *px, int *pct)
{
    *px = 0;
    *pct = 0;
    if (attr == NULL || attr->value == NULL) {
        return;
    }
    const char *s = attr->value;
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

static int parse_int_attr(const GumboAttribute *attr, int defval, int lo, int hi)
{
    if (attr == NULL || attr->value == NULL || attr->value[0] == '\0') {
        return defval;
    }
    char *end = NULL;
    long v = strtol(attr->value, &end, 10);
    if (end == attr->value) {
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

static enum h_align parse_halign_attr(const GumboAttribute *attr, enum h_align defval)
{
    if (attr == NULL || attr->value == NULL) {
        return defval;
    }
    if (strcasecmp(attr->value, "left") == 0) {
        return HALIGN_LEFT;
    }
    if (strcasecmp(attr->value, "center") == 0) {
        return HALIGN_CENTER;
    }
    if (strcasecmp(attr->value, "right") == 0) {
        return HALIGN_RIGHT;
    }
    return defval;
}

static enum v_align parse_valign_attr(const GumboAttribute *attr, enum v_align defval)
{
    if (attr == NULL || attr->value == NULL) {
        return defval;
    }
    if (strcasecmp(attr->value, "top") == 0) {
        return VALIGN_TOP;
    }
    if (strcasecmp(attr->value, "middle") == 0) {
        return VALIGN_MIDDLE;
    }
    if (strcasecmp(attr->value, "bottom") == 0) {
        return VALIGN_BOTTOM;
    }
    return defval;
}

static int parse_border_attr(const GumboAttribute *attr)
{
    if (attr == NULL) {
        return 0;
    }
    if (attr->value == NULL || attr->value[0] == '\0') {
        return 1;
    }
    int v = atoi(attr->value);
    if (v < 0) {
        v = 0;
    }
    if (v > 20) {
        v = 20;
    }
    return v;
}

static void parse_caption(struct builder *b, GumboNode *node, struct table *table,
                          const struct style_state *st, int depth)
{
    struct block_list *old_target = b->target;
    struct block *old_cur = b->cur;
    enum block_kind old_pending = b->pending_kind;
    bool old_pre = b->in_pre;
    b->target = &table->caption;
    b->cur = NULL;
    b->pending_kind = BLOCK_CENTER;
    b->in_pre = false;
    walk_children(b, node, st, depth + 1);
    finish_block(b);
    b->target = old_target;
    b->cur = old_cur;
    b->pending_kind = old_pending;
    b->in_pre = old_pre;
}

static void parse_table_row(struct builder *b, GumboNode *node, struct table *table,
                            const struct style_state *st, int depth)
{
    struct table_row *row = table_add_row(table);
    if (row == NULL) {
        return;
    }
    GumboElement *el = &node->v.element;
    for (unsigned int i = 0; i < el->children.length; i++) {
        GumboNode *child = (GumboNode *)el->children.data[i];
        if (child == NULL || child->type != GUMBO_NODE_ELEMENT) {
            continue;
        }
        GumboElement *ce = &child->v.element;
        if (ce->tag_namespace != GUMBO_NAMESPACE_HTML) {
            continue;
        }
        if (ce->tag != GUMBO_TAG_TD && ce->tag != GUMBO_TAG_TH) {
            continue;
        }
        struct table_cell *cell = table_row_add_cell(row);
        if (cell == NULL) {
            continue;
        }
        cell->colspan = parse_int_attr(gumbo_get_attribute(&ce->attributes, "colspan"), 1, 1, 64);
        cell->rowspan = parse_int_attr(gumbo_get_attribute(&ce->attributes, "rowspan"), 1, 1, 200);
        cell->align = parse_halign_attr(gumbo_get_attribute(&ce->attributes, "align"),
                                        ce->tag == GUMBO_TAG_TH ? HALIGN_CENTER : HALIGN_LEFT);
        cell->valign = parse_valign_attr(gumbo_get_attribute(&ce->attributes, "valign"), VALIGN_TOP);
        parse_width_attr(gumbo_get_attribute(&ce->attributes, "width"), &cell->width,
                         &cell->width_pct);
        GumboAttribute *bg = gumbo_get_attribute(&ce->attributes, "bgcolor");
        uint32_t rgb = 0;
        if (bg != NULL && bg->value != NULL && html_parse_color(bg->value, &rgb)) {
            cell->bg_color = DOC_COLOR_SET | rgb;
        }

        struct block_list *old_target = b->target;
        struct block *old_cur = b->cur;
        enum block_kind old_pending = b->pending_kind;
        bool old_pre = b->in_pre;
        b->target = &cell->blocks;
        b->cur = NULL;
        b->pending_kind = BLOCK_P;
        b->in_pre = false;
        struct style_state s2 = *st;
        if (ce->tag == GUMBO_TAG_TH) {
            s2.bold = true;
        }
        walk_children(b, child, &s2, depth + 1);
        finish_block(b);
        b->target = old_target;
        b->cur = old_cur;
        b->pending_kind = old_pending;
        b->in_pre = old_pre;
    }
}

static void parse_table_element(struct builder *b, GumboNode *node, struct table *table,
                                const struct style_state *st, int depth)
{
    if (depth > MAX_DEPTH) {
        return;
    }
    GumboElement *el = &node->v.element;
    for (unsigned int i = 0; i < el->children.length; i++) {
        GumboNode *child = (GumboNode *)el->children.data[i];
        if (child == NULL || child->type != GUMBO_NODE_ELEMENT) {
            continue;
        }
        GumboElement *ce = &child->v.element;
        if (ce->tag_namespace != GUMBO_NAMESPACE_HTML) {
            continue;
        }
        switch (ce->tag) {
        case GUMBO_TAG_CAPTION:
            parse_caption(b, child, table, st, depth + 1);
            break;
        case GUMBO_TAG_THEAD:
        case GUMBO_TAG_TBODY:
        case GUMBO_TAG_TFOOT:
            parse_table_element(b, child, table, st, depth + 1);
            break;
        case GUMBO_TAG_TR:
            parse_table_row(b, child, table, st, depth + 1);
            break;
        default:
            break;
        }
    }
}

static void parse_table(struct builder *b, GumboNode *node, const struct style_state *st,
                        int depth)
{
    finish_block(b);
    struct block *tb = block_list_add(b->target, BLOCK_TABLE);
    if (tb == NULL) {
        return;
    }
    struct table *table = table_create();
    if (table == NULL) {
        return;
    }
    tb->table = table;
    GumboElement *el = &node->v.element;
    table->border = parse_border_attr(gumbo_get_attribute(&el->attributes, "border"));
    if (gumbo_get_attribute(&el->attributes, "cellpadding") != NULL) {
        table->cellpadding = parse_int_attr(
            gumbo_get_attribute(&el->attributes, "cellpadding"), 1, 0, 64);
    }
    if (gumbo_get_attribute(&el->attributes, "cellspacing") != NULL) {
        table->cellspacing = parse_int_attr(
            gumbo_get_attribute(&el->attributes, "cellspacing"), 2, 0, 64);
    }
    parse_width_attr(gumbo_get_attribute(&el->attributes, "width"), &table->width,
                     &table->width_pct);
    table->align = parse_halign_attr(gumbo_get_attribute(&el->attributes, "align"),
                                     HALIGN_LEFT);
    GumboAttribute *bg = gumbo_get_attribute(&el->attributes, "bgcolor");
    uint32_t rgb = 0;
    if (bg != NULL && bg->value != NULL && html_parse_color(bg->value, &rgb)) {
        table->bg_color = DOC_COLOR_SET | rgb;
    }
    parse_table_element(b, node, table, st, depth + 1);
    finish_block(b);
}

static void walk_element(struct builder *b, GumboNode *node, const struct style_state *st,
                         int depth)
{
    if (depth > MAX_DEPTH) {
        return;
    }
    GumboElement *el = &node->v.element;
    if (el->tag_namespace != GUMBO_NAMESPACE_HTML) {
        return;
    }
    GumboTag tag = el->tag;

    switch (tag) {
    case GUMBO_TAG_HEAD:
    case GUMBO_TAG_TITLE:
    case GUMBO_TAG_BASE:
    case GUMBO_TAG_META:
    case GUMBO_TAG_LINK:
    case GUMBO_TAG_STYLE:
    case GUMBO_TAG_SCRIPT:
    case GUMBO_TAG_NOSCRIPT:
    case GUMBO_TAG_TEMPLATE:
    case GUMBO_TAG_NOFRAMES:
    case GUMBO_TAG_IFRAME:
    case GUMBO_TAG_FRAME:
    case GUMBO_TAG_FRAMESET:
    case GUMBO_TAG_EMBED:
    case GUMBO_TAG_OBJECT:
    case GUMBO_TAG_PARAM:
    case GUMBO_TAG_VIDEO:
    case GUMBO_TAG_AUDIO:
    case GUMBO_TAG_SOURCE:
    case GUMBO_TAG_TRACK:
    case GUMBO_TAG_CANVAS:
    case GUMBO_TAG_SVG:
    case GUMBO_TAG_MATH:
    case GUMBO_TAG_MAP:
    case GUMBO_TAG_AREA:
    case GUMBO_TAG_APPLET:
        return;
    default:
        break;
    }

    if (tag == GUMBO_TAG_TABLE) {
        parse_table(b, node, st, depth);
        return;
    }

    if (is_block_tag(tag)) {
        switch (tag) {
        case GUMBO_TAG_H1:
        case GUMBO_TAG_H2:
        case GUMBO_TAG_H3:
        case GUMBO_TAG_H4:
        case GUMBO_TAG_H5:
        case GUMBO_TAG_H6: {
            finish_block(b);
            if (tag == GUMBO_TAG_H1) {
                b->pending_kind = BLOCK_H1;
            } else if (tag == GUMBO_TAG_H2) {
                b->pending_kind = BLOCK_H2;
            } else {
                b->pending_kind = BLOCK_H3;
            }
            walk_children(b, node, st, depth);
            finish_block(b);
            return;
        }
        case GUMBO_TAG_CENTER:
            finish_block(b);
            b->pending_kind = BLOCK_CENTER;
            walk_children(b, node, st, depth);
            finish_block(b);
            return;
        case GUMBO_TAG_PRE:
        case GUMBO_TAG_LISTING:
        case GUMBO_TAG_XMP:
        case GUMBO_TAG_PLAINTEXT: {
            finish_block(b);
            b->pending_kind = BLOCK_PRE;
            bool old_pre = b->in_pre;
            b->in_pre = true;
            walk_children(b, node, st, depth);
            b->in_pre = old_pre;
            finish_block(b);
            return;
        }
        case GUMBO_TAG_HR:
            finish_block(b);
            block_list_add(b->target, BLOCK_HR);
            return;
        case GUMBO_TAG_UL:
        case GUMBO_TAG_OL:
        case GUMBO_TAG_MENU:
        case GUMBO_TAG_DIR:
            finish_block(b);
            walk_children(b, node, st, depth);
            finish_block(b);
            return;
        case GUMBO_TAG_LI:
            finish_block(b);
            b->pending_kind = BLOCK_LIST;
            walk_children(b, node, st, depth);
            finish_block(b);
            return;
        case GUMBO_TAG_P:
        case GUMBO_TAG_DIV:
        case GUMBO_TAG_BLOCKQUOTE:
        case GUMBO_TAG_ADDRESS:
        case GUMBO_TAG_ARTICLE:
        case GUMBO_TAG_SECTION:
        case GUMBO_TAG_NAV:
        case GUMBO_TAG_ASIDE:
        case GUMBO_TAG_HEADER:
        case GUMBO_TAG_FOOTER:
        case GUMBO_TAG_MAIN:
        case GUMBO_TAG_FIGURE:
        case GUMBO_TAG_FIGCAPTION:
        case GUMBO_TAG_DETAILS:
        case GUMBO_TAG_SUMMARY:
        case GUMBO_TAG_FORM:
        case GUMBO_TAG_FIELDSET:
        case GUMBO_TAG_LEGEND:
        case GUMBO_TAG_DL:
        case GUMBO_TAG_DT:
        case GUMBO_TAG_DD:
        case GUMBO_TAG_HGROUP:
        default:
            finish_block(b);
            b->pending_kind = BLOCK_P;
            walk_children(b, node, st, depth);
            finish_block(b);
            return;
        }
    }

    if (tag == GUMBO_TAG_BR) {
        add_newline(b);
        return;
    }
    if (tag == GUMBO_TAG_WBR) {
        return;
    }
    if (tag == GUMBO_TAG_IMG) {
        GumboAttribute *alt = gumbo_get_attribute(&el->attributes, "alt");
        const char *alt_val = (alt != NULL && alt->value != NULL) ? alt->value : "";
        GumboAttribute *src = gumbo_get_attribute(&el->attributes, "src");
        if (src == NULL || src->value == NULL || src->value[0] == '\0') {
            add_placeholder(b, "[", alt_val[0] != '\0' ? alt_val : "image", "]", st);
            return;
        }
        struct url u;
        char err[128];
        char abs_url[URL_MAX];
        if (url_resolve(b->base_url, src->value, &u, err, sizeof(err)) != 0 ||
            (strcmp(u.scheme, "http") != 0 && strcmp(u.scheme, "https") != 0) ||
            url_to_string(&u, abs_url, sizeof(abs_url)) != 0) {
            add_placeholder(b, "[", alt_val[0] != '\0' ? alt_val : "image", "]", st);
            return;
        }
        int aw = parse_dim_attr(gumbo_get_attribute(&el->attributes, "width"));
        int ah = parse_dim_attr(gumbo_get_attribute(&el->attributes, "height"));
        char align = parse_align_attr(gumbo_get_attribute(&el->attributes, "align"));
        int hspace = parse_space_attr(gumbo_get_attribute(&el->attributes, "hspace"));
        int vspace = parse_space_attr(gumbo_get_attribute(&el->attributes, "vspace"));
        GumboAttribute *border_attr = gumbo_get_attribute(&el->attributes, "border");
        bool border = border_attr != NULL &&
                      (border_attr->value == NULL || border_attr->value[0] == '\0' ||
                       atoi(border_attr->value) > 0);
        struct image *img = find_or_create_image(b->doc, abs_url, alt_val, aw, ah, align,
                                                 hspace, vspace, border);
        if (img == NULL) {
            add_placeholder(b, "[", alt_val[0] != '\0' ? alt_val : "image", "]", st);
            return;
        }
        struct block *block = ensure_block(b);
        if (block != NULL) {
            block_add_image_run(block, img, st->href);
        }
        return;
    }
    if (tag == GUMBO_TAG_INPUT) {
        add_placeholder(b, "[", "input", "]", st);
        return;
    }
    if (tag == GUMBO_TAG_TEXTAREA) {
        add_placeholder(b, "[", "textarea", "]", st);
        return;
    }

    struct style_state s2 = *st;
    switch (tag) {
    case GUMBO_TAG_A:
        resolve_link(b, el, st, &s2);
        break;
    case GUMBO_TAG_B:
    case GUMBO_TAG_STRONG:
    case GUMBO_TAG_H1:
    case GUMBO_TAG_H2:
    case GUMBO_TAG_H3:
    case GUMBO_TAG_H4:
    case GUMBO_TAG_H5:
    case GUMBO_TAG_H6:
        s2.bold = true;
        break;
    case GUMBO_TAG_SMALL:
    case GUMBO_TAG_SUB:
    case GUMBO_TAG_SUP:
        s2.small = true;
        break;
    case GUMBO_TAG_CODE:
    case GUMBO_TAG_TT:
    case GUMBO_TAG_KBD:
    case GUMBO_TAG_SAMP:
    case GUMBO_TAG_VAR:
        s2.code = true;
        break;
    case GUMBO_TAG_U:
    case GUMBO_TAG_INS:
        s2.underline = true;
        break;
    case GUMBO_TAG_BIG:
        if (s2.font_size < 5) {
            s2.font_size = 5;
        }
        break;
    case GUMBO_TAG_FONT: {
        GumboAttribute *color = gumbo_get_attribute(&el->attributes, "color");
        uint32_t rgb = 0;
        if (color != NULL && color->value != NULL &&
            html_parse_color(color->value, &rgb)) {
            s2.color = DOC_COLOR_SET | rgb;
        }
        GumboAttribute *size = gumbo_get_attribute(&el->attributes, "size");
        if (size != NULL && size->value != NULL) {
            int fs = parse_font_size(size->value);
            if (fs > 0) {
                s2.font_size = fs;
            }
        }
        break;
    }
    default:
        break;
    }
    walk_children(b, node, &s2, depth);
}

static void walk_node(struct builder *b, GumboNode *node, const struct style_state *st,
                      int depth)
{
    if (node == NULL || depth > MAX_DEPTH) {
        return;
    }
    switch (node->type) {
    case GUMBO_NODE_TEXT:
    case GUMBO_NODE_CDATA:
    case GUMBO_NODE_WHITESPACE:
        if (node->v.text.text != NULL) {
            add_text(b, node->v.text.text, strlen(node->v.text.text), st);
        }
        break;
    case GUMBO_NODE_ELEMENT:
        walk_element(b, node, st, depth);
        break;
    case GUMBO_NODE_DOCUMENT: {
        GumboDocument *d = &node->v.document;
        for (unsigned int i = 0; i < d->children.length; i++) {
            walk_node(b, (GumboNode *)d->children.data[i], st, depth + 1);
        }
        break;
    }
    default:
        break;
    }
}

static GumboNode *find_element(GumboNode *node, GumboTag tag, int depth)
{
    if (node == NULL || depth > MAX_DEPTH) {
        return NULL;
    }
    if (node->type == GUMBO_NODE_ELEMENT) {
        if (node->v.element.tag == tag &&
            node->v.element.tag_namespace == GUMBO_NAMESPACE_HTML) {
            return node;
        }
        GumboElement *el = &node->v.element;
        for (unsigned int i = 0; i < el->children.length; i++) {
            GumboNode *found = find_element((GumboNode *)el->children.data[i], tag, depth + 1);
            if (found != NULL) {
                return found;
            }
        }
    } else if (node->type == GUMBO_NODE_DOCUMENT) {
        GumboDocument *d = &node->v.document;
        for (unsigned int i = 0; i < d->children.length; i++) {
            GumboNode *found = find_element((GumboNode *)d->children.data[i], tag, depth + 1);
            if (found != NULL) {
                return found;
            }
        }
    }
    return NULL;
}

static void collect_title(GumboNode *node, char *buf, size_t cap, size_t *used, int depth)
{
    if (node == NULL || depth > MAX_DEPTH) {
        return;
    }
    if (node->type == GUMBO_NODE_TEXT || node->type == GUMBO_NODE_WHITESPACE ||
        node->type == GUMBO_NODE_CDATA) {
        const char *t = node->v.text.text;
        if (t == NULL) {
            return;
        }
        for (; *t != '\0' && *used + 1 < cap; t++) {
            char c = *t;
            if (c == '\n' || c == '\r' || c == '\t') {
                c = ' ';
            }
            buf[(*used)++] = c;
        }
        buf[*used] = '\0';
        return;
    }
    if (node->type == GUMBO_NODE_ELEMENT) {
        GumboElement *el = &node->v.element;
        if (el->tag == GUMBO_TAG_SCRIPT || el->tag == GUMBO_TAG_STYLE) {
            return;
        }
        for (unsigned int i = 0; i < el->children.length; i++) {
            collect_title((GumboNode *)el->children.data[i], buf, cap, used, depth + 1);
        }
    }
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

    GumboOutput *output =
        gumbo_parse_with_options(&kGumboDefaultOptions, html != NULL ? html : "", len);
    if (output == NULL) {
        log_error("Gumbo failed to parse document");
        const char *empty = doc_strdup_len(doc, "(empty page)", 12);
        if (empty != NULL) {
            doc_add_text(doc, BLOCK_P, STYLE_MUTED, empty);
        }
        return doc;
    }

    GumboNode *title_node = find_element(output->root, GUMBO_TAG_TITLE, 0);
    if (title_node != NULL) {
        char title_buf[256];
        size_t title_len = 0;
        title_buf[0] = '\0';
        collect_title(title_node, title_buf, sizeof(title_buf), &title_len, 0);
        while (title_len > 0 &&
               (title_buf[title_len - 1] == ' ' || title_buf[title_len - 1] == '\t')) {
            title_buf[--title_len] = '\0';
        }
        size_t start = 0;
        while (title_buf[start] == ' ') {
            start++;
        }
        if (title_buf[start] != '\0') {
            const char *t = doc_strdup_len(doc, title_buf + start, title_len - start);
            if (t != NULL) {
                doc->title = t;
            }
        }
    }

    GumboNode *body_node = find_element(output->root, GUMBO_TAG_BODY, 0);
    if (body_node != NULL) {
        GumboElement *body = &body_node->v.element;
        uint32_t rgb = 0;
        GumboAttribute *a;
        if ((a = gumbo_get_attribute(&body->attributes, "bgcolor")) != NULL &&
            html_parse_color(a->value, &rgb)) {
            doc->bg_color = DOC_COLOR_SET | rgb;
        }
        if ((a = gumbo_get_attribute(&body->attributes, "text")) != NULL &&
            html_parse_color(a->value, &rgb)) {
            doc->text_color = DOC_COLOR_SET | rgb;
        }
        if ((a = gumbo_get_attribute(&body->attributes, "link")) != NULL &&
            html_parse_color(a->value, &rgb)) {
            doc->link_color = DOC_COLOR_SET | rgb;
        }
    }

    char base_buf[URL_MAX];
    snprintf(base_buf, sizeof(base_buf), "%s", doc->url != NULL ? doc->url : "");
    GumboNode *base_node = find_element(output->root, GUMBO_TAG_BASE, 0);
    if (base_node != NULL) {
        GumboAttribute *href = gumbo_get_attribute(&base_node->v.element.attributes, "href");
        if (href != NULL && href->value != NULL && href->value[0] != '\0') {
            struct url base_url;
            char err[128];
            if (url_resolve(base_buf, href->value, &base_url, err, sizeof(err)) == 0 &&
                url_is_http(&base_url)) {
                char abs[URL_MAX];
                if (url_to_string(&base_url, abs, sizeof(abs)) == 0) {
                    snprintf(base_buf, sizeof(base_buf), "%s", abs);
                }
            }
        }
    }

    struct builder builder;
    memset(&builder, 0, sizeof(builder));
    builder.doc = doc;
    builder.base_url = base_buf;
    builder.pending_kind = BLOCK_P;
    builder.target = &doc->body;

    struct style_state initial;
    memset(&initial, 0, sizeof(initial));
    walk_node(&builder, output->root, &initial, 0);
    finish_block(&builder);

    if (doc->body.nblocks == 0) {
        const char *empty = doc_strdup_len(doc, "(empty page)", 12);
        if (empty != NULL) {
            doc_add_text(doc, BLOCK_P, STYLE_MUTED, empty);
        }
    }

    gumbo_destroy_output(&kGumboDefaultOptions, output);
    return doc;
}
