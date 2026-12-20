#ifndef NAVINET_DESKTOP_X11_SURFACE_H
#define NAVINET_DESKTOP_X11_SURFACE_H

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <stdbool.h>
#include <stdint.h>

struct desktop_surface {
    Display *dpy;
    int screen;
    Visual *visual;
    int depth;
    GC gc;
    XImage *image;
    uint32_t *pixels;
    unsigned char *convert;
    int width;
    int height;
    bool direct;
    int red_shift;
    int green_shift;
    int blue_shift;
    unsigned long red_mask;
    unsigned long green_mask;
    unsigned long blue_mask;
};

int desktop_surface_init(struct desktop_surface *surface, Display *dpy, int screen);
void desktop_surface_resize(struct desktop_surface *surface, int width, int height);
void desktop_surface_present(struct desktop_surface *surface, Drawable drawable);
void desktop_surface_free(struct desktop_surface *surface);

#endif
