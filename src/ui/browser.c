#include "ui/browser.h"

#include "text/font.h"
#include "ui/pointer.h"
#include "ui/theme.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHROME_TOP 30
#define STATUS_H 20

static void set_status(struct browser *b, double now, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b->status, sizeof(b->status), fmt, ap);
    va_end(ap);
    b->status_until = now + 1.8;
}

static void clamp_scroll(struct browser *b)
{
    if (b->scroll_y < 0) {
        b->scroll_y = 0;
    }
    if (b->scroll_y > b->max_scroll) {
        b->scroll_y = b->max_scroll;
    }
}

static void clamp_pointer(struct browser *b)
{
    int max_x = b->viewport_w - 11;
    int max_y = b->viewport_h - 16;
    if (max_x < 0) {
        max_x = 0;
    }
    if (max_y < 0) {
        max_y = 0;
    }
    if (b->pointer_x < 0) {
        b->pointer_x = 0;
    }
    if (b->pointer_x > max_x) {
        b->pointer_x = max_x;
    }
    if (b->pointer_y < 0) {
        b->pointer_y = 0;
    }
    if (b->pointer_y > max_y) {
        b->pointer_y = max_y;
    }
}

void browser_init(struct browser *b, struct document *doc, int screen_w, int screen_h)
{
    memset(b, 0, sizeof(*b));
    b->doc = doc;
    b->screen_w = screen_w;
    b->screen_h = screen_h;

    b->viewport_x = 0;
    b->viewport_y = CHROME_TOP;
    b->viewport_w = screen_w;
    b->viewport_h = screen_h - CHROME_TOP - STATUS_H;

    b->content_x = 8;
    int content_w = screen_w - 16;
    if (content_w < 1) {
        content_w = 1;
    }
    layout_init(&b->layout);
    layout_document(doc, b->content_x, 0, content_w, &b->layout);
    b->max_scroll = b->layout.height - b->viewport_h;
    if (b->max_scroll < 0) {
        b->max_scroll = 0;
    }

    b->pointer_x = b->viewport_w / 2;
    b->pointer_y = b->viewport_h / 2;
    clamp_pointer(b);
    b->dirty = true;
}

void browser_free(struct browser *b)
{
    if (b == NULL) {
        return;
    }
    layout_free(&b->layout);
    doc_free(b->doc);
    b->doc = NULL;
}

void browser_set_scroll(struct browser *b, int y)
{
    if (b == NULL) {
        return;
    }
    b->scroll_y = y;
    clamp_scroll(b);
    b->dirty = true;
}

void browser_handle_key(struct browser *b, const struct key_event *ev, double now)
{
    if (b == NULL || ev == NULL) {
        return;
    }
    b->dirty = true;

    if (!ev->pressed) {
        switch (ev->key) {
        case NK_UP: b->held_up = false; break;
        case NK_DOWN: b->held_down = false; break;
        case NK_LEFT: b->held_left = false; break;
        case NK_RIGHT: b->held_right = false; break;
        case NK_L1: b->held_l1 = false; break;
        case NK_R1: b->held_r1 = false; break;
        case NK_SELECT: b->select_held = false; break;
        default: break;
        }
        return;
    }

    switch (ev->key) {
    case NK_SELECT:
        b->select_held = true;
        break;
    case NK_UP:
        if (b->select_held) {
            b->scroll_y -= 32;
            clamp_scroll(b);
            set_status(b, now, "scroll up");
        } else if (!b->held_up) {
            b->held_up = true;
            b->up_since = now;
        }
        break;
    case NK_DOWN:
        if (b->select_held) {
            b->scroll_y += 32;
            clamp_scroll(b);
            set_status(b, now, "scroll down");
        } else if (!b->held_down) {
            b->held_down = true;
            b->down_since = now;
        }
        break;
    case NK_LEFT:
        if (!b->select_held && !b->held_left) {
            b->held_left = true;
            b->left_since = now;
        }
        break;
    case NK_RIGHT:
        if (!b->select_held && !b->held_right) {
            b->held_right = true;
            b->right_since = now;
        }
        break;
    case NK_L1:
        if (b->select_held) {
            b->scroll_y -= b->viewport_h - 32;
            clamp_scroll(b);
            set_status(b, now, "page up");
        } else if (!b->held_l1) {
            b->held_l1 = true;
        }
        break;
    case NK_R1:
        if (b->select_held) {
            b->scroll_y += b->viewport_h - 32;
            clamp_scroll(b);
            set_status(b, now, "page down");
        } else if (!b->held_r1) {
            b->held_r1 = true;
        }
        break;
    case NK_MENU:
        if (b->select_held) {
            b->quit = true;
        } else {
            b->scroll_y = 0;
            clamp_scroll(b);
            set_status(b, now, "Start page");
        }
        break;
    case NK_A:
        set_status(b, now, "click at %d,%d (links in M3)", b->pointer_x, b->pointer_y);
        break;
    case NK_B:
        set_status(b, now, "Back: no history yet");
        break;
    case NK_X:
        set_status(b, now, "On-screen keyboard arrives in M2");
        break;
    case NK_Y:
        set_status(b, now, "Address bar entry arrives in M2");
        break;
    case NK_START:
        set_status(b, now, "Reload: M1 page is static");
        break;
    case NK_L2:
        set_status(b, now, "Text size setting arrives in M2");
        break;
    case NK_R2:
        set_status(b, now, "Text size setting arrives in M2");
        break;
    default:
        break;
    }
}

void browser_tick(struct browser *b, double now)
{
    double dt = now - b->last_now;
    if (dt <= 0.0 || dt > 0.25) {
        dt = 1.0 / 30.0;
    }
    b->last_now = now;

    int old_px = b->pointer_x;
    int old_py = b->pointer_y;
    int old_scroll = b->scroll_y;
    bool had_status = b->status_until > 0.0;

    int dx = 0;
    int dy = 0;
    if (b->held_left) {
        int speed = 70 + (int)((now - b->left_since) * 500.0);
        if (speed > 460) {
            speed = 460;
        }
        dx -= (int)(speed * dt);
        if (dx == 0) {
            dx = -1;
        }
    }
    if (b->held_right) {
        int speed = 70 + (int)((now - b->right_since) * 500.0);
        if (speed > 460) {
            speed = 460;
        }
        dx += (int)(speed * dt);
        if (dx == 0) {
            dx = 1;
        }
    }
    if (b->held_up) {
        int speed = 70 + (int)((now - b->up_since) * 500.0);
        if (speed > 460) {
            speed = 460;
        }
        dy -= (int)(speed * dt);
        if (dy == 0) {
            dy = -1;
        }
    }
    if (b->held_down) {
        int speed = 70 + (int)((now - b->down_since) * 500.0);
        if (speed > 460) {
            speed = 460;
        }
        dy += (int)(speed * dt);
        if (dy == 0) {
            dy = 1;
        }
    }

    b->pointer_x += dx;
    b->pointer_y += dy;
    clamp_pointer(b);

    if (b->held_l1) {
        int move = (int)(260.0 * dt);
        b->scroll_y -= move > 0 ? move : 1;
    }
    if (b->held_r1) {
        int move = (int)(260.0 * dt);
        b->scroll_y += move > 0 ? move : 1;
    }

    /* Edge auto-scroll, NetSurf style. */
    const int edge = 12;
    if (b->pointer_y < edge) {
        int move = (int)(150.0 * dt) + 1;
        b->scroll_y -= move;
    } else if (b->pointer_y > b->viewport_h - 16 - edge) {
        int move = (int)(150.0 * dt) + 1;
        b->scroll_y += move;
    }

    clamp_scroll(b);

    if (b->status_until > 0.0 && now >= b->status_until) {
        b->status[0] = '\0';
        b->status_until = 0.0;
    }

    if (b->pointer_x != old_px || b->pointer_y != old_py ||
        b->scroll_y != old_scroll ||
        (had_status && b->status_until == 0.0)) {
        b->dirty = true;
    }
}

static void draw_top_bar(struct browser *b, struct canvas *c)
{
    int w = b->screen_w;
    canvas_fill_rect(c, 0, 0, w, CHROME_TOP, THEME_CHROME_BG);
    canvas_fill_rect(c, 0, CHROME_TOP - 1, w, 1, THEME_CHROME_BG2);

    /* Logo tile + app name. */
    canvas_fill_rect(c, 6, 4, 22, 22, THEME_CHROME_ACCENT);
    font_draw_text(c, &font_small_bold, 13, 5 + (&font_small_bold)->ascent, "N", 1,
                   THEME_CHROME_BG);
    int baseline = 6 + (&font_small_bold)->ascent;
    font_draw_text(c, &font_small_bold, 34, baseline, "NaviNet", -1, THEME_CHROME_TEXT);

    /* Back / forward glyphs (inactive in M1). */
    font_draw_text(c, &font_small, 98, baseline, "<", 1, THEME_CHROME_DIM);
    font_draw_text(c, &font_small, 112, baseline, ">", 1, THEME_CHROME_DIM);

    /* URL field. */
    int fx = 126;
    int fw = w - fx - 8;
    canvas_fill_rect(c, fx, 4, fw, 22, THEME_FIELD_BG);
    canvas_rect(c, fx, 4, fw, 22, THEME_FIELD_BORDER);
    canvas_set_clip(c, fx + 1, 5, fw - 2, 20);
    const char *url = (b->doc != NULL && b->doc->url != NULL) ? b->doc->url : "";
    font_draw_text(c, &font_small, fx + 8, 7 + (&font_small)->ascent, url, -1, THEME_CHROME_TEXT);
    canvas_reset_clip(c);
}

static void draw_content(struct browser *b, struct canvas *c)
{
    int vx = b->viewport_x;
    int vy = b->viewport_y;
    int vw = b->viewport_w;
    int vh = b->viewport_h;

    canvas_set_clip(c, vx, vy, vw, vh);
    canvas_fill_rect(c, vx, vy, vw, vh, THEME_PAGE_BG);

    for (int i = 0; i < b->layout.nops; i++) {
        const struct draw_op *op = &b->layout.ops[i];
        int y = vy + op->y - b->scroll_y;

        if (op->type == OP_TEXT) {
            int h = op->h > 0 ? op->h : 24;
            if (y + 2 < vy || y - h > vy + vh) {
                continue;
            }
            if (op->text != NULL && op->font != NULL) {
                font_draw_text(c, op->font, op->x, y, op->text, op->len, op->color);
            }
        } else if (op->type == OP_RECT) {
            if (y + op->h < vy || y > vy + vh) {
                continue;
            }
            canvas_fill_rect(c, op->x, y, op->w, op->h, op->color);
        } else if (op->type == OP_HLINE) {
            if (y < vy || y >= vy + vh) {
                continue;
            }
            canvas_fill_rect(c, op->x, y, op->w, 1, op->color);
        }
    }

    canvas_reset_clip(c);
}

static void draw_scrollbar(struct browser *b, struct canvas *c)
{
    if (b->max_scroll <= 0 || b->layout.height <= 0) {
        return;
    }
    int track_x = b->screen_w - 5;
    int track_y = b->viewport_y + 2;
    int track_w = 3;
    int track_h = b->viewport_h - 4;
    canvas_fill_rect(c, track_x, track_y, track_w, track_h, THEME_SCROLL_TRACK);

    int thumb_h = (int)(((long long)track_h * b->viewport_h) / b->layout.height);
    if (thumb_h < 24) {
        thumb_h = 24;
    }
    if (thumb_h > track_h) {
        thumb_h = track_h;
    }
    int thumb_y = track_y;
    if (b->max_scroll > 0) {
        thumb_y += (int)(((long long)(track_h - thumb_h) * b->scroll_y) / b->max_scroll);
    }
    canvas_fill_rect(c, track_x, thumb_y, track_w, thumb_h, THEME_SCROLL_THUMB);
}

static void draw_status_bar(struct browser *b, struct canvas *c)
{
    int w = b->screen_w;
    int h = b->screen_h;
    int y0 = h - STATUS_H;
    canvas_fill_rect(c, 0, y0, w, STATUS_H, THEME_CHROME_BG);
    canvas_fill_rect(c, 0, y0, w, 1, THEME_CHROME_BG2);

    char right[64];
    int pct = 0;
    if (b->max_scroll > 0) {
        pct = (int)(((long long)b->scroll_y * 100) / b->max_scroll);
    }
    snprintf(right, sizeof(right), "%d%%  %d,%d", pct, b->pointer_x, b->pointer_y);
    int right_w = font_text_width(&font_small, right, -1);
    int right_x = w - 6 - right_w;
    int baseline = y0 + 2 + (&font_small)->ascent;
    font_draw_text(c, &font_small, right_x, baseline, right, -1, THEME_CHROME_ACCENT);

    const char *left = b->status;
    uint32_t color = THEME_CHROME_ACCENT;
    if (left[0] == '\0') {
        left = "D-pad move  A click  L/R scroll  Y address  SELECT+MENU quit";
        color = THEME_CHROME_DIM;
    }
    canvas_set_clip(c, 6, y0 + 1, right_x - 12, STATUS_H - 1);
    font_draw_text(c, &font_small, 6, baseline, left, -1, color);
    canvas_reset_clip(c);
}

void browser_render(struct browser *b, struct canvas *c)
{
    if (b == NULL || c == NULL) {
        return;
    }
    draw_top_bar(b, c);
    draw_content(b, c);
    draw_scrollbar(b, c);

    if (b->pointer_x >= 0 && b->pointer_y >= 0 &&
        b->pointer_x < b->viewport_w && b->pointer_y < b->viewport_h) {
        ui_pointer_draw(c, b->viewport_x + b->pointer_x, b->viewport_y + b->pointer_y);
    }

    draw_status_bar(b, c);
    b->dirty = false;
}
