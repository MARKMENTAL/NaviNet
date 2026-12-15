#ifndef NAVINET_UI_BROWSER_H
#define NAVINET_UI_BROWSER_H

#include "canvas/canvas.h"
#include "doc/document.h"
#include "layout/layout.h"
#include "platform/input.h"

#include <stdbool.h>

struct browser {
    struct document *doc;
    struct layout layout;

    int screen_w;
    int screen_h;
    int content_x;

    int viewport_x;
    int viewport_y;
    int viewport_w;
    int viewport_h;

    int scroll_y;
    int max_scroll;

    int pointer_x;
    int pointer_y;

    bool quit;
    bool dirty;

    char status[160];
    double status_until;
    double last_now;

    bool held_up;
    bool held_down;
    bool held_left;
    bool held_right;
    double up_since;
    double down_since;
    double left_since;
    double right_since;

    bool held_l1;
    bool held_r1;
    bool select_held;
};

void browser_init(struct browser *b, struct document *doc, int screen_w, int screen_h);
void browser_free(struct browser *b);
void browser_set_scroll(struct browser *b, int y);

void browser_handle_key(struct browser *b, const struct key_event *ev, double now);
void browser_tick(struct browser *b, double now);
void browser_render(struct browser *b, struct canvas *c);

#endif
