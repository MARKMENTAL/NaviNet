#ifndef NAVINET_PLATFORM_FB_H
#define NAVINET_PLATFORM_FB_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * Minimal Linux framebuffer backend.
 *
 * The Miyoo Mini Plus panel is mounted upside down: the image must be rotated
 * 180 degrees when copying the logical backbuffer into /dev/fb0. We keep the
 * backbuffer in normal reading orientation and rotate only the rows we blit.
 *
 * Pixel format is assumed to be 32bpp XRGB (0x00RRGGBB), which is what the
 * MStar framebuffer exposes (red offset 16, green 8, blue 0).
 */
struct fb {
    int fd;
    uint8_t *mem;
    size_t map_size;
    uint32_t *back;
    int width;
    int height;
    int bpp;
    int stride_bytes;
    int xoffset;
    int yoffset;
    bool rotate;
    bool is_regular;
};

int fb_open(struct fb *fb, const char *path, bool rotate);
void fb_close(struct fb *fb);

/* Copy the whole logical backbuffer to the panel (180-degree rotated). */
void fb_present_all(struct fb *fb);

/* Copy a logical rectangle to the panel. Coordinates may be clipped. */
void fb_present_rect(struct fb *fb, int x, int y, int w, int h);

#endif
