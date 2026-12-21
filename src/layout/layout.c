#include "platform/dmfm.h"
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
#define MAX_TABLE_COLS 64

#define LAYOUT_FONT_PRESETS(prefix, small, small_bold, body, body_bold, heading, heading_bold) \
    static const struct layout_fonts prefix##_compact = { \
        small, small_bold, small, small_bold, body, body_bold }; \
    static const struct layout_fonts prefix##_normal = { \
        small, small_bold, body, body_bold, heading, heading_bold }; \
    static const struct layout_fonts prefix##_large = { \
        body, body_bold, heading, heading_bold, heading, heading_bold };

LAYOUT_FONT_PRESETS(terminus, &font_small, &font_small_bold, &font_body, &font_body_bold,
                    &font_heading, &font_heading_bold)
LAYOUT_FONT_PRESETS(proggy, &font_proggy_small, &font_proggy_small_bold,
                    &font_proggy_body, &font_proggy_body_bold,
                    &font_proggy_heading, &font_proggy_heading_bold)
LAYOUT_FONT_PRESETS(bigblue, &font_bigblue_small, &font_bigblue_small_bold,
                    &font_bigblue_body, &font_bigblue_body_bold,
                    &font_bigblue_heading, &font_bigblue_heading_bold)
LAYOUT_FONT_PRESETS(departure, &font_departure_small, &font_departure_small_bold,
                    &font_departure_body, &font_departure_body_bold,
                    &font_departure_heading, &font_departure_heading_bold)

const struct layout_fonts *layout_fonts_for(enum text_size_mode mode)
{
    return layout_fonts_for_family(mode, FONT_FAMILY_TERMINUS);
}

const struct layout_fonts *layout_fonts_for_family(enum text_size_mode mode,
                                                   enum font_family family)
{
    int index = (int)mode;
    if (index < TEXT_SIZE_COMPACT || index > TEXT_SIZE_LARGE) {
        index = TEXT_SIZE_NORMAL;
    }
    switch (family) {
    case FONT_FAMILY_PROGGY_CLEAN:
        return index == TEXT_SIZE_COMPACT ? &proggy_compact
                                          : (index == TEXT_SIZE_LARGE ? &proggy_large
                                                                      : &proggy_normal);
    case FONT_FAMILY_BIGBLUE_TERM:
        return index == TEXT_SIZE_COMPACT ? &bigblue_compact
                                          : (index == TEXT_SIZE_LARGE ? &bigblue_large
                                                                      : &bigblue_normal);
    case FONT_FAMILY_DEPARTURE_MONO:
        return index == TEXT_SIZE_COMPACT ? &departure_compact
                                          : (index == TEXT_SIZE_LARGE ? &departure_large
                                                                      : &departure_normal);
    case FONT_FAMILY_TERMINUS:
    default:
        return index == TEXT_SIZE_COMPACT ? &terminus_compact
                                          : (index == TEXT_SIZE_LARGE ? &terminus_large
                                                                      : &terminus_normal);
    }
}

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
    const struct layout_fonts *fonts;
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
    uint32_t element_id;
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
    const struct layout_fonts *fonts;
    const struct ui_theme *theme;
    struct layout *out;
    struct layout_float floats[LAYOUT_MAX_FLOATS];
    int align_override;
    int table_depth;
};

struct table_ref {
    struct table_cell *cell;
    int row;
    int col;
    int colspan;
    int rowspan;
    int outer_w;
    int content_w;
    int content_h;
};

static int layout_block_list(struct layout_ctx *ctx, const struct block_list *list,
                             int x, int y, int width);
static void layout_table(struct layout_ctx *ctx, const struct table *table, int x, int y,
                         int width, int *line_top);
static int measure_block_list_height(const struct layout_ctx *ctx,
                                     const struct block_list *list, int width);
static void measure_block_list_minmax(const struct block_list *list, int *min_w,
                                      int *max_w, const struct layout_fonts *fonts,
                                      int depth);
static void measure_table_minmax(const struct table *table, int *min_w, int *max_w,
                                 const struct layout_fonts *fonts, int depth);

struct line_region {
    int x;
    int width;
};

static int layout_grow(struct layout *out)
{
    int new_capacity = out->capacity == 0 ? 256 : out->capacity * 2;
    struct draw_op *ops = dmfm_realloc(out->ops, (size_t)new_capacity * sizeof(*ops));
    if (ops == NULL) {
        return -1;
    }
    out->ops = ops;
    out->capacity = new_capacity;
    return 0;
}

static struct draw_op *layout_op(struct layout *out)
{
    if (out == NULL) {
        return NULL;
    }
    if (out->nops >= out->capacity && layout_grow(out) != 0) {
        return NULL;
    }
    struct draw_op *op = &out->ops[out->nops++];
    dmfm_memset(op, 0, sizeof(*op));
    return op;
}

static void layout_text(struct layout *out, const struct font *font, int x, int baseline,
                        const char *text, int len, uint32_t color, const char *href,
                        uint32_t element_id)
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
    op->element_id = element_id;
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

static void layout_border_rect(struct layout *out, int x, int y, int w, int h,
                               uint32_t color)
{
    if (w <= 0 || h <= 0) {
        return;
    }
    layout_hline(out, x, y, w, color);
    layout_hline(out, x, y + h - 1, w, color);
    layout_rect(out, x, y, 1, h, color);
    layout_rect(out, x + w - 1, y, 1, h, color);
}

static void layout_image(struct layout *out, const struct image *image, int x, int y,
                         int w, int h, const char *href, uint32_t element_id)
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
    op->element_id = element_id;
    op->image = image;
    op->href = href;
}

static void layout_control(struct layout *out, const struct form_control *control,
                           int x, int y, int w, int h, uint32_t element_id)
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
    op->element_id = element_id;
    op->control = control;
}

static void layout_window(struct layout *out, int x, int y, int w, int h,
                          const struct font *font, const char *title, int len,
                          uint32_t element_id)
{
    struct draw_op *op = layout_op(out);
    if (op == NULL) {
        return;
    }
    op->type = OP_WINDOW;
    op->x = x;
    op->y = y;
    op->w = w;
    op->h = h;
    op->element_id = element_id;
    op->font = font;
    op->text = title;
    op->len = len;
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
                          int len, uint32_t color, bool underline, const char *href,
                          uint32_t element_id)
{
    if (ln->nsegs >= MAX_LINE_SEGS || len <= 0) {
        return;
    }
    struct line_seg *s = &ln->segs[ln->nsegs++];
    dmfm_memset(s, 0, sizeof(*s));
    s->element_id = element_id;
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
                         const char *href, uint32_t element_id)
{
    if (ln->nsegs >= MAX_LINE_SEGS || width <= 0 || height <= 0) {
        return;
    }
    struct line_seg *s = &ln->segs[ln->nsegs++];
    dmfm_memset(s, 0, sizeof(*s));
    s->element_id = element_id;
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
                         s->href, s->element_id);
        } else if (s->control != NULL) {
            layout_control(out, s->control, cx, baseline - s->height, s->width, s->height,
                           s->element_id);
        } else {
            layout_text(out, s->font, cx, baseline, s->text, s->len, s->color, s->href,
                        s->element_id);
            if (s->underline) {
                layout_hline(out, cx, baseline + 2, s->width, s->color);
            }
        }
        cx += s->width;
    }

    *line_top += ln->ascent + ln->descent + leading;
    line_reset(ln, base);
}

static void block_style_for(enum block_kind kind, const struct layout_fonts *fonts,
                            const struct ui_theme *theme, struct block_style *bs)
{
    dmfm_memset(bs, 0, sizeof(*bs));
    bs->fonts = fonts;
    bs->font = fonts->body;
    bs->color = theme->text;
    bs->leading = TEXT_LEADING;
    bs->align = ALIGN_LEFT;

    switch (kind) {
    case BLOCK_H1:
        bs->font = fonts->heading_bold;
        bs->leading = 6;
        bs->margin_top = 10;
        bs->margin_bottom = 8;
        break;
    case BLOCK_H2:
        bs->font = fonts->body_bold;
        bs->color = theme->accent;
        bs->leading = 4;
        bs->margin_top = 16;
        bs->margin_bottom = 6;
        break;
    case BLOCK_H3:
        bs->font = fonts->body_bold;
        bs->leading = 4;
        bs->margin_top = 12;
        bs->margin_bottom = 4;
        break;
    case BLOCK_PRE:
        bs->font = fonts->small;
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
    case BLOCK_TABLE:
        bs->leading = TEXT_LEADING;
        bs->margin_top = 6;
        bs->margin_bottom = 6;
        break;
    case BLOCK_TERMINAL:
        bs->leading = TEXT_LEADING;
        bs->margin_top = 8;
        bs->margin_bottom = 10;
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
        return bs->fonts->heading_bold;
    }
    if (kind == BLOCK_H2 || kind == BLOCK_H3) {
        return style == STYLE_SMALL ? bs->fonts->small : bs->fonts->body_bold;
    }
    switch (style) {
    case STYLE_BOLD:
        return bs->font == bs->fonts->small ? bs->fonts->small_bold : bs->fonts->body_bold;
    case STYLE_SMALL:
        return bs->fonts->small;
    case STYLE_CODE:
        return bs->font;
    default:
        return bs->font;
    }
}

static uint32_t run_color(const struct document *doc, const struct block_style *bs,
                          const struct text_run *run, const struct ui_theme *theme)
{
    if (theme->override_page_colors) {
        if (run->style == STYLE_LINK) {
            return theme->link;
        }
        if (run->style == STYLE_MUTED) {
            return theme->muted;
        }
        return bs->color;
    }
    if (run->color & DOC_COLOR_SET) {
        return DOC_COLOR_RGB(run->color);
    }
    if (run->style == STYLE_LINK) {
        return (doc->link_color & DOC_COLOR_SET) ? DOC_COLOR_RGB(doc->link_color) : theme->link;
    }
    if (run->style == STYLE_MUTED) {
        return theme->muted;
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
    return form_control_label(control);
}

static void control_display_size(const struct form_control *control, int max_width,
                                 const struct layout_fonts *fonts, int *out_w,
                                 int *out_h)
{
    const struct font *metric_font = fonts->body;
    const int cw = metric_font->cell_width;
    const int lh = metric_font->line_height;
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
            int tw = font_text_width(metric_font, control->options[i].text, -1);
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
    case FC_IMAGE:
        w = font_text_width(metric_font, control_label(control), -1) + 16;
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
    uint32_t element_id;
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
                line_add_text(&st->ln, font, spaces, 4, color, underline, href, st->element_id);
            } else {
                line_add_text(&st->ln, font, p - 1, 1, color, underline, href, st->element_id);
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
                              href, st->element_id);
                if (q < p) {
                    inline_flush(st, false);
                }
            }
        } else {
            if (st->ln.nsegs >= MAX_LINE_SEGS) {
                inline_flush(st, false);
            }
            line_add_text(&st->ln, font, word, word_len, color, underline, href, st->element_id);
        }
    }
}

static void layout_inline(struct layout_ctx *ctx, const struct block *block,
                          const struct block_style *bs, int x, int max_width,
                          int *line_top)
{
    struct inline_state st;
    dmfm_memset(&st, 0, sizeof(st));
    st.ctx = ctx;
    st.bs = bs;
    st.element_id = block->element_id;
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
                uint32_t fcolor = run_color(ctx->doc, bs, run, ctx->theme);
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
                    layout_image(ctx->out, img, fx, fy, iw, ih, href, block->element_id);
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
            line_add_box(&st.ln, img, NULL, iw, ih, href, block->element_id);
            continue;
        }

        if (run->control != NULL) {
            int cw;
            int ch;
            control_display_size(run->control, max_width, ctx->fonts, &cw, &ch);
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
            uint32_t control_element = run->control->element_id != 0
                                           ? run->control->element_id
                                           : block->element_id;
            line_add_box(&st.ln, NULL, run->control, cw, ch, href, control_element);
            continue;
        }

        const struct font *font = run_font(bs, block->kind, run->style);
        uint32_t color = run_color(ctx->doc, bs, run, ctx->theme);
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

    layout_rect(out, x, *line_top, width, block_h, ctx->theme->pre_bg);
    layout_hline(out, x, *line_top, width, ctx->theme->pre_border);
    layout_hline(out, x, *line_top + block_h - 1, width, ctx->theme->pre_border);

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
        uint32_t color = run_color(ctx->doc, bs, run, ctx->theme);
        bool underline = run->underline || run->style == STYLE_LINK;
        const char *href = run->href;
        const char *line_start = p;
        while (*p != '\0') {
            if (*p == '\n') {
                line_add_text(&ln, bs->font, line_start, (int)(p - line_start), color,
                              underline, href, block->element_id);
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
                      href, block->element_id);
    }
    flush_line(out, &ln, bs->font, text_x, text_w, ALIGN_LEFT, &y, bs->leading, true);

    *line_top += block_h;
}


/* ---- tables ------------------------------------------------------------- */

static void measure_text_minmax(const char *text, const struct font *font, bool pre,
                                int *out_min, int *out_max)
{
    *out_min = 0;
    *out_max = 0;
    if (text == NULL || font == NULL) {
        return;
    }
    int min_w = 0;
    int max_w = 0;
    int line_w = 0;
    int space_w = font_advance(font, ' ');
    const char *p = text;
    while (*p != '\0') {
        if (*p == '\n') {
            if (line_w > max_w) {
                max_w = line_w;
            }
            line_w = 0;
            p++;
            continue;
        }
        if (*p == ' ' || *p == '\t') {
            line_w += space_w;
            p++;
            continue;
        }
        const char *w = p;
        while (*p != '\0' && *p != ' ' && *p != '\t' && *p != '\n') {
            const char *next = p;
            utf8_decode(&next);
            p = next;
        }
        int ww = font_text_width(font, w, (int)(p - w));
        if (ww > min_w) {
            min_w = ww;
        }
        line_w += ww;
    }
    if (line_w > max_w) {
        max_w = line_w;
    }
    if (pre) {
        min_w = max_w;
    }
    if (min_w > 4096) {
        min_w = 4096;
    }
    if (max_w > 4096) {
        max_w = 4096;
    }
    if (max_w < min_w) {
        max_w = min_w;
    }
    *out_min = min_w;
    *out_max = max_w;
}

static void measure_table_minmax(const struct table *table, int *min_w, int *max_w,
                                 const struct layout_fonts *fonts, int depth)
{
    *min_w = 0;
    *max_w = 0;
    if (table == NULL || depth > 8) {
        return;
    }
    int spacing = table->cellspacing > 0 ? table->cellspacing : 0;
    if (spacing > 64) {
        spacing = 64;
    }
    int pad = table->cellpadding > 0 ? table->cellpadding : 0;
    if (pad > 64) {
        pad = 64;
    }
    int tbl_min = 0;
    int tbl_max = 0;
    for (int r = 0; r < table->nrows; r++) {
        const struct table_row *row = &table->rows[r];
        int row_min = spacing;
        int row_max = spacing;
        for (int c = 0; c < row->ncells; c++) {
            const struct table_cell *cell = &row->cells[c];
            int cmin = 0;
            int cmax = 0;
            measure_block_list_minmax(&cell->blocks, &cmin, &cmax, fonts, depth + 1);
            cmin += 2 * pad;
            cmax += 2 * pad;
            if (cell->width > 0) {
                if (cell->width > cmax) {
                    cmax = cell->width;
                }
                if (cell->width > cmin) {
                    cmin = cell->width;
                }
            }
            if (cmin + spacing > row_min) {
                row_min = cmin + spacing;
            }
            row_max += cmax + spacing;
        }
        if (row_min > tbl_min) {
            tbl_min = row_min;
        }
        if (row_max > tbl_max) {
            tbl_max = row_max;
        }
    }
    if (table->caption.nblocks > 0) {
        int capmin = 0;
        int capmax = 0;
        measure_block_list_minmax(&table->caption, &capmin, &capmax, fonts, depth + 1);
        if (capmin > tbl_min) {
            tbl_min = capmin;
        }
        if (capmax > tbl_max) {
            tbl_max = capmax;
        }
    }
    if (tbl_min < 1) {
        tbl_min = 1;
    }
    if (tbl_max < tbl_min) {
        tbl_max = tbl_min;
    }
    if (tbl_max > 4096) {
        tbl_max = 4096;
    }
    *min_w = tbl_min;
    *max_w = tbl_max;
}

static void measure_block_list_minmax(const struct block_list *list, int *min_w,
                                      int *max_w, const struct layout_fonts *fonts,
                                      int depth)
{
    *min_w = 0;
    *max_w = 0;
    if (list == NULL || depth > 10) {
        return;
    }
    for (int i = 0; i < list->nblocks; i++) {
        const struct block *block = &list->blocks[i];
        if (block->hidden || block->kind == BLOCK_HR) {
            continue;
        }
        struct block_style bs;
        block_style_for(block->kind, fonts, ui_theme_default(), &bs);
        int bmin = 0;
        int bmax = 0;
        if (block->kind == BLOCK_TABLE && block->table != NULL) {
            measure_table_minmax(block->table, &bmin, &bmax, fonts, depth + 1);
        } else if (block->kind == BLOCK_CONTAINER) {
            measure_block_list_minmax(&block->children, &bmin, &bmax, fonts, depth + 1);
            bmin += bs.indent;
            bmax += bs.indent;
        } else if (block->kind == BLOCK_TERMINAL) {
            measure_block_list_minmax(&block->children, &bmin, &bmax, fonts, depth + 1);
            int chrome = 2 * LAYOUT_WINDOW_BORDER + 2 * LAYOUT_WINDOW_BODY_PAD;
            bmin += chrome;
            bmax += chrome;
            if (block->terminal_title != NULL && block->terminal_title[0] != '\0') {
                int title_w = font_text_width(fonts->small_bold, block->terminal_title, -1) +
                              2 * LAYOUT_WINDOW_TITLE_PAD_X +
                              3 * LAYOUT_WINDOW_BUTTON_W + 2 * LAYOUT_WINDOW_BUTTON_GAP +
                              2 * LAYOUT_WINDOW_BUTTON_MARGIN +
                              2 * LAYOUT_WINDOW_BORDER;
                if (title_w > bmin) {
                    bmin = title_w;
                }
                if (title_w > bmax) {
                    bmax = title_w;
                }
            }
        } else {
            bool pre = block->kind == BLOCK_PRE;
            for (int r = 0; r < block->nruns; r++) {
                const struct text_run *run = &block->runs[r];
                const struct font *font = run_font(&bs, block->kind, run->style);
                if (run->image != NULL) {
                    const struct image *img = run->image;
                    if (img->loaded && img->pixels != NULL && img->src_width > 0 &&
                        img->src_height > 0) {
                        int iw = 0;
                        int ih = 0;
                        image_display_size(img, 0, &iw, &ih);
                        if (iw > bmin) {
                            bmin = iw;
                        }
                        bmax += iw;
                    } else {
                        const char *fb = (img->fallback != NULL && img->fallback[0] != '\0')
                                             ? img->fallback
                                             : "[image]";
                        int rmin = 0;
                        int rmax = 0;
                        measure_text_minmax(fb, font, false, &rmin, &rmax);
                        if (rmin > bmin) {
                            bmin = rmin;
                        }
                        bmax += rmax;
                    }
                } else if (run->control != NULL) {
                    int cw = 0;
                    int ch = 0;
                    control_display_size(run->control, 0, fonts, &cw, &ch);
                    if (cw > bmin) {
                        bmin = cw;
                    }
                    bmax += cw;
                } else if (run->text != NULL) {
                    int rmin = 0;
                    int rmax = 0;
                    measure_text_minmax(run->text, font, pre, &rmin, &rmax);
                    if (rmin > bmin) {
                        bmin = rmin;
                    }
                    if (pre) {
                        if (rmax > bmax) {
                            bmax = rmax;
                        }
                    } else {
                        bmax += rmax;
                    }
                }
            }
            bmin += bs.indent;
            bmax += bs.indent;
            if (bmin > 4096) {
                bmin = 4096;
            }
            if (bmax > 4096) {
                bmax = 4096;
            }
        }
        if (bmin > *min_w) {
            *min_w = bmin;
        }
        if (bmax > *max_w) {
            *max_w = bmax;
        }
    }
    if (*max_w > 4096) {
        *max_w = 4096;
    }
    if (*min_w > *max_w) {
        *min_w = *max_w;
    }
}

static void allocate_columns(int ncols, const int *col_min, const int *col_max,
                             int col_avail, int *col_w)
{
    long long sum_min = 0;
    long long sum_max = 0;
    for (int c = 0; c < ncols; c++) {
        sum_min += col_min[c];
        sum_max += col_max[c];
    }
    if (col_avail < ncols) {
        col_avail = ncols;
    }
    if (sum_min <= 0) {
        for (int c = 0; c < ncols; c++) {
            col_w[c] = 1;
        }
        int extra = col_avail - ncols;
        for (int c = 0; c < ncols && extra > 0; c++, extra--) {
            col_w[c]++;
        }
        return;
    }
    if (col_avail <= sum_min) {
        for (int c = 0; c < ncols; c++) {
            col_w[c] = (int)((long long)col_min[c] * col_avail / sum_min);
            if (col_w[c] < 1) {
                col_w[c] = 1;
            }
        }
        int sum = 0;
        for (int c = 0; c < ncols; c++) {
            sum += col_w[c];
        }
        int diff = col_avail - sum;
        while (diff > 0) {
            for (int c = 0; c < ncols && diff > 0; c++) {
                col_w[c]++;
                diff--;
            }
        }
        while (diff < 0) {
            bool changed = false;
            for (int c = ncols - 1; c >= 0 && diff < 0; c--) {
                if (col_w[c] > 1) {
                    col_w[c]--;
                    diff++;
                    changed = true;
                }
            }
            if (!changed) {
                break;
            }
        }
        return;
    }

    for (int c = 0; c < ncols; c++) {
        col_w[c] = col_min[c];
    }
    long long remaining = col_avail - sum_min;
    long long grow = sum_max - sum_min;
    if (remaining <= grow && grow > 0) {
        long long used = 0;
        for (int c = 0; c < ncols; c++) {
            int weight = col_max[c] - col_min[c];
            if (weight > 0) {
                int add = (int)(remaining * weight / grow);
                col_w[c] += add;
                used += add;
            }
        }
        long long left = remaining - used;
        for (int c = 0; c < ncols && left > 0; c++) {
            if (col_w[c] < col_max[c]) {
                col_w[c]++;
                left--;
            }
        }
        while (left > 0) {
            for (int c = 0; c < ncols && left > 0; c++) {
                col_w[c]++;
                left--;
            }
        }
        return;
    }

    for (int c = 0; c < ncols; c++) {
        col_w[c] = col_max[c];
    }
    remaining -= grow;
    if (remaining > 0) {
        long long base = sum_max > 0 ? sum_max : ncols;
        long long used = 0;
        for (int c = 0; c < ncols; c++) {
            long long weight = sum_max > 0 ? col_max[c] : 1;
            int add = (int)(remaining * weight / base);
            col_w[c] += add;
            used += add;
        }
        long long left = remaining - used;
        for (int c = 0; c < ncols && left > 0; c++, left--) {
            col_w[c]++;
        }
        while (left > 0) {
            for (int c = 0; c < ncols && left > 0; c++) {
                col_w[c]++;
                left--;
            }
        }
    }
}

static int measure_block_list_height(const struct layout_ctx *ctx,
                                     const struct block_list *list, int width)
{
    /* Measure-only pass: out == NULL disables op emission and allocation. */
    struct layout_ctx mctx;
    dmfm_memset(&mctx, 0, sizeof(mctx));
    mctx.doc = ctx->doc;
    mctx.fonts = ctx->fonts;
    mctx.theme = ctx->theme;
    mctx.out = NULL;
    mctx.align_override = ctx->align_override;
    mctx.table_depth = ctx->table_depth;
    int bottom = layout_block_list(&mctx, list, 0, 0, width);
    int fb = floats_bottom(&mctx);
    if (fb > bottom) {
        bottom = fb;
    }
    return bottom;
}

static void layout_table(struct layout_ctx *ctx, const struct table *table, int x, int y,
                         int width, int *line_top)
{
    if (table == NULL || ctx == NULL) {
        return;
    }
    if (ctx->table_depth > 8 || table->nrows <= 0) {
        return;
    }
    int depth = ctx->table_depth;
    ctx->table_depth = depth + 1;

    int nrows = table->nrows;
    int ncols = 0;
    int spacing = table->cellspacing > 0 ? table->cellspacing : 0;
    if (spacing > 64) {
        spacing = 64;
    }
    int pad = table->cellpadding > 0 ? table->cellpadding : 0;
    if (pad > 64) {
        pad = 64;
    }

    struct dmfm_arena scratch;
    dmfm_arena_init(&scratch);
    struct table_ref **row_refs =
        dmfm_arena_calloc(&scratch, (size_t)nrows, sizeof(*row_refs));
    unsigned char *occ =
        dmfm_arena_calloc(&scratch, (size_t)nrows * MAX_TABLE_COLS, 1);
    if (row_refs == NULL || occ == NULL) {
        dmfm_arena_free(&scratch);
        ctx->table_depth = depth;
        return;
    }
    for (int r = 0; r < nrows; r++) {
        struct table_row *row = &table->rows[r];
        if (row->ncells <= 0) {
            continue;
        }
        row_refs[r] =
            dmfm_arena_calloc(&scratch, (size_t)row->ncells, sizeof(struct table_ref));
        if (row_refs[r] == NULL) {
            continue;
        }
        int next_col = 0;
        for (int c = 0; c < row->ncells; c++) {
            struct table_cell *cell = &row->cells[c];
            struct table_ref *ref = &row_refs[r][c];
            ref->cell = cell;
            ref->row = r;
            int col = next_col;
            while (col < MAX_TABLE_COLS && occ[(size_t)r * MAX_TABLE_COLS + col]) {
                col++;
            }
            if (col >= MAX_TABLE_COLS) {
                ref->col = -1;
                continue;
            }
            int cs = cell->colspan < 1 ? 1 : cell->colspan;
            if (cs > MAX_TABLE_COLS - col) {
                cs = MAX_TABLE_COLS - col;
            }
            int rs = cell->rowspan < 1 ? 1 : cell->rowspan;
            if (rs > nrows - r) {
                rs = nrows - r;
            }
            ref->col = col;
            ref->colspan = cs;
            ref->rowspan = rs;
            for (int rr = r; rr < r + rs; rr++) {
                for (int cc = col; cc < col + cs; cc++) {
                    occ[(size_t)rr * MAX_TABLE_COLS + cc] = 1;
                }
            }
            if (col + cs > ncols) {
                ncols = col + cs;
            }
            next_col = col + cs;
        }
    }
    if (ncols <= 0) {
        dmfm_arena_free(&scratch);
        ctx->table_depth = depth;
        return;
    }

    int *col_min = dmfm_arena_calloc(&scratch, (size_t)ncols, sizeof(int));
    int *col_max = dmfm_arena_calloc(&scratch, (size_t)ncols, sizeof(int));
    int *col_w = dmfm_arena_calloc(&scratch, (size_t)ncols, sizeof(int));
    int *col_x = dmfm_arena_calloc(&scratch, (size_t)ncols, sizeof(int));
    int *row_h = dmfm_arena_calloc(&scratch, (size_t)nrows, sizeof(int));
    int *row_y = dmfm_arena_calloc(&scratch, (size_t)nrows, sizeof(int));
    if (col_min == NULL || col_max == NULL || col_w == NULL || col_x == NULL ||
        row_h == NULL || row_y == NULL) {
        dmfm_arena_free(&scratch);
        ctx->table_depth = depth;
        return;
    }

    for (int r = 0; r < nrows; r++) {
        if (row_refs[r] == NULL) {
            continue;
        }
        for (int c = 0; c < table->rows[r].ncells; c++) {
            struct table_ref *ref = &row_refs[r][c];
            if (ref->col < 0) {
                continue;
            }
            int cmin = 0;
            int cmax = 0;
            measure_block_list_minmax(&ref->cell->blocks, &cmin, &cmax, ctx->fonts, 0);
            int extra = 0;
            if (ref->cell->width > 0) {
                extra = ref->cell->width;
            } else if (ref->cell->width_pct > 0) {
                extra = (int)((long long)width * ref->cell->width_pct / 100);
            }
            if (extra > 0) {
                int d = extra - 2 * pad;
                if (d < 0) {
                    d = 0;
                }
                if (d > cmax) {
                    cmax = d;
                }
                if (d > cmin) {
                    cmin = d;
                }
            }
            int cs = ref->colspan;
            int req_min = (cmin + 2 * pad + cs - 1) / cs;
            int req_max = (cmax + 2 * pad + cs - 1) / cs;
            for (int k = 0; k < cs && ref->col + k < ncols; k++) {
                int ci = ref->col + k;
                if (req_min > col_min[ci]) {
                    col_min[ci] = req_min;
                }
                if (req_max > col_max[ci]) {
                    col_max[ci] = req_max;
                }
            }
        }
    }
    for (int c = 0; c < ncols; c++) {
        if (col_min[c] < 1) {
            col_min[c] = 1;
        }
        if (col_max[c] < col_min[c]) {
            col_max[c] = col_min[c];
        }
    }

    long long sum_min = 0;
    long long sum_max = 0;
    for (int c = 0; c < ncols; c++) {
        sum_min += col_min[c];
        sum_max += col_max[c];
    }
    long long min_total = (long long)spacing * (ncols + 1) + sum_min;
    long long nat_total = (long long)spacing * (ncols + 1) + sum_max;
    int avail = width > 0 ? width : 1;
    long long target;
    if (table->width_pct > 0) {
        target = (long long)avail * table->width_pct / 100;
    } else if (table->width > 0) {
        target = table->width;
    } else {
        target = nat_total;
    }
    if (target > avail) {
        target = avail;
    }
    if (target < min_total && min_total <= avail) {
        target = min_total;
    }
    if (target < 1) {
        target = 1;
    }
    int col_avail = (int)(target - (long long)spacing * (ncols + 1));
    if (col_avail < ncols) {
        col_avail = ncols;
    }
    allocate_columns(ncols, col_min, col_max, col_avail, col_w);

    int table_total_w = spacing * (ncols + 1);
    for (int c = 0; c < ncols; c++) {
        table_total_w += col_w[c];
    }
    int table_x = x;
    if (table_total_w < width) {
        if (table->align == HALIGN_CENTER) {
            table_x = x + (width - table_total_w) / 2;
        } else if (table->align == HALIGN_RIGHT) {
            table_x = x + width - table_total_w;
        }
    }
    if (table_x < x) {
        table_x = x;
    }
    col_x[0] = table_x + spacing;
    for (int c = 1; c < ncols; c++) {
        col_x[c] = col_x[c - 1] + col_w[c - 1] + spacing;
    }

    int table_top = *line_top;
    if (table->caption.nblocks > 0) {
        struct layout_ctx cap_ctx = *ctx;
        dmfm_memset(cap_ctx.floats, 0, sizeof(cap_ctx.floats));
        int after = layout_block_list(&cap_ctx, &table->caption, table_x, table_top,
                                      table_total_w);
        table_top = after + 4;
    }

    for (int r = 0; r < nrows; r++) {
        if (row_refs[r] == NULL) {
            continue;
        }
        for (int c = 0; c < table->rows[r].ncells; c++) {
            struct table_ref *ref = &row_refs[r][c];
            if (ref->col < 0) {
                continue;
            }
            int outer_w = spacing * (ref->colspan - 1);
            for (int k = 0; k < ref->colspan && ref->col + k < ncols; k++) {
                outer_w += col_w[ref->col + k];
            }
            ref->outer_w = outer_w;
            int content_w = outer_w - 2 * pad;
            if (content_w < 1) {
                content_w = 1;
            }
            ref->content_w = content_w;
            ref->content_h = measure_block_list_height(ctx, &ref->cell->blocks, content_w);
        }
    }

    for (int r = 0; r < nrows; r++) {
        if (row_refs[r] == NULL) {
            continue;
        }
        for (int c = 0; c < table->rows[r].ncells; c++) {
            struct table_ref *ref = &row_refs[r][c];
            if (ref->col < 0 || ref->rowspan != 1) {
                continue;
            }
            int need = ref->content_h + 2 * pad;
            if (need > row_h[r]) {
                row_h[r] = need;
            }
        }
    }
    for (int r = 0; r < nrows; r++) {
        if (row_refs[r] == NULL) {
            continue;
        }
        for (int c = 0; c < table->rows[r].ncells; c++) {
            struct table_ref *ref = &row_refs[r][c];
            if (ref->col < 0 || ref->rowspan <= 1) {
                continue;
            }
            int need = ref->content_h + 2 * pad;
            int avail_h = spacing * (ref->rowspan - 1);
            for (int k = 0; k < ref->rowspan; k++) {
                avail_h += row_h[r + k];
            }
            if (need > avail_h) {
                row_h[r + ref->rowspan - 1] += need - avail_h;
            }
        }
    }

    row_y[0] = table_top + spacing;
    for (int r = 1; r < nrows; r++) {
        row_y[r] = row_y[r - 1] + row_h[r - 1] + spacing;
    }
    int table_total_h = spacing * (nrows + 1);
    for (int r = 0; r < nrows; r++) {
        table_total_h += row_h[r];
    }

    struct layout *out = ctx->out;
    if (table->bg_color & DOC_COLOR_SET) {
        uint32_t bg = ctx->theme->override_page_colors ? ctx->theme->pre_bg
                                                        : DOC_COLOR_RGB(table->bg_color);
        layout_rect(out, table_x, table_top, table_total_w, table_total_h, bg);
    }
    for (int r = 0; r < nrows; r++) {
        if (row_refs[r] == NULL) {
            continue;
        }
        for (int c = 0; c < table->rows[r].ncells; c++) {
            struct table_ref *ref = &row_refs[r][c];
            if (ref->col < 0) {
                continue;
            }
            int outer_h = spacing * (ref->rowspan - 1);
            for (int k = 0; k < ref->rowspan; k++) {
                outer_h += row_h[r + k];
            }
            if (ref->cell->bg_color & DOC_COLOR_SET) {
                uint32_t bg = ctx->theme->override_page_colors
                                  ? ctx->theme->pre_bg
                                  : DOC_COLOR_RGB(ref->cell->bg_color);
                layout_rect(out, col_x[ref->col], row_y[r], ref->outer_w, outer_h, bg);
            }
        }
    }
    if (table->border > 0) {
        layout_border_rect(out, table_x, table_top, table_total_w, table_total_h,
                           ctx->theme->rule);
        for (int r = 0; r < nrows; r++) {
            if (row_refs[r] == NULL) {
                continue;
            }
            for (int c = 0; c < table->rows[r].ncells; c++) {
                struct table_ref *ref = &row_refs[r][c];
                if (ref->col < 0) {
                    continue;
                }
                int outer_h = spacing * (ref->rowspan - 1);
                for (int k = 0; k < ref->rowspan; k++) {
                    outer_h += row_h[r + k];
                }
                layout_border_rect(out, col_x[ref->col], row_y[r], ref->outer_w,
                                   outer_h, ctx->theme->rule);
            }
        }
    }
    if (out != NULL) {
        for (int r = 0; r < nrows; r++) {
            if (row_refs[r] == NULL) {
                continue;
            }
            for (int c = 0; c < table->rows[r].ncells; c++) {
                struct table_ref *ref = &row_refs[r][c];
                if (ref->col < 0) {
                    continue;
                }
                int outer_h = spacing * (ref->rowspan - 1);
                for (int k = 0; k < ref->rowspan; k++) {
                    outer_h += row_h[r + k];
                }
                int extra = outer_h - 2 * pad - ref->content_h;
                int voff = 0;
                if (ref->cell->valign == VALIGN_MIDDLE && extra > 0) {
                    voff = extra / 2;
                } else if (ref->cell->valign == VALIGN_BOTTOM && extra > 0) {
                    voff = extra;
                }
                struct layout_ctx cell_ctx = *ctx;
                dmfm_memset(cell_ctx.floats, 0, sizeof(cell_ctx.floats));
                if (ref->cell->align == HALIGN_CENTER) {
                    cell_ctx.align_override = HALIGN_CENTER;
                } else if (ref->cell->align == HALIGN_RIGHT) {
                    cell_ctx.align_override = HALIGN_RIGHT;
                } else {
                    cell_ctx.align_override = 0;
                }
                layout_block_list(&cell_ctx, &ref->cell->blocks, col_x[ref->col] + pad,
                                  row_y[r] + pad + voff, ref->content_w);
            }
        }
    }

    *line_top = table_top + table_total_h;

    dmfm_arena_free(&scratch);
    ctx->table_depth = depth;
}

static void layout_terminal(struct layout_ctx *ctx, const struct block *block,
                            int x, int y, int width, int *line_top)
{
    const struct font *title_font = ctx->fonts->small_bold;
    int title_h = layout_window_title_height(title_font);
    int inner_w = width - 2 * LAYOUT_WINDOW_BORDER - 2 * LAYOUT_WINDOW_BODY_PAD;
    if (inner_w < 1) {
        inner_w = 1;
    }
    int content_x = x + LAYOUT_WINDOW_BORDER + LAYOUT_WINDOW_BODY_PAD;
    int content_y = y + LAYOUT_WINDOW_BORDER + title_h + LAYOUT_WINDOW_BODY_PAD;
    int content_h = measure_block_list_height(ctx, &block->children, inner_w);
    if (content_h < 0) {
        content_h = 0;
    }
    int total_h = 2 * LAYOUT_WINDOW_BORDER + title_h + 2 * LAYOUT_WINDOW_BODY_PAD +
                  content_h;
    if (ctx->out != NULL) {
        const char *title = block->terminal_title != NULL ? block->terminal_title : "";
        layout_window(ctx->out, x, y, width, total_h, title_font, title,
                      (int)strlen(title), block->element_id);
        layout_block_list(ctx, &block->children, content_x, content_y, inner_w);
    }
    *line_top = y + total_h;
}

/* ---- block lists -------------------------------------------------------- */

static int layout_block_list(struct layout_ctx *ctx, const struct block_list *list,
                             int x, int y, int width)
{
    int line_top = y;
    for (int i = 0; i < list->nblocks; i++) {
        const struct block *block = &list->blocks[i];
        if (block->hidden) {
            continue;
        }
        struct block_style bs;
        block_style_for(block->kind, ctx->fonts, ctx->theme, &bs);
        if (ctx->align_override == HALIGN_CENTER) {
            bs.align = ALIGN_CENTER;
        } else if (ctx->align_override == HALIGN_RIGHT) {
            bs.align = ALIGN_RIGHT;
        }

        if (block->kind == BLOCK_HR) {
            line_top += 8;
            layout_hline(ctx->out, x, line_top, width, ctx->theme->rule);
            line_top += 1 + 8;
            continue;
        }

        line_top += bs.margin_top;

        if (block->kind == BLOCK_TABLE && block->table != NULL) {
            layout_table(ctx, block->table, x, line_top, width, &line_top);
        } else if (block->kind == BLOCK_CONTAINER) {
            int cx = x + bs.indent;
            int cw = width - bs.indent;
            if (cw < 1) {
                cw = 1;
            }
            line_top = layout_block_list(ctx, &block->children, cx, line_top, cw);
        } else if (block->kind == BLOCK_TERMINAL) {
            layout_terminal(ctx, block, x, line_top, width, &line_top);
        } else if (block->kind == BLOCK_PRE) {
            layout_pre(ctx, block, &bs, x, width, &line_top);
        } else {
            int content_x = x + bs.indent;
            int content_w = width - bs.indent;
            if (content_w < 1) {
                content_w = 1;
            }
            if (block->kind == BLOCK_LIST) {
                int baseline = line_top + ctx->fonts->body->ascent;
                layout_rect(ctx->out, x + 5, baseline - 5, 4, 4, ctx->theme->accent);
            }
            layout_inline(ctx, block, &bs, content_x, content_w, &line_top);
        }

        line_top += bs.margin_bottom;
    }
    return line_top;
}

int layout_document_opts(const struct document *doc, int x, int y, int width,
                         const struct layout_options *options, struct layout *out)
{
    if (out == NULL) {
        return -1;
    }
    out->x = x;
    out->y = y;
    out->width = width;
    out->height = 0;
    if (doc == NULL || width <= 0) {
        return 0;
    }

    struct layout_options defaults = {
        .text_size = TEXT_SIZE_NORMAL,
        .font_family = FONT_FAMILY_TERMINUS,
        .theme = ui_theme_default(),
    };
    const struct layout_options *opts = options != NULL ? options : &defaults;
    const struct ui_theme *theme = opts->theme != NULL ? opts->theme : ui_theme_default();

    struct layout_ctx ctx;
    dmfm_memset(&ctx, 0, sizeof(ctx));
    ctx.doc = doc;
    ctx.fonts = layout_fonts_for_family(opts->text_size, opts->font_family);
    ctx.theme = theme;
    ctx.out = out;

    int bottom = layout_block_list(&ctx, &doc->body, x, y + PAGE_PAD_TOP, width);
    int float_bottom = floats_bottom(&ctx);
    if (float_bottom > bottom) {
        bottom = float_bottom;
    }
    out->height = bottom + PAGE_PAD_BOTTOM;
    return 0;
}

int layout_document_sized(const struct document *doc, int x, int y, int width,
                          enum text_size_mode size, struct layout *out)
{
    struct layout_options opts = {
        .text_size = size,
        .font_family = FONT_FAMILY_TERMINUS,
        .theme = ui_theme_default(),
    };
    return layout_document_opts(doc, x, y, width, &opts, out);
}

int layout_document(const struct document *doc, int x, int y, int width,
                    struct layout *out)
{
    return layout_document_sized(doc, x, y, width, TEXT_SIZE_NORMAL, out);
}

void layout_init(struct layout *layout)
{
    dmfm_memset(layout, 0, sizeof(*layout));
}

void layout_free(struct layout *layout)
{
    if (layout == NULL) {
        return;
    }
    DMFM_FREE(layout->ops);
    dmfm_memset(layout, 0, sizeof(*layout));
}
