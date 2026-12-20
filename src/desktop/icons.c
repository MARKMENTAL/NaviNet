#include "desktop/icons.h"

#include "ui/chrome_logo_data.h"

#include "platform/dmfm.h"

#include <X11/Xutil.h>
#include <string.h>

unsigned long desktop_color_alloc(Display *dpy, int screen, uint32_t rgb)
{
    XColor color;
    dmfm_memset(&color, 0, sizeof(color));
    color.red = (unsigned short)(((rgb >> 16) & 0xffu) * 257u);
    color.green = (unsigned short)(((rgb >> 8) & 0xffu) * 257u);
    color.blue = (unsigned short)((rgb & 0xffu) * 257u);
    color.flags = DoRed | DoGreen | DoBlue;
    if (XAllocColor(dpy, DefaultColormap(dpy, screen), &color)) {
        return color.pixel;
    }
    return rgb < 0x00808080u ? BlackPixel(dpy, screen) : WhitePixel(dpy, screen);
}

static unsigned long icon_color(Display *dpy, int screen, const char *name,
                                unsigned long fallback)
{
    XColor color;
    Colormap cmap = DefaultColormap(dpy, screen);
    if (XAllocNamedColor(dpy, cmap, name, &color, &color)) {
        return color.pixel;
    }
    return fallback;
}

static void fill_poly(Display *dpy, Drawable d, GC gc, XPoint *pts, int n)
{
    XFillPolygon(dpy, d, gc, pts, n, Complex, CoordModeOrigin);
}

Pixmap desktop_icon_create(Display *dpy, int screen, enum desktop_icon icon,
                           uint32_t background_rgb, uint32_t foreground_rgb)
{
    if (dpy == NULL) {
        return 0;
    }
    Window root = RootWindow(dpy, screen);
    int depth = DefaultDepth(dpy, screen);
    Pixmap pm = XCreatePixmap(dpy, root, 24, 24, (unsigned int)depth);
    GC gc = XCreateGC(dpy, pm, 0, NULL);
    unsigned long background = desktop_color_alloc(dpy, screen, background_rgb);
    XSetForeground(dpy, gc, background);
    XFillRectangle(dpy, pm, gc, 0, 0, 24, 24);

    unsigned long black = desktop_color_alloc(dpy, screen, foreground_rgb);
    unsigned long white = icon_color(dpy, screen, "#ffffff", WhitePixel(dpy, screen));
    unsigned long green = icon_color(dpy, screen, "#168a3a", background);
    unsigned long dgreen = icon_color(dpy, screen, "#0b5a24", green);
    unsigned long blue = icon_color(dpy, screen, "#1c4f9c", green);
    unsigned long lblue = icon_color(dpy, screen, "#6ea8e8", blue);
    unsigned long yellow = icon_color(dpy, screen, "#e8c44a", white);
    unsigned long red = icon_color(dpy, screen, "#c62828", background);
    unsigned long gray = icon_color(dpy, screen, "#808080", black);
    unsigned long dgray = icon_color(dpy, screen, "#404040", black);
    unsigned long teal = icon_color(dpy, screen, "#008080", blue);
    unsigned long orange = icon_color(dpy, screen, "#d9822b", yellow);

    switch (icon) {
    case DESKTOP_ICON_BACK: {
        XPoint p[] = { {4, 12}, {11, 5}, {11, 9}, {20, 9}, {20, 15}, {11, 15}, {11, 19} };
        XSetForeground(dpy, gc, dgreen);
        fill_poly(dpy, pm, gc, p, 7);
        XSetForeground(dpy, gc, green);
        XPoint q[] = { {4, 12}, {11, 6}, {11, 10}, {19, 10}, {19, 14}, {11, 14}, {11, 18} };
        fill_poly(dpy, pm, gc, q, 7);
        break;
    }
    case DESKTOP_ICON_FORWARD: {
        XPoint p[] = { {20, 12}, {13, 5}, {13, 9}, {4, 9}, {4, 15}, {13, 15}, {13, 19} };
        XSetForeground(dpy, gc, dgreen);
        fill_poly(dpy, pm, gc, p, 7);
        XSetForeground(dpy, gc, green);
        XPoint q[] = { {20, 12}, {13, 6}, {13, 10}, {5, 10}, {5, 14}, {13, 14}, {13, 18} };
        fill_poly(dpy, pm, gc, q, 7);
        break;
    }
    case DESKTOP_ICON_RELOAD:
        XSetForeground(dpy, gc, lblue);
        XDrawArc(dpy, pm, gc, 5, 4, 15, 16, 30 * 64, 260 * 64);
        XSetForeground(dpy, gc, blue);
        XDrawArc(dpy, pm, gc, 5, 4, 15, 16, 30 * 64, 260 * 64);
        XPoint arrow[] = { {17, 3}, {22, 7}, {16, 9} };
        XSetForeground(dpy, gc, blue);
        fill_poly(dpy, pm, gc, arrow, 3);
        break;
    case DESKTOP_ICON_HOME: {
        XPoint roof[] = { {3, 11}, {12, 3}, {21, 11} };
        XSetForeground(dpy, gc, red);
        fill_poly(dpy, pm, gc, roof, 3);
        XSetForeground(dpy, gc, yellow);
        XFillRectangle(dpy, pm, gc, 6, 11, 12, 9);
        XSetForeground(dpy, gc, black);
        XDrawRectangle(dpy, pm, gc, 6, 11, 12, 9);
        XSetForeground(dpy, gc, blue);
        XFillRectangle(dpy, pm, gc, 11, 14, 3, 6);
        break;
    }
    case DESKTOP_ICON_SEARCH:
        XSetForeground(dpy, gc, blue);
        XDrawArc(dpy, pm, gc, 4, 3, 12, 12, 0, 360 * 64);
        XSetForeground(dpy, gc, lblue);
        XDrawArc(dpy, pm, gc, 5, 4, 10, 10, 0, 360 * 64);
        XSetForeground(dpy, gc, yellow);
        XFillRectangle(dpy, pm, gc, 15, 15, 5, 5);
        XSetForeground(dpy, gc, black);
        XDrawLine(dpy, pm, gc, 14, 14, 21, 21);
        XDrawLine(dpy, pm, gc, 13, 15, 20, 22);
        break;
    case DESKTOP_ICON_START:
        XSetForeground(dpy, gc, blue);
        XFillRectangle(dpy, pm, gc, 2, 2, 20, 20);
        XSetForeground(dpy, gc, lblue);
        XDrawRectangle(dpy, pm, gc, 2, 2, 20, 20);
        XSetForeground(dpy, gc, white);
        XDrawLine(dpy, pm, gc, 6, 18, 6, 6);
        XDrawLine(dpy, pm, gc, 6, 6, 18, 18);
        XDrawLine(dpy, pm, gc, 18, 18, 18, 6);
        XDrawLine(dpy, pm, gc, 7, 18, 7, 7);
        XDrawLine(dpy, pm, gc, 17, 17, 17, 6);
        break;
    case DESKTOP_ICON_BOOKMARKS:
        XSetForeground(dpy, gc, yellow);
        XFillRectangle(dpy, pm, gc, 4, 4, 7, 16);
        XFillRectangle(dpy, pm, gc, 13, 4, 7, 16);
        XSetForeground(dpy, gc, orange);
        XFillRectangle(dpy, pm, gc, 4, 4, 7, 4);
        XFillRectangle(dpy, pm, gc, 13, 4, 7, 4);
        XSetForeground(dpy, gc, black);
        XDrawLine(dpy, pm, gc, 12, 5, 12, 20);
        XDrawRectangle(dpy, pm, gc, 4, 4, 16, 16);
        break;
    case DESKTOP_ICON_DOWNLOAD:
        XSetForeground(dpy, gc, green);
        XFillRectangle(dpy, pm, gc, 4, 16, 16, 3);
        XFillRectangle(dpy, pm, gc, 10, 5, 4, 9);
        XPoint down[] = { {5, 12}, {19, 12}, {12, 20} };
        XSetForeground(dpy, gc, dgreen);
        fill_poly(dpy, pm, gc, down, 3);
        XSetForeground(dpy, gc, white);
        XDrawLine(dpy, pm, gc, 12, 8, 12, 17);
        break;
    case DESKTOP_ICON_STOP:
        XSetForeground(dpy, gc, red);
        XFillRectangle(dpy, pm, gc, 4, 4, 16, 16);
        XSetForeground(dpy, gc, white);
        XFillRectangle(dpy, pm, gc, 6, 11, 12, 2);
        break;
    case DESKTOP_ICON_SECURITY:
        XSetForeground(dpy, gc, yellow);
        XFillArc(dpy, pm, gc, 6, 3, 12, 13, 0, 180 * 64);
        XFillRectangle(dpy, pm, gc, 6, 9, 12, 11);
        XSetForeground(dpy, gc, black);
        XDrawArc(dpy, pm, gc, 6, 3, 12, 13, 0, 180 * 64);
        XDrawRectangle(dpy, pm, gc, 6, 9, 12, 11);
        XFillRectangle(dpy, pm, gc, 11, 12, 2, 4);
        break;
    case DESKTOP_ICON_SETTINGS:
        XSetForeground(dpy, gc, gray);
        XFillArc(dpy, pm, gc, 4, 4, 16, 16, 0, 360 * 64);
        XSetForeground(dpy, gc, background);
        XFillArc(dpy, pm, gc, 9, 9, 6, 6, 0, 360 * 64);
        XSetForeground(dpy, gc, blue);
        XDrawArc(dpy, pm, gc, 5, 5, 14, 14, 0, 360 * 64);
        for (int i = 0; i < 4; i++) {
            XFillRectangle(dpy, pm, gc, 10 + (i % 2) * 4, 1 + (i / 2) * 19, 4, 4);
        }
        break;
    case DESKTOP_ICON_PLAYGROUND:
        XSetForeground(dpy, gc, dgray);
        XFillRectangle(dpy, pm, gc, 2, 4, 20, 13);
        XSetForeground(dpy, gc, lblue);
        XFillRectangle(dpy, pm, gc, 4, 6, 16, 9);
        XSetForeground(dpy, gc, black);
        XFillRectangle(dpy, pm, gc, 8, 17, 8, 2);
        XFillRectangle(dpy, pm, gc, 6, 20, 12, 2);
        XSetForeground(dpy, gc, teal);
        XDrawLine(dpy, pm, gc, 6, 9, 9, 12);
        XDrawLine(dpy, pm, gc, 9, 12, 6, 14);
        XDrawLine(dpy, pm, gc, 12, 14, 17, 14);
        break;
    case DESKTOP_ICON_OFFLINE:
        XSetForeground(dpy, gc, yellow);
        XFillRectangle(dpy, pm, gc, 3, 7, 18, 13);
        XSetForeground(dpy, gc, orange);
        XFillRectangle(dpy, pm, gc, 3, 5, 8, 4);
        XSetForeground(dpy, gc, black);
        XDrawRectangle(dpy, pm, gc, 3, 5, 8, 4);
        XDrawRectangle(dpy, pm, gc, 3, 7, 18, 13);
        break;
    default:
        break;
    }
    XFreeGC(dpy, gc);
    return pm;
}

Pixmap desktop_logo_create(Display *dpy, int screen, uint32_t background_rgb)
{
    if (dpy == NULL) {
        return 0;
    }
    Window root = RootWindow(dpy, screen);
    int depth = DefaultDepth(dpy, screen);
    int size = CHROME_LOGO_SIZE;
    Pixmap pm = XCreatePixmap(dpy, root, (unsigned int)size, (unsigned int)size,
                              (unsigned int)depth);
    GC gc = XCreateGC(dpy, pm, 0, NULL);
    unsigned long bg = desktop_color_alloc(dpy, screen, background_rgb);
    XSetForeground(dpy, gc, bg);
    XFillRectangle(dpy, pm, gc, 0, 0, (unsigned int)size, (unsigned int)size);
    uint32_t br = (background_rgb >> 16) & 0xffu;
    uint32_t bgc = (background_rgb >> 8) & 0xffu;
    uint32_t bb = background_rgb & 0xffu;
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            uint32_t src = chrome_logo_pixels[y * size + x];
            uint32_t alpha = (src >> 24) & 0xffu;
            if (alpha == 0) {
                continue;
            }
            uint32_t sr = (src >> 16) & 0xffu;
            uint32_t sg = (src >> 8) & 0xffu;
            uint32_t sb = src & 0xffu;
            uint32_t r = (sr * alpha + br * (255u - alpha)) / 255u;
            uint32_t g = (sg * alpha + bgc * (255u - alpha)) / 255u;
            uint32_t b = (sb * alpha + bb * (255u - alpha)) / 255u;
            XSetForeground(dpy, gc, desktop_color_alloc(dpy, screen,
                                                       (r << 16) | (g << 8) | b));
            XDrawPoint(dpy, pm, gc, x, y);
        }
    }
    XFreeGC(dpy, gc);
    return pm;
}
