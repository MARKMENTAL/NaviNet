#include "layout/layout.h"

#include "platform/log.h"
#include "text/utf8.h"
#include "ui/theme.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#define MAX_LINE_SEGS 128
#define PAGE_PAD_TOP 8
#define PAGE_PAD_BOTTOM 8
#define TEXT_LEADING 3

enum align {
    ALIGN_LEFT = 0,
    ALIGN_CENTER,
    ALIGN_RIGHT,
};

struct block_style {
    const struct font *font;
    uint32_t color;
    int leading;
    int margin_top;
    int margin_bottom;
    int indent;
    enum align align;
};

struct line_seg {
    const char *text;
    int len;
    const struct font *font;
    uint32_t color;
    bool underline;
    const char *href;
    int width;
};

struct line {
    struct line_seg segs[MAX_LINE_SEGS];
    int nsegs;
    int width;
    int ascent;
    int descent;
};

static int layout_grow(struct layout *out)
{
    int new_capacity = out->capacity == 0 ? 256 : out->capacity * 2;
    struct draw_op *ops = realloc(out->ops, (size_t)new_capacity * sizeof(*ops));
    if (ops == NULL) {
        return -1;
    }
    out->ops = ops;
    out->capacity = new_capacity;
    return 0;
}

static struct draw_op *layout_op(struct layout *out)
{
    if (out->nops >= out->capacity && layout_grow(out) != 0) {
        return NULL;
    }
    struct draw_op *op = &out->ops[out->nops++];
    memset(op, 0, sizeof(*op));
    return op;
}

static void layout_text(struct layout *out, const struct font *font, int x, int baseline,
                        const char *text, int len, uint32_t color, const char *href)
{
    struct draw_op *op = layout_op(out);
    if (op == NULL) {
        return;
    }
    op->type = OP_TEXT;
    op->x = x;
    op->y = baseline;
    op->w = font_text_width(font, text, len);
    op->h = font->line_height;
    op->color = color;
    op->font = font;
    op->text = text;
    op->len = len;
    op->href = href;
}

static void layout_rect(struct layout *out, int x, int y, int w, int h, uint32_t color)
{
    struct draw_op *op = layout_op(out);
    if (op == NULL) {
        return;
    }
    op->type = OP_RECT;
    op->x = x;
    op->y = y;
    op->w = w;
    op->h = h;
    op->color = color;
}

static void layout_hline(struct layout *out, int x, int y, int w, uint32_t color)
{
    struct draw_op *op = layout_op(out);
    if (op == NULL) {
        return;
    }
    op->type = OP_HLINE;
    op->x = x;
    op->y = y;
    op->w = w;
    op->h = 1;
    op->color = color;
}

static void line_reset(struct line *ln, const struct font *base)
{
    ln->nsegs = 0;
    ln->width = 0;
    ln->ascent = base->ascent;
    ln->descent = base->descent;
}

static void line_recompute(struct line *ln, const struct font *base)
{
    ln->width = 0;
    ln->ascent = base->ascent;
    ln->descent = base->descent;
    for (int i = 0; i < ln->nsegs; i++) {
        const struct line_seg *s = &ln->segs[i];
        ln->width += s->width;
        if (s->font->ascent > ln->ascent) {
            ln->ascent = s->font->ascent;
        }
        if (s->font->descent > ln->descent) {
            ln->descent = s->font->descent;
        }
    }
}

static void line_add(struct line *ln, const struct font *font, const char *text, int len,
                     uint32_t color, bool underline, const char *href)
{
    if (ln->nsegs >= MAX_LINE_SEGS || len <= 0) {
        return;
    }
    struct line_seg *s = &ln->segs[ln->nsegs++];
    s->text = text;
    s->len = len;
    s->font = font;
    s->color = color;
    s->underline = underline;
    s->href = href;
    s->width = font_text_width(font, text, len);
    ln->width += s->width;
    if (font->ascent > ln->ascent) {
        ln->ascent = font->ascent;
    }
    if (font->descent > ln->descent) {
        ln->descent = font->descent;
    }
}

static bool seg_is_space(const struct line_seg *s)
{
    return s->len == 1 && s->text[0] == ' ';
}

static void line_trim_space(struct line *ln, const struct font *base)
{
    bool removed = false;
    while (ln->nsegs > 0 && seg_is_space(&ln->segs[ln->nsegs - 1])) {
        ln->nsegs--;
        removed = true;
    }
    if (removed) {
        line_recompute(ln, base);
    }
}

static void flush_line(struct layout *out, struct line *ln, const struct font *base,
                       int x, int max_width, enum align align, int *line_top,
                       int leading, bool force)
{
    if (ln->nsegs == 0 && !force) {
        return;
    }

    int offset = 0;
    if (align == ALIGN_CENTER) {
        offset = (max_width - ln->width) / 2;
    } else if (align == ALIGN_RIGHT) {
        offset = max_width - ln->width;
    }
    if (offset < 0) {
        offset = 0;
    }

    int baseline = *line_top + ln->ascent;
    int cx = x + offset;
    for (int i = 0; i < ln->nsegs; i++) {
        const struct line_seg *s = &ln->segs[i];
        layout_text(out, s->font, cx, baseline, s->text, s->len, s->color, s->href);
        if (s->underline) {
            layout_hline(out, cx, baseline + 2, s->width, s->color);
        }
        cx += s->width;
    }

    *line_top += ln->ascent + ln->descent + leading;
    line_reset(ln, base);
}

static void block_style_for(enum block_kind kind, struct block_style *bs)
{
    memset(bs, 0, sizeof(*bs));
    bs->font = &font_body;
    bs->color = THEME_TEXT;
    bs->leading = TEXT_LEADING;
    bs->align = ALIGN_LEFT;

    switch (kind) {
    case BLOCK_H1:
        bs->font = &font_heading_bold;
        bs->leading = 6;
        bs->margin_top = 10;
        bs->margin_bottom = 8;
        break;
    case BLOCK_H2:
        bs->font = &font_body_bold;
        bs->color = THEME_ACCENT;
        bs->leading = 4;
        bs->margin_top = 16;
        bs->margin_bottom = 6;
        break;
    case BLOCK_H3:
        bs->font = &font_body_bold;
        bs->leading = 4;
        bs->margin_top = 12;
        bs->margin_bottom = 4;
        break;
    case BLOCK_PRE:
        bs->font = &font_small;
        bs->leading = 2;
        bs->margin_top = 10;
        bs->margin_bottom = 10;
        break;
    case BLOCK_LIST:
        bs->leading = TEXT_LEADING;
        bs->margin_top = 0;
        bs->margin_bottom = 4;
        bs->indent = 20;
        break;
    case BLOCK_CENTER:
        bs->leading = TEXT_LEADING;
        bs->margin_top = 4;
        bs->margin_bottom = 10;
        bs->align = ALIGN_CENTER;
        break;
    case BLOCK_P:
    default:
        bs->leading = TEXT_LEADING;
        bs->margin_top = 0;
        bs->margin_bottom = 10;
        break;
    }
}

static const struct font *run_font(const struct block_style *bs, enum block_kind kind,
                                   enum text_style style)
{
    if (kind == BLOCK_H1) {
        return &font_heading_bold;
    }
    if (kind == BLOCK_H2 || kind == BLOCK_H3) {
        return style == STYLE_SMALL ? &font_small : &font_body_bold;
    }
    switch (style) {
    case STYLE_BOLD:
        return bs->font == &font_small ? &font_small_bold : &font_body_bold;
    case STYLE_SMALL:
        return &font_small;
    case STYLE_CODE:
        return bs->font;
    default:
        return bs->font;
    }
}

static uint32_t run_color(const struct document *doc, const struct block_style *bs,
                          const struct text_run *run)
{
    if (run->color & DOC_COLOR_SET) {
        return DOC_COLOR_RGB(run->color);
    }
    if (run->style == STYLE_LINK) {
        return (doc->link_color & DOC_COLOR_SET) ? DOC_COLOR_RGB(doc->link_color) : THEME_LINK;
    }
    if (run->style == STYLE_MUTED) {
        return THEME_MUTED;
    }
    if (doc->text_color & DOC_COLOR_SET) {
        return DOC_COLOR_RGB(doc->text_color);
    }
    return bs->color;
}

static void layout_inline(struct layout *out, const struct document *doc,
                          const struct block *block, const struct block_style *bs,
                          int x, int max_width, int *line_top)
{
    struct line ln;
    line_reset(&ln, bs->font);

    for (int r = 0; r < block->nruns; r++) {
        const struct text_run *run = &block->runs[r];
        const struct font *font = run_font(bs, block->kind, run->style);
        uint32_t color = run_color(doc, bs, run);
        bool underline = run->underline || run->style == STYLE_LINK;
        const char *href = run->href;
        const char *p = run->text;
        if (p == NULL) {
            continue;
        }

        while (*p != '\0') {
            if (*p == '\n') {
                line_trim_space(&ln, bs->font);
                flush_line(out, &ln, bs->font, x, max_width, bs->align, line_top,
                           bs->leading, true);
                line_reset(&ln, bs->font);
                p++;
                continue;
            }
            if (*p == ' ' || *p == '\t') {
                bool multiple = *p == '\t';
                p++;
                if (ln.nsegs == 0) {
                    continue;
                }
                if (seg_is_space(&ln.segs[ln.nsegs - 1])) {
                    continue;
                }
                if (ln.nsegs >= MAX_LINE_SEGS) {
                    flush_line(out, &ln, bs->font, x, max_width, bs->align, line_top,
                               bs->leading, false);
                    line_reset(&ln, bs->font);
                    continue;
                }
                if (multiple) {
                    static const char spaces[] = "    ";
                    line_add(&ln, font, spaces, 4, color, underline, href);
                } else {
                    line_add(&ln, font, p - 1, 1, color, underline, href);
                }
                continue;
            }

            const char *word = p;
            while (*p != '\0' && *p != ' ' && *p != '\t' && *p != '\n') {
                const char *next = p;
                utf8_decode(&next);
                p = next;
            }
            int word_len = (int)(p - word);
            int word_w = font_text_width(font, word, word_len);

            if (ln.nsegs > 0 && ln.width + word_w > max_width) {
                line_trim_space(&ln, bs->font);
                flush_line(out, &ln, bs->font, x, max_width, bs->align, line_top,
                           bs->leading, false);
                line_reset(&ln, bs->font);
            }

            if (word_w > max_width) {
                /* Hard-break an over-long word at glyph boundaries. */
                const char *q = word;
                while (q < p) {
                    const char *chunk = q;
                    int chunk_w = 0;
                    while (q < p) {
                        const char *next = q;
                        uint32_t cp = utf8_decode(&next);
                        int adv = font_advance(font, cp);
                        if (chunk_w + adv > max_width && q > chunk) {
                            break;
                        }
                        chunk_w += adv;
                        q = next;
                    }
                    if (ln.nsegs > 0 && ln.width + chunk_w > max_width) {
                        line_trim_space(&ln, bs->font);
                        flush_line(out, &ln, bs->font, x, max_width, bs->align, line_top,
                                   bs->leading, false);
                        line_reset(&ln, bs->font);
                    }
                    if (ln.nsegs >= MAX_LINE_SEGS) {
                        flush_line(out, &ln, bs->font, x, max_width, bs->align, line_top,
                                   bs->leading, false);
                        line_reset(&ln, bs->font);
                    }
                    line_add(&ln, font, chunk, (int)(q - chunk), color, underline, href);
                    if (q < p) {
                        flush_line(out, &ln, bs->font, x, max_width, bs->align, line_top,
                                   bs->leading, false);
                        line_reset(&ln, bs->font);
                    }
                }
            } else {
                if (ln.nsegs >= MAX_LINE_SEGS) {
                    flush_line(out, &ln, bs->font, x, max_width, bs->align, line_top,
                               bs->leading, false);
                    line_reset(&ln, bs->font);
                }
                line_add(&ln, font, word, word_len, color, underline, href);
            }
        }
    }

    line_trim_space(&ln, bs->font);
    flush_line(out, &ln, bs->font, x, max_width, bs->align, line_top, bs->leading,
               false);
}

static int pre_line_count(const struct block *block)
{
    int lines = 1;
    for (int r = 0; r < block->nruns; r++) {
        const char *p = block->runs[r].text;
        while (p != NULL && *p != '\0') {
            if (*p == '\n') {
                lines++;
            }
            p++;
        }
    }
    return lines;
}

static void layout_pre(struct layout *out, const struct document *doc,
                       const struct block *block, const struct block_style *bs,
                       int x, int width, int *line_top)
{
    const int pad = 8;
    const int line_h = bs->font->line_height + bs->leading;
    int lines = pre_line_count(block);
    int block_h = lines * line_h + pad * 2;

    layout_rect(out, x, *line_top, width, block_h, THEME_PRE_BG);
    layout_hline(out, x, *line_top, width, THEME_PRE_BORDER);
    layout_hline(out, x, *line_top + block_h - 1, width, THEME_PRE_BORDER);

    int text_x = x + pad;
    int text_w = width - pad * 2;
    if (text_w < 1) {
        text_w = 1;
    }
    int y = *line_top + pad;

    struct line ln;
    line_reset(&ln, bs->font);
    for (int r = 0; r < block->nruns; r++) {
        const struct text_run *run = &block->runs[r];
        const char *p = run->text;
        if (p == NULL) {
            continue;
        }
        uint32_t color = run_color(doc, bs, run);
        bool underline = run->underline || run->style == STYLE_LINK;
        const char *href = run->href;
        const char *line_start = p;
        while (*p != '\0') {
            if (*p == '\n') {
                line_add(&ln, bs->font, line_start, (int)(p - line_start), color,
                         underline, href);
                flush_line(out, &ln, bs->font, text_x, text_w, ALIGN_LEFT, &y,
                           bs->leading, true);
                line_reset(&ln, bs->font);
                p++;
                line_start = p;
            } else {
                p++;
            }
        }
        line_add(&ln, bs->font, line_start, (int)(p - line_start), color, underline, href);
    }
    flush_line(out, &ln, bs->font, text_x, text_w, ALIGN_LEFT, &y, bs->leading, true);

    *line_top += block_h;
}

int layout_document(const struct document *doc, int x, int y, int width,
                    struct layout *out)
{
    out->x = x;
    out->y = y;
    out->width = width;
    out->height = 0;
    if (doc == NULL || width <= 0) {
        return 0;
    }

    int line_top = y + PAGE_PAD_TOP;

    for (int i = 0; i < doc->nblocks; i++) {
        const struct block *block = &doc->blocks[i];
        struct block_style bs;
        block_style_for(block->kind, &bs);

        if (block->kind == BLOCK_HR) {
            line_top += 8;
            layout_hline(out, x, line_top, width, THEME_RULE);
            line_top += 1 + 8;
            continue;
        }

        line_top += bs.margin_top;

        if (block->kind == BLOCK_PRE) {
            layout_pre(out, doc, block, &bs, x, width, &line_top);
        } else {
            int content_x = x + bs.indent;
            int content_w = width - bs.indent;
            if (content_w < 1) {
                content_w = 1;
            }

            if (block->kind == BLOCK_LIST) {
                int baseline = line_top + (&font_body)->ascent;
                layout_rect(out, x + 5, baseline - 5, 4, 4, THEME_ACCENT);
            }

            layout_inline(out, doc, block, &bs, content_x, content_w, &line_top);
        }

        line_top += bs.margin_bottom;
    }

    out->height = line_top + PAGE_PAD_BOTTOM;
    return 0;
}

void layout_init(struct layout *layout)
{
    memset(layout, 0, sizeof(*layout));
}

void layout_free(struct layout *layout)
{
    if (layout == NULL) {
        return;
    }
    free(layout->ops);
    memset(layout, 0, sizeof(*layout));
}
