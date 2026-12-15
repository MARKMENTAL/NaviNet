#include "text/font.h"

#include "text/utf8.h"

#include <string.h>

#define MAP_MISSING 0xFFFFu
#define FIRST_CP 32u
#define LAST_CP 255u

static const struct font_glyph *lookup_own(const struct font *font, uint32_t codepoint)
{
    if (font->map != NULL && codepoint >= FIRST_CP && codepoint <= LAST_CP) {
        uint16_t index = font->map[codepoint - FIRST_CP];
        if (index != MAP_MISSING && index < font->nglyphs) {
            return &font->glyphs[index];
        }
    }
    if (font->ranges != NULL && font->nranges > 0 && codepoint > LAST_CP) {
        int lo = 0;
        int hi = font->nranges - 1;
        while (lo <= hi) {
            int mid = lo + (hi - lo) / 2;
            const struct font_range *r = &font->ranges[mid];
            if (codepoint < r->first) {
                hi = mid - 1;
            } else if (codepoint > r->last) {
                lo = mid + 1;
            } else {
                uint32_t index = r->glyph_base + (codepoint - r->first);
                if (index < (uint32_t)font->nglyphs) {
                    return &font->glyphs[index];
                }
                return NULL;
            }
        }
    }
    return NULL;
}

const struct font_glyph *font_glyph_from(const struct font *font, uint32_t codepoint,
                                         const struct font **source)
{
    if (source != NULL) {
        *source = font;
    }
    if (font == NULL) {
        return NULL;
    }
    const struct font *cur = font;
    for (int depth = 0; depth < 4 && cur != NULL; depth++) {
        const struct font_glyph *g = lookup_own(cur, codepoint);
        if (g != NULL) {
            if (source != NULL) {
                *source = cur;
            }
            return g;
        }
        cur = cur->fallback;
    }
    if (codepoint != '?') {
        return font_glyph_from(font, '?', source);
    }
    return NULL;
}

const struct font_glyph *font_glyph(const struct font *font, uint32_t codepoint)
{
    return font_glyph_from(font, codepoint, NULL);
}

static int glyph_advance(const struct font *font, const struct font *source,
                         const struct font_glyph *g)
{
    int adv = (g != NULL && g->advance != 0) ? g->advance
                                             : (source != NULL ? source->cell_width : 0);
    if (font != NULL && font->synthetic_bold && source == font) {
        adv += 1;
    }
    return adv;
}

int font_advance(const struct font *font, uint32_t codepoint)
{
    const struct font *source = NULL;
    const struct font_glyph *g = font_glyph_from(font, codepoint, &source);
    return glyph_advance(font, source, g);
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
        const struct font *source = NULL;
        const struct font_glyph *g = font_glyph_from(font, cp, &source);
        if (g != NULL && g->width > 0 && g->height > 0 && source != NULL) {
            int gx = cx + g->xoff;
            int gy = baseline_y - (g->yoff + g->height);
            const unsigned char *bits = source->bits + g->bits_offset;
            bool embolden = font->synthetic_bold && source == font;

            /* Cheap rejection before walking rows. */
            int x1 = gx + g->width + (embolden ? 1 : 0);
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
                            if (embolden) {
                                canvas_pixel(c, gx + col + 1, py, color);
                            }
                        }
                    }
                }
            }
        }
        cx += glyph_advance(font, source, g);
    }
    return cx;
}
