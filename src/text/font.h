#ifndef NAVINET_TEXT_FONT_H
#define NAVINET_TEXT_FONT_H

#include "canvas/canvas.h"

#include <stdint.h>

struct font_glyph {
    uint16_t bits_offset;
    uint8_t row_bytes;
    uint8_t width;
    uint8_t height;
    int8_t xoff;
    int8_t yoff;
    uint8_t advance;
};

struct font {
    const char *name;
    int pixel_size;
    int ascent;
    int descent;
    int line_height;
    int cell_width;
    const struct font_glyph *glyphs;
    int nglyphs;
    const unsigned char *bits;
    const uint16_t *map; /* U+0020..U+00FF -> glyph index, or 0xFFFF */
};

extern const struct font font_small;
extern const struct font font_small_bold;
extern const struct font font_body;
extern const struct font font_body_bold;
extern const struct font font_heading;
extern const struct font font_heading_bold;

const struct font_glyph *font_glyph(const struct font *font, uint32_t codepoint);
int font_advance(const struct font *font, uint32_t codepoint);
int font_text_width(const struct font *font, const char *text, int len);
/* Width of the first nbytes bytes of text (used for caret positioning). */
int font_text_width_n(const struct font *font, const char *text, int nbytes);

/* Draws UTF-8 text with its baseline at baseline_y. Returns the x after the
 * last glyph. len < 0 means NUL-terminated. */
int font_draw_text(struct canvas *c, const struct font *font, int x, int baseline_y,
                   const char *text, int len, uint32_t color);

#endif
