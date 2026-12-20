#ifndef NAVINET_DESKTOP_CLIPBOARD_H
#define NAVINET_DESKTOP_CLIPBOARD_H

#include <X11/Xlib.h>
#include <stdbool.h>
#include <stddef.h>

typedef void (*desktop_clipboard_paste_fn)(void *ctx, const char *text, size_t len);

struct desktop_clipboard {
    Display *dpy;
    Window owner;
    Atom clipboard;
    Atom utf8;
    Atom targets;
    Atom text_atom;
    Atom property;
    char *text;
    size_t len;
    bool owns;
    bool waiting;
    bool fallback_tried;
    desktop_clipboard_paste_fn on_paste;
    void *paste_ctx;
};

void desktop_clipboard_init(struct desktop_clipboard *cb, Display *dpy, Window owner,
                            desktop_clipboard_paste_fn on_paste, void *ctx);
void desktop_clipboard_free(struct desktop_clipboard *cb);
bool desktop_clipboard_own(struct desktop_clipboard *cb, const char *text, size_t len);
const char *desktop_clipboard_owned_text(const struct desktop_clipboard *cb,
                                         size_t *len);
void desktop_clipboard_request_paste(struct desktop_clipboard *cb);
bool desktop_clipboard_handle_event(struct desktop_clipboard *cb, XEvent *ev);

#endif
