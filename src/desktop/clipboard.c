#include "desktop/clipboard.h"

#include "platform/dmfm.h"

#include <X11/Xatom.h>
#include <stdlib.h>
#include <string.h>

#define DESKTOP_CLIPBOARD_MAX (200u * 1024u)

void desktop_clipboard_init(struct desktop_clipboard *cb, Display *dpy, Window owner,
                            desktop_clipboard_paste_fn on_paste, void *ctx)
{
    if (cb == NULL) {
        return;
    }
    dmfm_memset(cb, 0, sizeof(*cb));
    cb->dpy = dpy;
    cb->owner = owner;
    cb->on_paste = on_paste;
    cb->paste_ctx = ctx;
    cb->clipboard = XInternAtom(dpy, "CLIPBOARD", False);
    cb->utf8 = XInternAtom(dpy, "UTF8_STRING", False);
    cb->targets = XInternAtom(dpy, "TARGETS", False);
    cb->text_atom = XInternAtom(dpy, "TEXT", False);
    cb->property = XInternAtom(dpy, "NAVINET_CLIPBOARD_PROPERTY", False);
}

void desktop_clipboard_free(struct desktop_clipboard *cb)
{
    if (cb == NULL) {
        return;
    }
    if (cb->owns && cb->dpy != NULL) {
        XSetSelectionOwner(cb->dpy, cb->clipboard, None, CurrentTime);
        XFlush(cb->dpy);
    }
    DMFM_FREE(cb->text);
    cb->text = NULL;
    cb->len = 0;
    cb->owns = false;
    cb->waiting = false;
}

bool desktop_clipboard_own(struct desktop_clipboard *cb, const char *text, size_t len)
{
    if (cb == NULL || text == NULL) {
        return false;
    }
    if (len > DESKTOP_CLIPBOARD_MAX) {
        len = DESKTOP_CLIPBOARD_MAX;
    }
    char *copy = dmfm_malloc(len + 1);
    if (copy == NULL) {
        return false;
    }
    if (len > 0) {
        dmfm_memcpy(copy, text, len);
    }
    copy[len] = '\0';
    DMFM_FREE(cb->text);
    cb->text = copy;
    cb->len = len;
    XSetSelectionOwner(cb->dpy, cb->clipboard, cb->owner, CurrentTime);
    cb->owns = XGetSelectionOwner(cb->dpy, cb->clipboard) == cb->owner;
    XFlush(cb->dpy);
    return cb->owns;
}

const char *desktop_clipboard_owned_text(const struct desktop_clipboard *cb,
                                         size_t *len)
{
    if (len != NULL) {
        *len = cb != NULL ? cb->len : 0;
    }
    return cb != NULL ? cb->text : NULL;
}

void desktop_clipboard_request_paste(struct desktop_clipboard *cb)
{
    if (cb == NULL) {
        return;
    }
    if (cb->owns && cb->text != NULL) {
        if (cb->on_paste != NULL) {
            cb->on_paste(cb->paste_ctx, cb->text, cb->len);
        }
        return;
    }
    cb->waiting = true;
    cb->fallback_tried = false;
    XConvertSelection(cb->dpy, cb->clipboard, cb->utf8, cb->property, cb->owner,
                      CurrentTime);
    XFlush(cb->dpy);
}

static void send_selection_notify(struct desktop_clipboard *cb,
                                  XSelectionRequestEvent *req, Atom property)
{
    XEvent reply;
    dmfm_memset(&reply, 0, sizeof(reply));
    reply.xselection.type = SelectionNotify;
    reply.xselection.display = req->display;
    reply.xselection.requestor = req->requestor;
    reply.xselection.selection = req->selection;
    reply.xselection.target = req->target;
    reply.xselection.property = property;
    reply.xselection.time = req->time;
    XSendEvent(cb->dpy, req->requestor, False, NoEventMask, &reply);
    XFlush(cb->dpy);
}

static void handle_selection_request(struct desktop_clipboard *cb, XEvent *ev)
{
    XSelectionRequestEvent *req = &ev->xselectionrequest;
    if (req->selection != cb->clipboard) {
        send_selection_notify(cb, req, None);
        return;
    }
    Atom property = req->property != None ? req->property : req->target;
    if (req->target == cb->targets) {
        Atom list[4];
        list[0] = cb->targets;
        list[1] = cb->utf8;
        list[2] = cb->text_atom;
        list[3] = XA_STRING;
        XChangeProperty(cb->dpy, req->requestor, property, XA_ATOM, 32,
                        PropModeReplace, (unsigned char *)list, 4);
        send_selection_notify(cb, req, property);
        return;
    }
    if (req->target == cb->utf8 || req->target == cb->text_atom ||
        req->target == XA_STRING) {
        const char *data = cb->text != NULL ? cb->text : "";
        Atom type = req->target == XA_STRING ? XA_STRING : cb->utf8;
        XChangeProperty(cb->dpy, req->requestor, property, type, 8,
                        PropModeReplace, (const unsigned char *)data,
                        (int)cb->len);
        send_selection_notify(cb, req, property);
        return;
    }
    send_selection_notify(cb, req, None);
}

static void handle_selection_notify(struct desktop_clipboard *cb, XEvent *ev)
{
    XSelectionEvent *note = &ev->xselection;
    if (!cb->waiting || note->selection != cb->clipboard) {
        return;
    }
    if (note->property == None) {
        if (!cb->fallback_tried) {
            cb->fallback_tried = true;
            XConvertSelection(cb->dpy, cb->clipboard, XA_STRING, cb->property,
                              cb->owner, CurrentTime);
            XFlush(cb->dpy);
            return;
        }
        cb->waiting = false;
        if (cb->on_paste != NULL) {
            cb->on_paste(cb->paste_ctx, NULL, 0);
        }
        return;
    }
    Atom actual_type = None;
    int actual_format = 0;
    unsigned long nitems = 0;
    unsigned long bytes_after = 0;
    unsigned char *prop = NULL;
    if (XGetWindowProperty(cb->dpy, cb->owner, cb->property, 0,
                           (long)(DESKTOP_CLIPBOARD_MAX / 4), True, AnyPropertyType,
                           &actual_type, &actual_format, &nitems, &bytes_after,
                           &prop) == Success &&
        actual_format == 8 && prop != NULL) {
        if (cb->on_paste != NULL) {
            cb->on_paste(cb->paste_ctx, (const char *)prop, (size_t)nitems);
        }
        if (prop != NULL) {
            XFree(prop);
        }
    } else {
        if (prop != NULL) {
            XFree(prop);
        }
        if (cb->on_paste != NULL) {
            cb->on_paste(cb->paste_ctx, NULL, 0);
        }
    }
    cb->waiting = false;
}

bool desktop_clipboard_handle_event(struct desktop_clipboard *cb, XEvent *ev)
{
    if (cb == NULL || ev == NULL) {
        return false;
    }
    switch (ev->type) {
    case SelectionRequest:
        handle_selection_request(cb, ev);
        return true;
    case SelectionNotify:
        handle_selection_notify(cb, ev);
        return true;
    case SelectionClear:
        if (ev->xselectionclear.selection == cb->clipboard) {
            cb->owns = false;
        }
        return true;
    default:
        return false;
    }
}
