#ifndef NAVINET_LAYOUT_LAYOUT_H
#define NAVINET_LAYOUT_LAYOUT_H

#include "doc/document.h"
#include "text/font.h"
#include "text/font_family.h"
#include "text/text_size.h"

#include <stdint.h>

struct image;
struct form_control;
struct ui_theme;

struct layout_fonts {
    const struct font *small;
    const struct font *small_bold;
    const struct font *body;
    const struct font *body_bold;
    const struct font *heading;
    const struct font *heading_bold;
};

const struct layout_fonts *layout_fonts_for(enum text_size_mode mode);
const struct layout_fonts *layout_fonts_for_family(enum text_size_mode mode,
                                                  enum font_family family);

struct layout_options {
    enum text_size_mode text_size;
    enum font_family font_family;
    const struct ui_theme *theme;
};

#define LAYOUT_WINDOW_BORDER 3
#define LAYOUT_WINDOW_TITLE_BEVEL 2
#define LAYOUT_WINDOW_TITLE_CREASE 1
#define LAYOUT_WINDOW_TITLE_PAD_X 8
#define LAYOUT_WINDOW_TITLE_PAD_Y 4
#define LAYOUT_WINDOW_BODY_PAD 8
#define LAYOUT_WINDOW_BUTTON_W 18
#define LAYOUT_WINDOW_BUTTON_H 18
#define LAYOUT_WINDOW_BUTTON_BEVEL 2
#define LAYOUT_WINDOW_BUTTON_GAP 3
#define LAYOUT_WINDOW_BUTTON_MARGIN 5

static inline int layout_window_title_height(const struct font *title_font)
{
    return (title_font != NULL ? title_font->line_height : 16) +
           2 * LAYOUT_WINDOW_TITLE_PAD_Y;
}

static inline int layout_window_title_fill_height(const struct font *title_font)
{
    int h = layout_window_title_height(title_font) -
            2 * LAYOUT_WINDOW_TITLE_BEVEL - LAYOUT_WINDOW_TITLE_CREASE;
    return h > 0 ? h : 1;
}

static inline int layout_window_button_size(const struct font *title_font)
{
    int size = LAYOUT_WINDOW_BUTTON_W < LAYOUT_WINDOW_BUTTON_H
                   ? LAYOUT_WINDOW_BUTTON_W
                   : LAYOUT_WINDOW_BUTTON_H;
    int fill_h = layout_window_title_fill_height(title_font);
    if (size > fill_h) {
        size = fill_h;
    }
    if (size < 6) {
        size = 6;
    }
    return size;
}

static inline int layout_window_button_bevel(int button_size)
{
    return button_size >= 10 ? LAYOUT_WINDOW_BUTTON_BEVEL : 1;
}

static inline int layout_window_button_inset(int button_size)
{
    return 1 + layout_window_button_bevel(button_size);
}

static inline int layout_window_button_well(int button_size)
{
    int well = button_size - 2 * layout_window_button_inset(button_size);
    return well > 0 ? well : 1;
}

static inline int layout_window_maximize_inner_size(int button_size)
{
    int well = layout_window_button_well(button_size);
    int size = (well * 2) / 3;
    if (size < 3) {
        size = well < 3 ? well : 3;
    }
    if (size > well) {
        size = well;
    }
    if (size < 1) {
        size = 1;
    }
    return size;
}

static inline int layout_window_minimize_inner_size(int button_size)
{
    int well = layout_window_button_well(button_size);
    int size = well / 3;
    if (size < 3) {
        size = 3;
    }
    if (size > 4) {
        size = 4;
    }
    if (size > well) {
        size = well;
    }
    if (size < 1) {
        size = 1;
    }
    return size;
}

static inline int layout_window_button_y(const struct font *title_font, int title_y)
{
    int fill_h = layout_window_title_fill_height(title_font);
    int btn = layout_window_button_size(title_font);
    return title_y + LAYOUT_WINDOW_TITLE_BEVEL + (fill_h - btn) / 2;
}

enum op_type {
    OP_TEXT = 0,
    OP_RECT,
    OP_HLINE,
    OP_IMAGE,
    OP_CONTROL,
    OP_WINDOW,
};

struct draw_op {
    enum op_type type;
    int x;
    int y; /* OP_TEXT: baseline; others: top */
    int w;
    int h;
    uint32_t element_id;
    uint32_t color;
    const struct font *font;
    const char *text;
    int len;
    const char *href;
    const struct image *image;
    const struct form_control *control;
};

struct layout {
    struct draw_op *ops;
    int nops;
    int capacity;
    int x;
    int y;
    int width;
    int height;
};

void layout_init(struct layout *layout);
void layout_free(struct layout *layout);

/* Lays out a document at (x, y) with the given content width and text size.
 * Returns 0 on success; layout->height is the full document height. */
int layout_document_sized(const struct document *doc, int x, int y, int width,
                          enum text_size_mode size, struct layout *out);
int layout_document_opts(const struct document *doc, int x, int y, int width,
                         const struct layout_options *options, struct layout *out);
/* Convenience wrapper using TEXT_SIZE_NORMAL / Terminus / Default theme. */
int layout_document(const struct document *doc, int x, int y, int width,
                    struct layout *out);

#endif
