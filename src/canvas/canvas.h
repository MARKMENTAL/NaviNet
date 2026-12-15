#ifndef NAVINET_CANVAS_CANVAS_H
#define NAVINET_CANVAS_CANVAS_H

#include <stdint.h>

/*
 * Simple clipping 32-bit XRGB canvas. Colors are written as 0x00RRGGBB.
 */
struct canvas {
    uint32_t *pixels;
    int width;
    int height;
    int clip_x;
    int clip_y;
    int clip_w;
    int clip_h;
};

struct canvas_clip {
    int x;
    int y;
    int w;
    int h;
};

void canvas_init(struct canvas *c, uint32_t *pixels, int width, int height);
void canvas_reset_clip(struct canvas *c);
void canvas_set_clip(struct canvas *c, int x, int y, int w, int h);
void canvas_get_clip(const struct canvas *c, struct canvas_clip *clip);
void canvas_restore_clip(struct canvas *c, const struct canvas_clip *clip);
/* Intersects the current clip with the given rectangle. */
void canvas_intersect_clip(struct canvas *c, int x, int y, int w, int h);

void canvas_clear(struct canvas *c, uint32_t color);
void canvas_fill_rect(struct canvas *c, int x, int y, int w, int h, uint32_t color);
void canvas_rect(struct canvas *c, int x, int y, int w, int h, uint32_t color);
void canvas_hline(struct canvas *c, int x, int y, int w, uint32_t color);
void canvas_vline(struct canvas *c, int x, int y, int h, uint32_t color);
void canvas_pixel(struct canvas *c, int x, int y, uint32_t color);

/* Nearest-neighbour scaled blit with 0xAARRGGBB source pixels and alpha
 * blending over the destination. Clipped to the canvas clip rectangle. */
void canvas_blit_image(struct canvas *c, const uint32_t *pixels, int src_w, int src_h,
                       int x, int y, int w, int h);

int canvas_text_width(const char *text, int scale);
int canvas_text(struct canvas *c, int x, int y, const char *text, uint32_t color);
int canvas_text_scaled(struct canvas *c, int x, int y, const char *text, int scale,
                       uint32_t color);

#endif
