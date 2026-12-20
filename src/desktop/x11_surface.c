#include "desktop/x11_surface.h"

#include "platform/dmfm.h"

#include <string.h>

static int mask_shift(unsigned long mask)
{
    int shift = 0;
    if (mask == 0) {
        return 0;
    }
    while ((mask & 1u) == 0) {
        mask >>= 1;
        shift++;
    }
    return shift;
}

static int mask_bits(unsigned long mask)
{
    int bits = 0;
    while (mask != 0) {
        if (mask & 1u) {
            bits++;
        }
        mask >>= 1;
    }
    return bits;
}

int desktop_surface_init(struct desktop_surface *surface, Display *dpy, int screen)
{
    if (surface == NULL || dpy == NULL) {
        return -1;
    }
    dmfm_memset(surface, 0, sizeof(*surface));
    surface->dpy = dpy;
    surface->screen = screen;
    XVisualInfo vinfo;
    int bits_per_pixel = 0;
    int nformats = 0;
    XPixmapFormatValues *formats = XListPixmapFormats(dpy, &nformats);
    if (formats != NULL) {
        for (int i = 0; i < nformats; i++) {
            if (formats[i].depth == DefaultDepth(dpy, screen)) {
                bits_per_pixel = formats[i].bits_per_pixel;
                break;
            }
        }
        XFree(formats);
    }
    if (XMatchVisualInfo(dpy, screen, DefaultDepth(dpy, screen), TrueColor, &vinfo)) {
        surface->visual = vinfo.visual;
        surface->depth = vinfo.depth;
        surface->red_mask = vinfo.red_mask;
        surface->green_mask = vinfo.green_mask;
        surface->blue_mask = vinfo.blue_mask;
        surface->red_shift = mask_shift(vinfo.red_mask);
        surface->green_shift = mask_shift(vinfo.green_mask);
        surface->blue_shift = mask_shift(vinfo.blue_mask);
        surface->direct = bits_per_pixel == 32 &&
                          ImageByteOrder(dpy) == LSBFirst &&
                          vinfo.red_mask == 0xff0000ul &&
                          vinfo.green_mask == 0xff00ul &&
                          vinfo.blue_mask == 0xfful;
    } else {
        surface->visual = DefaultVisual(dpy, screen);
        surface->depth = DefaultDepth(dpy, screen);
        surface->red_mask = surface->visual->red_mask;
        surface->green_mask = surface->visual->green_mask;
        surface->blue_mask = surface->visual->blue_mask;
        surface->red_shift = mask_shift(surface->red_mask);
        surface->green_shift = mask_shift(surface->green_mask);
        surface->blue_shift = mask_shift(surface->blue_mask);
        surface->direct = false;
    }
    surface->gc = XCreateGC(dpy, RootWindow(dpy, screen), 0, NULL);
    if (surface->gc == NULL) {
        return -1;
    }
    return 0;
}

static void surface_destroy_image(struct desktop_surface *surface)
{
    if (surface->image != NULL) {
        /* Both pixel buffers are DMFM-owned; detach before freeing XImage. */
        surface->image->data = NULL;
        XFree(surface->image);
        surface->image = NULL;
    }
}

void desktop_surface_resize(struct desktop_surface *surface, int width, int height)
{
    if (surface == NULL || width <= 0 || height <= 0) {
        return;
    }
    if (width == surface->width && height == surface->height &&
        surface->image != NULL) {
        return;
    }
    surface_destroy_image(surface);
    DMFM_FREE(surface->pixels);
    DMFM_FREE(surface->convert);
    surface->pixels = NULL;
    surface->convert = NULL;
    surface->width = width;
    surface->height = height;
    size_t bytes = (size_t)width * (size_t)height * sizeof(uint32_t);
    surface->pixels = dmfm_calloc(1, bytes);
    if (surface->pixels == NULL) {
        surface->width = 0;
        surface->height = 0;
        return;
    }
    if (surface->direct) {
        surface->image = XCreateImage(surface->dpy, surface->visual, surface->depth,
                                      ZPixmap, 0, (char *)surface->pixels, width,
                                      height, 32, width * 4);
    } else {
        surface->convert = dmfm_calloc(1, bytes);
        if (surface->convert != NULL) {
            surface->image = XCreateImage(surface->dpy, surface->visual,
                                          surface->depth, ZPixmap, 0,
                                          (char *)surface->convert, width, height,
                                          32, width * 4);
        }
    }
    if (surface->image == NULL) {
        DMFM_FREE(surface->pixels);
        DMFM_FREE(surface->convert);
        surface->pixels = NULL;
        surface->convert = NULL;
        surface->width = 0;
        surface->height = 0;
    }
}

static unsigned long map_pixel(const struct desktop_surface *surface, uint32_t color)
{
    unsigned long r = (color >> 16) & 0xffu;
    unsigned long g = (color >> 8) & 0xffu;
    unsigned long b = color & 0xffu;
    int rb = mask_bits(surface->red_mask);
    int gb = mask_bits(surface->green_mask);
    int bb = mask_bits(surface->blue_mask);
    if (rb > 0 && rb < 8) {
        r >>= 8 - rb;
    }
    if (gb > 0 && gb < 8) {
        g >>= 8 - gb;
    }
    if (bb > 0 && bb < 8) {
        b >>= 8 - bb;
    }
    return (r << surface->red_shift) | (g << surface->green_shift) |
           (b << surface->blue_shift);
}

void desktop_surface_present(struct desktop_surface *surface, Drawable drawable)
{
    if (surface == NULL || surface->image == NULL || drawable == 0) {
        return;
    }
    if (!surface->direct && surface->convert != NULL) {
        int n = surface->width * surface->height;
        for (int i = 0; i < n; i++) {
            XPutPixel(surface->image, i % surface->width, i / surface->width,
                      map_pixel(surface, surface->pixels[i]));
        }
    }
    XPutImage(surface->dpy, drawable, surface->gc, surface->image, 0, 0, 0, 0,
              (unsigned int)surface->width, (unsigned int)surface->height);
}

void desktop_surface_free(struct desktop_surface *surface)
{
    if (surface == NULL) {
        return;
    }
    surface_destroy_image(surface);
    DMFM_FREE(surface->pixels);
    DMFM_FREE(surface->convert);
    surface->pixels = NULL;
    surface->convert = NULL;
    if (surface->gc != NULL && surface->dpy != NULL) {
        XFreeGC(surface->dpy, surface->gc);
        surface->gc = NULL;
    }
}
