#include "text/font.h"

#include "text/utf8.h"

#include <string.h>

#define MAP_MISSING 0xFFFFu
#define FIRST_CP 32u
#define LAST_CP 255u

const struct font_glyph *font_glyph(const struct font *font, uint32_t codepoint)
{
    if (font == NULL) {
        return NULL;
    }
    if (codepoint >= FIRST_CP && codepoint <= LAST_CP) {
        uint16_t index = font->map[codepoint - FIRST_CP];
        if (index != MAP_MISSING && index < font->nglyphs) {
            return &font->glyphs[index];
        }
    }
    /* Missing glyph: use '?' when available. */
    if (codepoint != '?') {
        return font_glyph(font, '?');
    }
    return NULL;
}

int font_advance(const struct font *font, uint32_t codepoint)
{
    const struct font_glyph *g = font_glyph(font, codepoint);
    if (g == NULL || g->advance == 0) {
        return font != NULL ? font->cell_width : 0;
    }
    return g->advance;
}

int font_text_width(const struct font *font, const char *text, int len)
{
    if (font == NULL || text == NULL) {
        return 0;
    }
    const char *p = text;
    const char *end = (len < 0) ? NULL : text + len;
    int width = 0;
    while (*p != '\0' && (end == NULL || p < end)) {
        uint32_t cp = utf8_decode(&p);
        width += font_advance(font, cp);
    }
    return width;
}

int font_text_width_n(const struct font *font, const char *text, int nbytes)
{
    if (nbytes < 0) {
        return font_text_width(font, text, -1);
    }
    return font_text_width(font, text, nbytes);
}

int font_draw_text(struct canvas *c, const struct font *font, int x, int baseline_y,
                   const char *text, int len, uint32_t color)
{
    if (c == NULL || font == NULL || text == NULL) {
        return x;
    }

    const char *p = text;
    const char *end = (len < 0) ? NULL : text + len;
    int cx = x;

    while (*p != '\0' && (end == NULL || p < end)) {
        uint32_t cp = utf8_decode(&p);
        const struct font_glyph *g = font_glyph(font, cp);
        if (g != NULL && g->width > 0 && g->height > 0) {
            int gx = cx + g->xoff;
            int gy = baseline_y - (g->yoff + g->height);
            const unsigned char *bits = font->bits + g->bits_offset;

            /* Cheap rejection before walking rows. */
            int x1 = gx + g->width;
            int y1 = gy + g->height;
            if (!(x1 <= c->clip_x || gx >= c->clip_x + c->clip_w ||
                  y1 <= c->clip_y || gy >= c->clip_y + c->clip_h)) {
                for (int row = 0; row < g->height; row++) {
                    const unsigned char *rowbits = bits + row * g->row_bytes;
                    int py = gy + row;
                    if (py < c->clip_y || py >= c->clip_y + c->clip_h) {
                        continue;
                    }
                    for (int col = 0; col < g->width; col++) {
                        if (rowbits[col >> 3] & (0x80u >> (col & 7))) {
                            canvas_pixel(c, gx + col, py, color);
                        }
                    }
                }
            }
        }
        cx += (g != NULL && g->advance != 0) ? g->advance : font->cell_width;
    }
    return cx;
}
