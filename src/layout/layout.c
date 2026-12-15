#include "layout/layout.h"

#include "form/form.h"
#include "image/image.h"
#include "platform/log.h"
#include "text/utf8.h"
#include "ui/theme.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#define MAX_LINE_SEGS 128
#define LAYOUT_MAX_FLOATS 8
#define PAGE_PAD_TOP 8
#define PAGE_PAD_BOTTOM 8
#define TEXT_LEADING 3

enum align {
    ALIGN_LEFT = 0,
    ALIGN_CENTER,
    ALIGN_RIGHT,
};

enum float_side {
    FLOAT_NONE = 0,
    FLOAT_LEFT,
    FLOAT_RIGHT,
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
    const struct image *image;
    const struct form_control *control;
    int width;
    int height;
};

struct line {
    struct line_seg segs[MAX_LINE_SEGS];
    int nsegs;
    int width;
    int ascent;
    int descent;
};

struct layout_float {
    enum float_side side;
    int y0;
    int y1;
    int left_end;
    int right_start;
};

struct layout_ctx {
    const struct document *doc;
    struct layout *out;
    struct layout_float floats[LAYOUT_MAX_FLOATS];
};

struct line_region {
    int x;
    int width;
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

static void layout_image(struct layout *out, const struct image *image, int x, int y,
                         int w, int h, const char *href)
{
    struct draw_op *op = layout_op(out);
    if (op == NULL) {
        return;
    }
    op->type = OP_IMAGE;
    op->x = x;
    op->y = y;
    op->w = w;
    op->h = h;
    op->image = image;
    op->href = href;
}

static void layout_control(struct layout *out, const struct form_control *control,
                           int x, int y, int w, int h)
{
    struct draw_op *op = layout_op(out);
    if (op == NULL) {
        return;
    }
    op->type = OP_CONTROL;
    op->x = x;
    op->y = y;
    op->w = w;
    op->h = h;
    op->control = control;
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
        if (s->image != NULL || s->control != NULL) {
            if (s->height > ln->ascent) {
                ln->ascent = s->height;
            }
        } else if (s->font != NULL) {
            if (s->font->ascent > ln->ascent) {
                ln->ascent = s->font->ascent;
            }
            if (s->font->descent > ln->descent) {
                ln->descent = s->font->descent;
            }
        }
    }
}

static void line_add_text(struct line *ln, const struct font *font, const char *text,
                          int len, uint32_t color, bool underline, const char *href)
{
    if (ln->nsegs >= MAX_LINE_SEGS || len <= 0) {
        return;
    }
    struct line_seg *s = &ln->segs[ln->nsegs++];
    memset(s, 0, sizeof(*s));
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

static void line_add_box(struct line *ln, const struct image *image,
                         const struct form_control *control, int width, int height,
                         const char *href)
{
    if (ln->nsegs >= MAX_LINE_SEGS || width <= 0 || height <= 0) {
        return;
    }
    struct line_seg *s = &ln->segs[ln->nsegs++];
    memset(s, 0, sizeof(*s));
    s->image = image;
    s->control = control;
    s->href = href;
    s->width = width;
    s->height = height;
    ln->width += width;
    if (height > ln->ascent) {
        ln->ascent = height;
    }
}

static bool seg_is_space(const struct line_seg *s)
{
    return s->image == NULL && s->control == NULL && s->len == 1 && s->text[0] == ' ';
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
        if (s->image != NULL) {
            layout_image(out, s->image, cx, baseline - s->height, s->width, s->height,
                         s->href);
        } else if (s->control != NULL) {
            layout_control(out, s->control, cx, baseline - s->height, s->width, s->height);
        } else {
            layout_text(out, s->font, cx, baseline, s->text, s->len, s->color, s->href);
            if (s->underline) {
                layout_hline(out, cx, baseline + 2, s->width, s->color);
            }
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
    case BLOCK_CONTAINER:
        bs->leading = TEXT_LEADING;
        bs->margin_top = 4;
        bs->margin_bottom = 8;
        bs->indent = 12;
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

/* ---- float context ------------------------------------------------------ */

static void compute_line_region(const struct layout_ctx *ctx, int base_x, int max_width,
                                int line_top, struct line_region *region)
{
    int left = base_x;
    int right = base_x + max_width;
    for (int i = 0; i < LAYOUT_MAX_FLOATS; i++) {
        const struct layout_float *f = &ctx->floats[i];
        if (f->side == FLOAT_NONE || line_top >= f->y1) {
            continue;
        }
        if (f->side == FLOAT_LEFT) {
            if (f->left_end > left) {
                left = f->left_end;
            }
        } else if (f->side == FLOAT_RIGHT) {
            if (f->right_start < right) {
                right = f->right_start;
            }
        }
    }
    if (right - left < 1) {
        left = base_x;
        right = base_x + max_width;
    }
    region->x = left;
    region->width = right - left;
}

static struct layout_float *float_slot(struct layout_ctx *ctx, int y)
{
    for (int i = 0; i < LAYOUT_MAX_FLOATS; i++) {
        struct layout_float *f = &ctx->floats[i];
        if (f->side == FLOAT_NONE || y >= f->y1) {
            return f;
        }
    }
    return NULL;
}

static int floats_bottom(const struct layout_ctx *ctx)
{
    int bottom = -1;
    for (int i = 0; i < LAYOUT_MAX_FLOATS; i++) {
        const struct layout_float *f = &ctx->floats[i];
        if (f->side != FLOAT_NONE && f->y1 > bottom) {
            bottom = f->y1;
        }
    }
    return bottom;
}

/* ---- replaced inline boxes ---------------------------------------------- */

static void image_display_size(const struct image *img, int max_width, int *out_w,
                               int *out_h)
{
    int iw;
    int ih;
    if (img->attr_width > 0 && img->attr_height > 0) {
        iw = img->attr_width;
        ih = img->attr_height;
    } else if (img->attr_width > 0) {
        iw = img->attr_width;
        if (img->src_width > 0 && img->src_height > 0) {
            ih = (int)(((long long)img->src_height * iw + img->src_width / 2) /
                       img->src_width);
        } else {
            ih = iw;
        }
    } else if (img->attr_height > 0) {
        ih = img->attr_height;
        if (img->src_width > 0 && img->src_height > 0) {
            iw = (int)(((long long)img->src_width * ih + img->src_height / 2) /
                       img->src_height);
        } else {
            iw = ih;
        }
    } else {
        iw = img->src_width > 0 ? img->src_width : 64;
        ih = img->src_height > 0 ? img->src_height : 64;
    }
    if (iw < 1) {
        iw = 1;
    }
    if (ih < 1) {
        ih = 1;
    }
    if (iw > 4096) {
        iw = 4096;
    }
    if (ih > 4096) {
        ih = 4096;
    }
    if (max_width > 0 && iw > max_width) {
        int nw = max_width;
        int nh = (int)(((long long)ih * nw + iw / 2) / iw);
        iw = nw;
        ih = nh > 0 ? nh : 1;
    }
    *out_w = iw;
    *out_h = ih;
}

static const char *control_label(const struct form_control *control)
{
    if (control->value != NULL && control->value[0] != '\0') {
        return control->value;
    }
    switch (control->kind) {
    case FC_SUBMIT:
        return "Submit";
    case FC_RESET:
        return "Reset";
    case FC_BUTTON:
        return "Button";
    default:
        return "";
    }
}

static void control_display_size(const struct form_control *control, int max_width,
                                 int *out_w, int *out_h)
{
    const int cw = (&font_body)->cell_width;
    const int lh = (&font_body)->line_height;
    int w = 80;
    int h = lh + 4;
    switch (control->kind) {
    case FC_HIDDEN:
        *out_w = 0;
        *out_h = 0;
        return;
    case FC_CHECKBOX:
    case FC_RADIO:
        w = 16;
        h = 16;
        break;
    case FC_TEXT:
    case FC_PASSWORD:
        w = (control->size > 0 ? control->size : 20) * cw + 8;
        break;
    case FC_TEXTAREA:
        w = (control->cols > 0 ? control->cols : 40) * cw + 8;
        h = (control->rows > 0 ? control->rows : 4) * lh + 6;
        break;
    case FC_SELECT: {
        int best = 0;
        for (int i = 0; i < control->noptions; i++) {
            int tw = font_text_width(&font_body, control->options[i].text, -1);
            if (tw > best) {
                best = tw;
            }
        }
        w = best + 24;
        if (w < 80) {
            w = 80;
        }
        break;
    }
    case FC_SUBMIT:
    case FC_RESET:
    case FC_BUTTON:
        w = font_text_width(&font_body, control_label(control), -1) + 16;
        if (w < 40) {
            w = 40;
        }
        break;
    default:
        break;
    }
    if (max_width > 0 && w > max_width) {
        w = max_width;
    }
    if (w < 1) {
        w = 1;
    }
    if (h < 1) {
        h = 1;
    }
    *out_w = w;
    *out_h = h;
}

/* ---- inline layout ------------------------------------------------------ */

struct inline_state {
    struct layout_ctx *ctx;
    struct line ln;
    const struct block_style *bs;
    int x;
    int max_width;
    int *line_top;
    int line_x;
    int line_w;
};

static void inline_region_update(struct inline_state *st)
{
    struct line_region region;
    compute_line_region(st->ctx, st->x, st->max_width, *st->line_top, &region);
    st->line_x = region.x;
    st->line_w = region.width;
}

static void inline_flush(struct inline_state *st, bool force)
{
    flush_line(st->ctx->out, &st->ln, st->bs->font, st->line_x, st->line_w,
               st->bs->align, st->line_top, st->bs->leading, force);
    inline_region_update(st);
}

static void layout_inline_text(struct inline_state *st, const char *p,
                               const struct font *font, uint32_t color,
                               bool underline, const char *href)
{
    if (p == NULL) {
        return;
    }
    const struct block_style *bs = st->bs;
    while (*p != '\0') {
        if (*p == '\n') {
            line_trim_space(&st->ln, bs->font);
            inline_flush(st, true);
            p++;
            continue;
        }
        if (*p == ' ' || *p == '\t') {
            bool multiple = *p == '\t';
            p++;
            if (st->ln.nsegs == 0) {
                continue;
            }
            if (seg_is_space(&st->ln.segs[st->ln.nsegs - 1])) {
                continue;
            }
            if (st->ln.nsegs >= MAX_LINE_SEGS) {
                inline_flush(st, false);
                continue;
            }
            if (multiple) {
                static const char spaces[] = "    ";
                line_add_text(&st->ln, font, spaces, 4, color, underline, href);
            } else {
                line_add_text(&st->ln, font, p - 1, 1, color, underline, href);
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

        if (st->ln.nsegs > 0 && st->ln.width + word_w > st->line_w) {
            line_trim_space(&st->ln, bs->font);
            inline_flush(st, false);
        }

        if (word_w > st->line_w) {
            /* Hard-break an over-long word at glyph boundaries. */
            const char *q = word;
            while (q < p) {
                const char *chunk = q;
                int chunk_w = 0;
                while (q < p) {
                    const char *next = q;
                    uint32_t cp = utf8_decode(&next);
                    int adv = font_advance(font, cp);
                    if (chunk_w + adv > st->line_w && q > chunk) {
                        break;
                    }
                    chunk_w += adv;
                    q = next;
                }
                if (st->ln.nsegs > 0 && st->ln.width + chunk_w > st->line_w) {
                    line_trim_space(&st->ln, bs->font);
                    inline_flush(st, false);
                }
                if (st->ln.nsegs >= MAX_LINE_SEGS) {
                    inline_flush(st, false);
                }
                line_add_text(&st->ln, font, chunk, (int)(q - chunk), color, underline,
                              href);
                if (q < p) {
                    inline_flush(st, false);
                }
            }
        } else {
            if (st->ln.nsegs >= MAX_LINE_SEGS) {
                inline_flush(st, false);
            }
            line_add_text(&st->ln, font, word, word_len, color, underline, href);
        }
    }
}

static void layout_inline(struct layout_ctx *ctx, const struct block *block,
                          const struct block_style *bs, int x, int max_width,
                          int *line_top)
{
    struct inline_state st;
    memset(&st, 0, sizeof(st));
    st.ctx = ctx;
    st.bs = bs;
    st.x = x;
    st.max_width = max_width;
    st.line_top = line_top;
    line_reset(&st.ln, bs->font);
    inline_region_update(&st);

    for (int r = 0; r < block->nruns; r++) {
        const struct text_run *run = &block->runs[r];
        const char *href = run->href;

        if (run->image != NULL) {
            const struct image *img = run->image;
            if (!img->loaded || img->pixels == NULL || img->src_width <= 0 ||
                img->src_height <= 0) {
                const char *fallback =
                    (img->fallback != NULL && img->fallback[0] != '\0') ? img->fallback
                                                                         : "[image]";
                const struct font *ffont = run_font(bs, block->kind, run->style);
                uint32_t fcolor = run_color(ctx->doc, bs, run);
                bool funderline = run->underline || run->style == STYLE_LINK;
                layout_inline_text(&st, fallback, ffont, fcolor, funderline, href);
                continue;
            }
            int iw;
            int ih;
            image_display_size(img, max_width, &iw, &ih);
            if ((img->align == 'L' || img->align == 'R') && st.ln.nsegs > 0) {
                inline_flush(&st, false);
            }
            if (img->align == 'L' || img->align == 'R') {
                struct layout_float *slot = float_slot(ctx, *line_top);
                if (slot != NULL) {
                    int hspace = img->hspace > 0 ? img->hspace : 0;
                    int vspace = img->vspace > 0 ? img->vspace : 0;
                    bool left = img->align == 'L';
                    int fx = left ? x : x + max_width - iw;
                    int fy = *line_top + vspace;
                    layout_image(ctx->out, img, fx, fy, iw, ih, href);
                    slot->side = left ? FLOAT_LEFT : FLOAT_RIGHT;
                    slot->y0 = *line_top;
                    slot->y1 = *line_top + ih + vspace * 2;
                    slot->left_end = fx + iw + hspace;
                    slot->right_start = fx - hspace;
                    inline_region_update(&st);
                    continue;
                }
            }
            if (st.ln.nsegs > 0 && st.ln.width + iw > st.line_w) {
                inline_flush(&st, false);
            }
            if (iw > st.line_w) {
                int nw = st.line_w > 0 ? st.line_w : 1;
                int nh = (int)(((long long)ih * nw + iw / 2) / iw);
                iw = nw;
                ih = nh > 0 ? nh : 1;
            }
            if (st.ln.nsegs >= MAX_LINE_SEGS) {
                inline_flush(&st, false);
            }
            line_add_box(&st.ln, img, NULL, iw, ih, href);
            continue;
        }

        if (run->control != NULL) {
            int cw;
            int ch;
            control_display_size(run->control, max_width, &cw, &ch);
            if (cw <= 0 || ch <= 0) {
                continue;
            }
            if (st.ln.nsegs > 0 && st.ln.width + cw > st.line_w) {
                inline_flush(&st, false);
            }
            if (cw > st.line_w) {
                cw = st.line_w > 0 ? st.line_w : 1;
            }
            if (st.ln.nsegs >= MAX_LINE_SEGS) {
                inline_flush(&st, false);
            }
            line_add_box(&st.ln, NULL, run->control, cw, ch, href);
            continue;
        }

        const struct font *font = run_font(bs, block->kind, run->style);
        uint32_t color = run_color(ctx->doc, bs, run);
        bool underline = run->underline || run->style == STYLE_LINK;
        layout_inline_text(&st, run->text, font, color, underline, href);
    }

    line_trim_space(&st.ln, bs->font);
    inline_flush(&st, false);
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

static void layout_pre(struct layout_ctx *ctx, const struct block *block,
                       const struct block_style *bs, int x, int width, int *line_top)
{
    const int pad = 8;
    const int line_h = bs->font->line_height + bs->leading;
    int lines = pre_line_count(block);
    int block_h = lines * line_h + pad * 2;
    struct layout *out = ctx->out;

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
        uint32_t color = run_color(ctx->doc, bs, run);
        bool underline = run->underline || run->style == STYLE_LINK;
        const char *href = run->href;
        const char *line_start = p;
        while (*p != '\0') {
            if (*p == '\n') {
                line_add_text(&ln, bs->font, line_start, (int)(p - line_start), color,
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
        line_add_text(&ln, bs->font, line_start, (int)(p - line_start), color, underline,
                      href);
    }
    flush_line(out, &ln, bs->font, text_x, text_w, ALIGN_LEFT, &y, bs->leading, true);

    *line_top += block_h;
}

/* ---- block lists -------------------------------------------------------- */

static int layout_block_list(struct layout_ctx *ctx, const struct block_list *list,
                             int x, int y, int width)
{
    int line_top = y;
    for (int i = 0; i < list->nblocks; i++) {
        const struct block *block = &list->blocks[i];
        struct block_style bs;
        block_style_for(block->kind, &bs);

        if (block->kind == BLOCK_HR) {
            line_top += 8;
            layout_hline(ctx->out, x, line_top, width, THEME_RULE);
            line_top += 1 + 8;
            continue;
        }

        line_top += bs.margin_top;

        if (block->kind == BLOCK_CONTAINER) {
            int cx = x + bs.indent;
            int cw = width - bs.indent;
            if (cw < 1) {
                cw = 1;
            }
            line_top = layout_block_list(ctx, &block->children, cx, line_top, cw);
        } else if (block->kind == BLOCK_PRE) {
            layout_pre(ctx, block, &bs, x, width, &line_top);
        } else {
            int content_x = x + bs.indent;
            int content_w = width - bs.indent;
            if (content_w < 1) {
                content_w = 1;
            }
            if (block->kind == BLOCK_LIST) {
                int baseline = line_top + (&font_body)->ascent;
                layout_rect(ctx->out, x + 5, baseline - 5, 4, 4, THEME_ACCENT);
            }
            layout_inline(ctx, block, &bs, content_x, content_w, &line_top);
        }

        line_top += bs.margin_bottom;
    }
    return line_top;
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

    struct layout_ctx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.doc = doc;
    ctx.out = out;

    int bottom = layout_block_list(&ctx, &doc->body, x, y + PAGE_PAD_TOP, width);
    int float_bottom = floats_bottom(&ctx);
    if (float_bottom > bottom) {
        bottom = float_bottom;
    }
    out->height = bottom + PAGE_PAD_BOTTOM;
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
