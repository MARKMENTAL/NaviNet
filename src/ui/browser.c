#include "ui/browser.h"

#include "form/form.h"
#include "image/image.h"
#include "net/url.h"
#include "text/font.h"
#include "ui/bookmarks.h"
#include "ui/osk.h"
#include "ui/pointer.h"
#include "ui/settings.h"
#include "ui/theme.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define CHROME_TOP 30
#define STATUS_H 20
#define OSK_PANEL_H 192
#define OSK_KEY_W 59
#define OSK_KEY_H 32
#define OSK_GAP_X 2
#define OSK_GAP_Y 4

#define QUICKSCROLL_TAP_MAX 0.30
#define QUICKSCROLL_DOUBLE_GAP 0.35

static const char *text_size_name(enum text_size_mode mode)
{
    switch (mode) {
    case TEXT_SIZE_COMPACT:
        return "Compact";
    case TEXT_SIZE_LARGE:
        return "Large";
    case TEXT_SIZE_NORMAL:
    default:
        return "Normal";
    }
}

static void damage_osk_key(struct browser *b, int row, int col);

static void damage_add(struct browser *b, int x, int y, int w, int h)
{
    if (b == NULL || b->screen_w <= 0 || b->screen_h <= 0 || w <= 0 || h <= 0) {
        return;
    }
    if (x < 0) {
        w += x;
        x = 0;
    }
    if (y < 0) {
        h += y;
        y = 0;
    }
    if (x + w > b->screen_w) {
        w = b->screen_w - x;
    }
    if (y + h > b->screen_h) {
        h = b->screen_h - y;
    }
    if (w <= 0 || h <= 0) {
        return;
    }

    struct browser_rect r = { x, y, w, h };
    for (int i = 0; i < b->ndamage;) {
        struct browser_rect e = b->damage[i];
        if (r.x <= e.x && r.y <= e.y && r.x + r.w >= e.x + e.w &&
            r.y + r.h >= e.y + e.h) {
            for (int j = i + 1; j < b->ndamage; j++) {
                b->damage[j - 1] = b->damage[j];
            }
            b->ndamage--;
            continue;
        }
        if (e.x <= r.x && e.y <= r.y && e.x + e.w >= r.x + r.w &&
            e.y + e.h >= r.y + r.h) {
            return;
        }
        bool touch = r.x <= e.x + e.w && r.x + r.w >= e.x &&
                     r.y <= e.y + e.h && r.y + r.h >= e.y;
        if (touch) {
            int x0 = r.x < e.x ? r.x : e.x;
            int y0 = r.y < e.y ? r.y : e.y;
            int x1 = r.x + r.w > e.x + e.w ? r.x + r.w : e.x + e.w;
            int y1 = r.y + r.h > e.y + e.h ? r.y + r.h : e.y + e.h;
            r.x = x0;
            r.y = y0;
            r.w = x1 - x0;
            r.h = y1 - y0;
            for (int j = i + 1; j < b->ndamage; j++) {
                b->damage[j - 1] = b->damage[j];
            }
            b->ndamage--;
            i = 0;
            continue;
        }
        i++;
    }
    if (b->ndamage >= BROWSER_DAMAGE_MAX) {
        b->damage[0].x = 0;
        b->damage[0].y = 0;
        b->damage[0].w = b->screen_w;
        b->damage[0].h = b->screen_h;
        b->ndamage = 1;
        b->dirty = true;
        return;
    }
    b->damage[b->ndamage++] = r;
    b->dirty = true;
}

static void damage_all(struct browser *b)
{
    if (b == NULL) {
        return;
    }
    b->ndamage = 0;
    b->rendered_valid = false;
    b->scroll_shift_pending = false;
    damage_add(b, 0, 0, b->screen_w, b->screen_h);
}

static void damage_top_bar(struct browser *b)
{
    damage_add(b, 0, 0, b->screen_w, CHROME_TOP);
}

static void damage_status_bar(struct browser *b)
{
    damage_add(b, 0, b->screen_h - STATUS_H, b->screen_w, STATUS_H);
}

static void damage_viewport_rect(struct browser *b, int x, int y, int w, int h)
{
    if (b == NULL) {
        return;
    }
    int x0 = x > b->viewport_x ? x : b->viewport_x;
    int y0 = y > b->viewport_y ? y : b->viewport_y;
    int x1 = x + w;
    int y1 = y + h;
    int vx1 = b->viewport_x + b->viewport_w;
    int vy1 = b->viewport_y + b->viewport_h;
    if (x1 > vx1) {
        x1 = vx1;
    }
    if (y1 > vy1) {
        y1 = vy1;
    }
    if (x1 > x0 && y1 > y0) {
        damage_add(b, x0, y0, x1 - x0, y1 - y0);
    }
}

static void damage_viewport(struct browser *b)
{
    damage_viewport_rect(b, b->viewport_x, b->viewport_y, b->viewport_w, b->viewport_h);
}

static void note_scroll_change(struct browser *b, int old_scroll)
{
    if (b == NULL || b->scroll_y == old_scroll) {
        return;
    }
    int delta = b->scroll_y - old_scroll;
    bool can_shift = b->rendered_valid && !b->editing && delta != 0 &&
                     delta > -b->viewport_h && delta < b->viewport_h &&
                     b->viewport_w > 0 && b->viewport_h > 0;
    if (can_shift) {
        b->scroll_shift_pending = true;
        b->dirty = true;
        damage_status_bar(b);
    } else {
        damage_viewport(b);
        damage_status_bar(b);
    }
}

static void damage_osk_panel(struct browser *b)
{
    if (b == NULL) {
        return;
    }
    int y0 = b->screen_h - STATUS_H - OSK_PANEL_H;
    damage_add(b, 0, y0, b->screen_w, OSK_PANEL_H);
}

static void damage_pointer_at(struct browser *b, int px, int py)
{
    if (b == NULL) {
        return;
    }
    damage_viewport_rect(b, b->viewport_x + px, b->viewport_y + py, 11, 16);
}

static bool pointer_is_visible(const struct browser *b)
{
    return b != NULL && !b->editing && b->pointer_x >= 0 && b->pointer_y >= 0 &&
           b->pointer_x < b->viewport_w && b->pointer_y < b->viewport_h;
}

/* Marks the last drawn pointer position and the current pointer position so a
 * moved/hidden/shown cursor is erased and redrawn. */
static void damage_pointer_redraw(struct browser *b)
{
    if (b == NULL) {
        return;
    }
    bool visible = pointer_is_visible(b);
    if (!b->drawn_pointer_visible && !visible) {
        return;
    }
    if (b->drawn_pointer_visible && visible &&
        b->drawn_pointer_x == b->pointer_x && b->drawn_pointer_y == b->pointer_y) {
        return;
    }
    if (b->drawn_pointer_visible) {
        damage_pointer_at(b, b->drawn_pointer_x, b->drawn_pointer_y);
    }
    if (visible) {
        damage_pointer_at(b, b->pointer_x, b->pointer_y);
    }
}

static bool find_control_op_index(const struct browser *b,
                                  const struct form_control *control, int *out_index)
{
    if (b == NULL || control == NULL) {
        return false;
    }
    for (int i = 0; i < b->layout.nops; i++) {
        const struct draw_op *op = &b->layout.ops[i];
        if (op->type == OP_CONTROL && op->control == control) {
            *out_index = i;
            return true;
        }
    }
    return false;
}

static bool op_hover_bounds(const struct browser *b, int idx, struct browser_rect *r)
{
    if (b == NULL || r == NULL || idx < 0 || idx >= b->layout.nops) {
        return false;
    }
    const struct draw_op *op = &b->layout.ops[idx];
    if (op->type == OP_TEXT) {
        if (op->href == NULL || op->font == NULL) {
            return false;
        }
        r->x = op->x - 1;
        r->y = b->viewport_y + op->y - b->scroll_y - op->font->ascent - 1;
        r->w = op->w + 2;
        r->h = op->font->line_height + 2;
        return true;
    }
    if (op->type == OP_IMAGE) {
        if (op->href == NULL) {
            return false;
        }
        r->x = op->x - 1;
        r->y = b->viewport_y + op->y - b->scroll_y - 1;
        r->w = op->w + 2;
        r->h = op->h + 2;
        return true;
    }
    if (op->type == OP_CONTROL) {
        r->x = op->x - 1;
        r->y = b->viewport_y + op->y - b->scroll_y - 1;
        r->w = op->w + 2;
        r->h = op->h + 2;
        return true;
    }
    return false;
}

static void damage_op_hover(struct browser *b, int idx)
{
    struct browser_rect r;
    if (op_hover_bounds(b, idx, &r)) {
        damage_viewport_rect(b, r.x, r.y, r.w, r.h);
    }
}

static void damage_control_op(struct browser *b, const struct form_control *control)
{
    int idx = -1;
    if (find_control_op_index(b, control, &idx)) {
        damage_op_hover(b, idx);
    }
}

static void osk_key_bounds(const struct browser *b, int row, int col, int *x, int *y,
                           int *w, int *h)
{
    int panel_y = b->screen_h - STATUS_H - OSK_PANEL_H;
    int grid_h = OSK_ROWS * OSK_KEY_H + (OSK_ROWS - 1) * OSK_GAP_Y;
    int grid_w = OSK_COLS * OSK_KEY_W + (OSK_COLS - 1) * OSK_GAP_X;
    int start_x = (b->screen_w - grid_w) / 2;
    int start_y = panel_y + (OSK_PANEL_H - grid_h) / 2;
    *x = start_x + col * (OSK_KEY_W + OSK_GAP_X);
    *y = start_y + row * (OSK_KEY_H + OSK_GAP_Y);
    *w = OSK_KEY_W;
    *h = OSK_KEY_H;
}

static void damage_osk_key(struct browser *b, int row, int col)
{
    if (b == NULL || row < 0 || row >= OSK_ROWS || col < 0 || col >= OSK_COLS) {
        return;
    }
    int x, y, w, h;
    osk_key_bounds(b, row, col, &x, &y, &w, &h);
    damage_add(b, x, y, w, h);
}

static void set_status(struct browser *b, double now, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b->status, sizeof(b->status), fmt, ap);
    va_end(ap);
    b->status_until = now + 1.8;
    damage_status_bar(b);
}

static void request_navigation(struct browser *b, const char *url,
                               enum browser_nav_mode mode)
{
    snprintf(b->pending_url, sizeof(b->pending_url), "%s", url != NULL ? url : "");
    b->has_pending = b->pending_url[0] != '\0';
    b->nav_mode = mode;
}

static void browser_relayout(struct browser *b);

static bool query_value(const char *query, const char *key, char *out, size_t outlen)
{
    if (query == NULL || key == NULL || out == NULL || outlen == 0) {
        return false;
    }
    size_t klen = strlen(key);
    const char *p = query;
    while (*p != '\0') {
        const char *amp = strchr(p, '&');
        size_t seg_len = amp != NULL ? (size_t)(amp - p) : strlen(p);
        if (seg_len > klen && strncmp(p, key, klen) == 0 && p[klen] == '=') {
            size_t vlen = seg_len - klen - 1;
            if (vlen >= outlen) {
                vlen = outlen - 1;
            }
            memcpy(out, p + klen + 1, vlen);
            out[vlen] = '\0';
            return true;
        }
        if (amp == NULL) {
            break;
        }
        p = amp + 1;
    }
    return false;
}

static void apply_settings_query(struct browser *b, const char *query, double now)
{
    struct navinet_settings s;
    settings_load(&s);
    char val[64];
    bool layout_changed = false;
    if (query_value(query, "images", val, sizeof(val))) {
        s.images_enabled = atoi(val) != 0;
        b->images_enabled = s.images_enabled;
    }
    if (query_value(query, "text_size", val, sizeof(val))) {
        int v = atoi(val);
        if (v >= TEXT_SIZE_COMPACT && v <= TEXT_SIZE_LARGE) {
            s.text_size = (enum text_size_mode)v;
            if (b->text_size != s.text_size) {
                layout_changed = true;
            }
            b->text_size = s.text_size;
        }
    }
    if (query_value(query, "font", val, sizeof(val))) {
        int v = atoi(val);
        if (v >= FONT_FAMILY_TERMINUS && v <= FONT_FAMILY_DEPARTURE_MONO) {
            s.font_family = (enum font_family)v;
            if (b->font_family != s.font_family) {
                layout_changed = true;
            }
            b->font_family = s.font_family;
        }
    }
    if (query_value(query, "theme", val, sizeof(val))) {
        int v = atoi(val);
        if (v >= 0 && v < ui_theme_count()) {
            s.theme_index = v;
            if (b->theme_index != v) {
                layout_changed = true;
            }
            b->theme_index = v;
        }
    }
    settings_save(&s);
    if (layout_changed) {
        browser_relayout(b);
    }
    request_navigation(b, "navinet://start", NAV_RELOAD);
    set_status(b, now, "Settings saved");
}

static void submit_form(struct browser *b, struct form *form,
                        struct form_control *submit, double now)
{
    if (b == NULL || form == NULL) {
        return;
    }
    if (form->action != NULL && strcmp(form->action, "navinet://settings") == 0) {
        char query[1024];
        if (form_build_query(form, submit, query, sizeof(query)) != 0) {
            set_status(b, now, "Settings data is too long");
            return;
        }
        apply_settings_query(b, query, now);
        return;
    }
    const char *method = (form->method != NULL && form->method[0] != '\0')
                             ? form->method
                             : "get";
    if (strcasecmp(method, "post") == 0) {
        set_status(b, now, "POST forms are not supported");
        b->status_until = now + 3.0;
        return;
    }
    if (strcasecmp(method, "get") != 0) {
        set_status(b, now, "Unsupported form method: %s", method);
        b->status_until = now + 3.0;
        return;
    }
    char query[4096];
    if (form_build_query(form, submit, query, sizeof(query)) != 0) {
        set_status(b, now, "Form data is too long");
        b->status_until = now + 3.0;
        return;
    }
    const char *base = (b->doc != NULL && b->doc->url != NULL) ? b->doc->url : "";
    if (base[0] == '\0') {
        set_status(b, now, "No page URL for form");
        return;
    }
    const char *action =
        (form->action != NULL && form->action[0] != '\0') ? form->action : base;
    char err[128];
    err[0] = '\0';
    struct url u;
    if (url_resolve(base, action, &u, err, sizeof(err)) != 0) {
        set_status(b, now, "Form error: %s", err[0] != '\0' ? err : "bad action");
        b->status_until = now + 3.0;
        return;
    }
    if (!url_is_http(&u)) {
        set_status(b, now, "Unsupported form action");
        b->status_until = now + 3.0;
        return;
    }
    u.fragment[0] = '\0';
    char *existing = strchr(u.path, '?');
    if (existing != NULL) {
        *existing = '\0';
    }
    if (query[0] != '\0') {
        size_t plen = strlen(u.path);
        size_t qlen = strlen(query);
        if (plen + 1 + qlen >= sizeof(u.path)) {
            set_status(b, now, "Form URL is too long");
            b->status_until = now + 3.0;
            return;
        }
        u.path[plen] = '?';
        memcpy(u.path + plen + 1, query, qlen + 1);
    }
    char target[BROWSER_URL_MAX];
    if (url_to_string(&u, target, sizeof(target)) != 0) {
        set_status(b, now, "Form URL is too long");
        b->status_until = now + 3.0;
        return;
    }
    request_navigation(b, target, NAV_NORMAL);
    set_status(b, now, "Submitting...");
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
    b->l1_tap_press = 0.0;
    b->l1_last_tap = 0.0;
    b->r1_tap_press = 0.0;
    b->r1_last_tap = 0.0;
    b->l1_tap_suppress = false;
    b->r1_tap_suppress = false;
}

static void browser_update_hover(struct browser *b)
{
    if (b == NULL) {
        return;
    }
    const char *old_href = b->hover_href;
    int old_op = b->hover_op;
    int old_control = b->hover_control_op;
    b->hover_href = NULL;
    b->hover_op = -1;
    b->hover_control_op = -1;
    if (!b->editing && b->layout.nops > 0) {
        int px = b->viewport_x + b->pointer_x;
        int py = b->pointer_y + b->scroll_y;
        for (int i = 0; i < b->layout.nops; i++) {
            const struct draw_op *op = &b->layout.ops[i];
            if (op->type == OP_CONTROL && b->hover_control_op < 0) {
                if (px >= op->x && px < op->x + op->w && py >= op->y &&
                    py < op->y + op->h) {
                    b->hover_control_op = i;
                }
            }
            if (op->href == NULL || b->hover_op >= 0) {
                continue;
            }
            if (op->type == OP_TEXT && op->font != NULL) {
                int top = op->y - op->font->ascent;
                int bottom = op->y + op->font->descent;
                if (px >= op->x && px < op->x + op->w && py >= top && py < bottom) {
                    b->hover_href = op->href;
                    b->hover_op = i;
                }
            } else if (op->type == OP_IMAGE) {
                if (px >= op->x && px < op->x + op->w && py >= op->y &&
                    py < op->y + op->h) {
                    b->hover_href = op->href;
                    b->hover_op = i;
                }
            }
        }
    }
    if (old_op != b->hover_op) {
        damage_op_hover(b, old_op);
        damage_op_hover(b, b->hover_op);
    }
    if (old_control != b->hover_control_op) {
        damage_op_hover(b, old_control);
        damage_op_hover(b, b->hover_control_op);
    }
    if (old_href != b->hover_href || old_op != b->hover_op ||
        old_control != b->hover_control_op) {
        damage_status_bar(b);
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
    struct layout_options options = {
        .text_size = b->text_size,
        .font_family = b->font_family,
        .theme = ui_theme_at(b->theme_index),
    };
    layout_document_opts(b->doc, b->content_x, 0, content_w, &options, &b->layout);
    b->max_scroll = b->layout.height - b->viewport_h;
    if (b->max_scroll < 0) {
        b->max_scroll = 0;
    }
    clamp_scroll(b);
    clamp_pointer(b);
    b->hover_href = NULL;
    b->hover_op = -1;
    b->hover_control_op = -1;
    damage_all(b);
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
    struct navinet_settings initial_settings;
    settings_load(&initial_settings);
    b->images_enabled = initial_settings.images_enabled;
    b->text_size = initial_settings.text_size;
    b->font_family = initial_settings.font_family;
    b->theme_index = initial_settings.theme_index;
    clamp_pointer(b);
    browser_relayout(b);
    if (doc != NULL && doc->url != NULL && doc->url[0] != '\0') {
        history_push(b, doc->url);
    }
    browser_update_hover(b);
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
    int old_scroll = b->scroll_y;
    b->scroll_y = y;
    clamp_scroll(b);
    note_scroll_change(b, old_scroll);
    browser_update_hover(b);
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
    b->edit_control = NULL;
    b->edit_url[0] = '\0';
    b->edit_cursor = 0;
    b->hover_control_op = -1;
    b->status[0] = '\0';
    b->status_until = 0.0;
    clear_held(b);
    b->scroll_y = 0;
    browser_relayout(b);
    browser_update_hover(b);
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
    b->edit_control = NULL;
    b->edit_url[0] = '\0';
    b->edit_cursor = 0;
    b->osk_row = 0;
    b->osk_col = 0;
    b->osk_layer = 0;
    b->osk_shift = false;
    b->status[0] = '\0';
    b->status_until = 0.0;
    clear_held(b);
    browser_update_hover(b);
    damage_pointer_redraw(b);
    damage_top_bar(b);
    damage_status_bar(b);
    damage_osk_panel(b);
}

static void open_control_edit(struct browser *b, struct form_control *control)
{
    if (b == NULL || control == NULL) {
        return;
    }
    b->editing = true;
    b->edit_control = control;
    snprintf(b->edit_url, sizeof(b->edit_url), "%s",
             control->value != NULL ? control->value : "");
    b->edit_cursor = (int)strlen(b->edit_url);
    b->osk_row = 0;
    b->osk_col = 0;
    b->osk_layer = 0;
    b->osk_shift = false;
    b->status[0] = '\0';
    b->status_until = 0.0;
    clear_held(b);
    browser_update_hover(b);
    damage_pointer_redraw(b);
    damage_control_op(b, control);
    damage_top_bar(b);
    damage_status_bar(b);
    damage_osk_panel(b);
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
    int old_row = b->osk_row;
    int old_col = b->osk_col;
    int old_layer = b->osk_layer;
    bool old_shift = b->osk_shift;
    struct form_control *edit_ctrl_before = b->edit_control;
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
        if (b->edit_control != NULL) {
            struct form_control *control = b->edit_control;
            form_control_set_value(control, b->edit_url);
            b->editing = false;
            b->edit_control = NULL;
            b->edit_url[0] = '\0';
            b->edit_cursor = 0;
            b->osk_shift = false;
            set_status(b, now, "Field updated");
        } else if (b->edit_url[0] != '\0') {
            request_navigation(b, b->edit_url, NAV_NORMAL);
            b->editing = false;
            b->edit_control = NULL;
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
        if (b->edit_control != NULL) {
            b->edit_control = NULL;
            set_status(b, now, "Field edit cancelled");
        } else {
            set_status(b, now, "Address edit cancelled");
        }
        b->osk_shift = false;
        break;
    default:
        break;
    }

    damage_top_bar(b);
    if (!b->editing) {
        damage_osk_panel(b);
        damage_status_bar(b);
        damage_pointer_redraw(b);
        if (edit_ctrl_before != NULL) {
            damage_control_op(b, edit_ctrl_before);
        }
        return;
    }
    damage_status_bar(b);
    if (old_layer != b->osk_layer || old_shift != b->osk_shift) {
        damage_osk_panel(b);
    } else if (old_row != b->osk_row || old_col != b->osk_col) {
        damage_osk_key(b, old_row, old_col);
        damage_osk_key(b, b->osk_row, b->osk_col);
    }
}

static void activate_form_control(struct browser *b, struct form_control *control,
                                  double now)
{
    if (control == NULL) {
        return;
    }
    if (control->disabled) {
        set_status(b, now, "Control is disabled");
        return;
    }
    switch (control->kind) {
    case FC_TEXT:
    case FC_PASSWORD:
    case FC_TEXTAREA:
        open_control_edit(b, control);
        break;
    case FC_CHECKBOX:
        control->checked = !control->checked;
        damage_control_op(b, control);
        set_status(b, now, control->checked ? "Checked" : "Unchecked");
        break;
    case FC_RADIO:
        if (control->form != NULL) {
            const char *name = control->name != NULL ? control->name : "";
            for (int i = 0; i < control->form->ncontrols; i++) {
                struct form_control *other = control->form->controls[i];
                if (other == NULL || other == control || other->kind != FC_RADIO) {
                    continue;
                }
                const char *oname = other->name != NULL ? other->name : "";
                if (strcmp(name, oname) == 0 && other->checked) {
                    other->checked = false;
                    damage_control_op(b, other);
                }
            }
        }
        control->checked = true;
        damage_control_op(b, control);
        break;
    case FC_SELECT:
        if (control->noptions > 0) {
            int cur = 0;
            for (int i = 0; i < control->noptions; i++) {
                if (control->options[i].selected) {
                    cur = i;
                    break;
                }
            }
            int next = (cur + 1) % control->noptions;
            form_control_select_option(control, next);
            form_control_set_value(control, form_control_selected_value(control));
            damage_control_op(b, control);
            const char *txt = form_control_selected_text(control);
            set_status(b, now, "%s", txt[0] != '\0' ? txt : "Option selected");
        }
        break;
    case FC_RESET:
        if (control->form != NULL) {
            form_reset(control->form);
            browser_relayout(b);
            set_status(b, now, "Form reset");
        }
        break;
    case FC_SUBMIT:
    case FC_IMAGE:
        if (control->form != NULL) {
            submit_form(b, control->form, control, now);
        }
        break;
    case FC_BUTTON:
        set_status(b, now, "Button: %s", form_control_label(control));
        break;
    case FC_HIDDEN:
    default:
        break;
    }
}

void browser_handle_key(struct browser *b, const struct key_event *ev, double now)
{
    if (b == NULL || ev == NULL) {
        return;
    }

    /* SELECT is a modifier, and a one-shot Shift while editing. */
    if (ev->key == NK_SELECT) {
        if (ev->pressed) {
            if (!b->select_held && b->editing) {
                b->osk_shift = !b->osk_shift;
                damage_osk_panel(b);
                damage_status_bar(b);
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
        case NK_L1:
            if (b->l1_tap_suppress) {
                b->l1_tap_suppress = false;
                b->l1_tap_press = 0.0;
                b->l1_last_tap = 0.0;
            } else {
                if (b->l1_tap_press > 0.0 && now >= b->l1_tap_press &&
                    now - b->l1_tap_press <= QUICKSCROLL_TAP_MAX) {
                    b->l1_last_tap = now;
                } else {
                    b->l1_last_tap = 0.0;
                }
                b->l1_tap_press = 0.0;
            }
            b->held_l1 = false;
            break;
        case NK_R1:
            if (b->r1_tap_suppress) {
                b->r1_tap_suppress = false;
                b->r1_tap_press = 0.0;
                b->r1_last_tap = 0.0;
            } else {
                if (b->r1_tap_press > 0.0 && now >= b->r1_tap_press &&
                    now - b->r1_tap_press <= QUICKSCROLL_TAP_MAX) {
                    b->r1_last_tap = now;
                } else {
                    b->r1_last_tap = 0.0;
                }
                b->r1_tap_press = 0.0;
            }
            b->held_r1 = false;
            break;
        default: break;
        }
        return;
    }

    switch (ev->key) {
    case NK_UP:
        if (b->select_held) {
            int old_scroll = b->scroll_y;
            b->scroll_y -= 32;
            clamp_scroll(b);
            note_scroll_change(b, old_scroll);
            browser_update_hover(b);
            set_status(b, now, "scroll up");
        } else if (!b->held_up) {
            b->held_up = true;
            b->up_since = now;
        }
        break;
    case NK_DOWN:
        if (b->select_held) {
            int old_scroll = b->scroll_y;
            b->scroll_y += 32;
            clamp_scroll(b);
            note_scroll_change(b, old_scroll);
            browser_update_hover(b);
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
            b->l1_tap_press = 0.0;
            b->l1_last_tap = 0.0;
            b->l1_tap_suppress = false;
            int old_scroll = b->scroll_y;
            b->scroll_y -= b->viewport_h - 32;
            clamp_scroll(b);
            note_scroll_change(b, old_scroll);
            browser_update_hover(b);
            set_status(b, now, "page up");
        } else if (!b->held_l1) {
            if (b->l1_last_tap > 0.0 && now >= b->l1_last_tap &&
                now - b->l1_last_tap <= QUICKSCROLL_DOUBLE_GAP) {
                b->l1_tap_suppress = true;
                b->l1_tap_press = 0.0;
                b->l1_last_tap = 0.0;
                b->held_l1 = false;
                browser_set_scroll(b, 0);
                set_status(b, now, "Top");
            } else {
                b->l1_tap_press = now;
                b->l1_last_tap = 0.0;
                b->held_l1 = true;
            }
        }
        break;
    case NK_R1:
        if (b->select_held) {
            b->r1_tap_press = 0.0;
            b->r1_last_tap = 0.0;
            b->r1_tap_suppress = false;
            int old_scroll = b->scroll_y;
            b->scroll_y += b->viewport_h - 32;
            clamp_scroll(b);
            note_scroll_change(b, old_scroll);
            browser_update_hover(b);
            set_status(b, now, "page down");
        } else if (!b->held_r1) {
            if (b->r1_last_tap > 0.0 && now >= b->r1_last_tap &&
                now - b->r1_last_tap <= QUICKSCROLL_DOUBLE_GAP) {
                b->r1_tap_suppress = true;
                b->r1_tap_press = 0.0;
                b->r1_last_tap = 0.0;
                b->held_r1 = false;
                browser_set_scroll(b, b->max_scroll);
                set_status(b, now, "Bottom");
            } else {
                b->r1_tap_press = now;
                b->r1_last_tap = 0.0;
                b->held_r1 = true;
            }
        }
        break;
    case NK_MENU:
        request_navigation(b, "navinet://start", NAV_NORMAL);
        set_status(b, now, "Home");
        break;
    case NK_A:
        if (b->select_held) {
            const char *doc_url =
                (b->doc != NULL && b->doc->url != NULL) ? b->doc->url : "";
            if (strncmp(doc_url, "http://", 7) != 0 &&
                strncmp(doc_url, "https://", 8) != 0) {
                set_status(b, now, "Cannot bookmark this page");
                break;
            }
            const char *title =
                (b->doc->title != NULL && b->doc->title[0] != '\0') ? b->doc->title
                                                                    : doc_url;
            struct bookmark_list list;
            bookmarks_init(&list);
            bookmarks_load(&list);
            int result = bookmarks_toggle(&list, doc_url, title);
            if (result < 0) {
                set_status(b, now, "Bookmark list full");
            } else if (bookmarks_save(&list) != 0) {
                set_status(b, now, "Could not save bookmark");
            } else {
                set_status(b, now, result == 1 ? "Bookmark added" : "Bookmark removed");
            }
            bookmarks_free(&list);
            break;
        }
        browser_update_hover(b);
        if (b->hover_href != NULL &&
            strncmp(b->hover_href, "navinet://settings", 18) == 0) {
            const char *q = strchr(b->hover_href, '?');
            apply_settings_query(b, q != NULL ? q + 1 : "", now);
        } else if (b->hover_href != NULL) {
            request_navigation(b, b->hover_href, NAV_NORMAL);
            set_status(b, now, "Opening link...");
        } else if (b->hover_control_op >= 0 &&
                   b->hover_control_op < b->layout.nops) {
            const struct draw_op *op = &b->layout.ops[b->hover_control_op];
            if (op->type == OP_CONTROL && op->control != NULL) {
                activate_form_control(b, (struct form_control *)op->control, now);
            } else {
                set_status(b, now, "No link under pointer");
            }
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
    case NK_R2: {
        enum text_size_mode next = b->text_size;
        if (ev->key == NK_L2) {
            if (next > TEXT_SIZE_COMPACT) {
                next = (enum text_size_mode)(next - 1);
            }
        } else {
            if (next < TEXT_SIZE_LARGE) {
                next = (enum text_size_mode)(next + 1);
            }
        }
        if (next != b->text_size) {
            b->text_size = next;
            settings_set_text_size(next);
            browser_relayout(b);
        }
        set_status(b, now, "Text size: %s", text_size_name(b->text_size));
        break;
    }
    default:
        break;
    }
}

void browser_tick(struct browser *b, double now)
{
    if (b == NULL) {
        return;
    }
    if (b->editing) {
        b->last_now = now;
        if (b->status_until > 0.0 && now >= b->status_until) {
            b->status[0] = '\0';
            b->status_until = 0.0;
            damage_status_bar(b);
        }
        return;
    }

    double dt = now - b->last_now;
    if (dt <= 0.0 || dt > 0.25) {
        dt = 1.0 / 30.0;
    }
    b->last_now = now;

    int old_scroll = b->scroll_y;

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
        damage_status_bar(b);
    }

    bool pointer_moved = b->drawn_pointer_visible &&
                         (b->drawn_pointer_x != b->pointer_x ||
                          b->drawn_pointer_y != b->pointer_y);
    if (b->scroll_y != old_scroll) {
        note_scroll_change(b, old_scroll);
    } else if (pointer_moved) {
        damage_pointer_redraw(b);
        damage_status_bar(b);
    }
}

static bool clip_intersects(const struct canvas *c, int x, int y, int w, int h)
{
    if (c == NULL || c->clip_w <= 0 || c->clip_h <= 0 || w <= 0 || h <= 0) {
        return false;
    }
    int x1 = c->clip_x + c->clip_w;
    int y1 = c->clip_y + c->clip_h;
    return x < x1 && x + w > c->clip_x && y < y1 && y + h > c->clip_y;
}

static void draw_top_bar(struct browser *b, struct canvas *c)
{
    const struct ui_theme *theme = ui_theme_at(b->theme_index);
    if (!clip_intersects(c, 0, 0, b->screen_w, CHROME_TOP)) {
        return;
    }
    struct canvas_clip saved;
    canvas_get_clip(c, &saved);
    int w = b->screen_w;
    canvas_fill_rect(c, 0, 0, w, CHROME_TOP, theme->chrome_bg);
    canvas_fill_rect(c, 0, CHROME_TOP - 1, w, 1, theme->chrome_bg2);

    canvas_fill_rect(c, 6, 4, 22, 22, theme->chrome_accent);
    font_draw_text(c, &font_small_bold, 13, 5 + (&font_small_bold)->ascent, "N", 1,
                   theme->chrome_bg);
    int baseline = 6 + (&font_small_bold)->ascent;
    font_draw_text(c, &font_small_bold, 34, baseline, "NaviNet", -1, theme->chrome_text);
    uint32_t back_color = (b->history_index > 0) ? theme->chrome_accent : theme->chrome_dim;
    uint32_t forward_color =
        (b->history_index >= 0 && b->history_index + 1 < b->history_count)
            ? theme->chrome_accent
            : theme->chrome_dim;
    font_draw_text(c, &font_small, 98, baseline, "<", 1, back_color);
    font_draw_text(c, &font_small, 112, baseline, ">", 1, forward_color);

    int fx = 126;
    int fy = 4;
    int fw = w - fx - 8;
    int fh = 22;
    canvas_fill_rect(c, fx, fy, fw, fh, theme->field_bg);
    canvas_rect(c, fx, fy, fw, fh, b->editing ? theme->chrome_accent : theme->field_border);

    int inner_x = fx + 8;
    int inner_w = fw - 16;
    int text_baseline = 7 + (&font_small)->ascent;
    canvas_intersect_clip(c, fx + 1, fy + 1, fw - 2, fh - 2);

    if (!b->editing) {
        const char *url = (b->doc != NULL && b->doc->url != NULL) ? b->doc->url : "";
        font_draw_text(c, &font_small, inner_x, text_baseline, url, -1, theme->chrome_text);
    } else {
        if (b->edit_url[0] == '\0') {
            font_draw_text(c, &font_small, inner_x + 5, text_baseline,
                           b->edit_control != NULL ? "Type text..." : "Type an address...",
                           -1, theme->chrome_dim);
        }
        char masked[BROWSER_URL_MAX];
        const char *shown = b->edit_url;
        int shown_len = (int)strlen(b->edit_url);
        if (b->edit_control != NULL && b->edit_control->kind == FC_PASSWORD) {
            if (shown_len >= (int)sizeof(masked)) {
                shown_len = (int)sizeof(masked) - 1;
            }
            memset(masked, '*', (size_t)shown_len);
            masked[shown_len] = '\0';
            shown = masked;
        }
        int cursor = b->edit_cursor;
        if (cursor > (int)strlen(shown)) {
            cursor = (int)strlen(shown);
        }
        if (cursor < 0) {
            cursor = 0;
        }
        int caret_w = font_text_width_n(&font_small, shown, cursor);
        int scroll_off = 0;
        if (caret_w > inner_w - 8) {
            scroll_off = caret_w - (inner_w - 8);
        }
        if (shown[0] != '\0') {
            font_draw_text(c, &font_small, inner_x - scroll_off, text_baseline,
                           shown, -1, theme->chrome_text);
        }
        int caret_x = inner_x + caret_w - scroll_off;
        canvas_fill_rect(c, caret_x, 6, 2, fh - 4, theme->chrome_accent);
    }
    canvas_restore_clip(c, &saved);
}

static void draw_image_placeholder(struct canvas *c, const struct ui_theme *theme,
                                   const struct draw_op *op, int screen_y)
{
    canvas_fill_rect(c, op->x, screen_y, op->w, op->h, theme->pre_bg);
    canvas_rect(c, op->x, screen_y, op->w, op->h, theme->pre_border);
    if (op->h < (&font_small)->line_height) {
        return;
    }
    const char *alt = (op->image != NULL && op->image->alt != NULL && op->image->alt[0] != '\0')
                          ? op->image->alt
                          : "[image]";
    font_draw_text(c, &font_small, op->x + 4, screen_y + 4 + (&font_small)->ascent,
                   alt, -1, theme->muted);
}

static void draw_form_control(struct browser *b, struct canvas *c,
                              const struct draw_op *op, int screen_y)
{
    const struct form_control *ctrl = op->control;
    if (ctrl == NULL) {
        return;
    }
    const struct ui_theme *theme = ui_theme_at(b->theme_index);
    const struct font *ui_font = layout_fonts_for_family(b->text_size, b->font_family)->small;
    bool disabled = ctrl->disabled;
    bool editing = b->editing && b->edit_control == ctrl;
    int x = op->x;
    int y = screen_y;
    int w = op->w;
    int h = op->h;
    uint32_t border = editing ? theme->accent
                              : (disabled ? theme->control_disabled_border
                                          : theme->control_border);
    if (ctrl->kind == FC_CHECKBOX || ctrl->kind == FC_RADIO) {
        int box = w < h ? w : h;
        if (box > 16) {
            box = 16;
        }
        if (box < 4) {
            box = 4;
        }
        int bx = x + (w - box) / 2;
        int by = y + (h - box) / 2;
        canvas_fill_rect(c, bx, by, box, box,
                         disabled ? theme->control_disabled_bg
                                  : theme->control_check_bg);
        canvas_rect(c, bx, by, box, box, border);
        if (ctrl->checked) {
            int inset = ctrl->kind == FC_RADIO ? box / 3 : 3;
            if (inset < 2) {
                inset = 2;
            }
            if (box > 2 * inset) {
                canvas_fill_rect(c, bx + inset, by + inset, box - 2 * inset,
                                 box - 2 * inset,
                                 disabled ? theme->control_disabled_check_fill
                                          : theme->control_check_fill);
            }
        }
        return;
    }

    struct canvas_clip saved;
    canvas_get_clip(c, &saved);
    uint32_t fg = disabled ? theme->control_disabled_fg : theme->control_fg;
    int font_h = (ui_font)->line_height;
    int baseline = y + (h - font_h) / 2 + (ui_font)->ascent;
    if (baseline < y + (ui_font)->ascent) {
        baseline = y + (ui_font)->ascent;
    }

    if (ctrl->kind == FC_SUBMIT || ctrl->kind == FC_RESET ||
        ctrl->kind == FC_BUTTON || ctrl->kind == FC_IMAGE) {
        canvas_fill_rect(c, x, y, w, h,
                         disabled ? theme->control_disabled_bg : theme->button_bg);
        canvas_rect(c, x, y, w, h, editing ? theme->accent : theme->button_border);
        int clip_w = w - 4 > 0 ? w - 4 : 1;
        int clip_h = h - 2 > 0 ? h - 2 : 1;
        canvas_intersect_clip(c, x + 2, y + 1, clip_w, clip_h);
        const char *label = form_control_label(ctrl);
        int tw = font_text_width(ui_font, label, -1);
        int tx = x + (w - tw) / 2;
        if (tx < x + 3) {
            tx = x + 3;
        }
        font_draw_text(c, ui_font, tx, baseline, label, -1, fg);
        canvas_restore_clip(c, &saved);
        return;
    }

    canvas_fill_rect(c, x, y, w, h,
                     disabled ? theme->control_disabled_bg : theme->control_bg);
    canvas_rect(c, x, y, w, h, border);
    int field_clip_w = w - 4 > 0 ? w - 4 : 1;
    int field_clip_h = h - 2 > 0 ? h - 2 : 1;
    canvas_intersect_clip(c, x + 2, y + 1, field_clip_w, field_clip_h);
    if (ctrl->kind == FC_TEXTAREA) {
        const char *p = ctrl->value != NULL ? ctrl->value : "";
        int ty = y + 2;
        while (*p != '\0' && ty < y + h - 2) {
            const char *e = strchr(p, '\n');
            int len = e != NULL ? (int)(e - p) : (int)strlen(p);
            font_draw_text(c, ui_font, x + 4, ty + (ui_font)->ascent, p,
                           len, fg);
            ty += (ui_font)->line_height;
            if (e == NULL) {
                break;
            }
            p = e + 1;
        }
    } else if (ctrl->kind == FC_SELECT) {
        const char *text = form_control_selected_text(ctrl);
        font_draw_text(c, ui_font, x + 4, baseline, text, -1, fg);
        font_draw_text(c, ui_font, x + w - 11, baseline, "v", 1,
                       disabled ? theme->control_disabled_fg : theme->muted);
    } else {
        const char *text = ctrl->value != NULL ? ctrl->value : "";
        char mask[512];
        if (ctrl->kind == FC_PASSWORD) {
            size_t n = strlen(text);
            if (n >= sizeof(mask)) {
                n = sizeof(mask) - 1;
            }
            memset(mask, '*', n);
            mask[n] = '\0';
            text = mask;
        }
        if (text[0] != '\0') {
            font_draw_text(c, ui_font, x + 4, baseline, text, -1, fg);
        }
    }
    canvas_restore_clip(c, &saved);
}

static void draw_content(struct browser *b, struct canvas *c)
{
    const struct ui_theme *theme = ui_theme_at(b->theme_index);
    int vx = b->viewport_x;
    int vy = b->viewport_y;
    int vw = b->viewport_w;
    int vh = b->viewport_h;

    struct canvas_clip saved;
    canvas_get_clip(c, &saved);
    canvas_intersect_clip(c, vx, vy, vw, vh);
    if (c->clip_w <= 0 || c->clip_h <= 0) {
        canvas_restore_clip(c, &saved);
        return;
    }
    int cx0 = c->clip_x;
    int cy0 = c->clip_y;
    int cx1 = cx0 + c->clip_w;
    int cy1 = cy0 + c->clip_h;

    uint32_t page_bg = theme->page_bg;
    if (!theme->override_page_colors && b->doc != NULL &&
        (b->doc->bg_color & DOC_COLOR_SET)) {
        page_bg = DOC_COLOR_RGB(b->doc->bg_color);
    }
    canvas_fill_rect(c, vx, vy, vw, vh, page_bg);

    for (int i = 0; i < b->layout.nops; i++) {
        const struct draw_op *op = &b->layout.ops[i];
        int y = vy + op->y - b->scroll_y;

        if (op->type == OP_TEXT) {
            int top = op->font != NULL ? y - op->font->ascent - 2 : y - 26;
            int bottom = op->font != NULL ? y + op->font->descent + 2 : y + 2;
            if (op->x + op->w + 2 <= cx0 || op->x - 2 >= cx1 ||
                bottom <= cy0 || top >= cy1) {
                continue;
            }
            if (op->text != NULL && op->font != NULL) {
                font_draw_text(c, op->font, op->x, y, op->text, op->len, op->color);
            }
        } else if (op->type == OP_RECT) {
            if (op->x + op->w <= cx0 || op->x >= cx1 || y + op->h <= cy0 || y >= cy1) {
                continue;
            }
            canvas_fill_rect(c, op->x, y, op->w, op->h, op->color);
        } else if (op->type == OP_HLINE) {
            if (y < cy0 || y >= cy1 || op->x + op->w <= cx0 || op->x >= cx1) {
                continue;
            }
            canvas_fill_rect(c, op->x, y, op->w, 1, op->color);
        } else if (op->type == OP_IMAGE) {
            if (op->x + op->w <= cx0 || op->x >= cx1 || y + op->h <= cy0 || y >= cy1 ||
                op->image == NULL) {
                continue;
            }
            if (op->image->pixels != NULL && op->image->src_width > 0 &&
                op->image->src_height > 0) {
                canvas_blit_image(c, op->image->pixels, op->image->src_width,
                                  op->image->src_height, op->x, y, op->w, op->h);
                if (op->image->border) {
                    canvas_rect(c, op->x, y, op->w, op->h, theme->text);
                }
            } else {
                draw_image_placeholder(c, theme, op, y);
            }
        } else if (op->type == OP_CONTROL) {
            if (op->x + op->w <= cx0 || op->x >= cx1 || y + op->h <= cy0 || y >= cy1) {
                continue;
            }
            draw_form_control(b, c, op, y);
        }
    }

    if (b->hover_op >= 0 && b->hover_op < b->layout.nops) {
        const struct draw_op *op = &b->layout.ops[b->hover_op];
        if (op->type == OP_TEXT && op->href != NULL && op->font != NULL) {
            int top = vy + op->y - b->scroll_y - op->font->ascent - 1;
            int h = op->font->line_height + 2;
            if (top + h >= vy && top <= vy + vh) {
                canvas_rect(c, op->x - 1, top, op->w + 2, h, theme->accent);
            }
        } else if (op->type == OP_IMAGE && op->href != NULL) {
            int top = vy + op->y - b->scroll_y - 1;
            int h = op->h + 2;
            if (top + h >= vy && top <= vy + vh) {
                canvas_rect(c, op->x - 1, top, op->w + 2, h, theme->accent);
            }
        }
    }
    if (!b->editing && b->hover_control_op >= 0 &&
        b->hover_control_op < b->layout.nops) {
        const struct draw_op *op = &b->layout.ops[b->hover_control_op];
        if (op->type == OP_CONTROL) {
            int top = vy + op->y - b->scroll_y - 1;
            int h = op->h + 2;
            if (top + h >= vy && top <= vy + vh) {
                canvas_rect(c, op->x - 1, top, op->w + 2, h, theme->accent);
            }
        }
    }

    canvas_restore_clip(c, &saved);
}

static void draw_scrollbar(struct browser *b, struct canvas *c)
{
    const struct ui_theme *theme = ui_theme_at(b->theme_index);
    if (b->max_scroll <= 0 || b->layout.height <= 0) {
        return;
    }
    int track_x = b->screen_w - 5;
    int track_y = b->viewport_y + 2;
    int track_w = 3;
    int track_h = b->viewport_h - 4;
    if (!clip_intersects(c, track_x, track_y, track_w, track_h)) {
        return;
    }
    canvas_fill_rect(c, track_x, track_y, track_w, track_h, theme->scroll_track);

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
    canvas_fill_rect(c, track_x, thumb_y, track_w, thumb_h, theme->scroll_thumb);
}

static void draw_status_bar(struct browser *b, struct canvas *c)
{
    const struct ui_theme *theme = ui_theme_at(b->theme_index);
    int w = b->screen_w;
    int h = b->screen_h;
    int y0 = h - STATUS_H;
    if (!clip_intersects(c, 0, y0, w, STATUS_H)) {
        return;
    }
    struct canvas_clip saved;
    canvas_get_clip(c, &saved);
    canvas_fill_rect(c, 0, y0, w, STATUS_H, theme->chrome_bg);
    canvas_fill_rect(c, 0, y0, w, 1, theme->chrome_bg2);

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
    font_draw_text(c, &font_small, right_x, baseline, right, -1, theme->chrome_accent);

    const char *left;
    uint32_t color;
    char control_status[160];
    if (b->status[0] != '\0') {
        left = b->status;
        color = theme->chrome_accent;
    } else if (b->editing) {
        left = b->edit_control != NULL
                   ? "A type  B del  Y space  START done  SELECT shift  L2/R2 sym  X cancel"
                   : "A type  B del  Y space  START go  SELECT shift  L2/R2 sym  X cancel";
        color = theme->chrome_dim;
    } else if (b->hover_href != NULL) {
        left = b->hover_href;
        color = theme->chrome_accent;
    } else if (b->hover_control_op >= 0 &&
               b->hover_control_op < b->layout.nops &&
               b->layout.ops[b->hover_control_op].type == OP_CONTROL &&
               b->layout.ops[b->hover_control_op].control != NULL) {
        const struct form_control *ctrl =
            b->layout.ops[b->hover_control_op].control;
        const char *name = (ctrl->name != NULL && ctrl->name[0] != '\0')
                               ? ctrl->name
                               : form_control_label(ctrl);
        if (name[0] == '\0') {
            name = "field";
        }
        if (ctrl->disabled) {
            snprintf(control_status, sizeof(control_status), "%s (disabled)", name);
        } else {
            switch (ctrl->kind) {
            case FC_TEXT:
            case FC_PASSWORD:
            case FC_TEXTAREA:
                snprintf(control_status, sizeof(control_status),
                         "Text field: %s - A to edit", name);
                break;
            case FC_CHECKBOX:
                snprintf(control_status, sizeof(control_status),
                         "Checkbox: %s - A to toggle", name);
                break;
            case FC_RADIO:
                snprintf(control_status, sizeof(control_status),
                         "Radio: %s - A to select", name);
                break;
            case FC_SELECT:
                snprintf(control_status, sizeof(control_status),
                         "Menu: %s - A to change", name);
                break;
            case FC_SUBMIT:
            case FC_IMAGE:
                snprintf(control_status, sizeof(control_status),
                         "Button: %s - A to submit", name);
                break;
            case FC_RESET:
                snprintf(control_status, sizeof(control_status),
                         "Reset: %s - A to reset", name);
                break;
            default:
                snprintf(control_status, sizeof(control_status), "Control: %s", name);
                break;
            }
        }
        left = control_status;
        color = theme->chrome_accent;
    } else {
        left = "D-pad move  A open  SEL+A bookmark  Y address  MENU home  SEL+MENU quit";
        color = theme->chrome_dim;
    }
    canvas_intersect_clip(c, 6, y0 + 1, right_x - 12, STATUS_H - 1);
    font_draw_text(c, &font_small, 6, baseline, left, -1, color);
    canvas_restore_clip(c, &saved);
}

static void draw_osk(struct browser *b, struct canvas *c)
{
    const struct ui_theme *theme = ui_theme_at(b->theme_index);
    int w = b->screen_w;
    int y0 = b->screen_h - STATUS_H - OSK_PANEL_H;
    if (!clip_intersects(c, 0, y0, w, OSK_PANEL_H)) {
        return;
    }
    canvas_fill_rect(c, 0, y0, w, OSK_PANEL_H, theme->osk_bg);
    canvas_fill_rect(c, 0, y0, w, 1, theme->field_border);

    const int key_w = OSK_KEY_W;
    const int key_h = OSK_KEY_H;
    const int gap_x = OSK_GAP_X;
    const int gap_y = OSK_GAP_Y;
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
            if (!clip_intersects(c, x, y, key_w, key_h)) {
                continue;
            }
            uint32_t bg = selected ? theme->chrome_accent : theme->osk_key_bg;
            uint32_t border = selected ? theme->chrome_accent : theme->osk_key_border;
            uint32_t fg = selected ? theme->osk_selected_fg : theme->osk_key_fg;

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
                                 theme->chrome_accent);
            }
        }
    }
}

static bool shift_viewport_pixels(struct browser *b, struct canvas *c, int delta)
{
    int vx = b->viewport_x;
    int vy = b->viewport_y;
    int vw = b->viewport_w;
    int vh = b->viewport_h;
    if (c == NULL || c->pixels == NULL || vx < 0 || vy < 0 || vw <= 0 || vh <= 0 ||
        vx + vw > c->width || vy + vh > c->height) {
        return false;
    }
    if (delta > 0) {
        int rows = vh - delta;
        if (rows <= 0) {
            return false;
        }
        for (int i = 0; i < rows; i++) {
            uint32_t *dst = c->pixels + (size_t)(vy + i) * (size_t)c->width + (size_t)vx;
            const uint32_t *src =
                c->pixels + (size_t)(vy + i + delta) * (size_t)c->width + (size_t)vx;
            memmove(dst, src, (size_t)vw * sizeof(uint32_t));
        }
    } else if (delta < 0) {
        int d = -delta;
        int rows = vh - d;
        if (rows <= 0) {
            return false;
        }
        for (int i = rows - 1; i >= 0; i--) {
            uint32_t *dst =
                c->pixels + (size_t)(vy + d + i) * (size_t)c->width + (size_t)vx;
            const uint32_t *src = c->pixels + (size_t)(vy + i) * (size_t)c->width + (size_t)vx;
            memmove(dst, src, (size_t)vw * sizeof(uint32_t));
        }
    } else {
        return false;
    }
    return true;
}

static void draw_browser_layers(struct browser *b, struct canvas *c)
{
    draw_top_bar(b, c);
    draw_content(b, c);
    draw_scrollbar(b, c);

    if (pointer_is_visible(b) &&
        clip_intersects(c, b->viewport_x + b->pointer_x, b->viewport_y + b->pointer_y, 11,
                        16)) {
        ui_pointer_draw(c, b->viewport_x + b->pointer_x, b->viewport_y + b->pointer_y);
    }
    if (b->editing) {
        draw_osk(b, c);
    }

    draw_status_bar(b, c);
}

int browser_render_damage(struct browser *b, struct canvas *c,
                          struct browser_rect *out, int out_max)
{
    if (b == NULL || c == NULL) {
        return 0;
    }
    bool shifted = false;
    if (b->scroll_shift_pending) {
        b->scroll_shift_pending = false;
        int delta = b->scroll_y - b->rendered_scroll_y;
        bool can_shift = b->rendered_valid && !b->editing && delta != 0 &&
                         delta > -b->viewport_h && delta < b->viewport_h &&
                         c->width == b->screen_w && c->height == b->screen_h &&
                         shift_viewport_pixels(b, c, delta);
        if (can_shift) {
            shifted = true;
            if (b->drawn_pointer_visible) {
                damage_viewport_rect(b, b->viewport_x + b->drawn_pointer_x,
                                     b->viewport_y + b->drawn_pointer_y - delta, 11, 16);
            }
            if (pointer_is_visible(b)) {
                damage_viewport_rect(b, b->viewport_x + b->pointer_x,
                                     b->viewport_y + b->pointer_y, 11, 16);
            }
            damage_viewport_rect(b, b->screen_w - 6, b->viewport_y, 6, b->viewport_h);
            if (delta > 0) {
                damage_add(b, b->viewport_x, b->viewport_y + b->viewport_h - delta,
                           b->viewport_w, delta);
            } else {
                damage_add(b, b->viewport_x, b->viewport_y, b->viewport_w, -delta);
            }
        } else if (delta != 0) {
            damage_viewport(b);
        }
    }
    int count = b->ndamage;
    if (count <= 0) {
        b->dirty = false;
        b->rendered_scroll_y = b->scroll_y;
        b->rendered_valid = true;
        return 0;
    }
    struct browser_rect rects[BROWSER_DAMAGE_MAX];
    for (int i = 0; i < count; i++) {
        rects[i] = b->damage[i];
    }
    b->ndamage = 0;
    b->dirty = false;
    for (int i = 0; i < count; i++) {
        const struct browser_rect *r = &rects[i];
        if (r->w <= 0 || r->h <= 0) {
            continue;
        }
        canvas_set_clip(c, r->x, r->y, r->w, r->h);
        draw_browser_layers(b, c);
        if (!shifted && out != NULL && i < out_max) {
            out[i] = *r;
        }
    }
    canvas_reset_clip(c);
    b->drawn_pointer_visible = pointer_is_visible(b);
    b->drawn_pointer_x = b->pointer_x;
    b->drawn_pointer_y = b->pointer_y;
    b->rendered_scroll_y = b->scroll_y;
    b->rendered_valid = true;
    if (shifted) {
        if (out != NULL && out_max > 0) {
            out[0].x = 0;
            out[0].y = 0;
            out[0].w = b->screen_w;
            out[0].h = b->screen_h;
        }
        return 1;
    }
    return count;
}

void browser_render(struct browser *b, struct canvas *c)
{
    (void)browser_render_damage(b, c, NULL, 0);
}

void browser_invalidate_all(struct browser *b)
{
    if (b == NULL) {
        return;
    }
    damage_all(b);
}
