#include "ui/browser.h"

#include "form/form.h"
#include "image/image.h"
#include "text/font.h"
#include "ui/osk.h"
#include "ui/pointer.h"
#include "ui/settings.h"
#include "ui/theme.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHROME_TOP 30
#define STATUS_H 20
#define OSK_PANEL_H 192

static void set_status(struct browser *b, double now, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b->status, sizeof(b->status), fmt, ap);
    va_end(ap);
    b->status_until = now + 1.8;
}

static void request_navigation(struct browser *b, const char *url,
                               enum browser_nav_mode mode)
{
    snprintf(b->pending_url, sizeof(b->pending_url), "%s", url != NULL ? url : "");
    b->has_pending = b->pending_url[0] != '\0';
    b->nav_mode = mode;
}

static void history_replace(struct browser *b, int index, const char *url)
{
    if (index < 0 || index >= b->history_count || url == NULL) {
        return;
    }
    char *copy = strdup(url);
    if (copy == NULL) {
        return;
    }
    free(b->history[index]);
    b->history[index] = copy;
}

static void history_push(struct browser *b, const char *url)
{
    if (url == NULL || url[0] == '\0') {
        return;
    }
    if (b->history_count >= BROWSER_HISTORY_MAX) {
        free(b->history[0]);
        memmove(&b->history[0], &b->history[1],
                sizeof(b->history[0]) * (BROWSER_HISTORY_MAX - 1));
        b->history_count--;
        if (b->history_index > 0) {
            b->history_index--;
        }
    }
    char *copy = strdup(url);
    if (copy == NULL) {
        return;
    }
    b->history[b->history_count++] = copy;
    b->history_index = b->history_count - 1;
}

static void history_truncate_after(struct browser *b, int index)
{
    for (int i = index + 1; i < b->history_count; i++) {
        free(b->history[i]);
        b->history[i] = NULL;
    }
    if (b->history_count > index + 1) {
        b->history_count = index + 1;
    }
}

static void history_clear(struct browser *b)
{
    for (int i = 0; i < b->history_count; i++) {
        free(b->history[i]);
        b->history[i] = NULL;
    }
    b->history_count = 0;
    b->history_index = -1;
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

static void clear_held(struct browser *b)
{
    b->held_up = false;
    b->held_down = false;
    b->held_left = false;
    b->held_right = false;
    b->held_l1 = false;
    b->held_r1 = false;
}

static void browser_update_hover(struct browser *b)
{
    if (b == NULL) {
        return;
    }
    b->hover_href = NULL;
    b->hover_op = -1;
    if (b->editing || b->layout.nops <= 0) {
        return;
    }
    int px = b->viewport_x + b->pointer_x;
    int py = b->pointer_y + b->scroll_y;
    for (int i = 0; i < b->layout.nops; i++) {
        const struct draw_op *op = &b->layout.ops[i];
        if (op->href == NULL) {
            continue;
        }
        if (op->type == OP_TEXT && op->font != NULL) {
            int top = op->y - op->font->ascent;
            int bottom = op->y + op->font->descent;
            if (px >= op->x && px < op->x + op->w && py >= top && py < bottom) {
                b->hover_href = op->href;
                b->hover_op = i;
                return;
            }
        } else if (op->type == OP_IMAGE) {
            if (px >= op->x && px < op->x + op->w && py >= op->y && py < op->y + op->h) {
                b->hover_href = op->href;
                b->hover_op = i;
                return;
            }
        }
    }
}

static void browser_relayout(struct browser *b)
{
    layout_free(&b->layout);
    layout_init(&b->layout);
    int content_w = b->screen_w - 16;
    if (content_w < 1) {
        content_w = 1;
    }
    layout_document(b->doc, b->content_x, 0, content_w, &b->layout);
    b->max_scroll = b->layout.height - b->viewport_h;
    if (b->max_scroll < 0) {
        b->max_scroll = 0;
    }
    clamp_scroll(b);
    clamp_pointer(b);
    b->dirty = true;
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

    b->pointer_x = b->viewport_w / 2;
    b->pointer_y = b->viewport_h / 2;
    b->images_enabled = settings_images_enabled();
    clamp_pointer(b);
    browser_relayout(b);
    if (doc != NULL && doc->url != NULL && doc->url[0] != '\0') {
        history_push(b, doc->url);
    }
    browser_update_hover(b);
    b->dirty = true;
}

void browser_free(struct browser *b)
{
    if (b == NULL) {
        return;
    }
    history_clear(b);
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
    browser_update_hover(b);
    b->dirty = true;
}

void browser_load_document(struct browser *b, struct document *doc)
{
    if (b == NULL || doc == NULL) {
        return;
    }
    b->hover_href = NULL;
    b->hover_op = -1;
    layout_free(&b->layout);
    doc_free(b->doc);
    b->doc = doc;
    b->editing = false;
    b->edit_url[0] = '\0';
    b->edit_cursor = 0;
    b->status[0] = '\0';
    b->status_until = 0.0;
    clear_held(b);
    b->scroll_y = 0;
    browser_relayout(b);
    browser_update_hover(b);
    b->dirty = true;
}

void browser_commit_document(struct browser *b, struct document *doc)
{
    if (b == NULL || doc == NULL) {
        return;
    }
    const char *url = doc->url != NULL ? doc->url : "";
    if (url[0] != '\0') {
        switch (b->nav_mode) {
        case NAV_BACK:
            if (b->history_index > 0) {
                b->history_index--;
            }
            history_replace(b, b->history_index, url);
            break;
        case NAV_FORWARD:
            if (b->history_index + 1 < b->history_count) {
                b->history_index++;
            }
            history_replace(b, b->history_index, url);
            break;
        case NAV_RELOAD:
            if (b->history_count == 0) {
                history_push(b, url);
            } else {
                history_replace(b, b->history_index, url);
            }
            break;
        case NAV_NORMAL:
        default:
            if (b->history_count == 0 || b->history_index < 0 ||
                b->history_index >= b->history_count ||
                strcmp(b->history[b->history_index], url) != 0) {
                if (b->history_count > 0 && b->history_index + 1 < b->history_count) {
                    history_truncate_after(b, b->history_index);
                }
                history_push(b, url);
            }
            break;
        }
    }
    b->nav_mode = NAV_NORMAL;
    browser_load_document(b, doc);
}

bool browser_take_pending(struct browser *b, char *out, size_t outlen)
{
    if (b == NULL || out == NULL || outlen == 0 || !b->has_pending) {
        return false;
    }
    snprintf(out, outlen, "%s", b->pending_url);
    b->pending_url[0] = '\0';
    b->has_pending = false;
    return true;
}

static void open_editor(struct browser *b)
{
    b->editing = true;
    b->edit_url[0] = '\0';
    b->edit_cursor = 0;
    b->osk_row = 0;
    b->osk_col = 0;
    b->osk_layer = 0;
    b->osk_shift = false;
    b->status[0] = '\0';
    b->status_until = 0.0;
    b->hover_href = NULL;
    b->hover_op = -1;
    clear_held(b);
    b->dirty = true;
}

void browser_open_editor(struct browser *b)
{
    if (b != NULL) {
        open_editor(b);
    }
}

bool browser_images_enabled(const struct browser *b)
{
    return b != NULL ? b->images_enabled : true;
}

static void edit_insert(struct browser *b, const char *text, size_t len)
{
    size_t cur_len = strlen(b->edit_url);
    if (b->edit_cursor < 0) {
        b->edit_cursor = 0;
    }
    if (b->edit_cursor > (int)cur_len) {
        b->edit_cursor = (int)cur_len;
    }
    if ((size_t)b->edit_cursor + len >= sizeof(b->edit_url)) {
        return;
    }
    memmove(b->edit_url + b->edit_cursor + (int)len,
            b->edit_url + b->edit_cursor,
            cur_len - (size_t)b->edit_cursor + 1);
    memcpy(b->edit_url + b->edit_cursor, text, len);
    b->edit_cursor += (int)len;
}

static void edit_backspace(struct browser *b)
{
    int len = (int)strlen(b->edit_url);
    if (b->edit_cursor > len) {
        b->edit_cursor = len;
    }
    if (b->edit_cursor <= 0) {
        return;
    }
    int pos = b->edit_cursor - 1;
    while (pos > 0 && ((unsigned char)b->edit_url[pos] & 0xC0) == 0x80) {
        pos--;
    }
    int end = b->edit_cursor;
    memmove(b->edit_url + pos, b->edit_url + end, (size_t)(len - end) + 1);
    b->edit_cursor = pos;
}

static void edit_cursor_left(struct browser *b)
{
    if (b->edit_cursor <= 0) {
        return;
    }
    int pos = b->edit_cursor - 1;
    while (pos > 0 && ((unsigned char)b->edit_url[pos] & 0xC0) == 0x80) {
        pos--;
    }
    b->edit_cursor = pos;
}

static void edit_cursor_right(struct browser *b)
{
    int len = (int)strlen(b->edit_url);
    if (b->edit_cursor >= len) {
        return;
    }
    int pos = b->edit_cursor + 1;
    while (pos < len && ((unsigned char)b->edit_url[pos] & 0xC0) == 0x80) {
        pos++;
    }
    b->edit_cursor = pos;
}

static void osk_activate(struct browser *b)
{
    const struct osk_key *key =
        &osk_layers[b->osk_layer][b->osk_row][b->osk_col];
    if (key->shift) {
        b->osk_shift = !b->osk_shift;
        return;
    }
    char text[24];
    osk_key_text(key, b->osk_shift, text, sizeof(text));
    if (text[0] != '\0') {
        edit_insert(b, text, strlen(text));
    }
    b->osk_shift = false;
}

static void handle_editing_key(struct browser *b, const struct key_event *ev, double now)
{
    if (!ev->pressed) {
        return;
    }
    switch (ev->key) {
    case NK_UP:
        b->osk_row = (b->osk_row + OSK_ROWS - 1) % OSK_ROWS;
        break;
    case NK_DOWN:
        b->osk_row = (b->osk_row + 1) % OSK_ROWS;
        break;
    case NK_LEFT:
        b->osk_col = (b->osk_col + OSK_COLS - 1) % OSK_COLS;
        break;
    case NK_RIGHT:
        b->osk_col = (b->osk_col + 1) % OSK_COLS;
        break;
    case NK_A:
        osk_activate(b);
        break;
    case NK_B:
        edit_backspace(b);
        break;
    case NK_Y:
        edit_insert(b, " ", 1);
        break;
    case NK_START:
        if (b->edit_url[0] != '\0') {
            request_navigation(b, b->edit_url, NAV_NORMAL);
            b->editing = false;
            b->status[0] = '\0';
            b->status_until = 0.0;
        } else {
            set_status(b, now, "Enter an address first");
        }
        break;
    case NK_L1:
        edit_cursor_left(b);
        break;
    case NK_R1:
        edit_cursor_right(b);
        break;
    case NK_L2:
    case NK_R2:
        b->osk_layer = 1 - b->osk_layer;
        break;
    case NK_X:
    case NK_MENU:
        b->editing = false;
        set_status(b, now, "Address edit cancelled");
        break;
    default:
        break;
    }
}

void browser_handle_key(struct browser *b, const struct key_event *ev, double now)
{
    if (b == NULL || ev == NULL) {
        return;
    }
    b->dirty = true;

    /* SELECT is a modifier, and a one-shot Shift while editing. */
    if (ev->key == NK_SELECT) {
        if (ev->pressed) {
            if (!b->select_held && b->editing) {
                b->osk_shift = !b->osk_shift;
            }
            b->select_held = true;
        } else {
            b->select_held = false;
        }
        return;
    }

    if (ev->pressed && ev->key == NK_MENU && b->select_held) {
        b->quit = true;
        return;
    }

    if (b->editing) {
        handle_editing_key(b, ev, now);
        return;
    }

    if (!ev->pressed) {
        switch (ev->key) {
        case NK_UP: b->held_up = false; break;
        case NK_DOWN: b->held_down = false; break;
        case NK_LEFT: b->held_left = false; break;
        case NK_RIGHT: b->held_right = false; break;
        case NK_L1: b->held_l1 = false; break;
        case NK_R1: b->held_r1 = false; break;
        default: break;
        }
        return;
    }

    switch (ev->key) {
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
        request_navigation(b, "navinet://start", NAV_NORMAL);
        set_status(b, now, "Home");
        break;
    case NK_A:
        browser_update_hover(b);
        if (b->hover_href != NULL) {
            request_navigation(b, b->hover_href, NAV_NORMAL);
            set_status(b, now, "Opening link...");
        } else {
            set_status(b, now, "No link under pointer");
        }
        break;
    case NK_B:
        if (b->select_held) {
            if (b->history_index + 1 >= b->history_count) {
                set_status(b, now, "No next page");
                break;
            }
            request_navigation(b, b->history[b->history_index + 1], NAV_FORWARD);
            set_status(b, now, "Forward");
        } else {
            if (b->history_index <= 0) {
                set_status(b, now, "No previous page");
                break;
            }
            request_navigation(b, b->history[b->history_index - 1], NAV_BACK);
            set_status(b, now, "Back");
        }
        break;
    case NK_X:
        if (b->select_held) {
            b->images_enabled = !b->images_enabled;
            settings_set_images_enabled(b->images_enabled);
            if (b->doc != NULL && b->doc->url != NULL && b->doc->url[0] != '\0') {
                request_navigation(b, b->doc->url, NAV_RELOAD);
            }
            set_status(b, now, b->images_enabled ? "Images on" : "Images off");
        } else {
            open_editor(b);
        }
        break;
    case NK_Y:
        open_editor(b);
        break;
    case NK_START:
        if (b->doc != NULL && b->doc->url != NULL && b->doc->url[0] != '\0') {
            request_navigation(b, b->doc->url, NAV_RELOAD);
            set_status(b, now, "Reloading...");
        }
        break;
    case NK_L2:
    case NK_R2:
        set_status(b, now, "Text size setting comes later");
        break;
    default:
        break;
    }
}

void browser_tick(struct browser *b, double now)
{
    if (b->editing) {
        b->last_now = now;
        if (b->status_until > 0.0 && now >= b->status_until) {
            b->status[0] = '\0';
            b->status_until = 0.0;
            b->dirty = true;
        }
        return;
    }

    double dt = now - b->last_now;
    if (dt <= 0.0 || dt > 0.25) {
        dt = 1.0 / 30.0;
    }
    b->last_now = now;

    int old_px = b->pointer_x;
    int old_py = b->pointer_y;
    int old_scroll = b->scroll_y;
    const char *old_hover = b->hover_href;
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
    browser_update_hover(b);

    if (b->status_until > 0.0 && now >= b->status_until) {
        b->status[0] = '\0';
        b->status_until = 0.0;
    }

    if (b->pointer_x != old_px || b->pointer_y != old_py ||
        b->scroll_y != old_scroll || b->hover_href != old_hover ||
        (had_status && b->status_until == 0.0)) {
        b->dirty = true;
    }
}

static void draw_top_bar(struct browser *b, struct canvas *c)
{
    int w = b->screen_w;
    canvas_fill_rect(c, 0, 0, w, CHROME_TOP, THEME_CHROME_BG);
    canvas_fill_rect(c, 0, CHROME_TOP - 1, w, 1, THEME_CHROME_BG2);

    canvas_fill_rect(c, 6, 4, 22, 22, THEME_CHROME_ACCENT);
    font_draw_text(c, &font_small_bold, 13, 5 + (&font_small_bold)->ascent, "N", 1,
                   THEME_CHROME_BG);
    int baseline = 6 + (&font_small_bold)->ascent;
    font_draw_text(c, &font_small_bold, 34, baseline, "NaviNet", -1, THEME_CHROME_TEXT);
    uint32_t back_color = (b->history_index > 0) ? THEME_CHROME_ACCENT : THEME_CHROME_DIM;
    uint32_t forward_color =
        (b->history_index >= 0 && b->history_index + 1 < b->history_count)
            ? THEME_CHROME_ACCENT
            : THEME_CHROME_DIM;
    font_draw_text(c, &font_small, 98, baseline, "<", 1, back_color);
    font_draw_text(c, &font_small, 112, baseline, ">", 1, forward_color);

    int fx = 126;
    int fy = 4;
    int fw = w - fx - 8;
    int fh = 22;
    canvas_fill_rect(c, fx, fy, fw, fh, THEME_FIELD_BG);
    canvas_rect(c, fx, fy, fw, fh, b->editing ? THEME_CHROME_ACCENT : THEME_FIELD_BORDER);

    int inner_x = fx + 8;
    int inner_w = fw - 16;
    int text_baseline = 7 + (&font_small)->ascent;
    canvas_set_clip(c, fx + 1, fy + 1, fw - 2, fh - 2);

    if (!b->editing) {
        const char *url = (b->doc != NULL && b->doc->url != NULL) ? b->doc->url : "";
        font_draw_text(c, &font_small, inner_x, text_baseline, url, -1, THEME_CHROME_TEXT);
    } else {
        if (b->edit_url[0] == '\0') {
            font_draw_text(c, &font_small, inner_x + 5, text_baseline,
                           "Type an address...", -1, THEME_CHROME_DIM);
        }
        int caret_w = font_text_width_n(&font_small, b->edit_url, b->edit_cursor);
        int scroll_off = 0;
        if (caret_w > inner_w - 8) {
            scroll_off = caret_w - (inner_w - 8);
        }
        if (b->edit_url[0] != '\0') {
            font_draw_text(c, &font_small, inner_x - scroll_off, text_baseline,
                           b->edit_url, -1, THEME_CHROME_TEXT);
        }
        int caret_x = inner_x + caret_w - scroll_off;
        canvas_fill_rect(c, caret_x, 6, 2, fh - 4, THEME_CHROME_ACCENT);
    }
    canvas_reset_clip(c);
}

static void draw_image_placeholder(struct canvas *c, const struct draw_op *op,
                                   int screen_y)
{
    canvas_fill_rect(c, op->x, screen_y, op->w, op->h, THEME_PRE_BG);
    canvas_rect(c, op->x, screen_y, op->w, op->h, THEME_PRE_BORDER);
    if (op->h < (&font_small)->line_height) {
        return;
    }
    const char *alt = (op->image != NULL && op->image->alt != NULL && op->image->alt[0] != '\0')
                          ? op->image->alt
                          : "[image]";
    font_draw_text(c, &font_small, op->x + 4, screen_y + 4 + (&font_small)->ascent,
                   alt, -1, THEME_MUTED);
}

static void draw_control_placeholder(struct canvas *c, const struct draw_op *op,
                                     int screen_y)
{
    const struct form_control *ctrl = op->control;
    if (ctrl == NULL) {
        return;
    }
    canvas_fill_rect(c, op->x, screen_y, op->w, op->h, 0x00eef1f4u);
    canvas_rect(c, op->x, screen_y, op->w, op->h, THEME_PRE_BORDER);
    if (ctrl->kind == FC_CHECKBOX || ctrl->kind == FC_RADIO) {
        if (ctrl->checked) {
            int inset = ctrl->kind == FC_RADIO ? 5 : 4;
            if (op->w > 2 * inset && op->h > 2 * inset) {
                canvas_fill_rect(c, op->x + inset, screen_y + inset, op->w - 2 * inset,
                                 op->h - 2 * inset, THEME_ACCENT);
            }
        }
        return;
    }
    const char *label = ctrl->value;
    if (label == NULL || label[0] == '\0') {
        switch (ctrl->kind) {
        case FC_SUBMIT: label = "Submit"; break;
        case FC_RESET: label = "Reset"; break;
        case FC_BUTTON: label = "Button"; break;
        default: label = ""; break;
        }
    }
    if (label[0] != '\0') {
        int baseline = screen_y + (op->h - (&font_small)->line_height) / 2 +
                       (&font_small)->ascent;
        if (baseline < screen_y + (&font_small)->ascent) {
            baseline = screen_y + (&font_small)->ascent;
        }
        font_draw_text(c, &font_small, op->x + 4, baseline, label, -1, THEME_TEXT);
    }
}

static void draw_content(struct browser *b, struct canvas *c)
{
    int vx = b->viewport_x;
    int vy = b->viewport_y;
    int vw = b->viewport_w;
    int vh = b->viewport_h;

    canvas_set_clip(c, vx, vy, vw, vh);
    uint32_t page_bg = (b->doc != NULL && (b->doc->bg_color & DOC_COLOR_SET))
                           ? DOC_COLOR_RGB(b->doc->bg_color)
                           : THEME_PAGE_BG;
    canvas_fill_rect(c, vx, vy, vw, vh, page_bg);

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
        } else if (op->type == OP_IMAGE) {
            if (y + op->h < vy || y > vy + vh || op->image == NULL) {
                continue;
            }
            if (op->image->pixels != NULL && op->image->src_width > 0 &&
                op->image->src_height > 0) {
                canvas_blit_image(c, op->image->pixels, op->image->src_width,
                                  op->image->src_height, op->x, y, op->w, op->h);
                if (op->image->border) {
                    canvas_rect(c, op->x, y, op->w, op->h, THEME_TEXT);
                }
            } else {
                draw_image_placeholder(c, op, y);
            }
        } else if (op->type == OP_CONTROL) {
            if (y + op->h < vy || y > vy + vh) {
                continue;
            }
            draw_control_placeholder(c, op, y);
        }
    }

    if (b->hover_op >= 0 && b->hover_op < b->layout.nops) {
        const struct draw_op *op = &b->layout.ops[b->hover_op];
        if (op->type == OP_TEXT && op->href != NULL && op->font != NULL) {
            int top = vy + op->y - b->scroll_y - op->font->ascent - 1;
            int h = op->font->line_height + 2;
            if (top + h >= vy && top <= vy + vh) {
                canvas_rect(c, op->x - 1, top, op->w + 2, h, THEME_ACCENT);
            }
        } else if (op->type == OP_IMAGE && op->href != NULL) {
            int top = vy + op->y - b->scroll_y - 1;
            int h = op->h + 2;
            if (top + h >= vy && top <= vy + vh) {
                canvas_rect(c, op->x - 1, top, op->w + 2, h, THEME_ACCENT);
            }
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

    char right[80];
    if (b->editing) {
        snprintf(right, sizeof(right), "%s%s", b->osk_layer ? "SYM" : "abc",
                 b->osk_shift ? " SHIFT" : "");
    } else {
        int pct = 0;
        if (b->max_scroll > 0) {
            pct = (int)(((long long)b->scroll_y * 100) / b->max_scroll);
        }
        snprintf(right, sizeof(right), "%d%%  %d,%d", pct, b->pointer_x, b->pointer_y);
    }
    int right_w = font_text_width(&font_small, right, -1);
    int right_x = w - 6 - right_w;
    int baseline = y0 + 2 + (&font_small)->ascent;
    font_draw_text(c, &font_small, right_x, baseline, right, -1, THEME_CHROME_ACCENT);

    const char *left;
    uint32_t color;
    if (b->status[0] != '\0') {
        left = b->status;
        color = THEME_CHROME_ACCENT;
    } else if (b->editing) {
        left = "A type  B del  Y space  START go  SELECT shift  L2/R2 sym  X cancel";
        color = THEME_CHROME_DIM;
    } else if (b->hover_href != NULL) {
        left = b->hover_href;
        color = THEME_CHROME_ACCENT;
    } else {
        left = "D-pad move  A open  L/R scroll  Y address  MENU home  SELECT+MENU quit";
        color = THEME_CHROME_DIM;
    }
    canvas_set_clip(c, 6, y0 + 1, right_x - 12, STATUS_H - 1);
    font_draw_text(c, &font_small, 6, baseline, left, -1, color);
    canvas_reset_clip(c);
}

static void draw_osk(struct browser *b, struct canvas *c)
{
    int w = b->screen_w;
    int y0 = b->screen_h - STATUS_H - OSK_PANEL_H;
    canvas_fill_rect(c, 0, y0, w, OSK_PANEL_H, 0x000b1a28u);
    canvas_fill_rect(c, 0, y0, w, 1, THEME_FIELD_BORDER);

    const int key_w = 59;
    const int key_h = 32;
    const int gap_x = 2;
    const int gap_y = 4;
    int grid_h = OSK_ROWS * key_h + (OSK_ROWS - 1) * gap_y;
    int grid_w = OSK_COLS * key_w + (OSK_COLS - 1) * gap_x;
    int start_x = (w - grid_w) / 2;
    int start_y = y0 + (OSK_PANEL_H - grid_h) / 2;

    for (int row = 0; row < OSK_ROWS; row++) {
        for (int col = 0; col < OSK_COLS; col++) {
            const struct osk_key *key = &osk_layers[b->osk_layer][row][col];
            bool selected = (row == b->osk_row && col == b->osk_col);
            int x = start_x + col * (key_w + gap_x);
            int y = start_y + row * (key_h + gap_y);
            uint32_t bg = selected ? THEME_CHROME_ACCENT : 0x001b3347u;
            uint32_t border = selected ? THEME_CHROME_ACCENT : 0x00304c63u;
            uint32_t fg = selected ? 0x000b1a28u : THEME_CHROME_TEXT;

            canvas_fill_rect(c, x, y, key_w, key_h, bg);
            canvas_rect(c, x, y, key_w, key_h, border);

            char label[24];
            osk_key_label(key, b->osk_shift, label, sizeof(label));
            int tw = font_text_width(&font_small, label, -1);
            int tx = x + (key_w - tw) / 2;
            int baseline = y + (key_h - (&font_small)->line_height) / 2 +
                           (&font_small)->ascent;
            font_draw_text(c, &font_small, tx, baseline, label, -1, fg);
            if (key->shift && b->osk_shift) {
                canvas_fill_rect(c, x + 6, y + key_h - 4, key_w - 12, 2,
                                 THEME_CHROME_ACCENT);
            }
        }
    }
}

void browser_render(struct browser *b, struct canvas *c)
{
    if (b == NULL || c == NULL) {
        return;
    }
    draw_top_bar(b, c);
    draw_content(b, c);
    draw_scrollbar(b, c);

    if (!b->editing && b->pointer_x >= 0 && b->pointer_y >= 0 &&
        b->pointer_x < b->viewport_w && b->pointer_y < b->viewport_h) {
        ui_pointer_draw(c, b->viewport_x + b->pointer_x, b->viewport_y + b->pointer_y);
    }
    if (b->editing) {
        draw_osk(b, c);
    }

    draw_status_bar(b, c);
    b->dirty = false;
}
