#ifndef NAVINET_DESKTOP_ICONS_H
#define NAVINET_DESKTOP_ICONS_H

#include <X11/Xlib.h>
#include <stdint.h>

enum desktop_icon {
    DESKTOP_ICON_BACK = 0,
    DESKTOP_ICON_FORWARD,
    DESKTOP_ICON_RELOAD,
    DESKTOP_ICON_HOME,
    DESKTOP_ICON_SEARCH,
    DESKTOP_ICON_START,
    DESKTOP_ICON_BOOKMARKS,
    DESKTOP_ICON_DOWNLOAD,
    DESKTOP_ICON_STOP,
    DESKTOP_ICON_SECURITY,
    DESKTOP_ICON_SETTINGS,
    DESKTOP_ICON_PLAYGROUND,
    DESKTOP_ICON_OFFLINE,
};

unsigned long desktop_color_alloc(Display *dpy, int screen, uint32_t rgb);
Pixmap desktop_icon_create(Display *dpy, int screen, enum desktop_icon icon,
                           uint32_t background_rgb, uint32_t foreground_rgb);
Pixmap desktop_logo_create(Display *dpy, int screen, uint32_t background_rgb);

#endif
