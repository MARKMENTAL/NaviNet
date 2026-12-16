#include "platform/dmfm.h"
#include "canvas/canvas.h"

#include "font8x16.h"

#include <string.h>

void canvas_init(struct canvas *c, uint32_t *pixels, int width, int height)
{
    dmfm_memset(c, 0, sizeof(*c));
    c->pixels = pixels;
    c->width = width;
    c->height = height;
    canvas_reset_clip(c);
}

void canvas_reset_clip(struct canvas *c)
{
    c->clip_x = 0;
    c->clip_y = 0;
    c->clip_w = c->width;
    c->clip_h = c->height;
}

void canvas_set_clip(struct canvas *c, int x, int y, int w, int h)
{
    if (x < 0) {
        w += x;
        x = 0;
    }
    if (y < 0) {
        h += y;
        y = 0;
    }
    if (x + w > c->width) {
        w = c->width - x;
    }
    if (y + h > c->height) {
        h = c->height - y;
    }
    if (w < 0) {
        w = 0;
    }
    if (h < 0) {
        h = 0;
    }
    c->clip_x = x;
    c->clip_y = y;
    c->clip_w = w;
    c->clip_h = h;
}

void canvas_get_clip(const struct canvas *c, struct canvas_clip *clip)
{
    if (c == NULL || clip == NULL) {
        return;
    }
    clip->x = c->clip_x;
    clip->y = c->clip_y;
    clip->w = c->clip_w;
    clip->h = c->clip_h;
}

void canvas_restore_clip(struct canvas *c, const struct canvas_clip *clip)
{
    if (c == NULL || clip == NULL) {
        return;
    }
    c->clip_x = clip->x;
    c->clip_y = clip->y;
    c->clip_w = clip->w;
    c->clip_h = clip->h;
}

void canvas_intersect_clip(struct canvas *c, int x, int y, int w, int h)
{
    if (c == NULL) {
        return;
    }
    int x0 = x > c->clip_x ? x : c->clip_x;
    int y0 = y > c->clip_y ? y : c->clip_y;
    int x1 = x + w;
    int y1 = y + h;
    int cx1 = c->clip_x + c->clip_w;
    int cy1 = c->clip_y + c->clip_h;
    if (x1 > cx1) {
        x1 = cx1;
    }
    if (y1 > cy1) {
        y1 = cy1;
    }
    if (x1 < x0) {
        x1 = x0;
    }
    if (y1 < y0) {
        y1 = y0;
    }
    c->clip_x = x0;
    c->clip_y = y0;
    c->clip_w = x1 - x0;
    c->clip_h = y1 - y0;
}

static inline int in_clip(const struct canvas *c, int x, int y)
{
    return x >= c->clip_x && y >= c->clip_y &&
           x < c->clip_x + c->clip_w && y < c->clip_y + c->clip_h;
}

void canvas_pixel(struct canvas *c, int x, int y, uint32_t color)
{
    if (in_clip(c, x, y)) {
        c->pixels[(size_t)y * (size_t)c->width + (size_t)x] = color;
    }
}

void canvas_clear(struct canvas *c, uint32_t color)
{
    canvas_fill_rect(c, 0, 0, c->width, c->height, color);
}

void canvas_fill_rect(struct canvas *c, int x, int y, int w, int h, uint32_t color)
{
    int x0 = x < c->clip_x ? c->clip_x : x;
    int y0 = y < c->clip_y ? c->clip_y : y;
    int x1 = x + w;
    int y1 = y + h;
    if (x1 > c->clip_x + c->clip_w) {
        x1 = c->clip_x + c->clip_w;
    }
    if (y1 > c->clip_y + c->clip_h) {
        y1 = c->clip_y + c->clip_h;
    }
    if (x0 >= x1 || y0 >= y1) {
        return;
    }
    for (int py = y0; py < y1; py++) {
        uint32_t *row = c->pixels + (size_t)py * (size_t)c->width;
        for (int px = x0; px < x1; px++) {
            row[px] = color;
        }
    }
}

void canvas_rect(struct canvas *c, int x, int y, int w, int h, uint32_t color)
{
    if (w <= 0 || h <= 0) {
        return;
    }
    canvas_hline(c, x, y, w, color);
    canvas_hline(c, x, y + h - 1, w, color);
    canvas_vline(c, x, y, h, color);
    canvas_vline(c, x + w - 1, y, h, color);
}

void canvas_hline(struct canvas *c, int x, int y, int w, uint32_t color)
{
    canvas_fill_rect(c, x, y, w, 1, color);
}

void canvas_vline(struct canvas *c, int x, int y, int h, uint32_t color)
{
    canvas_fill_rect(c, x, y, 1, h, color);
}

void canvas_blit_image(struct canvas *c, const uint32_t *pixels, int src_w, int src_h,
                       int x, int y, int w, int h)
{
    if (c == NULL || pixels == NULL || src_w <= 0 || src_h <= 0 || w <= 0 || h <= 0) {
        return;
    }
    int x0 = x < c->clip_x ? c->clip_x : x;
    int y0 = y < c->clip_y ? c->clip_y : y;
    int x1 = x + w;
    int y1 = y + h;
    if (x1 > c->clip_x + c->clip_w) {
        x1 = c->clip_x + c->clip_w;
    }
    if (y1 > c->clip_y + c->clip_h) {
        y1 = c->clip_y + c->clip_h;
    }
    if (x0 >= x1 || y0 >= y1) {
        return;
    }
    for (int py = y0; py < y1; py++) {
        int sy = (int)(((long long)(py - y) * src_h) / h);
        if (sy < 0) {
            sy = 0;
        } else if (sy >= src_h) {
            sy = src_h - 1;
        }
        const uint32_t *src_row = pixels + (size_t)sy * (size_t)src_w;
        uint32_t *dst_row = c->pixels + (size_t)py * (size_t)c->width;
        for (int px = x0; px < x1; px++) {
            int sx = (int)(((long long)(px - x) * src_w) / w);
            if (sx < 0) {
                sx = 0;
            } else if (sx >= src_w) {
                sx = src_w - 1;
            }
            uint32_t sp = src_row[sx];
            unsigned alpha = (sp >> 24) & 0xffu;
            if (alpha == 0) {
                continue;
            }
            uint32_t sr = (sp >> 16) & 0xffu;
            uint32_t sg = (sp >> 8) & 0xffu;
            uint32_t sb = sp & 0xffu;
            if (alpha == 255) {
                dst_row[px] = (sr << 16) | (sg << 8) | sb;
            } else {
                uint32_t dp = dst_row[px];
                uint32_t dr = (dp >> 16) & 0xffu;
                uint32_t dg = (dp >> 8) & 0xffu;
                uint32_t db = dp & 0xffu;
                uint32_t inv = 255u - alpha;
                uint32_t r = (sr * alpha + dr * inv + 127u) / 255u;
                uint32_t g = (sg * alpha + dg * inv + 127u) / 255u;
                uint32_t b = (sb * alpha + db * inv + 127u) / 255u;
                dst_row[px] = (r << 16) | (g << 8) | b;
            }
        }
    }
}

static const unsigned char *glyph_for(unsigned char ch)
{
    if (ch < FONT_FIRST || ch >= FONT_FIRST + FONT_COUNT) {
        ch = '?';
    }
    return font_bits[ch - FONT_FIRST];
}

int canvas_text_width(const char *text, int scale)
{
    if (text == NULL) {
        return 0;
    }
    int max_cols = 0;
    int cols = 0;
    for (const char *p = text; *p != '\0'; p++) {
        if (*p == '\n') {
            if (cols > max_cols) {
                max_cols = cols;
            }
            cols = 0;
        } else {
            cols++;
        }
    }
    if (cols > max_cols) {
        max_cols = cols;
    }
    return max_cols * FONT_W * scale;
}

int canvas_text_scaled(struct canvas *c, int x, int y, const char *text, int scale,
                       uint32_t color)
{
    if (text == NULL || scale <= 0) {
        return x;
    }
    int cx = x;
    int cy = y;
    for (const unsigned char *p = (const unsigned char *)text; *p != '\0'; p++) {
        if (*p == '\n') {
            cx = x;
            cy += FONT_H * scale;
            continue;
        }
        const unsigned char *bits = glyph_for(*p);
        for (int row = 0; row < FONT_H; row++) {
            unsigned char line = bits[row];
            if (line == 0) {
                continue;
            }
            for (int col = 0; col < FONT_W; col++) {
                if ((line & (0x80u >> col)) == 0) {
                    continue;
                }
                int px = cx + col * scale;
                int py = cy + row * scale;
                if (scale == 1) {
                    canvas_pixel(c, px, py, color);
                } else {
                    canvas_fill_rect(c, px, py, scale, scale, color);
                }
            }
        }
        cx += FONT_W * scale;
    }
    return cx;
}

int canvas_text(struct canvas *c, int x, int y, const char *text, uint32_t color)
{
    return canvas_text_scaled(c, x, y, text, 1, color);
}
