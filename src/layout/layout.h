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

#define LAYOUT_WINDOW_BORDER 2
#define LAYOUT_WINDOW_TITLE_PAD_X 8
#define LAYOUT_WINDOW_TITLE_PAD_Y 4
#define LAYOUT_WINDOW_BODY_PAD 8
#define LAYOUT_WINDOW_BUTTON_W 14
#define LAYOUT_WINDOW_BUTTON_H 14
#define LAYOUT_WINDOW_BUTTON_GAP 3
#define LAYOUT_WINDOW_BUTTON_MARGIN 5

static inline int layout_window_title_height(const struct font *title_font)
{
    return (title_font != NULL ? title_font->line_height : 16) +
           2 * LAYOUT_WINDOW_TITLE_PAD_Y;
}

static inline int layout_window_button_size(const struct font *title_font)
{
    int size = LAYOUT_WINDOW_BUTTON_W < LAYOUT_WINDOW_BUTTON_H
                   ? LAYOUT_WINDOW_BUTTON_W
                   : LAYOUT_WINDOW_BUTTON_H;
    int title_h = layout_window_title_height(title_font);
    if (size > title_h - 4) {
        size = title_h - 4;
    }
    if (size < 6) {
        size = 6;
    }
    return size;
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
