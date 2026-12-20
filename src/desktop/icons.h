#ifndef NAVINET_DESKTOP_ICONS_H
#define NAVINET_DESKTOP_ICONS_H

#include <X11/Xlib.h>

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
    DESKTOP_ICON_LOGO,
};

Pixmap desktop_icon_create(Display *dpy, int screen, enum desktop_icon icon,
                           unsigned long background);

#endif
