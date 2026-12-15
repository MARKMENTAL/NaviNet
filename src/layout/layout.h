#ifndef NAVINET_LAYOUT_LAYOUT_H
#define NAVINET_LAYOUT_LAYOUT_H

#include "doc/document.h"
#include "text/font.h"

#include <stdint.h>

struct image;
struct form_control;

enum op_type {
    OP_TEXT = 0,
    OP_RECT,
    OP_HLINE,
    OP_IMAGE,
    OP_CONTROL,
};

struct draw_op {
    enum op_type type;
    int x;
    int y; /* OP_TEXT: baseline; others: top */
    int w;
    int h;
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

/* Lays out a document at (x, y) with the given content width. Returns 0 on
 * success; layout->height is the full document height. */
int layout_document(const struct document *doc, int x, int y, int width,
                    struct layout *out);

#endif
