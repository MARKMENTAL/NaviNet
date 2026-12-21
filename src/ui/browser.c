#include "platform/dmfm.h"
#include "ui/browser.h"

#include "form/form.h"
#include "html/js_compat.h"
#include "image/image.h"
#include "net/offline_pages.h"
#include "net/url.h"
#include "platform/log.h"
#include "script/crs_runtime.h"
#include "text/font.h"
#include "text/utf8.h"
#include "ui/bookmarks.h"
#include "ui/chrome_logo_data.h"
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
#define OSK_TOP_KEY_W 53
#define OSK_KEY_H 32
#define OSK_GAP_X 2
#define OSK_GAP_Y 4

#define QUICKSCROLL_TAP_MAX 0.30
#define QUICKSCROLL_DOUBLE_GAP 0.35
#define CRS_SOURCE_MAX 65536u
#define INLINE_CLIPBOARD_MAX 65536u
#define INLINE_EDIT_HOLD_SELECT_SEC 2.0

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
    if (b != NULL && b->desktop_mode) {
        return;
    }
    damage_add(b, 0, 0, b->screen_w, CHROME_TOP);
}

static void damage_status_bar(struct browser *b)
{
    if (b != NULL && b->desktop_mode) {
        return;
    }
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
    bool can_shift = b->rendered_valid && !b->editing && !b->find_active &&
                     delta != 0 && delta > -b->viewport_h && delta < b->viewport_h &&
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
    if (b == NULL || b->desktop_mode) {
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
    return b != NULL && !b->desktop_mode && !b->editing && !b->viewer.active &&
           b->pointer_x >= 0 &&
           b->pointer_y >= 0 && b->pointer_x < b->viewport_w &&
           b->pointer_y < b->viewport_h;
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
    int cols = osk_row_cols(row);
    int key_w = row == 0 ? OSK_TOP_KEY_W : OSK_KEY_W;
    int grid_w = cols * key_w + (cols - 1) * OSK_GAP_X;
    int start_x = (b->screen_w - grid_w) / 2;
    int start_y = panel_y + (OSK_PANEL_H - grid_h) / 2;
    *x = start_x + col * (key_w + OSK_GAP_X);
    *y = start_y + row * (OSK_KEY_H + OSK_GAP_Y);
    *w = key_w;
    *h = OSK_KEY_H;
}

static void damage_osk_key(struct browser *b, int row, int col)
{
    if (b == NULL || row < 0 || row >= OSK_ROWS || col < 0 ||
        col >= osk_row_cols(row)) {
        return;
    }
    int x, y, w, h;
    osk_key_bounds(b, row, col, &x, &y, &w, &h);
    damage_add(b, x, y, w, h);
}

static void osk_navigate(struct browser *b, enum navinet_key key)
{
    if (b == NULL) {
        return;
    }
    switch (key) {
    case NK_LEFT: {
        int cols = osk_row_cols(b->osk_row);
        b->osk_col = (b->osk_col + cols - 1) % cols;
        break;
    }
    case NK_RIGHT: {
        int cols = osk_row_cols(b->osk_row);
        b->osk_col = (b->osk_col + 1) % cols;
        break;
    }
    case NK_UP:
        b->osk_row = (b->osk_row + OSK_ROWS - 1) % OSK_ROWS;
        if (b->osk_col >= osk_row_cols(b->osk_row)) {
            b->osk_col = osk_row_cols(b->osk_row) - 1;
        }
        break;
    case NK_DOWN:
        b->osk_row = (b->osk_row + 1) % OSK_ROWS;
        if (b->osk_col >= osk_row_cols(b->osk_row)) {
            b->osk_col = osk_row_cols(b->osk_row) - 1;
        }
        break;
    default:
        break;
    }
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

void browser_clear_pending_playground_source(struct browser *b)
{
    if (b == NULL) {
        return;
    }
    DMFM_FREE(b->pending_playground_source);
    b->pending_playground_source = NULL;
}

const char *browser_pending_playground_source(const struct browser *b)
{
    return b != NULL ? b->pending_playground_source : NULL;
}

static int set_pending_playground_source(struct browser *b, const char *source)
{
    if (b == NULL) {
        return -1;
    }
    const char *src = source != NULL ? source : "";
    size_t len = strlen(src);
    char *copy = dmfm_malloc(len + 1);
    if (copy == NULL) {
        return -1;
    }
    dmfm_memcpy(copy, src, len + 1);
    DMFM_FREE(b->pending_playground_source);
    b->pending_playground_source = copy;
    return 0;
}

static void clear_pending_request(struct browser *b)
{
    if (b == NULL) {
        return;
    }
    b->pending_url[0] = '\0';
    b->has_pending = false;
    b->pending_method = BROWSER_METHOD_GET;
    b->pending_manual_download = false;
    b->pending_body[0] = '\0';
    b->pending_body_len = 0;
}

static void request_navigation(struct browser *b, const char *url,
                               enum browser_nav_mode mode)
{
    browser_clear_pending_playground_source(b);
    snprintf(b->pending_url, sizeof(b->pending_url), "%s", url != NULL ? url : "");
    b->has_pending = b->pending_url[0] != '\0';
    b->pending_method = BROWSER_METHOD_GET;
    b->pending_manual_download = false;
    b->pending_body[0] = '\0';
    b->pending_body_len = 0;
    b->nav_mode = mode;
}

static bool request_post_navigation(struct browser *b, const char *url,
                                    const char *body, enum browser_nav_mode mode)
{
    if (b == NULL || url == NULL || url[0] == '\0') {
        return false;
    }
    const char *data = body != NULL ? body : "";
    size_t len = strlen(data);
    if (len >= sizeof(b->pending_body)) {
        return false;
    }
    browser_clear_pending_playground_source(b);
    snprintf(b->pending_url, sizeof(b->pending_url), "%s", url);
    b->has_pending = b->pending_url[0] != '\0';
    b->pending_method = BROWSER_METHOD_POST;
    b->pending_manual_download = false;
    if (len > 0) {
        dmfm_memcpy(b->pending_body, data, len);
    }
    b->pending_body[len] = '\0';
    b->pending_body_len = len;
    b->nav_mode = mode;
    return b->has_pending;
}

static bool request_manual_download(struct browser *b, const char *url)
{
    if (b == NULL || url == NULL || url[0] == '\0' ||
        strlen(url) >= sizeof(b->pending_url)) {
        return false;
    }
    browser_clear_pending_playground_source(b);
    snprintf(b->pending_url, sizeof(b->pending_url), "%s", url);
    b->has_pending = true;
    b->pending_method = BROWSER_METHOD_GET;
    b->pending_manual_download = true;
    b->pending_body[0] = '\0';
    b->pending_body_len = 0;
    b->nav_mode = NAV_NORMAL;
    return true;
}

static const struct image *image_under_pointer(struct browser *b)
{
    if (b == NULL || b->layout.nops <= 0) {
        return NULL;
    }
    int px = b->viewport_x + b->pointer_x;
    int py = b->pointer_y + b->scroll_y;
    for (int i = b->layout.nops - 1; i >= 0; i--) {
        const struct draw_op *op = &b->layout.ops[i];
        if (op->type != OP_IMAGE || op->image == NULL) {
            continue;
        }
        if (px >= op->x && px < op->x + op->w && py >= op->y && py < op->y + op->h) {
            return op->image;
        }
    }
    return NULL;
}

static const char *image_url_under_pointer(struct browser *b)
{
    const struct image *img = image_under_pointer(b);
    if (img != NULL && img->url != NULL && img->url[0] != '\0') {
        return img->url;
    }
    return NULL;
}

static void browser_relayout(struct browser *b);
static void desktop_selection_reset(struct browser *b);
static void inline_edit_reset_state(struct browser *b);
static void inline_edit_tick(struct browser *b, double now);
static void inline_edit_scroll_into_view(struct browser *b);
static void inline_edit_damage(struct browser *b);
static void clipboard_copy(struct browser *b, const char *text, size_t len);
static void clipboard_free(struct browser *b);
static bool browser_dispatch_event_id(struct browser *b, const char *event_name,
                                      uint32_t element_id);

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
            dmfm_memcpy(out, p + klen + 1, vlen);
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
    if (form->action != NULL && strcmp(form->action, "navinet://playground") == 0) {
        const char *source = "";
        const struct form_control *first_textarea = NULL;
        bool found_code = false;
        for (int i = 0; i < form->ncontrols; i++) {
            const struct form_control *control = form->controls[i];
            if (control == NULL || control->disabled ||
                control->kind != FC_TEXTAREA) {
                continue;
            }
            if (first_textarea == NULL) {
                first_textarea = control;
            }
            if (control->name != NULL && strcmp(control->name, "code") == 0) {
                source = control->value != NULL ? control->value : "";
                found_code = true;
                break;
            }
        }
        if (!found_code && first_textarea != NULL) {
            source = first_textarea->value != NULL ? first_textarea->value : "";
        }
        if (strlen(source) > CRS_SOURCE_MAX) {
            set_status(b, now, "Script exceeds 64 KB limit");
            return;
        }
        request_navigation(b, "navinet://playground?run=1", NAV_NORMAL);
        if (set_pending_playground_source(b, source) != 0) {
            clear_pending_request(b);
            set_status(b, now, "Out of memory");
            return;
        }
        set_status(b, now, "Running CRustScript...");
        return;
    }
    if (form->element_id != 0 && b->script_runtime != NULL &&
        crs_runtime_has_event(b->script_runtime, "submit", form->element_id)) {
        browser_dispatch_event_id(b, "submit", form->element_id);
    }
    const char *method = (form->method != NULL && form->method[0] != '\0')
                             ? form->method
                             : "get";
    bool is_post;
    if (strcasecmp(method, "post") == 0) {
        is_post = true;
    } else if (strcasecmp(method, "get") == 0) {
        is_post = false;
    } else {
        set_status(b, now, "Unsupported form method: %s", method);
        b->status_until = now + 3.0;
        return;
    }
    char data[BROWSER_FORM_BODY_MAX];
    if (form_build_query(form, submit, data, sizeof(data)) != 0) {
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
    bool offline_action = offline_url_is_pages(&u);
    if (!url_is_http(&u) && !offline_action) {
        set_status(b, now, "Unsupported form action");
        b->status_until = now + 3.0;
        return;
    }
    if (offline_action && is_post) {
        set_status(b, now, "Offline pages do not support POST");
        b->status_until = now + 3.0;
        return;
    }
    u.fragment[0] = '\0';
    if (!is_post) {
        char *existing = strchr(u.path, '?');
        if (existing != NULL) {
            *existing = '\0';
        }
        if (data[0] != '\0') {
            size_t plen = strlen(u.path);
            size_t qlen = strlen(data);
            if (plen + 1 + qlen >= sizeof(u.path)) {
                set_status(b, now, "Form URL is too long");
                b->status_until = now + 3.0;
                return;
            }
            u.path[plen] = '?';
            dmfm_memcpy(u.path + plen + 1, data, qlen + 1);
        }
    }
    char target[BROWSER_URL_MAX];
    if (url_to_string(&u, target, sizeof(target)) != 0) {
        set_status(b, now, "Form URL is too long");
        b->status_until = now + 3.0;
        return;
    }
    if (is_post) {
        if (!request_post_navigation(b, target, data, NAV_NORMAL)) {
            set_status(b, now, "Form data is too long");
            b->status_until = now + 3.0;
            return;
        }
    } else {
        request_navigation(b, target, NAV_NORMAL);
    }
    set_status(b, now, "Submitting...");
}

static void history_replace(struct browser *b, int index, const char *url)
{
    if (index < 0 || index >= b->history_count || url == NULL) {
        return;
    }
    char *copy = dmfm_strdup(url);
    if (copy == NULL) {
        return;
    }
    DMFM_FREE(b->history[index]);
    b->history[index] = copy;
}

static void history_push(struct browser *b, const char *url)
{
    if (url == NULL || url[0] == '\0') {
        return;
    }
    if (b->history_count >= BROWSER_HISTORY_MAX) {
        DMFM_FREE(b->history[0]);
        dmfm_memmove(&b->history[0], &b->history[1],
                sizeof(b->history[0]) * (BROWSER_HISTORY_MAX - 1));
        b->history_count--;
        if (b->history_index > 0) {
            b->history_index--;
        }
    }
    char *copy = dmfm_strdup(url);
    if (copy == NULL) {
        return;
    }
    b->history[b->history_count++] = copy;
    b->history_index = b->history_count - 1;
}

static void history_truncate_after(struct browser *b, int index)
{
    for (int i = index + 1; i < b->history_count; i++) {
        DMFM_FREE(b->history[i]);
        b->history[i] = NULL;
    }
    if (b->history_count > index + 1) {
        b->history_count = index + 1;
    }
}

static void history_clear(struct browser *b)
{
    for (int i = 0; i < b->history_count; i++) {
        DMFM_FREE(b->history[i]);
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

static void browser_sync_viewport_for_osk(struct browser *b)
{
    if (b == NULL || b->desktop_mode) {
        return;
    }
    int h = b->screen_h - CHROME_TOP - STATUS_H;
    if (b->editing) {
        h -= OSK_PANEL_H;
    }
    if (h < 1) {
        h = 1;
    }
    if (h == b->viewport_h) {
        return;
    }
    b->viewport_h = h;
    b->max_scroll = b->layout.height - b->viewport_h;
    if (b->max_scroll < 0) {
        b->max_scroll = 0;
    }
    clamp_scroll(b);
    damage_viewport(b);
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

static void viewer_clear(struct browser *b)
{
    if (b == NULL) {
        return;
    }
    dmfm_memset(&b->viewer, 0, sizeof(b->viewer));
}

static int viewer_scaled_dim(int src, int percent)
{
    if (src <= 0) {
        return 1;
    }
    long long v = ((long long)src * percent + 50) / 100;
    if (v < 1) {
        v = 1;
    }
    return (int)v;
}

static int viewer_fit_percent(const struct browser *b)
{
    if (b == NULL || b->viewer.image == NULL || b->viewport_w <= 0 ||
        b->viewport_h <= 0) {
        return 100;
    }
    const struct image *img = b->viewer.image;
    if (img->src_width <= 0 || img->src_height <= 0) {
        return 100;
    }
    long long pw = ((long long)b->viewport_w * 100) / img->src_width;
    long long ph = ((long long)b->viewport_h * 100) / img->src_height;
    int percent = (int)(pw < ph ? pw : ph);
    if (percent > 100) {
        percent = 100;
    }
    if (percent < 1) {
        percent = 1;
    }
    return percent;
}

static int viewer_percent(const struct browser *b)
{
    if (b->viewer.fit) {
        return viewer_fit_percent(b);
    }
    return b->viewer.zoom_percent;
}

static void viewer_dimensions(const struct browser *b, int *dw, int *dh)
{
    const struct image *img = b->viewer.image;
    int percent = viewer_percent(b);
    *dw = img != NULL ? viewer_scaled_dim(img->src_width, percent) : 1;
    *dh = img != NULL ? viewer_scaled_dim(img->src_height, percent) : 1;
}

static void viewer_clamp_pan(struct browser *b)
{
    int dw = 1;
    int dh = 1;
    viewer_dimensions(b, &dw, &dh);
    int vw = b->viewport_w;
    int vh = b->viewport_h;
    if (dw <= vw) {
        b->viewer.pan_x = (vw - dw) / 2;
    } else {
        if (b->viewer.pan_x > 0) {
            b->viewer.pan_x = 0;
        }
        if (b->viewer.pan_x < vw - dw) {
            b->viewer.pan_x = vw - dw;
        }
    }
    if (dh <= vh) {
        b->viewer.pan_y = (vh - dh) / 2;
    } else {
        if (b->viewer.pan_y > 0) {
            b->viewer.pan_y = 0;
        }
        if (b->viewer.pan_y < vh - dh) {
            b->viewer.pan_y = vh - dh;
        }
    }
}

static void viewer_zoom_to(struct browser *b, bool fit, int percent)
{
    if (b == NULL || !b->viewer.active || b->viewer.image == NULL) {
        return;
    }
    const struct image *img = b->viewer.image;
    if (img->src_width <= 0 || img->src_height <= 0) {
        return;
    }
    int old_w = 1;
    int old_h = 1;
    viewer_dimensions(b, &old_w, &old_h);
    long long fx = ((long long)(b->viewport_w / 2 - b->viewer.pan_x) *
                    img->src_width) / old_w;
    long long fy = ((long long)(b->viewport_h / 2 - b->viewer.pan_y) *
                    img->src_height) / old_h;
    if (fx < 0) {
        fx = 0;
    } else if (fx >= img->src_width) {
        fx = img->src_width - 1;
    }
    if (fy < 0) {
        fy = 0;
    } else if (fy >= img->src_height) {
        fy = img->src_height - 1;
    }
    b->viewer.fit_percent = viewer_fit_percent(b);
    if (fit) {
        b->viewer.fit = true;
        b->viewer.zoom_percent = b->viewer.fit_percent;
    } else {
        if (percent < 10) {
            percent = 10;
        }
        if (percent > 800) {
            percent = 800;
        }
        b->viewer.fit = false;
        b->viewer.zoom_percent = percent;
    }
    int new_w = 1;
    int new_h = 1;
    viewer_dimensions(b, &new_w, &new_h);
    b->viewer.pan_x = b->viewport_w / 2 -
                      (int)((fx * new_w) / img->src_width);
    b->viewer.pan_y = b->viewport_h / 2 -
                      (int)((fy * new_h) / img->src_height);
    viewer_clamp_pan(b);
    damage_viewport(b);
    damage_status_bar(b);
}

static void viewer_zoom_step(struct browser *b, int direction)
{
    if (b == NULL || !b->viewer.active) {
        return;
    }
    static const int steps[] = { 10, 25, 50, 75, 100, 125, 150,
                                 200, 300, 400, 600, 800 };
    int current = viewer_percent(b);
    int target = direction > 0 ? steps[0] : steps[(int)(sizeof(steps) / sizeof(steps[0])) - 1];
    if (direction > 0) {
        target = 800;
        for (size_t i = 0; i < sizeof(steps) / sizeof(steps[0]); i++) {
            if (steps[i] > current) {
                target = steps[i];
                break;
            }
        }
    } else {
        target = 10;
        for (int i = (int)(sizeof(steps) / sizeof(steps[0])) - 1; i >= 0; i--) {
            if (steps[i] < current) {
                target = steps[i];
                break;
            }
        }
    }
    viewer_zoom_to(b, false, target);
}

static void viewer_toggle_fit(struct browser *b)
{
    if (b == NULL || !b->viewer.active) {
        return;
    }
    if (b->viewer.fit) {
        viewer_zoom_to(b, false, 100);
    } else {
        viewer_zoom_to(b, true, viewer_fit_percent(b));
    }
}

static void viewer_open_image(struct browser *b, const struct image *img,
                              bool overlay)
{
    if (b == NULL || img == NULL || img->pixels == NULL || img->src_width <= 0 ||
        img->src_height <= 0) {
        return;
    }
    dmfm_memset(&b->viewer, 0, sizeof(b->viewer));
    b->viewer.active = true;
    b->viewer.overlay = overlay;
    b->viewer.image = img;
    b->viewer.fit_percent = viewer_fit_percent(b);
    if (img->src_width <= b->viewport_w && img->src_height <= b->viewport_h) {
        b->viewer.fit = false;
        b->viewer.zoom_percent = 100;
    } else {
        b->viewer.fit = true;
        b->viewer.zoom_percent = b->viewer.fit_percent;
    }
    viewer_clamp_pan(b);
    clear_held(b);
    b->status[0] = '\0';
    b->status_until = 0.0;
    damage_all(b);
}

static void viewer_close_overlay(struct browser *b)
{
    if (b == NULL || !b->viewer.overlay) {
        return;
    }
    viewer_clear(b);
    clear_held(b);
    b->status[0] = '\0';
    b->status_until = 0.0;
    browser_update_hover(b);
    damage_all(b);
}

static void viewer_sync_document(struct browser *b)
{
    viewer_clear(b);
    if (b == NULL || b->doc == NULL || b->doc->viewer_image == NULL) {
        return;
    }
    struct image *img = b->doc->viewer_image;
    if (img->loaded && img->pixels != NULL && img->src_width > 0 &&
        img->src_height > 0) {
        viewer_open_image(b, img, false);
    }
}

static bool viewer_pan_by(struct browser *b, int dx, int dy)
{
    if (b == NULL || !b->viewer.active) {
        return false;
    }
    int old_x = b->viewer.pan_x;
    int old_y = b->viewer.pan_y;
    b->viewer.pan_x += dx;
    b->viewer.pan_y += dy;
    viewer_clamp_pan(b);
    return b->viewer.pan_x != old_x || b->viewer.pan_y != old_y;
}

static void viewer_tick(struct browser *b, double now, double dt)
{
    int dx = 0;
    int dy = 0;
    if (b->held_left) {
        int speed = 70 + (int)((now - b->left_since) * 500.0);
        if (speed > 460) {
            speed = 460;
        }
        dx += (int)(speed * dt);
        if (dx == 0) {
            dx = 1;
        }
    }
    if (b->held_right) {
        int speed = 70 + (int)((now - b->right_since) * 500.0);
        if (speed > 460) {
            speed = 460;
        }
        dx -= (int)(speed * dt);
        if (dx == 0) {
            dx = -1;
        }
    }
    if (b->held_up) {
        int speed = 70 + (int)((now - b->up_since) * 500.0);
        if (speed > 460) {
            speed = 460;
        }
        dy += (int)(speed * dt);
        if (dy == 0) {
            dy = 1;
        }
    }
    if (b->held_down) {
        int speed = 70 + (int)((now - b->down_since) * 500.0);
        if (speed > 460) {
            speed = 460;
        }
        dy -= (int)(speed * dt);
        if (dy == 0) {
            dy = -1;
        }
    }
    if (b->held_l1) {
        int move = (int)(260.0 * dt);
        dy += move > 0 ? move : 1;
    }
    if (b->held_r1) {
        int move = (int)(260.0 * dt);
        dy -= move > 0 ? move : 1;
    }
    if ((dx != 0 || dy != 0) && viewer_pan_by(b, dx, dy)) {
        damage_viewport(b);
    }
}

static void find_clear_results(struct browser *b)
{
    if (b == NULL) {
        return;
    }
    if (b->find_matches != NULL) {
        for (int i = 0; i < b->nfind_matches; i++) {
            DMFM_FREE(b->find_matches[i].spans);
        }
        DMFM_FREE(b->find_matches);
    }
    b->find_matches = NULL;
    b->nfind_matches = 0;
    b->find_capacity = 0;
    b->find_current = 0;
    b->find_truncated = false;
}

static void find_reset(struct browser *b)
{
    if (b == NULL) {
        return;
    }
    find_clear_results(b);
    b->find_active = false;
    b->find_editing = false;
    b->find_query[0] = '\0';
}

static struct find_match *find_new_match(struct browser *b)
{
    if (b->nfind_matches >= b->find_capacity) {
        int cap = b->find_capacity == 0 ? 16 : b->find_capacity * 2;
        if (cap > BROWSER_FIND_LIMIT) {
            cap = BROWSER_FIND_LIMIT;
        }
        struct find_match *matches =
            dmfm_realloc(b->find_matches, (size_t)cap * sizeof(*matches));
        if (matches == NULL) {
            return NULL;
        }
        b->find_matches = matches;
        b->find_capacity = cap;
    }
    struct find_match *m = &b->find_matches[b->nfind_matches++];
    dmfm_memset(m, 0, sizeof(*m));
    return m;
}

static int find_add_span(struct find_match *m, const struct draw_op *op,
                         int byte_start, int byte_len)
{
    if (m->nspans >= m->capacity) {
        int cap = m->capacity == 0 ? 4 : m->capacity * 2;
        struct find_span *spans = dmfm_realloc(m->spans, (size_t)cap * sizeof(*spans));
        if (spans == NULL) {
            return -1;
        }
        m->spans = spans;
        m->capacity = cap;
    }
    struct find_span *sp = &m->spans[m->nspans++];
    dmfm_memset(sp, 0, sizeof(*sp));
    sp->op = op;
    sp->byte_start = byte_start;
    sp->byte_len = byte_len;
    int prefix_w = font_text_width(op->font, op->text, byte_start);
    int span_w = font_text_width(op->font, op->text + byte_start, byte_len);
    if (span_w < 1) {
        span_w = 1;
    }
    sp->rect.x = op->x + prefix_w;
    sp->rect.y = op->y - op->font->ascent - 1;
    sp->rect.w = span_w;
    sp->rect.h = op->font->line_height + 2;
    return 0;
}

static bool find_match_bounds(const struct find_match *m, int *x, int *y, int *w, int *h)
{
    if (m == NULL || m->nspans <= 0) {
        return false;
    }
    int min_x = m->spans[0].rect.x;
    int min_y = m->spans[0].rect.y;
    int max_x = min_x + m->spans[0].rect.w;
    int max_y = min_y + m->spans[0].rect.h;
    for (int i = 1; i < m->nspans; i++) {
        const struct browser_rect *r = &m->spans[i].rect;
        if (r->x < min_x) {
            min_x = r->x;
        }
        if (r->y < min_y) {
            min_y = r->y;
        }
        if (r->x + r->w > max_x) {
            max_x = r->x + r->w;
        }
        if (r->y + r->h > max_y) {
            max_y = r->y + r->h;
        }
    }
    if (x != NULL) {
        *x = min_x;
    }
    if (y != NULL) {
        *y = min_y;
    }
    if (w != NULL) {
        *w = max_x - min_x;
    }
    if (h != NULL) {
        *h = max_y - min_y;
    }
    return true;
}

static void damage_match_spans(struct browser *b, int index)
{
    if (b == NULL || index < 0 || index >= b->nfind_matches) {
        return;
    }
    const struct find_match *m = &b->find_matches[index];
    for (int i = 0; i < m->nspans; i++) {
        const struct browser_rect *r = &m->spans[i].rect;
        int sx = r->x;
        int sy = b->viewport_y + r->y - b->scroll_y;
        damage_viewport_rect(b, sx - 1, sy - 1, r->w + 2, r->h + 2);
    }
}

static void find_box_text(const struct browser *b, char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return;
    }
    if (b == NULL) {
        out[0] = '\0';
        return;
    }
    if (b->find_editing) {
        int limit = BROWSER_FIND_MAX - 1;
        snprintf(out, cap, "Find: %.*s", limit, b->edit_url);
    } else if (b->nfind_matches <= 0) {
        snprintf(out, cap, "Find: %s  No matches", b->find_query);
    } else {
        snprintf(out, cap, "Find: %s  %d/%d%s", b->find_query, b->find_current + 1,
                 b->nfind_matches, b->find_truncated ? "+" : "");
    }
}

static struct browser_rect find_box_bounds(const struct browser *b)
{
    struct browser_rect r = { 0, 0, 0, 0 };
    if (b == NULL || !b->find_active) {
        return r;
    }
    char text[BROWSER_FIND_MAX + 64];
    find_box_text(b, text, sizeof(text));
    int w = font_text_width(&font_small, text, -1) + 24;
    if (w < 160) {
        w = 160;
    }
    if (w > b->screen_w - 16) {
        w = b->screen_w - 16;
    }
    if (w < 0) {
        w = 0;
    }
    int h = 26;
    r.x = b->screen_w - w - 8;
    if (r.x < 0) {
        r.x = 0;
    }
    if (b->find_editing) {
        int osk_y = b->screen_h - STATUS_H - OSK_PANEL_H;
        r.y = osk_y - h - 6;
    } else {
        r.y = b->screen_h - STATUS_H - h - 6;
    }
    if (r.y < b->viewport_y) {
        r.y = b->viewport_y;
    }
    if (r.y < 0) {
        r.y = 0;
    }
    r.w = w;
    r.h = h;
    return r;
}

static void damage_find_box(struct browser *b)
{
    if (b == NULL || b->desktop_mode || !b->find_active) {
        return;
    }
    struct browser_rect r = find_box_bounds(b);
    damage_add(b, r.x, r.y, r.w, r.h);
}

struct find_segment {
    int start;
    int len;
    int op_index;
};

struct find_stream {
    char *text;
    int len;
    int capacity;
    struct find_segment *segs;
    int nsegs;
    int seg_capacity;
};

static int find_stream_reserve(struct find_stream *st, int add)
{
    if (st->len + add + 1 <= st->capacity) {
        return 0;
    }
    int cap = st->capacity == 0 ? 256 : st->capacity;
    while (cap < st->len + add + 1) {
        cap *= 2;
    }
    char *text = dmfm_realloc(st->text, (size_t)cap);
    if (text == NULL) {
        return -1;
    }
    st->text = text;
    st->capacity = cap;
    return 0;
}

static int find_stream_append_space(struct find_stream *st)
{
    if (find_stream_reserve(st, 1) != 0) {
        return -1;
    }
    st->text[st->len++] = ' ';
    st->text[st->len] = '\0';
    return 0;
}

static int find_stream_append_op(struct find_stream *st, const struct draw_op *op,
                                 int len, int op_index)
{
    if (find_stream_reserve(st, len) != 0) {
        return -1;
    }
    if (st->nsegs >= st->seg_capacity) {
        int cap = st->seg_capacity == 0 ? 64 : st->seg_capacity * 2;
        struct find_segment *segs =
            dmfm_realloc(st->segs, (size_t)cap * sizeof(*segs));
        if (segs == NULL) {
            return -1;
        }
        st->segs = segs;
        st->seg_capacity = cap;
    }
    struct find_segment *seg = &st->segs[st->nsegs++];
    seg->start = st->len;
    seg->len = len;
    seg->op_index = op_index;
    for (int i = 0; i < len; i++) {
        unsigned char c = (unsigned char)op->text[i];
        if (c >= 'A' && c <= 'Z') {
            c = (unsigned char)(c - 'A' + 'a');
        }
        st->text[st->len + i] = (char)c;
    }
    st->len += len;
    st->text[st->len] = '\0';
    return 0;
}

static void find_search(struct browser *b)
{
    if (b == NULL) {
        return;
    }
    find_clear_results(b);
    if (b->find_query[0] == '\0') {
        return;
    }

    char query[BROWSER_FIND_MAX];
    size_t qlen_size = strlen(b->find_query);
    if (qlen_size >= sizeof(query)) {
        qlen_size = sizeof(query) - 1;
    }
    for (size_t i = 0; i < qlen_size; i++) {
        unsigned char c = (unsigned char)b->find_query[i];
        if (c >= 'A' && c <= 'Z') {
            c = (unsigned char)(c - 'A' + 'a');
        }
        query[i] = (char)c;
    }
    query[qlen_size] = '\0';
    int qlen = (int)qlen_size;

    struct find_stream st;
    dmfm_memset(&st, 0, sizeof(st));
    bool failed = false;
    bool have_prev = false;
    int prev_y = 0;
    int prev_x_end = 0;
    for (int i = 0; i < b->layout.nops; i++) {
        const struct draw_op *op = &b->layout.ops[i];
        if (op->type != OP_TEXT || op->text == NULL || op->font == NULL) {
            continue;
        }
        int len = op->len;
        if (len < 0) {
            len = (int)strlen(op->text);
        }
        if (len <= 0) {
            continue;
        }
        if (have_prev) {
            bool new_group = op->y != prev_y || op->x != prev_x_end;
            if (new_group) {
                bool prev_space = st.len > 0 && st.text[st.len - 1] == ' ';
                bool next_space = op->text[0] == ' ';
                if (!prev_space && !next_space &&
                    find_stream_append_space(&st) != 0) {
                    failed = true;
                    break;
                }
            }
        }
        if (find_stream_append_op(&st, op, len, i) != 0) {
            failed = true;
            break;
        }
        prev_y = op->y;
        prev_x_end = op->x + op->w;
        have_prev = true;
    }

    if (!failed && qlen > 0 && st.len >= qlen) {
        int pos = 0;
        while (pos <= st.len - qlen) {
            char *hit = strstr(st.text + pos, query);
            if (hit == NULL) {
                break;
            }
            int start = (int)(hit - st.text);
            int end = start + qlen;
            int span_count = 0;
            for (int s = 0; s < st.nsegs; s++) {
                const struct find_segment *seg = &st.segs[s];
                if (seg->start < end && seg->start + seg->len > start) {
                    span_count++;
                }
            }
            if (span_count > 0) {
                if (b->nfind_matches >= BROWSER_FIND_LIMIT) {
                    b->find_truncated = true;
                    break;
                }
                struct find_match *m = find_new_match(b);
                if (m == NULL) {
                    failed = true;
                    break;
                }
                for (int s = 0; s < st.nsegs; s++) {
                    const struct find_segment *seg = &st.segs[s];
                    int ov_start = seg->start > start ? seg->start : start;
                    int seg_end = seg->start + seg->len;
                    int ov_end = seg_end < end ? seg_end : end;
                    if (ov_end <= ov_start) {
                        continue;
                    }
                    const struct draw_op *op = &b->layout.ops[seg->op_index];
                    int byte_start = ov_start - seg->start;
                    int byte_len = ov_end - ov_start;
                    if (find_add_span(m, op, byte_start, byte_len) != 0) {
                        failed = true;
                        break;
                    }
                }
                if (failed) {
                    break;
                }
            }
            pos = end;
        }
    }
    DMFM_FREE(st.text);
    DMFM_FREE(st.segs);
    if (failed) {
        find_clear_results(b);
        return;
    }

    if (b->nfind_matches > 0) {
        b->find_current = 0;
        for (int i = 0; i < b->nfind_matches; i++) {
            int x, y, w, h;
            if (find_match_bounds(&b->find_matches[i], &x, &y, &w, &h) &&
                y + h > b->scroll_y) {
                b->find_current = i;
                break;
            }
        }
    }
}

static void find_scroll_to_current(struct browser *b)
{
    if (b == NULL || !b->find_active || b->find_current < 0 ||
        b->find_current >= b->nfind_matches) {
        return;
    }
    int x, y, w, h;
    if (!find_match_bounds(&b->find_matches[b->find_current], &x, &y, &w, &h)) {
        return;
    }
    int view_top = b->scroll_y;
    int view_bottom = b->scroll_y + b->viewport_h;
    int target = b->scroll_y;
    if (y < view_top + 8) {
        target = y - 32;
    } else if (y + h > view_bottom - 8) {
        target = y + h - b->viewport_h + 32;
    }
    if (target != b->scroll_y) {
        browser_set_scroll(b, target);
    }
}

static void find_open_editor(struct browser *b)
{
    if (b == NULL) {
        return;
    }
    bool had_box = b->find_active;
    bool had_matches = b->nfind_matches > 0;
    if (had_box) {
        damage_find_box(b);
    }
    if (had_matches) {
        damage_viewport(b);
    }
    find_clear_results(b);
    b->find_active = true;
    b->find_editing = true;
    b->editing = true;
    browser_sync_viewport_for_osk(b);
    b->edit_control = NULL;
    snprintf(b->edit_url, sizeof(b->edit_url), "%s", b->find_query);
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
    damage_find_box(b);
    damage_osk_panel(b);
    damage_status_bar(b);
}

static void find_execute(struct browser *b, double now)
{
    if (b == NULL || b->edit_url[0] == '\0') {
        return;
    }
    damage_find_box(b);
    size_t qlen = strlen(b->edit_url);
    if (qlen >= sizeof(b->find_query)) {
        qlen = sizeof(b->find_query) - 1;
    }
    dmfm_memcpy(b->find_query, b->edit_url, qlen);
    b->find_query[qlen] = '\0';
    b->find_editing = false;
    b->editing = false;
    browser_sync_viewport_for_osk(b);
    b->edit_control = NULL;
    b->edit_url[0] = '\0';
    b->edit_cursor = 0;
    b->osk_shift = false;
    b->status[0] = '\0';
    b->status_until = 0.0;
    find_clear_results(b);
    find_search(b);
    if (b->nfind_matches > 0) {
        find_scroll_to_current(b);
    }
    damage_osk_panel(b);
    damage_viewport(b);
    damage_find_box(b);
    damage_status_bar(b);
    damage_pointer_redraw(b);
    browser_update_hover(b);
    (void)now;
}

static void find_cycle(struct browser *b, double now)
{
    if (b == NULL || !b->find_active || b->nfind_matches <= 0) {
        return;
    }
    struct browser_rect old_box = find_box_bounds(b);
    int old_current = b->find_current;
    damage_match_spans(b, old_current);
    b->find_current = (old_current + 1) % b->nfind_matches;
    damage_match_spans(b, b->find_current);
    damage_add(b, old_box.x, old_box.y, old_box.w, old_box.h);
    damage_find_box(b);
    find_scroll_to_current(b);
    (void)now;
}

static void find_close_results(struct browser *b, double now)
{
    if (b == NULL || !b->find_active) {
        return;
    }
    damage_find_box(b);
    b->find_active = false;
    b->find_editing = false;
    b->editing = false;
    browser_sync_viewport_for_osk(b);
    b->edit_control = NULL;
    b->edit_url[0] = '\0';
    b->edit_cursor = 0;
    find_clear_results(b);
    b->status[0] = '\0';
    b->status_until = 0.0;
    damage_viewport(b);
    damage_status_bar(b);
    browser_update_hover(b);
    (void)now;
}

static void find_cancel_edit(struct browser *b, double now)
{
    if (b == NULL) {
        return;
    }
    if (b->find_active) {
        damage_find_box(b);
    }
    b->find_editing = false;
    b->editing = false;
    browser_sync_viewport_for_osk(b);
    b->edit_control = NULL;
    b->find_active = false;
    b->edit_url[0] = '\0';
    b->edit_cursor = 0;
    b->osk_shift = false;
    find_clear_results(b);
    damage_osk_panel(b);
    damage_viewport(b);
    damage_pointer_redraw(b);
    browser_update_hover(b);
    set_status(b, now, "Find cancelled");
}

static void find_abort_for_editor(struct browser *b)
{
    if (b == NULL) {
        return;
    }
    if (b->find_active || b->find_editing || b->nfind_matches > 0) {
        if (b->find_active) {
            damage_find_box(b);
        }
        damage_viewport(b);
    }
    find_reset(b);
}

static bool document_is_playground(const struct document *doc)
{
    return doc != NULL && doc->url != NULL &&
           strcmp(doc->url, "navinet://playground") == 0;
}

static void playground_set_field(struct browser *b, const char *id, const char *text)
{
    if (b == NULL || b->doc == NULL || id == NULL || text == NULL) {
        return;
    }
    struct dom_element *el = doc_get_element_by_dom_id(b->doc, id);
    if (el != NULL) {
        doc_element_set_text(b->doc, el, text);
    }
}

static void playground_set_console_output(struct browser *b)
{
    const char *out = crs_runtime_output(b->script_runtime);
    playground_set_field(b, "console", out[0] != '\0' ? out : "(no output)");
}

static void playground_set_failure(struct browser *b, const char *prefix, int line,
                                   int col, const char *message)
{
    const char *out = crs_runtime_output(b->script_runtime);
    size_t cap = strlen(out) + strlen(prefix) + strlen(message) + 96;
    char *buf = dmfm_malloc(cap);
    if (buf == NULL) {
        playground_set_field(b, "console", message);
        return;
    }
    if (out[0] != '\0') {
        snprintf(buf, cap, "%s%s at %d:%d: %s", out, prefix, line, col, message);
    } else {
        snprintf(buf, cap, "%s at %d:%d: %s", prefix, line, col, message);
    }
    playground_set_field(b, "console", buf);
    DMFM_FREE(buf);
}

static void browser_free_script_runtime(struct browser *b)
{
    if (b != NULL && b->script_runtime != NULL) {
        crs_runtime_free(b->script_runtime);
        DMFM_FREE(b->script_runtime);
        b->script_runtime = NULL;
    }
}

static void run_document_scripts(struct browser *b, struct document *doc)
{
    if (b == NULL || doc == NULL || doc->nscripts <= 0) {
        return;
    }
    browser_free_script_runtime(b);
    struct crs_runtime *runtime = dmfm_calloc(1, sizeof(*runtime));
    if (runtime == NULL) {
        log_error("crustscript: out of runtime memory");
        return;
    }
    crs_runtime_init(runtime, doc);
    crs_runtime_set_now(runtime, b->script_now);
    b->script_runtime = runtime;
    bool playground = document_is_playground(doc);
    if (playground) {
        crs_runtime_set_capture(runtime, true);
        crs_runtime_clear_capture(runtime);
    }
    for (int i = 0; i < doc->nscripts; i++) {
        const char *source = doc->scripts[i].source;
        if (doc->scripts[i].error != NULL) {
            log_error("crustscript: script %d: %s", i + 1, doc->scripts[i].error);
            if (playground) {
                playground_set_failure(b, "Script load error", 0, 0,
                                       doc->scripts[i].error);
                playground_set_field(b, "status", doc->scripts[i].error);
            }
            continue;
        }
        if (source == NULL) {
            continue;
        }
        if (strlen(source) > CRS_SOURCE_MAX) {
            log_error("crustscript: script %d exceeds %u byte limit", i + 1,
                      (unsigned)CRS_SOURCE_MAX);
            if (playground) {
                playground_set_failure(b, "Compile error", 0, 0,
                                       "script exceeds 64 KB limit");
                playground_set_field(b, "status", "Script rejected: exceeds 64 KB limit");
            }
            continue;
        }
        struct crs_diag diag;
        int program_index = -1;
        if (crs_runtime_compile_program(runtime, source, &diag, &program_index) != 0) {
            log_error("crustscript:%d:%d: %s", diag.line, diag.col,
                      diag.message[0] != '\0' ? diag.message : "compile error");
            if (playground) {
                playground_set_failure(b, "Compile error", diag.line, diag.col,
                                       diag.message);
                char status[120];
                snprintf(status, sizeof(status), "Compile failed at line %d, column %d",
                         diag.line, diag.col);
                playground_set_field(b, "status", status);
            }
            continue;
        }
        struct crs_vm_result result;
        if (crs_runtime_run_program(runtime, program_index, &result) != 0) {
            log_error("crustscript runtime:%d:%d: %s", result.line, result.col,
                      result.error[0] != '\0' ? result.error : "runtime error");
            if (playground) {
                playground_set_failure(b, "Runtime error", result.line, result.col,
                                       result.error);
                char status[120];
                snprintf(status, sizeof(status), "Runtime error after %d steps",
                         result.steps);
                playground_set_field(b, "status", status);
            }
            continue;
        }
        if (playground) {
            playground_set_console_output(b);
            struct crs_runtime_stats stats;
            crs_runtime_get_stats(runtime, &stats);
            char status[160];
            snprintf(status, sizeof(status),
                     "Ran OK - %d steps - script scratch peak %zu B", result.steps,
                     stats.scratch_peak_bytes);
            playground_set_field(b, "status", status);
        }
    }
}

static uint32_t hovered_element_id(const struct browser *b)
{
    if (b == NULL || b->doc == NULL) {
        return 0;
    }
    int px = b->viewport_x + b->pointer_x;
    int py = b->pointer_y + b->scroll_y;
    for (int i = b->layout.nops - 1; i >= 0; i--) {
        const struct draw_op *op = &b->layout.ops[i];
        if (op->element_id == 0) {
            continue;
        }
        if (op->type == OP_CONTROL || op->type == OP_IMAGE) {
            if (px >= op->x && px < op->x + op->w && py >= op->y &&
                py < op->y + op->h) {
                return op->element_id;
            }
        } else if (op->type == OP_TEXT && op->font != NULL) {
            int top = op->y - op->font->ascent;
            int bottom = top + op->font->line_height;
            if (px >= op->x && px < op->x + op->w && py >= top && py < bottom) {
                return op->element_id;
            }
        }
    }
    return 0;
}

static bool browser_dispatch_event_id(struct browser *b, const char *event_name,
                                      uint32_t element_id)
{
    if (b == NULL || b->script_runtime == NULL || event_name == NULL ||
        element_id == 0) {
        return false;
    }
    struct crs_runtime *runtime = b->script_runtime;
    if (!crs_runtime_has_event(runtime, event_name, element_id)) {
        return false;
    }
    crs_runtime_set_now(runtime, b->script_now);
    struct crs_vm_result result;
    int rc = crs_runtime_dispatch_event(runtime, event_name, element_id, &result);
    bool playground = document_is_playground(b->doc);
    if (rc != 0) {
        log_error("crustscript %s:%d:%d: %s", event_name, result.line, result.col,
                  result.error[0] != '\0' ? result.error : "event error");
        if (playground) {
            playground_set_failure(b, "Runtime error", result.line, result.col,
                                   result.error);
            char status[120];
            snprintf(status, sizeof(status), "Event error after %d steps", result.steps);
            playground_set_field(b, "status", status);
        }
    } else if (playground) {
        playground_set_console_output(b);
        char status[128];
        snprintf(status, sizeof(status), "Event %s - %d steps", event_name,
                 result.steps);
        playground_set_field(b, "status", status);
    }
    if (runtime->host.mutated || playground) {
        browser_relayout(b);
    }
    return true;
}

static void browser_dispatch_control_event(struct browser *b, const char *event_name,
                                           const struct form_control *control)
{
    if (control != NULL && control->element_id != 0) {
        browser_dispatch_event_id(b, event_name, control->element_id);
    }
}

static void browser_dispatch_load_events(struct browser *b)
{
    if (b == NULL || b->script_runtime == NULL ||
        !crs_runtime_has_any_event(b->script_runtime, "load")) {
        return;
    }
    crs_runtime_set_now(b->script_runtime, b->script_now);
    struct crs_vm_result result;
    int rc = crs_runtime_dispatch_load(b->script_runtime, &result);
    bool playground = document_is_playground(b->doc);
    if (rc != 0) {
        log_error("crustscript load:%d:%d: %s", result.line, result.col,
                  result.error[0] != '\0' ? result.error : "event error");
        if (playground) {
            playground_set_failure(b, "Runtime error", result.line, result.col,
                                   result.error);
            char status[120];
            snprintf(status, sizeof(status), "Load event error");
            playground_set_field(b, "status", status);
        }
    } else if (playground) {
        playground_set_console_output(b);
        char status[128];
        snprintf(status, sizeof(status), "Load event - %d steps", result.steps);
        playground_set_field(b, "status", status);
    }
    if (b->script_runtime->host.mutated || playground) {
        browser_relayout(b);
    }
}

static void browser_dispatch_script_timers(struct browser *b, double now)
{
    if (b == NULL || b->script_runtime == NULL) {
        return;
    }
    struct crs_runtime *runtime = b->script_runtime;
    struct crs_vm_result result;
    int fired = 0;
    int rc = crs_runtime_tick(runtime, now, &result, &fired);
    if (rc == 0 && fired == 0) {
        return;
    }
    bool playground = document_is_playground(b->doc);
    if (rc != 0) {
        log_error("crustscript timer:%d:%d: %s", result.line, result.col,
                  result.error[0] != '\0' ? result.error : "timer error");
        if (playground) {
            playground_set_failure(b, "Runtime error", result.line, result.col,
                                   result.error);
            char status[120];
            snprintf(status, sizeof(status), "Timer error after %d steps",
                     result.steps);
            playground_set_field(b, "status", status);
        }
    } else if (playground) {
        playground_set_console_output(b);
        char status[128];
        snprintf(status, sizeof(status), "Timer - %d steps", result.steps);
        playground_set_field(b, "status", status);
    }
    if (runtime->host.mutated || (playground && (fired > 0 || rc != 0))) {
        browser_relayout(b);
    }
}

static void browser_run_onload_shim(struct browser *b)
{
    if (b == NULL || b->doc == NULL || b->doc->body_onload == NULL) {
        return;
    }
    struct js_compat_result result;
    char err[160];
    err[0] = '\0';
    if (js_compat_eval_onload(b->doc, b->doc->body_onload, &result, err,
                              sizeof(err)) != 0) {
        log_error("jdfc1 onload: %s",
                  err[0] != '\0' ? err : "unsupported expression");
        return;
    }
    for (int i = 0; i < result.nforms; i++) {
        submit_form(b, result.forms[i], NULL, b->last_now);
    }
}

static void browser_relayout(struct browser *b)
{
    find_reset(b);
    desktop_selection_reset(b);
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

static void browser_init_mode(struct browser *b, struct document *doc, int screen_w,
                              int screen_h, bool desktop)
{
    dmfm_memset(b, 0, sizeof(*b));
    b->doc = doc;
    b->screen_w = screen_w;
    b->screen_h = screen_h;
    b->desktop_mode = desktop;

    b->viewport_x = 0;
    b->viewport_y = desktop ? 0 : CHROME_TOP;
    b->viewport_w = screen_w;
    b->viewport_h = desktop ? screen_h : screen_h - CHROME_TOP - STATUS_H;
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
    b->hover_event_element = 0;
    run_document_scripts(b, doc);
    browser_relayout(b);
    viewer_sync_document(b);
    if (doc != NULL && doc->url != NULL && doc->url[0] != '\0') {
        history_push(b, doc->url);
    }
    browser_update_hover(b);
    browser_dispatch_load_events(b);
    browser_run_onload_shim(b);
}

void browser_init(struct browser *b, struct document *doc, int screen_w, int screen_h)
{
    browser_init_mode(b, doc, screen_w, screen_h, false);
}

void browser_init_desktop(struct browser *b, struct document *doc, int width, int height)
{
    browser_init_mode(b, doc, width, height, true);
}

void browser_set_viewport_size(struct browser *b, int width, int height)
{
    if (b == NULL || width <= 0 || height <= 0) {
        return;
    }
    if (width == b->screen_w && height == b->screen_h) {
        return;
    }
    b->screen_w = width;
    b->screen_h = height;
    b->viewport_x = 0;
    b->viewport_y = b->desktop_mode ? 0 : CHROME_TOP;
    b->viewport_w = width;
    b->viewport_h = b->desktop_mode ? height : height - CHROME_TOP - STATUS_H;
    if (!b->desktop_mode && b->editing) {
        b->viewport_h -= OSK_PANEL_H;
    }
    if (b->viewport_h < 1) {
        b->viewport_h = 1;
    }
    clamp_pointer(b);
    browser_relayout(b);
    damage_all(b);
}

bool browser_is_desktop(const struct browser *b)
{
    return b != NULL && b->desktop_mode;
}

void browser_set_clock(struct browser *b, double now)
{
    if (b == NULL) {
        return;
    }
    b->script_now = now;
    if (b->script_runtime != NULL) {
        crs_runtime_set_now(b->script_runtime, now);
    }
}

void browser_free(struct browser *b)
{
    if (b == NULL) {
        return;
    }
    find_reset(b);
    desktop_selection_reset(b);
    inline_edit_reset_state(b);
    clipboard_free(b);
    viewer_clear(b);
    browser_free_script_runtime(b);
    browser_clear_pending_playground_source(b);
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
    viewer_clear(b);
    find_reset(b);
    browser_free_script_runtime(b);
    layout_free(&b->layout);
    doc_free(b->doc);
    b->doc = doc;
    inline_edit_reset_state(b);
    b->editing = false;
    browser_sync_viewport_for_osk(b);
    b->edit_control = NULL;
    b->edit_url[0] = '\0';
    b->edit_cursor = 0;
    b->hover_control_op = -1;
    b->status[0] = '\0';
    b->status_until = 0.0;
    b->activity = BROWSER_ACTIVITY_NONE;
    b->activity_label[0] = '\0';
    b->stop_requested = false;
    clear_held(b);
    b->scroll_y = 0;
    b->hover_event_element = 0;
    run_document_scripts(b, doc);
    browser_relayout(b);
    viewer_sync_document(b);
    browser_update_hover(b);
    browser_dispatch_load_events(b);
    browser_run_onload_shim(b);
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

bool browser_take_request(struct browser *b, struct browser_request *out)
{
    if (b == NULL || out == NULL || !b->has_pending) {
        return false;
    }
    dmfm_memset(out, 0, sizeof(*out));
    snprintf(out->url, sizeof(out->url), "%s", b->pending_url);
    out->method = b->pending_method;
    out->manual_download = b->pending_manual_download;
    if (out->method == BROWSER_METHOD_POST) {
        size_t len = b->pending_body_len;
        if (len >= sizeof(out->body)) {
            len = sizeof(out->body) - 1;
        }
        if (len > 0) {
            dmfm_memcpy(out->body, b->pending_body, len);
        }
        out->body[len] = '\0';
        out->body_len = len;
    }
    clear_pending_request(b);
    return true;
}

bool browser_take_pending(struct browser *b, char *out, size_t outlen)
{
    if (b == NULL || out == NULL || outlen == 0 || !b->has_pending ||
        b->pending_method != BROWSER_METHOD_GET) {
        return false;
    }
    snprintf(out, outlen, "%s", b->pending_url);
    clear_pending_request(b);
    return true;
}

void browser_show_status(struct browser *b, double now, const char *message)
{
    if (b == NULL) {
        return;
    }
    set_status(b, now, "%s", message != NULL ? message : "");
}

void browser_set_activity(struct browser *b, enum browser_activity activity,
                          const char *label, double now)
{
    if (b == NULL) {
        return;
    }
    if (b->activity != activity) {
        b->stop_requested = false;
    }
    b->activity = activity;
    if (label != NULL) {
        snprintf(b->activity_label, sizeof(b->activity_label), "%s", label);
    } else {
        b->activity_label[0] = '\0';
    }
    if (now > 0.0) {
        b->last_now = now;
    }
    damage_status_bar(b);
}

bool browser_take_stop_request(struct browser *b)
{
    if (b == NULL || !b->stop_requested) {
        return false;
    }
    b->stop_requested = false;
    return true;
}

static void open_editor(struct browser *b)
{
    find_abort_for_editor(b);
    b->editing = true;
    browser_sync_viewport_for_osk(b);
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

static void open_inline_osk(struct browser *b, double now)
{
    if (b == NULL || b->desktop_mode || !b->inline_edit_active ||
        b->inline_edit_control == NULL) {
        return;
    }
    (void)now;
    b->inline_edit_a_down = false;
    b->inline_edit_a_long_fired = false;
    b->inline_edit_a_focus_press = false;
    b->inline_edit_selecting = false;
    b->editing = true;
    browser_sync_viewport_for_osk(b);
    inline_edit_scroll_into_view(b);
    b->edit_control = b->inline_edit_control;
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
    damage_status_bar(b);
    damage_osk_panel(b);
    damage_control_op(b, b->inline_edit_control);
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
    size_t cap = b->find_editing ? BROWSER_FIND_MAX : sizeof(b->edit_url);
    if ((size_t)b->edit_cursor + len >= cap) {
        return;
    }
    dmfm_memmove(b->edit_url + b->edit_cursor + (int)len,
            b->edit_url + b->edit_cursor,
            cur_len - (size_t)b->edit_cursor + 1);
    dmfm_memcpy(b->edit_url + b->edit_cursor, text, len);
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
    dmfm_memmove(b->edit_url + pos, b->edit_url + end, (size_t)(len - end) + 1);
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

static void osk_activate(struct browser *b, double now)
{
    const struct osk_key *key =
        &osk_layers[b->osk_layer][b->osk_row][b->osk_col];
    if (key->backspace) {
        if (b->inline_edit_active) {
            browser_inline_edit_backspace(b, now);
        } else {
            edit_backspace(b);
        }
        return;
    }
    if (key->shift) {
        b->osk_shift = !b->osk_shift;
        return;
    }
    char text[24];
    osk_key_text(key, b->osk_shift, text, sizeof(text));
    if (text[0] != '\0') {
        if (b->inline_edit_active) {
            browser_inline_edit_insert(b, text, now);
        } else {
            edit_insert(b, text, strlen(text));
        }
    }
    b->osk_shift = false;
}

static void handle_inline_osk_key(struct browser *b, const struct key_event *ev,
                                  double now)
{
    if (!ev->pressed) {
        return;
    }
    int old_row = b->osk_row;
    int old_col = b->osk_col;
    int old_layer = b->osk_layer;
    bool old_shift = b->osk_shift;
    switch (ev->key) {
    case NK_UP:
    case NK_DOWN:
    case NK_LEFT:
    case NK_RIGHT:
        osk_navigate(b, ev->key);
        break;
    case NK_A:
        osk_activate(b, now);
        break;
    case NK_B:
        browser_inline_edit_commit(b, now);
        break;
    case NK_Y:
        browser_inline_edit_insert(b, " ", now);
        break;
    case NK_START:
        if (b->inline_edit_control != NULL &&
            b->inline_edit_control->kind == FC_TEXTAREA) {
            browser_inline_edit_insert(b, "\n", now);
            set_status(b, now, "New line");
        }
        break;
    case NK_L1:
        browser_inline_edit_move_left(b, false, now);
        break;
    case NK_R1:
        browser_inline_edit_move_right(b, false, now);
        break;
    case NK_L2:
    case NK_R2:
        b->osk_layer = 1 - b->osk_layer;
        break;
    case NK_X:
    case NK_MENU:
        browser_inline_edit_cancel(b, now);
        break;
    default:
        break;
    }
    damage_status_bar(b);
    if (!b->editing) {
        damage_osk_panel(b);
        damage_pointer_redraw(b);
        return;
    }
    if (old_layer != b->osk_layer || old_shift != b->osk_shift) {
        damage_osk_panel(b);
    } else if (old_row != b->osk_row || old_col != b->osk_col) {
        damage_osk_key(b, old_row, old_col);
        damage_osk_key(b, b->osk_row, b->osk_col);
    }
}

static void handle_inline_field_key(struct browser *b, const struct key_event *ev,
                                    double now)
{
    if (b == NULL || ev == NULL) {
        return;
    }
    if (ev->key == NK_A) {
        if (ev->pressed) {
            if (b->inline_edit_a_down) {
                return;
            }
            b->inline_edit_a_down = true;
            b->inline_edit_a_press_at = now;
            b->inline_edit_a_long_fired = false;
            b->inline_edit_a_focus_press = false;
        } else if (b->inline_edit_a_down) {
            bool open = !b->inline_edit_a_long_fired && !b->inline_edit_a_focus_press;
            b->inline_edit_a_down = false;
            b->inline_edit_a_long_fired = false;
            b->inline_edit_a_focus_press = false;
            if (open) {
                open_inline_osk(b, now);
            }
        }
        return;
    }
    if (!ev->pressed) {
        return;
    }
    bool extend = b->inline_edit_selecting;
    switch (ev->key) {
    case NK_LEFT:
        browser_inline_edit_move_left(b, extend, now);
        break;
    case NK_RIGHT:
        browser_inline_edit_move_right(b, extend, now);
        break;
    case NK_UP:
        browser_inline_edit_move_up(b, extend, now);
        break;
    case NK_DOWN:
        browser_inline_edit_move_down(b, extend, now);
        break;
    case NK_L1:
        if (b->inline_edit_selecting) {
            const char *selected = browser_inline_edit_selection_text(b);
            if (selected != NULL && selected[0] != '\0') {
                clipboard_copy(b, selected, strlen(selected));
                set_status(b, now, "Copied selection");
            } else {
                set_status(b, now, "No selection");
            }
        }
        break;
    case NK_R1:
        if (b->clipboard_text == NULL || b->clipboard_len == 0) {
            set_status(b, now, "Clipboard is empty");
        } else {
            browser_inline_edit_replace_selection(b, b->clipboard_text, now);
            set_status(b, now, "Pasted");
        }
        break;
    case NK_START:
        if (!b->inline_edit_selecting && b->inline_edit_control != NULL &&
            b->inline_edit_control->kind == FC_TEXTAREA) {
            browser_inline_edit_insert(b, "\n", now);
            set_status(b, now, "New line");
        }
        break;
    case NK_B:
        if (b->inline_edit_selecting) {
            b->inline_edit_selecting = false;
            b->inline_edit_anchor = b->inline_edit_cursor;
            DMFM_FREE(b->inline_edit_sel_text);
            b->inline_edit_sel_text = NULL;
            inline_edit_damage(b);
            set_status(b, now, "Selection mode off");
        } else {
            browser_inline_edit_commit(b, now);
        }
        break;
    case NK_X:
        if (b->inline_edit_selecting &&
            b->inline_edit_cursor != b->inline_edit_anchor) {
            browser_inline_edit_replace_selection(b, "", now);
            set_status(b, now, "Deleted selection");
        } else {
            browser_inline_edit_cancel(b, now);
        }
        break;
    case NK_MENU:
        browser_inline_edit_cancel(b, now);
        break;
    default:
        break;
    }
}

static void handle_editing_key(struct browser *b, const struct key_event *ev, double now)
{
    if (!ev->pressed) {
        return;
    }
    if (b->edit_control != NULL && b->inline_edit_active) {
        handle_inline_osk_key(b, ev, now);
        return;
    }
    if (b->find_editing) {
        if (ev->key == NK_B) {
            if (b->edit_url[0] != '\0') {
                find_execute(b, now);
            } else {
                set_status(b, now, "Enter find text");
            }
            return;
        }
        if (ev->key == NK_X || ev->key == NK_MENU) {
            find_cancel_edit(b, now);
            return;
        }
    }
    int old_row = b->osk_row;
    int old_col = b->osk_col;
    int old_layer = b->osk_layer;
    bool old_shift = b->osk_shift;
    struct form_control *edit_ctrl_before = b->edit_control;
    struct browser_rect find_box_before = { 0, 0, 0, 0 };
    if (b->find_editing) {
        find_box_before = find_box_bounds(b);
    }
    switch (ev->key) {
    case NK_UP:
    case NK_DOWN:
    case NK_LEFT:
    case NK_RIGHT:
        osk_navigate(b, ev->key);
        break;
    case NK_A:
        osk_activate(b, now);
        break;
    case NK_B:
        if (b->edit_control != NULL) {
            struct form_control *control = b->edit_control;
            form_control_set_value(control, b->edit_url);
            b->editing = false;
            b->edit_control = NULL;
            b->edit_url[0] = '\0';
            b->edit_cursor = 0;
            b->osk_shift = false;
            set_status(b, now, "Field updated");
            browser_dispatch_control_event(b, "change", control);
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
    case NK_Y:
        edit_insert(b, " ", 1);
        break;
    case NK_START:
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

    if (!b->editing) {
        browser_sync_viewport_for_osk(b);
    }
    if (edit_ctrl_before != NULL && !b->editing && b->edit_control == NULL) {
        browser_dispatch_control_event(b, "blur", edit_ctrl_before);
    }

    if (b->find_editing) {
        damage_add(b, find_box_before.x, find_box_before.y, find_box_before.w,
                   find_box_before.h);
        damage_find_box(b);
        damage_status_bar(b);
        if (old_layer != b->osk_layer || old_shift != b->osk_shift) {
            damage_osk_panel(b);
        } else if (old_row != b->osk_row || old_col != b->osk_col) {
            damage_osk_key(b, old_row, old_col);
            damage_osk_key(b, b->osk_row, b->osk_col);
        }
        return;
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
        if (b->desktop_mode) {
            browser_inline_edit_begin(b, control, now);
            break;
        }
        if (browser_inline_edit_begin_at(b, control, b->pointer_x, b->pointer_y,
                                         now)) {
            b->inline_edit_a_down = true;
            b->inline_edit_a_press_at = now;
            b->inline_edit_a_long_fired = false;
            b->inline_edit_a_focus_press = true;
            set_status(b, now, "A: keyboard  Hold A: select");
        }
        break;
    case FC_CHECKBOX:
        control->checked = !control->checked;
        damage_control_op(b, control);
        browser_dispatch_control_event(b, "change", control);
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
        browser_dispatch_control_event(b, "change", control);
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
            browser_dispatch_control_event(b, "change", control);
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

static bool handle_viewer_key(struct browser *b, const struct key_event *ev,
                              double now)
{
    if (b == NULL || !b->viewer.active || ev == NULL || !ev->pressed) {
        return false;
    }
    switch (ev->key) {
    case NK_UP:
        if (b->select_held) {
            if (viewer_pan_by(b, 0, 32)) {
                damage_viewport(b);
            }
        } else if (!b->held_up) {
            b->held_up = true;
            b->up_since = now;
        }
        return true;
    case NK_DOWN:
        if (b->select_held) {
            if (viewer_pan_by(b, 0, -32)) {
                damage_viewport(b);
            }
        } else if (!b->held_down) {
            b->held_down = true;
            b->down_since = now;
        }
        return true;
    case NK_LEFT:
        if (b->select_held) {
            if (viewer_pan_by(b, 32, 0)) {
                damage_viewport(b);
            }
        } else if (!b->held_left) {
            b->held_left = true;
            b->left_since = now;
        }
        return true;
    case NK_RIGHT:
        if (b->select_held) {
            if (viewer_pan_by(b, -32, 0)) {
                damage_viewport(b);
            }
        } else if (!b->held_right) {
            b->held_right = true;
            b->right_since = now;
        }
        return true;
    case NK_L1:
        if (b->select_held) {
            if (viewer_pan_by(b, 0, b->viewport_h - 32)) {
                damage_viewport(b);
            }
        } else {
            b->held_l1 = true;
        }
        return true;
    case NK_R1:
        if (b->select_held) {
            if (viewer_pan_by(b, 0, -(b->viewport_h - 32))) {
                damage_viewport(b);
            }
        } else {
            b->held_r1 = true;
        }
        return true;
    case NK_L2:
        viewer_zoom_step(b, -1);
        return true;
    case NK_R2:
        viewer_zoom_step(b, 1);
        return true;
    case NK_A:
        if (b->select_held) {
            return false;
        }
        viewer_toggle_fit(b);
        return true;
    case NK_B:
        if (b->viewer.overlay) {
            viewer_close_overlay(b);
        } else if (b->history_index <= 0) {
            set_status(b, now, "No previous page");
        } else {
            request_navigation(b, b->history[b->history_index - 1], NAV_BACK);
            set_status(b, now, "Back");
        }
        return true;
    case NK_Y:
        if (b->select_held) {
            const char *url = (b->viewer.image != NULL &&
                               b->viewer.image->url != NULL &&
                               b->viewer.image->url[0] != '\0')
                                  ? b->viewer.image->url
                                  : ((b->doc != NULL && b->doc->url != NULL)
                                         ? b->doc->url
                                         : "");
            if (strncmp(url, "http://", 7) != 0 &&
                strncmp(url, "https://", 8) != 0) {
                set_status(b, now, "Cannot download this page");
            } else if (!request_manual_download(b, url)) {
                set_status(b, now, "Download URL is too long");
            } else {
                set_status(b, now, "Downloading...");
            }
        } else {
            open_editor(b);
        }
        return true;
    case NK_X:
        set_status(b, now, "Image viewer");
        return true;
    case NK_START:
        if (!b->viewer.overlay && b->doc != NULL && b->doc->url != NULL &&
            b->doc->url[0] != '\0') {
            request_navigation(b, b->doc->url, NAV_RELOAD);
            set_status(b, now, "Reloading...");
        } else if (b->viewer.overlay) {
            set_status(b, now, "Image viewer");
        }
        return true;
    case NK_MENU:
        request_navigation(b, "navinet://start", NAV_NORMAL);
        set_status(b, now, "Home");
        return true;
    default:
        return true;
    }
}

void browser_handle_key(struct browser *b, const struct key_event *ev, double now)
{
    if (b == NULL || ev == NULL) {
        return;
    }
    browser_set_clock(b, now);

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

    if (ev->pressed && ev->key == NK_START && b->select_held &&
        b->activity != BROWSER_ACTIVITY_NONE) {
        b->stop_requested = true;
        set_status(b, now, "Stopping...");
        return;
    }

    if (b->editing) {
        handle_editing_key(b, ev, now);
        return;
    }

    if (!b->desktop_mode && b->inline_edit_active) {
        handle_inline_field_key(b, ev, now);
        return;
    }

    if (b->viewer.active && handle_viewer_key(b, ev, now)) {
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
            struct url bookmark_url;
            char bookmark_err[64];
            bool bookmarkable =
                strncmp(doc_url, "http://", 7) == 0 ||
                strncmp(doc_url, "https://", 8) == 0 ||
                (url_parse_absolute(doc_url, &bookmark_url, bookmark_err,
                                    sizeof(bookmark_err)) == 0 &&
                 offline_url_is_pages(&bookmark_url));
            if (!bookmarkable) {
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
        uint32_t click_element = hovered_element_id(b);
        if (click_element != 0 && b->script_runtime != NULL &&
            crs_runtime_has_event(b->script_runtime, "click", click_element)) {
            browser_dispatch_event_id(b, "click", click_element);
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
            const struct image *img = image_under_pointer(b);
            if (img != NULL && img->loaded && img->pixels != NULL &&
                img->src_width > 0 && img->src_height > 0) {
                viewer_open_image(b, img, true);
            } else if (img != NULL) {
                set_status(b, now, "Image not available");
            } else {
                set_status(b, now, "No link under pointer");
            }
        }
        break;
    case NK_B:
        if (b->find_active && !b->select_held) {
            find_close_results(b, now);
            break;
        }
        if (!b->select_held && b->activity == BROWSER_ACTIVITY_LOADING) {
            if (b->history_count <= 0 || b->history_index < 0 ||
                b->history_index >= b->history_count) {
                set_status(b, now, "No previous page");
                break;
            }
            request_navigation(b, b->history[b->history_index], NAV_RELOAD);
            set_status(b, now, "Stopping...");
            break;
        }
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
            if (b->activity == BROWSER_ACTIVITY_LOADING) {
                set_status(b, now, "Loading...");
                break;
            }
            b->images_enabled = !b->images_enabled;
            settings_set_images_enabled(b->images_enabled);
            if (b->doc != NULL && b->doc->url != NULL && b->doc->url[0] != '\0') {
                request_navigation(b, b->doc->url, NAV_RELOAD);
            }
            set_status(b, now, b->images_enabled ? "Images on" : "Images off");
        } else {
            find_open_editor(b);
        }
        break;
    case NK_Y:
        if (b->select_held) {
            if (b->activity == BROWSER_ACTIVITY_LOADING) {
                set_status(b, now, "Loading...");
                break;
            }
            const char *image_url = image_url_under_pointer(b);
            const char *target =
                image_url != NULL
                    ? image_url
                    : ((b->doc != NULL && b->doc->url != NULL) ? b->doc->url : "");
            if (strncmp(target, "http://", 7) != 0 &&
                strncmp(target, "https://", 8) != 0) {
                set_status(b, now, "Cannot download this page");
            } else if (!request_manual_download(b, target)) {
                set_status(b, now, "Download URL is too long");
            } else {
                set_status(b, now, "Downloading...");
            }
        } else {
            open_editor(b);
        }
        break;
    case NK_START:
        if (b->find_active) {
            find_cycle(b, now);
            break;
        }
        if (b->activity == BROWSER_ACTIVITY_LOADING) {
            set_status(b, now, "Loading...");
            break;
        }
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

static void damage_image_op_rect(struct browser *b, const struct draw_op *op)
{
    if (b == NULL || op == NULL) {
        return;
    }
    int y = b->viewport_y + op->y - b->scroll_y;
    damage_viewport_rect(b, op->x, y, op->w, op->h);
}

static void browser_tick_images(struct browser *b, double now)
{
    if (b == NULL || b->doc == NULL) {
        return;
    }
    for (int i = 0; i < b->doc->nimages; i++) {
        struct image *img = b->doc->images[i];
        if (img == NULL || !img->loaded || !img->animated) {
            continue;
        }
        if (!image_animation_tick(img, now)) {
            continue;
        }
        if (b->viewer.active && b->viewer.image == img) {
            damage_viewport(b);
        }
        for (int j = 0; j < b->layout.nops; j++) {
            const struct draw_op *op = &b->layout.ops[j];
            if (op->type == OP_IMAGE && op->image == img) {
                damage_image_op_rect(b, op);
            }
        }
    }
}

void browser_tick(struct browser *b, double now)
{
    if (b == NULL) {
        return;
    }
    browser_set_clock(b, now);
    browser_dispatch_script_timers(b, now);
    browser_tick_images(b, now);
    if (b->inline_edit_active) {
        inline_edit_tick(b, now);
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
    if (!b->desktop_mode && b->inline_edit_active) {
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

    if (b->viewer.active) {
        if (!b->desktop_mode) {
            viewer_tick(b, now, dt);
        }
        if (b->status_until > 0.0 && now >= b->status_until) {
            b->status[0] = '\0';
            b->status_until = 0.0;
            damage_status_bar(b);
        }
        return;
    }

    if (b->desktop_mode) {
        if (b->status_until > 0.0 && now >= b->status_until) {
            b->status[0] = '\0';
            b->status_until = 0.0;
        }
        return;
    }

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

    if (b->script_runtime != NULL) {
        uint32_t next_element = hovered_element_id(b);
        if (next_element != b->hover_event_element) {
            uint32_t old_element = b->hover_event_element;
            b->hover_event_element = next_element;
            if (old_element != 0) {
                browser_dispatch_event_id(b, "mouseout", old_element);
            }
            if (next_element != 0) {
                browser_dispatch_event_id(b, "mouseover", next_element);
            }
        }
    }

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

    canvas_blit_image(c, chrome_logo_pixels, CHROME_LOGO_SIZE, CHROME_LOGO_SIZE,
                      5, 2, CHROME_LOGO_SIZE, CHROME_LOGO_SIZE);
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
    bool editing_field = b->editing && !b->find_editing && b->edit_control == NULL;
    canvas_fill_rect(c, fx, fy, fw, fh, theme->field_bg);
    canvas_rect(c, fx, fy, fw, fh, editing_field ? theme->chrome_accent : theme->field_border);

    int inner_x = fx + 8;
    int inner_w = fw - 16;
    int text_baseline = 7 + (&font_small)->ascent;
    canvas_intersect_clip(c, fx + 1, fy + 1, fw - 2, fh - 2);

    if (!editing_field) {
        const char *url = (b->doc != NULL && b->doc->url != NULL) ? b->doc->url : "";
        font_draw_text(c, &font_small, inner_x, text_baseline, url, -1, theme->chrome_text);
    } else {
        const char *shown = b->edit_url;
        int shown_len = (int)strlen(shown);
        if (shown_len == 0) {
            font_draw_text(c, &font_small, inner_x + 5, text_baseline,
                           "Type an address...", -1, theme->chrome_dim);
        }
        int cursor = b->edit_cursor;
        if (cursor > shown_len) {
            cursor = shown_len;
        }
        if (cursor < 0) {
            cursor = 0;
        }
        int caret_w = font_text_width_n(&font_small, shown, cursor);
        int scroll_off = 0;
        if (caret_w > inner_w - 8) {
            scroll_off = caret_w - (inner_w - 8);
        }
        if (shown_len > 0) {
            font_draw_text(c, &font_small, inner_x - scroll_off, text_baseline,
                           shown, shown_len, theme->chrome_text);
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

#define INLINE_EDIT_MAX 65536

static void inline_edit_reset_state(struct browser *b);
static void inline_edit_commit_internal(struct browser *b, double now);
static void inline_edit_cancel_internal(struct browser *b, double now);

static bool inline_edit_field_kind(enum form_control_kind kind)
{
    return kind == FC_TEXT || kind == FC_PASSWORD || kind == FC_TEXTAREA;
}

static const struct font *inline_edit_font(const struct browser *b)
{
    return layout_fonts_for_family(b->text_size, b->font_family)->small;
}

static const struct draw_op *inline_edit_op(const struct browser *b)
{
    if (b == NULL || !b->inline_edit_active || b->inline_edit_control == NULL) {
        return NULL;
    }
    for (int i = 0; i < b->layout.nops; i++) {
        const struct draw_op *op = &b->layout.ops[i];
        if (op->type == OP_CONTROL && op->control == b->inline_edit_control) {
            return op;
        }
    }
    return NULL;
}

static int inline_cp_len(unsigned char c)
{
    if (c < 0x80) {
        return 1;
    }
    if ((c & 0xE0) == 0xC0) {
        return 2;
    }
    if ((c & 0xF0) == 0xE0) {
        return 3;
    }
    if ((c & 0xF8) == 0xF0) {
        return 4;
    }
    return 1;
}

static int inline_cp_next(const char *s, int len, int pos)
{
    if (pos >= len) {
        return len;
    }
    int n = inline_cp_len((unsigned char)s[pos]);
    if (pos + n > len) {
        n = len - pos;
    }
    return pos + n;
}

static int inline_cp_prev(const char *s, int pos)
{
    if (pos <= 0) {
        return 0;
    }
    pos--;
    while (pos > 0 && (((unsigned char)s[pos] & 0xC0) == 0x80)) {
        pos--;
    }
    return pos;
}

static int inline_edit_char_width(const struct browser *b, const char *text,
                                     int pos, int end)
{
    const struct font *f = inline_edit_font(b);
    if (b->inline_edit_control != NULL &&
        b->inline_edit_control->kind == FC_PASSWORD) {
        return font_text_width(f, "*", 1);
    }
    int n = inline_cp_next(text, end, pos) - pos;
    return font_text_width(f, text + pos, n);
}

static int inline_edit_measure(const struct browser *b, int start, int end)
{
    if (start < 0) {
        start = 0;
    }
    if (end > (int)b->inline_edit_len) {
        end = (int)b->inline_edit_len;
    }
    if (end <= start) {
        return 0;
    }
    if (b->inline_edit_control != NULL &&
        b->inline_edit_control->kind == FC_PASSWORD) {
        const struct font *f = inline_edit_font(b);
        int sw = font_text_width(f, "*", 1);
        int count = 0;
        int pos = start;
        while (pos < end) {
            pos = inline_cp_next(b->inline_edit_text, end, pos);
            count++;
        }
        return count * sw;
    }
    return font_text_width(inline_edit_font(b), b->inline_edit_text + start,
                           end - start);
}

static void inline_edit_free_lines(struct browser *b)
{
    DMFM_FREE(b->inline_edit_lines);
    b->inline_edit_lines = NULL;
    b->inline_edit_nlines = 0;
    b->inline_edit_lines_cap = 0;
    b->inline_edit_layout_width = -1;
}

static bool inline_edit_add_line(struct browser *b, int start, int end, int next,
                                    int width)
{
    if (b->inline_edit_nlines >= b->inline_edit_lines_cap) {
        int cap = b->inline_edit_lines_cap == 0 ? 8
                                                    : b->inline_edit_lines_cap * 2;
        struct inline_edit_line *lines = dmfm_realloc(
            b->inline_edit_lines, (size_t)cap * sizeof(*lines));
        if (lines == NULL) {
            return false;
        }
        b->inline_edit_lines = lines;
        b->inline_edit_lines_cap = cap;
    }
    struct inline_edit_line *line = &b->inline_edit_lines[b->inline_edit_nlines++];
    line->start = start;
    line->end = end;
    line->next = next;
    line->width = width;
    return true;
}

static void inline_edit_rebuild_lines(struct browser *b, int inner_w)
{
    if (b == NULL || !b->inline_edit_active) {
        return;
    }
    if (b->inline_edit_layout_width == inner_w &&
        b->inline_edit_lines != NULL) {
        return;
    }
    if (inner_w < 1) {
        inner_w = 1;
    }
    inline_edit_free_lines(b);
    b->inline_edit_layout_width = inner_w;
    const char *buf = b->inline_edit_text != NULL ? b->inline_edit_text : "";
    int len = (int)b->inline_edit_len;
    bool wrap = b->inline_edit_control != NULL &&
                b->inline_edit_control->kind == FC_TEXTAREA;
    int line_start = 0;
    int line_w = 0;
    int pos = 0;
    while (pos < len) {
        if (buf[pos] == '\n') {
            if (!inline_edit_add_line(b, line_start, pos, pos + 1, line_w)) {
                return;
            }
            pos++;
            line_start = pos;
            line_w = 0;
            continue;
        }
        int n = inline_cp_next(buf, len, pos);
        int cw = inline_edit_char_width(b, buf, pos, len);
        if (wrap && pos > line_start && line_w + cw > inner_w) {
            if (!inline_edit_add_line(b, line_start, pos, pos, line_w)) {
                return;
            }
            line_start = pos;
            line_w = 0;
        }
        line_w += cw;
        pos = n;
    }
    if (b->inline_edit_nlines == 0 || line_start <= len) {
        if (!inline_edit_add_line(b, line_start, len, len, line_w)) {
            return;
        }
    }
}

static void inline_edit_line_of(const struct browser *b, int pos, int *line_out,
                                   int *x_out)
{
    int line_idx = 0;
    int x = 0;
    if (pos < 0) {
        pos = 0;
    }
    if (pos > (int)b->inline_edit_len) {
        pos = (int)b->inline_edit_len;
    }
    for (int i = 0; i < b->inline_edit_nlines; i++) {
        const struct inline_edit_line *line = &b->inline_edit_lines[i];
        if (pos >= line->start && pos < line->end) {
            line_idx = i;
            x = inline_edit_measure(b, line->start, pos);
            break;
        }
        if (pos == line->end) {
            if (line->next > line->end) {
                line_idx = i;
                x = inline_edit_measure(b, line->start, pos);
            } else if (i + 1 < b->inline_edit_nlines &&
                       b->inline_edit_lines[i + 1].start == line->end) {
                continue;
            } else {
                line_idx = i;
                x = inline_edit_measure(b, line->start, pos);
            }
            break;
        }
        if (i == b->inline_edit_nlines - 1) {
            line_idx = i;
            x = inline_edit_measure(b, line->start, pos);
        }
    }
    if (line_out != NULL) {
        *line_out = line_idx;
    }
    if (x_out != NULL) {
        *x_out = x;
    }
}

static int inline_edit_line_offset(const struct browser *b, int line_idx, int target_x)
{
    if (line_idx < 0 || line_idx >= b->inline_edit_nlines) {
        return 0;
    }
    const struct inline_edit_line *line = &b->inline_edit_lines[line_idx];
    if (target_x <= 0) {
        return line->start;
    }
    if (target_x >= line->width) {
        return line->end;
    }
    int x = 0;
    int pos = line->start;
    while (pos < line->end) {
        int n = inline_cp_next(b->inline_edit_text, line->end, pos);
        int cw = inline_edit_char_width(b, b->inline_edit_text, pos, line->end);
        if (x + cw / 2 >= target_x) {
            return pos;
        }
        x += cw;
        pos = n;
    }
    return line->end;
}

static void inline_edit_ensure_caret(struct browser *b)
{
    if (b == NULL || !b->inline_edit_active) {
        return;
    }
    const struct draw_op *op = inline_edit_op(b);
    if (op == NULL) {
        return;
    }
    const struct font *f = inline_edit_font(b);
    int inner_w = op->w - 8 > 0 ? op->w - 8 : 1;
    int inner_h = op->h - 4 > 0 ? op->h - 4 : 1;
    inline_edit_rebuild_lines(b, inner_w);
    if (b->inline_edit_lines == NULL || b->inline_edit_nlines <= 0) {
        return;
    }
    int line_idx = 0;
    int x = 0;
    inline_edit_line_of(b, b->inline_edit_cursor, &line_idx, &x);
    if (b->inline_edit_control->kind == FC_TEXTAREA) {
        int visible = inner_h / f->line_height;
        if (visible < 1) {
            visible = 1;
        }
        if (line_idx < b->inline_edit_scroll_line) {
            b->inline_edit_scroll_line = line_idx;
        }
        if (line_idx >= b->inline_edit_scroll_line + visible) {
            b->inline_edit_scroll_line = line_idx - visible + 1;
        }
        if (b->inline_edit_scroll_line < 0) {
            b->inline_edit_scroll_line = 0;
        }
        if (b->inline_edit_nlines <= visible) {
            b->inline_edit_scroll_line = 0;
        } else if (b->inline_edit_scroll_line > b->inline_edit_nlines - visible) {
            b->inline_edit_scroll_line = b->inline_edit_nlines - visible;
        }
    } else {
        if (x < b->inline_edit_scroll_x) {
            b->inline_edit_scroll_x = x;
        }
        if (x > b->inline_edit_scroll_x + inner_w - 2) {
            b->inline_edit_scroll_x = x - (inner_w - 2);
        }
        if (b->inline_edit_scroll_x < 0) {
            b->inline_edit_scroll_x = 0;
        }
    }
    inline_edit_scroll_into_view(b);
}

static void inline_edit_scroll_into_view(struct browser *b)
{
    if (b == NULL || b->desktop_mode || !b->editing ||
        !b->inline_edit_active) {
        return;
    }
    const struct draw_op *op = inline_edit_op(b);
    if (op == NULL) {
        return;
    }
    const int margin = 4;
    int visible_top = b->viewport_y;
    int visible_bottom = b->viewport_y + b->viewport_h;
    int new_scroll = b->scroll_y;
    if (op->h <= b->viewport_h - 2 * margin) {
        int top = b->viewport_y + op->y - new_scroll;
        int bottom = top + op->h;
        if (top < visible_top + margin) {
            new_scroll = op->y - margin;
        } else if (bottom > visible_bottom - margin) {
            new_scroll = op->y + op->h - b->viewport_h + margin;
        }
    } else {
        const struct font *f = inline_edit_font(b);
        int inner_w = op->w - 8 > 0 ? op->w - 8 : 1;
        inline_edit_rebuild_lines(b, inner_w);
        int line_idx = 0;
        int x = 0;
        inline_edit_line_of(b, b->inline_edit_cursor, &line_idx, &x);
        (void)x;
        int row = line_idx - b->inline_edit_scroll_line;
        if (row < 0) {
            row = 0;
        }
        int line_top_page = op->y + 2 + row * f->line_height;
        int top = b->viewport_y + line_top_page - new_scroll;
        int bottom = top + f->line_height;
        if (top < visible_top + margin) {
            new_scroll = line_top_page - margin;
        } else if (bottom > visible_bottom - margin) {
            new_scroll = line_top_page + f->line_height - b->viewport_h + margin;
        }
    }
    if (new_scroll < 0) {
        new_scroll = 0;
    }
    if (new_scroll > b->max_scroll) {
        new_scroll = b->max_scroll;
    }
    if (new_scroll != b->scroll_y) {
        int old_scroll = b->scroll_y;
        b->scroll_y = new_scroll;
        clamp_scroll(b);
        note_scroll_change(b, old_scroll);
    }
}

static void inline_edit_touch_caret(struct browser *b, double now)
{
    b->inline_edit_caret_on = true;
    b->inline_edit_blink_at = now + 0.53;
}

static void inline_edit_damage(struct browser *b)
{
    if (b != NULL && b->inline_edit_control != NULL) {
        damage_control_op(b, b->inline_edit_control);
    } else if (b != NULL) {
        damage_viewport(b);
    }
}

static void inline_edit_free_buffers(struct browser *b)
{
    DMFM_FREE(b->inline_edit_text);
    b->inline_edit_text = NULL;
    b->inline_edit_len = 0;
    b->inline_edit_cap = 0;
    DMFM_FREE(b->inline_edit_sel_text);
    b->inline_edit_sel_text = NULL;
    inline_edit_free_lines(b);
}

static void inline_edit_reset_state(struct browser *b)
{
    if (b == NULL) {
        return;
    }
    inline_edit_free_buffers(b);
    b->inline_edit_active = false;
    b->inline_edit_control = NULL;
    b->inline_edit_cursor = 0;
    b->inline_edit_anchor = 0;
    b->inline_edit_scroll_x = 0;
    b->inline_edit_scroll_line = 0;
    b->inline_edit_caret_on = false;
    b->inline_edit_blink_at = 0.0;
    b->inline_edit_selecting = false;
    b->inline_edit_a_down = false;
    b->inline_edit_a_long_fired = false;
    b->inline_edit_a_focus_press = false;
    b->inline_edit_a_press_at = 0.0;
    b->edit_control = NULL;
}

static void inline_edit_close_osk(struct browser *b)
{
    if (b == NULL || b->desktop_mode || !b->editing) {
        return;
    }
    b->editing = false;
    browser_sync_viewport_for_osk(b);
    b->edit_control = NULL;
    b->edit_url[0] = '\0';
    b->edit_cursor = 0;
    b->osk_shift = false;
    damage_status_bar(b);
    damage_osk_panel(b);
    damage_pointer_redraw(b);
}

static void clipboard_free(struct browser *b)
{
    if (b == NULL) {
        return;
    }
    DMFM_FREE(b->clipboard_text);
    b->clipboard_text = NULL;
    b->clipboard_len = 0;
    b->clipboard_cap = 0;
}

static void clipboard_copy(struct browser *b, const char *text, size_t len)
{
    if (b == NULL) {
        return;
    }
    if (text == NULL) {
        text = "";
        len = 0;
    }
    if (len > INLINE_CLIPBOARD_MAX - 1) {
        len = INLINE_CLIPBOARD_MAX - 1;
    }
    if (len + 1 > b->clipboard_cap) {
        size_t cap = b->clipboard_cap == 0 ? 64 : b->clipboard_cap * 2;
        while (cap < len + 1) {
            cap *= 2;
        }
        if (cap > INLINE_CLIPBOARD_MAX) {
            cap = INLINE_CLIPBOARD_MAX;
        }
        char *buf = dmfm_realloc(b->clipboard_text, cap);
        if (buf == NULL) {
            return;
        }
        b->clipboard_text = buf;
        b->clipboard_cap = cap;
    }
    if (len > 0) {
        dmfm_memcpy(b->clipboard_text, text, len);
    }
    b->clipboard_text[len] = '\0';
    b->clipboard_len = len;
}

static void inline_edit_sel_range(const struct browser *b, int *start, int *end)
{
    int a = b->inline_edit_cursor;
    int c = b->inline_edit_anchor;
    if (a > c) {
        int t = a;
        a = c;
        c = t;
    }
    *start = a;
    *end = c;
}

static bool inline_edit_reserve(struct browser *b, size_t need)
{
    if (need + 1 > INLINE_EDIT_MAX) {
        return false;
    }
    if (need + 1 <= b->inline_edit_cap) {
        return true;
    }
    size_t cap = b->inline_edit_cap == 0 ? 64 : b->inline_edit_cap * 2;
    while (cap < need + 1) {
        cap *= 2;
    }
    if (cap > INLINE_EDIT_MAX) {
        cap = INLINE_EDIT_MAX;
    }
    char *buf = dmfm_realloc(b->inline_edit_text, cap);
    if (buf == NULL) {
        return false;
    }
    b->inline_edit_text = buf;
    b->inline_edit_cap = cap;
    return true;
}

static void inline_edit_delete_range(struct browser *b, int start, int end, double now)
{
    int len = (int)b->inline_edit_len;
    if (start < 0) {
        start = 0;
    }
    if (end > len) {
        end = len;
    }
    if (end <= start) {
        return;
    }
    dmfm_memmove(b->inline_edit_text + start, b->inline_edit_text + end,
                 (size_t)(len - end) + 1);
    b->inline_edit_len -= (size_t)(end - start);
    b->inline_edit_cursor = start;
    b->inline_edit_anchor = start;
    DMFM_FREE(b->inline_edit_sel_text);
    b->inline_edit_sel_text = NULL;
    inline_edit_free_lines(b);
    inline_edit_touch_caret(b, now);
    inline_edit_ensure_caret(b);
    inline_edit_damage(b);
}

static void inline_edit_insert_internal(struct browser *b, const char *text,
                                           size_t text_len, double now)
{
    if (b == NULL || !b->inline_edit_active || text == NULL || text_len == 0) {
        return;
    }
    bool single = b->inline_edit_control->kind != FC_TEXTAREA;
    char *clean = NULL;
    if (single) {
        clean = dmfm_malloc(text_len);
        if (clean == NULL) {
            return;
        }
        size_t out = 0;
        for (size_t i = 0; i < text_len; i++) {
            char ch = text[i];
            clean[out++] = (ch == '\r' || ch == '\n') ? ' ' : ch;
        }
        text = clean;
        text_len = out;
    }
    int sel_start = 0;
    int sel_end = 0;
    inline_edit_sel_range(b, &sel_start, &sel_end);
    if (sel_end > sel_start) {
        int len = (int)b->inline_edit_len;
        dmfm_memmove(b->inline_edit_text + sel_start,
                     b->inline_edit_text + sel_end,
                     (size_t)(len - sel_end) + 1);
        b->inline_edit_len -= (size_t)(sel_end - sel_start);
    }
    int len = (int)b->inline_edit_len;
    if (text_len > INLINE_EDIT_MAX - 1 - (size_t)len - (size_t)sel_start) {
        text_len = INLINE_EDIT_MAX - 1 - (size_t)len - (size_t)sel_start;
    }
    if (text_len > 0 && inline_edit_reserve(b, (size_t)len + text_len)) {
        dmfm_memmove(b->inline_edit_text + sel_start + (int)text_len,
                     b->inline_edit_text + sel_start,
                     (size_t)(len - sel_start) + 1);
        dmfm_memcpy(b->inline_edit_text + sel_start, text, text_len);
        b->inline_edit_len += text_len;
        b->inline_edit_cursor = sel_start + (int)text_len;
        b->inline_edit_anchor = b->inline_edit_cursor;
        DMFM_FREE(b->inline_edit_sel_text);
        b->inline_edit_sel_text = NULL;
        inline_edit_free_lines(b);
        inline_edit_touch_caret(b, now);
        inline_edit_ensure_caret(b);
        inline_edit_damage(b);
    }
    DMFM_FREE(clean);
}

static void inline_edit_commit_internal(struct browser *b, double now)
{
    if (b == NULL || !b->inline_edit_active) {
        return;
    }
    struct form_control *control = b->inline_edit_control;
    bool changed = true;
    const char *old = control->value != NULL ? control->value : "";
    if (strlen(old) == b->inline_edit_len && b->inline_edit_len > 0 &&
        memcmp(old, b->inline_edit_text, b->inline_edit_len) == 0) {
        changed = false;
    } else if (strlen(old) == 0 && b->inline_edit_len == 0) {
        changed = false;
    }
    if (changed && b->inline_edit_text != NULL) {
        form_control_set_value(control, b->inline_edit_text);
    }
    struct form_control *blur_control = control;
    inline_edit_reset_state(b);
    inline_edit_close_osk(b);
    damage_control_op(b, blur_control);
    if (changed) {
        browser_dispatch_control_event(b, "change", blur_control);
        set_status(b, now, "Field updated");
    }
    browser_dispatch_control_event(b, "blur", blur_control);
}

static void inline_edit_cancel_internal(struct browser *b, double now)
{
    if (b == NULL || !b->inline_edit_active) {
        return;
    }
    struct form_control *control = b->inline_edit_control;
    inline_edit_reset_state(b);
    inline_edit_close_osk(b);
    damage_control_op(b, control);
    browser_dispatch_control_event(b, "blur", control);
    set_status(b, now, "Field edit cancelled");
}

static bool inline_edit_point_pos(struct browser *b, int x, int y, int *pos_out)
{
    const struct draw_op *op = inline_edit_op(b);
    if (op == NULL || b->inline_edit_control == NULL) {
        return false;
    }
    const struct font *f = inline_edit_font(b);
    int inner_x = op->x + 4;
    int inner_y = op->y + 2;
    int inner_w = op->w - 8 > 0 ? op->w - 8 : 1;
    int inner_h = op->h - 4 > 0 ? op->h - 4 : 1;
    inline_edit_rebuild_lines(b, inner_w);
    if (b->inline_edit_lines == NULL || b->inline_edit_nlines <= 0) {
        return false;
    }
    int line_idx = 0;
    int target_x = x - inner_x;
    if (b->inline_edit_control->kind == FC_TEXTAREA) {
        int visible = inner_h / f->line_height;
        if (visible < 1) {
            visible = 1;
        }
        int row = (y + b->scroll_y - inner_y) / f->line_height;
        if (row < 0) {
            row = 0;
        }
        if (row >= visible) {
            row = visible - 1;
        }
        line_idx = b->inline_edit_scroll_line + row;
        if (line_idx < 0) {
            line_idx = 0;
        }
        if (line_idx >= b->inline_edit_nlines) {
            line_idx = b->inline_edit_nlines - 1;
        }
    } else {
        target_x += b->inline_edit_scroll_x;
    }
    int pos = inline_edit_line_offset(b, line_idx, target_x);
    if (pos_out != NULL) {
        *pos_out = pos;
    }
    return true;
}

static bool inline_edit_begin_internal(struct browser *b, struct form_control *control,
                                          int x, int y, bool has_point, double now)
{
    if (b == NULL || control == NULL || control->disabled ||
        !inline_edit_field_kind(control->kind)) {
        return false;
    }
    if (b->inline_edit_active) {
        if (b->inline_edit_control == control) {
            if (has_point) {
                int pos = 0;
                if (inline_edit_point_pos(b, x, y, &pos)) {
                    b->inline_edit_cursor = pos;
                    b->inline_edit_anchor = pos;
                    DMFM_FREE(b->inline_edit_sel_text);
                    b->inline_edit_sel_text = NULL;
                    inline_edit_touch_caret(b, now);
                    inline_edit_ensure_caret(b);
                    inline_edit_damage(b);
                }
            }
            return true;
        }
        inline_edit_commit_internal(b, now);
    }
    if (control->disabled || !inline_edit_field_kind(control->kind)) {
        return false;
    }
    desktop_selection_reset(b);
    inline_edit_free_buffers(b);
    size_t len = control->value != NULL ? strlen(control->value) : 0;
    if (len >= INLINE_EDIT_MAX) {
        len = INLINE_EDIT_MAX - 1;
    }
    if (!inline_edit_reserve(b, len)) {
        return false;
    }
    if (len > 0) {
        dmfm_memcpy(b->inline_edit_text, control->value, len);
    }
    b->inline_edit_text[len] = '\0';
    b->inline_edit_len = len;
    if (control->kind != FC_TEXTAREA) {
        for (size_t i = 0; i < len; i++) {
            if (b->inline_edit_text[i] == '\r' ||
                b->inline_edit_text[i] == '\n') {
                b->inline_edit_text[i] = ' ';
            }
        }
    }
    b->inline_edit_active = true;
    b->inline_edit_control = control;
    b->edit_control = control;
    b->inline_edit_selecting = false;
    b->inline_edit_a_down = false;
    b->inline_edit_a_long_fired = false;
    b->inline_edit_a_focus_press = false;
    b->inline_edit_a_press_at = 0.0;
    b->inline_edit_cursor = (int)len;
    b->inline_edit_anchor = (int)len;
    b->inline_edit_scroll_x = 0;
    b->inline_edit_scroll_line = 0;
    inline_edit_touch_caret(b, now);
    inline_edit_free_lines(b);
    if (has_point) {
        int pos = 0;
        if (inline_edit_point_pos(b, x, y, &pos)) {
            b->inline_edit_cursor = pos;
            b->inline_edit_anchor = pos;
        }
    }
    inline_edit_ensure_caret(b);
    browser_dispatch_control_event(b, "focus", control);
    damage_control_op(b, control);
    return true;
}

static void inline_edit_draw_field(struct browser *b, struct canvas *c,
                                      const struct draw_op *op, int screen_y)
{
    const struct form_control *ctrl = b->inline_edit_control;
    const struct ui_theme *theme = ui_theme_at(b->theme_index);
    const struct font *f = inline_edit_font(b);
    int x = op->x;
    int y = screen_y;
    int w = op->w;
    int h = op->h;
    int inner_x = x + 4;
    int inner_y = y + 2;
    int inner_w = w - 8 > 0 ? w - 8 : 1;
    int inner_h = h - 4 > 0 ? h - 4 : 1;
    inline_edit_rebuild_lines(b, inner_w);
    if (b->inline_edit_lines == NULL || b->inline_edit_nlines <= 0) {
        return;
    }
    int sel_start = 0;
    int sel_end = 0;
    inline_edit_sel_range(b, &sel_start, &sel_end);
    bool password = ctrl->kind == FC_PASSWORD;
    bool textarea = ctrl->kind == FC_TEXTAREA;
    if (textarea) {
        int visible = inner_h / f->line_height;
        if (visible < 1) {
            visible = 1;
        }
        for (int row = 0; row < visible; row++) {
            int li = b->inline_edit_scroll_line + row;
            if (li < 0 || li >= b->inline_edit_nlines) {
                break;
            }
            const struct inline_edit_line *line = &b->inline_edit_lines[li];
            int baseline = inner_y + row * f->line_height + f->ascent;
            int len = line->end - line->start;
            if (len > 0) {
                int s0 = sel_start > line->start ? sel_start : line->start;
                int s1 = sel_end < line->end ? sel_end : line->end;
                if (s1 > s0) {
                    int x0 = inner_x + inline_edit_measure(b, line->start, s0);
                    int x1 = inner_x + inline_edit_measure(b, line->start, s1);
                    canvas_fill_rect(c, x0, baseline - f->ascent, x1 - x0,
                                     f->line_height, theme->accent);
                }
                font_draw_text(c, f, inner_x, baseline,
                               b->inline_edit_text + line->start, len,
                               theme->control_fg);
            }
        }
    } else {
        const struct inline_edit_line *line = &b->inline_edit_lines[0];
        int baseline = y + (h - f->line_height) / 2 + f->ascent;
        if (baseline < y + f->ascent) {
            baseline = y + f->ascent;
        }
        int xoff = b->inline_edit_scroll_x;
        int s0 = sel_start > line->start ? sel_start : line->start;
        int s1 = sel_end < line->end ? sel_end : line->end;
        if (password) {
            int sw = font_text_width(f, "*", 1);
            int cp_index = 0;
            int sel_cp0 = -1;
            int sel_cp1 = -1;
            int pos = line->start;
            while (pos < line->end) {
                if (pos == s0) {
                    sel_cp0 = cp_index;
                }
                if (pos == s1 && sel_cp1 < 0) {
                    sel_cp1 = cp_index;
                }
                pos = inline_cp_next(b->inline_edit_text, line->end, pos);
                cp_index++;
            }
            if (s1 == line->end) {
                sel_cp1 = cp_index;
            }
            if (sel_cp0 >= 0 && sel_cp1 > sel_cp0) {
                canvas_fill_rect(c, inner_x - xoff + sel_cp0 * sw,
                                 baseline - f->ascent,
                                 (sel_cp1 - sel_cp0) * sw, f->line_height,
                                 theme->accent);
            }
            pos = line->start;
            int idx = 0;
            while (pos < line->end) {
                font_draw_text(c, f, inner_x - xoff + idx * sw, baseline, "*", 1,
                               theme->control_fg);
                pos = inline_cp_next(b->inline_edit_text, line->end, pos);
                idx++;
            }
        } else if (line->end > line->start) {
            if (s1 > s0) {
                int x0 = inner_x - xoff + inline_edit_measure(b, line->start, s0);
                int x1 = inner_x - xoff + inline_edit_measure(b, line->start, s1);
                canvas_fill_rect(c, x0, baseline - f->ascent, x1 - x0,
                                 f->line_height, theme->accent);
            }
            font_draw_text(c, f, inner_x - xoff, baseline,
                           b->inline_edit_text + line->start,
                           line->end - line->start, theme->control_fg);
        }
    }
    if (b->inline_edit_caret_on) {
        int line_idx = 0;
        int cx = 0;
        inline_edit_line_of(b, b->inline_edit_cursor, &line_idx, &cx);
        int caret_x = inner_x + cx;
        int caret_y = y + (h - f->line_height) / 2;
        if (textarea) {
            int row = line_idx - b->inline_edit_scroll_line;
            caret_y = inner_y + row * f->line_height;
        } else {
            caret_x = inner_x - b->inline_edit_scroll_x + cx;
        }
        if (!b->desktop_mode) {
            int cell_w = font_text_width(f, "M", 1);
            if (cell_w <= 0) {
                cell_w = 6;
            }
            if (line_idx >= 0 && line_idx < b->inline_edit_nlines) {
                const struct inline_edit_line *line = &b->inline_edit_lines[line_idx];
                if (b->inline_edit_cursor < line->end) {
                    cell_w = inline_edit_char_width(b, b->inline_edit_text,
                                                    b->inline_edit_cursor, line->end);
                    if (cell_w <= 0) {
                        cell_w = font_text_width(f, "M", 1);
                    }
                }
            }
            if (caret_x + cell_w > inner_x + inner_w) {
                cell_w = inner_x + inner_w - caret_x;
            }
            if (cell_w < 1) {
                cell_w = 1;
            }
            canvas_fill_rect(c, caret_x, caret_y, cell_w, f->line_height,
                             theme->accent);
        } else {
            canvas_fill_rect(c, caret_x, caret_y, 1, f->line_height,
                             theme->accent);
        }
    }
}

static void inline_edit_move_to(struct browser *b, int pos, bool extend, double now)
{
    if (b == NULL || !b->inline_edit_active) {
        return;
    }
    if (pos < 0) {
        pos = 0;
    }
    if (pos > (int)b->inline_edit_len) {
        pos = (int)b->inline_edit_len;
    }
    if (!extend) {
        b->inline_edit_anchor = pos;
    }
    b->inline_edit_cursor = pos;
    DMFM_FREE(b->inline_edit_sel_text);
    b->inline_edit_sel_text = NULL;
    inline_edit_touch_caret(b, now);
    inline_edit_ensure_caret(b);
    inline_edit_damage(b);
}

static void inline_edit_move_vertical(struct browser *b, int dir, bool extend,
                                         double now)
{
    if (b == NULL || !b->inline_edit_active ||
        b->inline_edit_control->kind != FC_TEXTAREA) {
        return;
    }
    const struct draw_op *op = inline_edit_op(b);
    if (op == NULL) {
        return;
    }
    inline_edit_rebuild_lines(b, op->w - 8 > 0 ? op->w - 8 : 1);
    if (b->inline_edit_nlines <= 0) {
        return;
    }
    int li = 0;
    int x = 0;
    inline_edit_line_of(b, b->inline_edit_cursor, &li, &x);
    int target = li + dir;
    if (target < 0 || target >= b->inline_edit_nlines) {
        return;
    }
    int pos = inline_edit_line_offset(b, target, x);
    inline_edit_move_to(b, pos, extend, now);
}

static void inline_edit_tick(struct browser *b, double now)
{
    if (b == NULL || !b->inline_edit_active) {
        return;
    }
    if (now >= b->inline_edit_blink_at) {
        b->inline_edit_caret_on = !b->inline_edit_caret_on;
        b->inline_edit_blink_at = now + 0.53;
        inline_edit_damage(b);
    }
    if (!b->desktop_mode && b->inline_edit_a_down &&
        !b->inline_edit_a_long_fired &&
        now - b->inline_edit_a_press_at >= INLINE_EDIT_HOLD_SELECT_SEC) {
        b->inline_edit_a_long_fired = true;
        if (!b->inline_edit_selecting) {
            b->inline_edit_selecting = true;
            b->inline_edit_anchor = b->inline_edit_cursor;
            DMFM_FREE(b->inline_edit_sel_text);
            b->inline_edit_sel_text = NULL;
            set_status(b, now,
                       "Selection: D-pad select, L1 copy, R1 paste, X del, B exit");
            inline_edit_damage(b);
        }
    }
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
    bool editing = (b->editing && b->edit_control == ctrl) ||
                   (b->inline_edit_active && b->inline_edit_control == ctrl);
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
    if (b->inline_edit_active &&
        b->inline_edit_control == ctrl && inline_edit_field_kind(ctrl->kind)) {
        inline_edit_draw_field(b, c, op, y);
        canvas_restore_clip(c, &saved);
        return;
    }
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
            dmfm_memset(mask, '*', n);
            mask[n] = '\0';
            text = mask;
        }
        if (text[0] != '\0') {
            font_draw_text(c, ui_font, x + 4, baseline, text, -1, fg);
        }
    }
    canvas_restore_clip(c, &saved);
}


#define BROWSER_DESKTOP_SEL_BG 0x00b3d7ffu

static void desktop_selection_reset(struct browser *b)
{
    if (b == NULL) {
        return;
    }
    b->desktop_sel_active = false;
    b->desktop_sel_anchor_op = 0;
    b->desktop_sel_anchor_off = 0;
    b->desktop_sel_focus_op = 0;
    b->desktop_sel_focus_off = 0;
    DMFM_FREE(b->desktop_sel_text);
    b->desktop_sel_text = NULL;
}

static bool desktop_selection_ordered(const struct browser *b, int *start_op,
                                      int *start_off, int *end_op, int *end_off)
{
    if (b == NULL || !b->desktop_sel_active || b->layout.ops == NULL) {
        return false;
    }
    int aop = b->desktop_sel_anchor_op;
    int aoff = b->desktop_sel_anchor_off;
    int fop = b->desktop_sel_focus_op;
    int foff = b->desktop_sel_focus_off;
    if (aop < 0 || aop >= b->layout.nops || fop < 0 || fop >= b->layout.nops) {
        return false;
    }
    if (aop > fop || (aop == fop && aoff > foff)) {
        int top = aop;
        int toff = aoff;
        aop = fop;
        aoff = foff;
        fop = top;
        foff = toff;
    }
    if (aop == fop && aoff == foff) {
        return false;
    }
    if (start_op != NULL) {
        *start_op = aop;
    }
    if (start_off != NULL) {
        *start_off = aoff;
    }
    if (end_op != NULL) {
        *end_op = fop;
    }
    if (end_off != NULL) {
        *end_off = foff;
    }
    return true;
}

static int desktop_op_text_len(const struct draw_op *op)
{
    if (op == NULL || op->type != OP_TEXT || op->text == NULL) {
        return 0;
    }
    return op->len >= 0 ? op->len : (int)strlen(op->text);
}

static bool desktop_op_selected_range(const struct browser *b, int op_index,
                                      int *start_off, int *end_off)
{
    int sop, soff, eop, eoff;
    if (!desktop_selection_ordered(b, &sop, &soff, &eop, &eoff) ||
        op_index < sop || op_index > eop) {
        return false;
    }
    const struct draw_op *op = &b->layout.ops[op_index];
    int len = desktop_op_text_len(op);
    int a = op_index == sop ? soff : 0;
    int c = op_index == eop ? eoff : len;
    if (a < 0) {
        a = 0;
    }
    if (c > len) {
        c = len;
    }
    if (c <= a) {
        return false;
    }
    if (start_off != NULL) {
        *start_off = a;
    }
    if (end_off != NULL) {
        *end_off = c;
    }
    return true;
}

static bool desktop_point_to_text_pos(const struct browser *b, int x, int y,
                                      int *op_out, int *off_out)
{
    if (b == NULL || b->layout.ops == NULL || b->layout.nops <= 0) {
        return false;
    }
    int best = -1;
    long best_score = 0;
    for (int i = 0; i < b->layout.nops; i++) {
        const struct draw_op *op = &b->layout.ops[i];
        if (op->type != OP_TEXT || op->text == NULL || op->font == NULL) {
            continue;
        }
        int top = op->y - op->font->ascent - 2;
        int bottom = op->y + op->font->descent + 2;
        long vdist = 0;
        if (y < top) {
            vdist = top - y;
        } else if (y > bottom) {
            vdist = y - bottom;
        }
        long hdist = 0;
        if (x < op->x) {
            hdist = op->x - x;
        } else if (x > op->x + op->w) {
            hdist = x - (op->x + op->w);
        }
        long score = vdist * 10000L + hdist;
        if (best < 0 || score < best_score) {
            best = i;
            best_score = score;
        }
    }
    if (best < 0) {
        return false;
    }
    const struct draw_op *op = &b->layout.ops[best];
    int len = desktop_op_text_len(op);
    int off = 0;
    if (x <= op->x) {
        off = 0;
    } else if (x >= op->x + op->w) {
        off = len;
    } else {
        int target = x - op->x;
        for (int i = 1; i <= len; i++) {
            int w = font_text_width(op->font, op->text, i);
            if (w >= target) {
                off = i;
                break;
            }
            off = i;
        }
    }
    if (off < 0) {
        off = 0;
    }
    if (off > len) {
        off = len;
    }
    if (op_out != NULL) {
        *op_out = best;
    }
    if (off_out != NULL) {
        *off_out = off;
    }
    return true;
}

static void desktop_selection_append(char **buf, size_t *len, size_t *cap,
                                     const char *data, size_t n)
{
    if (n == 0) {
        return;
    }
    if (*len + n + 1 > *cap) {
        size_t new_cap = *cap ? *cap : 128;
        while (new_cap < *len + n + 1) {
            new_cap *= 2;
        }
        char *nb = dmfm_realloc(*buf, new_cap);
        if (nb == NULL) {
            return;
        }
        *buf = nb;
        *cap = new_cap;
    }
    dmfm_memcpy(*buf + *len, data, n);
    *len += n;
    (*buf)[*len] = '\0';
}

static void desktop_selection_rebuild_text(struct browser *b)
{
    DMFM_FREE(b->desktop_sel_text);
    b->desktop_sel_text = NULL;
    int sop, soff, eop, eoff;
    if (!desktop_selection_ordered(b, &sop, &soff, &eop, &eoff)) {
        b->desktop_sel_text = dmfm_strdup("");
        return;
    }
    char *buf = NULL;
    size_t len = 0;
    size_t cap = 0;
    desktop_selection_append(&buf, &len, &cap, "", 0);
    bool have_prev = false;
    int prev_y = 0;
    int prev_x_end = 0;
    for (int i = sop; i <= eop; i++) {
        int a = 0;
        int c = 0;
        if (!desktop_op_selected_range(b, i, &a, &c)) {
            continue;
        }
        const struct draw_op *op = &b->layout.ops[i];
        if (have_prev) {
            if (op->y != prev_y) {
                desktop_selection_append(&buf, &len, &cap, "\n", 1);
            } else if (op->x > prev_x_end) {
                desktop_selection_append(&buf, &len, &cap, " ", 1);
            }
        }
        desktop_selection_append(&buf, &len, &cap, op->text + a, (size_t)(c - a));
        prev_y = op->y;
        prev_x_end = op->x + op->w;
        have_prev = true;
    }
    if (buf == NULL) {
        buf = dmfm_strdup("");
    }
    b->desktop_sel_text = buf;
}

static uint32_t terminal_mix_color(uint32_t a, uint32_t b, int b_percent)
{
    if (b_percent < 0) {
        b_percent = 0;
    } else if (b_percent > 100) {
        b_percent = 100;
    }
    int a_percent = 100 - b_percent;
    int ar = (int)((a >> 16) & 0xFFu);
    int ag = (int)((a >> 8) & 0xFFu);
    int ab = (int)(a & 0xFFu);
    int br = (int)((b >> 16) & 0xFFu);
    int bg = (int)((b >> 8) & 0xFFu);
    int bb = (int)(b & 0xFFu);
    int r = (ar * a_percent + br * b_percent + 50) / 100;
    int g = (ag * a_percent + bg * b_percent + 50) / 100;
    int bl = (ab * a_percent + bb * b_percent + 50) / 100;
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)bl;
}

static uint32_t terminal_highlight(uint32_t color)
{
    return terminal_mix_color(color, 0x00FFFFFFu, 42);
}

static uint32_t terminal_shadow(uint32_t color)
{
    return terminal_mix_color(color, 0x00000000u, 52);
}

enum terminal_button_kind {
    TERM_BUTTON_WINDOWMENU = 0,
    TERM_BUTTON_MINIMIZE,
    TERM_BUTTON_MAXIMIZE,
};

static void draw_terminal_button_face(struct canvas *c,
                                      const struct ui_theme *theme,
                                      int bx, int by, int btn)
{
    uint32_t bg = theme->button_bg;
    uint32_t hi = terminal_highlight(bg);
    uint32_t sh = terminal_shadow(bg);
    canvas_fill_rect(c, bx, by, btn, btn, bg);
    canvas_rect(c, bx, by, btn, btn, theme->button_border);
    if (btn <= 2) {
        return;
    }
    int bevel = layout_window_button_bevel(btn);
    int inner = btn - 2;
    if (bevel * 2 >= inner) {
        bevel = inner > 1 ? inner / 2 : 1;
    }
    if (bevel < 1) {
        bevel = 1;
    }
    canvas_fill_rect(c, bx + 1, by + 1, inner, bevel, hi);
    canvas_fill_rect(c, bx + 1, by + 1, bevel, inner, hi);
    canvas_fill_rect(c, bx + 1, by + btn - 1 - bevel, inner, bevel, sh);
    canvas_fill_rect(c, bx + btn - 1 - bevel, by + 1, bevel, inner, sh);
}

static void draw_terminal_windowmenu_glyph(struct canvas *c,
                                           const struct ui_theme *theme,
                                           int wx, int wy, int ww, int wh)
{
    int bar_w = ww - 4;
    if (bar_w < 3) {
        bar_w = ww;
    }
    if (bar_w > 8) {
        bar_w = 8;
    }
    if (bar_w < 1) {
        bar_w = 1;
    }
    int bar_h = wh >= 10 ? 2 : 1;
    if (bar_h > wh) {
        bar_h = wh;
    }
    if (bar_h < 1) {
        bar_h = 1;
    }
    int x0 = wx + (ww - bar_w) / 2;
    int y0 = wy + (wh - bar_h) / 2;
    canvas_fill_rect(c, x0, y0, bar_w, bar_h, theme->button_fg);
}

static void draw_terminal_beveled_square(struct canvas *c,
                                         const struct ui_theme *theme,
                                         int x, int y, int size,
                                         bool pressed)
{
    if (size <= 0) {
        return;
    }
    uint32_t bg = theme->button_bg;
    uint32_t hi = terminal_highlight(bg);
    uint32_t sh = terminal_shadow(bg);
    if (pressed) {
        x += 1;
        y += 1;
    }
    canvas_fill_rect(c, x, y, size, size, bg);
    if (size == 1) {
        canvas_pixel(c, x, y, pressed ? sh : hi);
        return;
    }
    uint32_t top_left = pressed ? sh : hi;
    uint32_t bottom_right = pressed ? hi : sh;
    canvas_fill_rect(c, x, y, size, 1, top_left);
    canvas_fill_rect(c, x, y, 1, size, top_left);
    canvas_fill_rect(c, x, y + size - 1, size, 1, bottom_right);
    canvas_fill_rect(c, x + size - 1, y, 1, size, bottom_right);
}

static void draw_terminal_center_square(struct canvas *c,
                                        const struct ui_theme *theme,
                                        int wx, int wy, int ww, int wh,
                                        int size)
{
    if (size > ww) {
        size = ww;
    }
    if (size > wh) {
        size = wh;
    }
    if (size < 1) {
        return;
    }
    int x0 = wx + (ww - size) / 2;
    int y0 = wy + (wh - size) / 2;
    draw_terminal_beveled_square(c, theme, x0, y0, size, false);
}

static void draw_terminal_button(struct canvas *c,
                                 const struct ui_theme *theme,
                                 int bx, int by, int btn,
                                 enum terminal_button_kind kind)
{
    draw_terminal_button_face(c, theme, bx, by, btn);
    int inset = layout_window_button_inset(btn);
    int wx = bx + inset;
    int wy = by + inset;
    int ww = btn - 2 * inset;
    int wh = ww;
    if (ww < 1 || wh < 1) {
        return;
    }
    struct canvas_clip saved;
    canvas_get_clip(c, &saved);
    canvas_intersect_clip(c, wx, wy, ww, wh);
    if (c->clip_w > 0 && c->clip_h > 0) {
        if (kind == TERM_BUTTON_WINDOWMENU) {
            draw_terminal_windowmenu_glyph(c, theme, wx, wy, ww, wh);
        } else if (kind == TERM_BUTTON_MINIMIZE) {
            draw_terminal_center_square(c, theme, wx, wy, ww, wh,
                                        layout_window_minimize_inner_size(btn));
        } else {
            draw_terminal_center_square(c, theme, wx, wy, ww, wh,
                                        layout_window_maximize_inner_size(btn));
        }
    }
    canvas_restore_clip(c, &saved);
}

struct terminal_title_span {
    int prefix_len;
    int prefix_w;
    bool ellipsis;
    int ellipsis_w;
    int total_w;
};

static void terminal_title_span(const struct font *font, const char *text,
                                int len, int max_w,
                                struct terminal_title_span *span)
{
    span->prefix_len = 0;
    span->prefix_w = 0;
    span->ellipsis = false;
    span->ellipsis_w = 0;
    span->total_w = 0;
    if (font == NULL || text == NULL || len <= 0 || max_w <= 0) {
        return;
    }
    int full_w = font_text_width(font, text, len);
    if (full_w <= max_w) {
        span->prefix_len = len;
        span->prefix_w = full_w;
        span->total_w = full_w;
        return;
    }
    int ell_w = font_text_width(font, "...", -1);
    if (ell_w > max_w) {
        return;
    }
    span->ellipsis = true;
    span->ellipsis_w = ell_w;
    int target = max_w - ell_w;
    const char *p = text;
    const char *end = text + len;
    int w = 0;
    while (p < end && *p != '\0') {
        const char *next = p;
        uint32_t cp = utf8_decode(&next);
        if (next > end) {
            next = end;
        }
        int adv = font_advance(font, cp);
        if (w + adv > target) {
            break;
        }
        w += adv;
        p = next;
        if (p >= end) {
            break;
        }
    }
    span->prefix_len = (int)(p - text);
    span->prefix_w = w;
    span->total_w = w + ell_w;
}

static void draw_terminal_title(struct canvas *c, const struct font *font,
                                const struct ui_theme *theme,
                                const struct draw_op *op,
                                int track_x, int track_y, int track_w,
                                int track_h)
{
    if (track_w <= 0 || track_h <= 0 || op->text == NULL || op->len <= 0) {
        return;
    }
    struct terminal_title_span span;
    terminal_title_span(font, op->text, op->len, track_w, &span);
    if (span.total_w <= 0) {
        return;
    }
    struct canvas_clip saved;
    canvas_get_clip(c, &saved);
    canvas_intersect_clip(c, track_x, track_y, track_w, track_h);
    if (c->clip_w > 0 && c->clip_h > 0) {
        int tx = track_x + (track_w - span.total_w) / 2;
        int baseline = track_y + (track_h - font->line_height) / 2 +
                       font->ascent;
        uint32_t shadow = terminal_shadow(theme->chrome_bg);
        if (span.prefix_len > 0) {
            font_draw_text(c, font, tx + 1, baseline + 1, op->text,
                           span.prefix_len, shadow);
            font_draw_text(c, font, tx, baseline, op->text,
                           span.prefix_len, theme->chrome_text);
        }
        if (span.ellipsis) {
            int ex = tx + span.prefix_w;
            font_draw_text(c, font, ex + 1, baseline + 1, "...", -1,
                           shadow);
            font_draw_text(c, font, ex, baseline, "...", -1,
                           theme->chrome_text);
        }
    }
    canvas_restore_clip(c, &saved);
}

static void draw_terminal_window(struct browser *b, struct canvas *c,
                                 const struct draw_op *op, int y)
{
    const struct ui_theme *theme = ui_theme_at(b->theme_index);
    const struct font *f = op->font != NULL ? op->font
                                            : layout_fonts_for_family(
                                                  b->text_size, b->font_family)
                                                  ->small_bold;
    int x = op->x;
    int w = op->w;
    int h = op->h;
    if (w <= 0 || h <= 0) {
        return;
    }
    struct canvas_clip saved;
    canvas_get_clip(c, &saved);
    int border = LAYOUT_WINDOW_BORDER;
    int title_h = layout_window_title_height(f);
    if (title_h > h - 2 * border) {
        title_h = h - 2 * border;
    }
    if (title_h < f->line_height) {
        title_h = f->line_height;
    }
    int ix = x + border;
    int iy = y + border;
    int iw = w - 2 * border;
    int ih = h - 2 * border;
    if (iw <= 0 || ih <= 0) {
        canvas_restore_clip(c, &saved);
        return;
    }

    uint32_t outer = terminal_mix_color(theme->chrome_bg, 0x00000000u, 70);
    uint32_t matte = theme->chrome_bg2;
    uint32_t matte_hi = terminal_highlight(matte);
    uint32_t matte_sh = terminal_shadow(matte);
    uint32_t title_fill = theme->chrome_bg;
    uint32_t title_hi = terminal_highlight(title_fill);
    uint32_t title_sh = terminal_shadow(title_fill);

    /* Outer dark perimeter grounds the raised resize matte. */
    canvas_fill_rect(c, x, y, w, h, outer);
    if (w > 2 && h > 2) {
        canvas_fill_rect(c, x + 1, y + 1, w - 2, h - 2, matte);
        int matte_bevel = border - 1;
        if (matte_bevel > 4) {
            matte_bevel = 4;
        }
        for (int i = 0; i < matte_bevel; i++) {
            canvas_fill_rect(c, x + 1 + i, y + 1, w - 2 - 2 * i, 1,
                             matte_hi);
            canvas_fill_rect(c, x + 1, y + 1 + i, 1, h - 2 - 2 * i,
                             matte_hi);
        }
        for (int i = 0; i < matte_bevel; i++) {
            canvas_fill_rect(c, x + 1 + i, y + h - 2 - i, w - 2 - 2 * i, 1,
                             matte_sh);
            canvas_fill_rect(c, x + w - 2 - i, y + 1 + i, 1, h - 2 - 2 * i,
                             matte_sh);
        }
        /* Angled miter seams at the top corners mark the resize grips. */
        for (int i = 0; i < 2; i++) {
            canvas_pixel(c, x + 1 + i, y + 1 + i, outer);
            canvas_pixel(c, x + w - 2 - i, y + 1 + i, outer);
        }
    }

    canvas_fill_rect(c, ix, iy, iw, ih, theme->pre_bg);

    /* Title bar vertical stack: highlight bevel, fill band, shadow bevel,
       inner crease above the client area. */
    canvas_fill_rect(c, ix, iy, iw, title_h, title_fill);
    int bevel = LAYOUT_WINDOW_TITLE_BEVEL;
    if (bevel * 2 + LAYOUT_WINDOW_TITLE_CREASE > title_h) {
        bevel = 1;
    }
    int fill_y = iy + bevel;
    int fill_h = title_h - 2 * bevel - LAYOUT_WINDOW_TITLE_CREASE;
    if (fill_h < 1) {
        fill_h = 1;
    }
    canvas_fill_rect(c, ix, iy, iw, bevel, title_hi);
    canvas_fill_rect(c, ix, fill_y, iw, fill_h, title_fill);
    canvas_fill_rect(c, ix, fill_y + fill_h, iw, bevel, title_sh);
    canvas_fill_rect(c, ix, iy + title_h - LAYOUT_WINDOW_TITLE_CREASE, iw,
                     LAYOUT_WINDOW_TITLE_CREASE, outer);

    if (ih > title_h) {
        int cy = iy + title_h;
        int ch = ih - title_h;
        canvas_fill_rect(c, ix, cy, 1, ch, theme->pre_border);
        canvas_fill_rect(c, ix + iw - 1, cy, 1, ch, theme->pre_border);
        canvas_fill_rect(c, ix, iy + ih - 1, iw, 1, theme->pre_border);
    }

    int btn = layout_window_button_size(f);
    if (btn > fill_h) {
        btn = fill_h;
    }
    if (btn < 1) {
        btn = 1;
    }
    int btn_y = fill_y + (fill_h - btn) / 2;
    int opt_x = ix + LAYOUT_WINDOW_BUTTON_MARGIN;
    int max_x = ix + iw - LAYOUT_WINDOW_BUTTON_MARGIN - btn;
    int min_x = max_x - LAYOUT_WINDOW_BUTTON_GAP - btn;
    int track_x = opt_x + btn + LAYOUT_WINDOW_BUTTON_GAP;
    int track_right = min_x - LAYOUT_WINDOW_BUTTON_GAP;
    int track_w = track_right - track_x;
    draw_terminal_title(c, f, theme, op, track_x, fill_y, track_w, fill_h);

    struct canvas_clip title_clip;
    canvas_get_clip(c, &title_clip);
    canvas_intersect_clip(c, ix, iy, iw, title_h);
    if (c->clip_w > 0 && c->clip_h > 0) {
        draw_terminal_button(c, theme, opt_x, btn_y, btn,
                             TERM_BUTTON_WINDOWMENU);
        draw_terminal_button(c, theme, min_x, btn_y, btn,
                             TERM_BUTTON_MINIMIZE);
        draw_terminal_button(c, theme, max_x, btn_y, btn,
                             TERM_BUTTON_MAXIMIZE);
    }
    canvas_restore_clip(c, &title_clip);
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

    if (b->viewer.active && b->viewer.image != NULL) {
        const struct image *img = b->viewer.image;
        canvas_fill_rect(c, vx, vy, vw, vh, theme->page_bg);
        if (img->pixels != NULL && img->src_width > 0 && img->src_height > 0 &&
            image_pixel_width(img) > 0 && image_pixel_height(img) > 0) {
            int dw = 1;
            int dh = 1;
            viewer_dimensions(b, &dw, &dh);
            canvas_blit_image(c, img->pixels, image_pixel_width(img),
                              image_pixel_height(img), vx + b->viewer.pan_x,
                              vy + b->viewer.pan_y, dw, dh);
        }
        canvas_restore_clip(c, &saved);
        return;
    }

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
                op->image->src_height > 0 && image_pixel_width(op->image) > 0 &&
                image_pixel_height(op->image) > 0) {
                canvas_blit_image(c, op->image->pixels, image_pixel_width(op->image),
                                  image_pixel_height(op->image), op->x, y, op->w, op->h);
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
        } else if (op->type == OP_WINDOW) {
            if (op->x + op->w <= cx0 || op->x >= cx1 || y + op->h <= cy0 || y >= cy1) {
                continue;
            }
            draw_terminal_window(b, c, op, y);
        }
    }

    if (b->find_active && b->nfind_matches > 0) {
        for (int mi = 0; mi < b->nfind_matches; mi++) {
            const struct find_match *m = &b->find_matches[mi];
            uint32_t bg = mi == b->find_current ? BROWSER_FIND_CURRENT_BG
                                                : BROWSER_FIND_MATCH_BG;
            for (int si = 0; si < m->nspans; si++) {
                const struct find_span *sp = &m->spans[si];
                int top = vy + sp->rect.y - b->scroll_y;
                int bottom = top + sp->rect.h;
                if (sp->rect.x + sp->rect.w <= cx0 || sp->rect.x >= cx1 ||
                    bottom <= cy0 || top >= cy1) {
                    continue;
                }
                canvas_fill_rect(c, sp->rect.x, top, sp->rect.w, sp->rect.h, bg);
                if (sp->op != NULL && sp->op->type == OP_TEXT &&
                    sp->op->font != NULL && sp->op->text != NULL) {
                    int baseline = vy + sp->op->y - b->scroll_y;
                    font_draw_text(c, sp->op->font, sp->rect.x, baseline,
                                   sp->op->text + sp->byte_start, sp->byte_len,
                                   BROWSER_FIND_FG);
                }
            }
        }
    }

    if (b->desktop_mode && desktop_selection_ordered(b, NULL, NULL, NULL, NULL)) {
        int sop, soff, eop, eoff;
        if (desktop_selection_ordered(b, &sop, &soff, &eop, &eoff)) {
            (void)soff;
            (void)eoff;
            for (int i = sop; i <= eop; i++) {
                int a = 0;
                int z = 0;
                if (!desktop_op_selected_range(b, i, &a, &z)) {
                    continue;
                }
                const struct draw_op *op = &b->layout.ops[i];
                if (op->type != OP_TEXT || op->font == NULL || op->text == NULL) {
                    continue;
                }
                int y = vy + op->y - b->scroll_y;
                int top = y - op->font->ascent - 1;
                int bottom = y + op->font->descent + 1;
                if (bottom <= cy0 || top >= cy1) {
                    continue;
                }
                int x0 = op->x + font_text_width(op->font, op->text, a);
                int x1 = op->x + font_text_width(op->font, op->text, z);
                if (x1 > x0) {
                    canvas_fill_rect(c, x0, top, x1 - x0, bottom - top,
                                     BROWSER_DESKTOP_SEL_BG);
                    font_draw_text(c, op->font, x0, y, op->text + a, z - a,
                                   op->color);
                }
            }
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
    } else if (b->viewer.active && b->viewer.image != NULL) {
        snprintf(right, sizeof(right), "%dx%d %s%d%%", b->viewer.image->src_width,
                 b->viewer.image->src_height, b->viewer.fit ? "Fit " : "",
                 viewer_percent(b));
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
    } else if (b->find_editing) {
        left = "A type DEL del Y space B find SELECT shift L2/R2 sym X cancel";
        color = theme->chrome_dim;
    } else if (b->editing) {
        if (b->edit_control != NULL) {
            left = b->inline_edit_control != NULL &&
                           b->inline_edit_control->kind == FC_TEXTAREA
                       ? "A type DEL del Y space START newline B done SELECT shift L2/R2 X cancel"
                       : "A type DEL del Y space B done SELECT shift L2/R2 sym X cancel";
        } else {
            left = "A type DEL del Y space B go SELECT shift L2/R2 sym X cancel";
        }
        color = theme->chrome_dim;
    } else if (b->viewer.active) {
        left = "D-pad pan  L2/R2 zoom  A fit  B back  SEL+Y save";
        color = theme->chrome_dim;
    } else if (b->find_active) {
        left = "START next match  B close find";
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
    } else if (b->activity != BROWSER_ACTIVITY_NONE &&
               b->activity_label[0] != '\0') {
        left = b->activity_label;
        color = theme->chrome_accent;
    } else {
        left = "D-pad move  A open  SEL+A bookmark  X find  Y address  SEL+MENU quit";
        color = theme->chrome_dim;
    }
    canvas_intersect_clip(c, 6, y0 + 1, right_x - 12, STATUS_H - 1);
    font_draw_text(c, &font_small, 6, baseline, left, -1, color);
    canvas_restore_clip(c, &saved);
}

static void draw_find_box(struct browser *b, struct canvas *c)
{
    if (b == NULL || !b->find_active || c == NULL) {
        return;
    }
    struct browser_rect r = find_box_bounds(b);
    if (r.w <= 0 || r.h <= 0 || !clip_intersects(c, r.x, r.y, r.w, r.h)) {
        return;
    }
    const struct ui_theme *theme = ui_theme_at(b->theme_index);
    canvas_fill_rect(c, r.x, r.y, r.w, r.h, theme->field_bg);
    canvas_rect(c, r.x, r.y, r.w, r.h, theme->chrome_accent);

    char text[BROWSER_FIND_MAX + 64];
    find_box_text(b, text, sizeof(text));
    int baseline = r.y + (r.h - (&font_small)->line_height) / 2 + (&font_small)->ascent;
    struct canvas_clip saved;
    canvas_get_clip(c, &saved);
    canvas_intersect_clip(c, r.x + 2, r.y + 1, r.w - 4, r.h - 2);
    font_draw_text(c, &font_small, r.x + 10, baseline, text, -1, theme->chrome_text);
    if (b->find_editing) {
        int cursor = b->edit_cursor;
        int shown_len = (int)strlen(b->edit_url);
        if (cursor > shown_len) {
            cursor = shown_len;
        }
        if (cursor < 0) {
            cursor = 0;
        }
        int caret_x = r.x + 10 +
                      font_text_width(&font_small, "Find: ", 6) +
                      font_text_width(&font_small, b->edit_url, cursor);
        canvas_fill_rect(c, caret_x, r.y + 5, 2, r.h - 10, theme->chrome_accent);
    }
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

    for (int row = 0; row < OSK_ROWS; row++) {
        int cols = osk_row_cols(row);
        for (int col = 0; col < cols; col++) {
            const struct osk_key *key = &osk_layers[b->osk_layer][row][col];
            bool selected = (row == b->osk_row && col == b->osk_col);
            int x = 0;
            int y = 0;
            int key_w = 0;
            int key_h = 0;
            osk_key_bounds(b, row, col, &x, &y, &key_w, &key_h);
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
            dmfm_memmove(dst, src, (size_t)vw * sizeof(uint32_t));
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
            dmfm_memmove(dst, src, (size_t)vw * sizeof(uint32_t));
        }
    } else {
        return false;
    }
    return true;
}

static void draw_browser_layers(struct browser *b, struct canvas *c)
{
    if (b->desktop_mode) {
        draw_content(b, c);
        return;
    }
    draw_top_bar(b, c);
    draw_content(b, c);
    if (!b->viewer.active) {
        draw_scrollbar(b, c);
    }

    if (pointer_is_visible(b) &&
        clip_intersects(c, b->viewport_x + b->pointer_x, b->viewport_y + b->pointer_y, 11,
                        16)) {
        ui_pointer_draw(c, b->viewport_x + b->pointer_x, b->viewport_y + b->pointer_y);
    }
    draw_find_box(b, c);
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
        bool can_shift = b->rendered_valid && !b->editing && !b->find_active &&
                         !b->viewer.active &&
                         delta != 0 && delta > -b->viewport_h &&
                         delta < b->viewport_h && c->width == b->screen_w &&
                         c->height == b->screen_h &&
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
            if (!b->desktop_mode) {
                damage_viewport_rect(b, b->screen_w - 6, b->viewport_y, 6,
                                     b->viewport_h);
            }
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


void browser_desktop_mouse_move(struct browser *b, int x, int y, double now)
{
    if (b == NULL) {
        return;
    }
    if (x < 0) {
        x = 0;
    }
    if (y < 0) {
        y = 0;
    }
    if (x >= b->viewport_w) {
        x = b->viewport_w > 0 ? b->viewport_w - 1 : 0;
    }
    if (y >= b->viewport_h) {
        y = b->viewport_h > 0 ? b->viewport_h - 1 : 0;
    }
    b->pointer_x = x;
    b->pointer_y = y;
    browser_update_hover(b);
    if (b->script_runtime != NULL) {
        uint32_t next_element = hovered_element_id(b);
        if (next_element != b->hover_event_element) {
            uint32_t old_element = b->hover_event_element;
            b->hover_event_element = next_element;
            if (old_element != 0) {
                browser_dispatch_event_id(b, "mouseout", old_element);
            }
            if (next_element != 0) {
                browser_dispatch_event_id(b, "mouseover", next_element);
            }
        }
    }
    (void)now;
}

struct form_control *browser_control_at(const struct browser *b, int x, int y)
{
    if (b == NULL || b->doc == NULL) {
        return NULL;
    }
    int px = b->viewport_x + x;
    int py = y + b->scroll_y;
    for (int i = b->layout.nops - 1; i >= 0; i--) {
        const struct draw_op *op = &b->layout.ops[i];
        if (op->type == OP_CONTROL && op->control != NULL &&
            px >= op->x && px < op->x + op->w && py >= op->y &&
            py < op->y + op->h) {
            return (struct form_control *)op->control;
        }
    }
    return NULL;
}

void browser_desktop_click(struct browser *b, int x, int y, double now)
{
    if (b == NULL) {
        return;
    }
    if (b->viewer.active) {
        return;
    }
    if (b->desktop_sel_active) {
        desktop_selection_reset(b);
        damage_viewport(b);
    }
    browser_desktop_mouse_move(b, x, y, now);
    struct form_control *clicked_ctrl = browser_control_at(b, x, y);
    if (b->desktop_mode && b->inline_edit_active) {
        if (clicked_ctrl != NULL &&
            clicked_ctrl == b->inline_edit_control) {
            browser_inline_edit_begin_at(b, clicked_ctrl, x, y, now);
            return;
        }
        browser_inline_edit_commit(b, now);
        browser_desktop_mouse_move(b, x, y, now);
        clicked_ctrl = browser_control_at(b, x, y);
    }
    if (b->desktop_mode && clicked_ctrl != NULL &&
        !clicked_ctrl->disabled &&
        (clicked_ctrl->kind == FC_TEXT || clicked_ctrl->kind == FC_PASSWORD ||
         clicked_ctrl->kind == FC_TEXTAREA)) {
        browser_inline_edit_begin_at(b, clicked_ctrl, x, y, now);
        return;
    }
    uint32_t click_element = hovered_element_id(b);
    if (click_element != 0 && b->script_runtime != NULL &&
        crs_runtime_has_event(b->script_runtime, "click", click_element)) {
        browser_dispatch_event_id(b, "click", click_element);
        return;
    }
    if (b->hover_href != NULL &&
        strncmp(b->hover_href, "navinet://settings", 18) == 0) {
        const char *q = strchr(b->hover_href, '?');
        apply_settings_query(b, q != NULL ? q + 1 : "", now);
    } else if (b->hover_href != NULL) {
        request_navigation(b, b->hover_href, NAV_NORMAL);
        set_status(b, now, "Opening link...");
    } else if (b->hover_control_op >= 0 && b->hover_control_op < b->layout.nops) {
        const struct draw_op *op = &b->layout.ops[b->hover_control_op];
        if (op->type == OP_CONTROL && op->control != NULL) {
            activate_form_control(b, (struct form_control *)op->control, now);
        } else {
            set_status(b, now, "No control under pointer");
        }
    } else {
        const struct image *img = image_under_pointer(b);
        if (img != NULL && img->loaded && img->pixels != NULL &&
            img->src_width > 0 && img->src_height > 0) {
            viewer_open_image(b, img, true);
        } else if (img != NULL) {
            set_status(b, now, "Image not available");
        } else {
            set_status(b, now, "No link under pointer");
        }
    }
}

bool browser_desktop_scroll(struct browser *b, int dy, double now)
{
    (void)now;
    if (b == NULL || b->viewer.active) {
        return false;
    }
    int old = b->scroll_y;
    browser_set_scroll(b, b->scroll_y + dy);
    return b->scroll_y != old;
}

void browser_desktop_selection_begin(struct browser *b, int x, int y)
{
    if (b == NULL || b->viewer.active) {
        return;
    }
    desktop_selection_reset(b);
    int op = 0;
    int off = 0;
    if (desktop_point_to_text_pos(b, x, y + b->scroll_y, &op, &off)) {
        b->desktop_sel_active = true;
        b->desktop_sel_anchor_op = op;
        b->desktop_sel_anchor_off = off;
        b->desktop_sel_focus_op = op;
        b->desktop_sel_focus_off = off;
        damage_viewport(b);
    }
}

void browser_desktop_selection_update(struct browser *b, int x, int y)
{
    if (b == NULL || !b->desktop_sel_active) {
        return;
    }
    int op = 0;
    int off = 0;
    if (desktop_point_to_text_pos(b, x, y + b->scroll_y, &op, &off)) {
        if (op != b->desktop_sel_focus_op || off != b->desktop_sel_focus_off) {
            b->desktop_sel_focus_op = op;
            b->desktop_sel_focus_off = off;
            DMFM_FREE(b->desktop_sel_text);
            b->desktop_sel_text = NULL;
            damage_viewport(b);
        }
    }
}

void browser_desktop_selection_clear(struct browser *b)
{
    if (b == NULL) {
        return;
    }
    if (b->desktop_sel_active) {
        desktop_selection_reset(b);
        damage_viewport(b);
    } else {
        desktop_selection_reset(b);
    }
}

void browser_desktop_select_all(struct browser *b)
{
    if (b == NULL || b->viewer.active || b->layout.ops == NULL) {
        return;
    }
    int first = -1;
    int last = -1;
    for (int i = 0; i < b->layout.nops; i++) {
        if (b->layout.ops[i].type == OP_TEXT &&
            desktop_op_text_len(&b->layout.ops[i]) > 0) {
            if (first < 0) {
                first = i;
            }
            last = i;
        }
    }
    desktop_selection_reset(b);
    if (first < 0 || last < 0) {
        return;
    }
    b->desktop_sel_active = true;
    b->desktop_sel_anchor_op = first;
    b->desktop_sel_anchor_off = 0;
    b->desktop_sel_focus_op = last;
    b->desktop_sel_focus_off = desktop_op_text_len(&b->layout.ops[last]);
    damage_viewport(b);
}

bool browser_desktop_selection_active(const struct browser *b)
{
    return b != NULL && desktop_selection_ordered(b, NULL, NULL, NULL, NULL);
}

const char *browser_desktop_selection_text(struct browser *b)
{
    if (b == NULL) {
        return "";
    }
    desktop_selection_rebuild_text(b);
    return b->desktop_sel_text != NULL ? b->desktop_sel_text : "";
}

void browser_desktop_select_option(struct browser *b, struct form_control *control,
                                   int index, double now)
{
    if (b == NULL || control == NULL || control->kind != FC_SELECT ||
        index < 0 || index >= control->noptions) {
        return;
    }
    form_control_select_option(control, index);
    form_control_set_value(control, form_control_selected_value(control));
    damage_control_op(b, control);
    browser_dispatch_control_event(b, "change", control);
    const char *txt = form_control_selected_text(control);
    set_status(b, now, "%s", txt[0] != '\0' ? txt : "Option selected");
}

void browser_desktop_go_back(struct browser *b, double now)
{
    if (b == NULL) {
        return;
    }
    if (b->viewer.active && b->viewer.overlay) {
        viewer_close_overlay(b);
        return;
    }
    if (b->history_index <= 0) {
        set_status(b, now, "No previous page");
        return;
    }
    request_navigation(b, b->history[b->history_index - 1], NAV_BACK);
    set_status(b, now, "Back");
}

void browser_desktop_go_forward(struct browser *b, double now)
{
    if (b == NULL) {
        return;
    }
    if (b->history_index + 1 >= b->history_count) {
        set_status(b, now, "No next page");
        return;
    }
    request_navigation(b, b->history[b->history_index + 1], NAV_FORWARD);
    set_status(b, now, "Forward");
}

void browser_desktop_reload(struct browser *b, double now)
{
    if (b == NULL) {
        return;
    }
    if (b->activity == BROWSER_ACTIVITY_LOADING) {
        set_status(b, now, "Loading...");
        return;
    }
    if (b->doc != NULL && b->doc->url != NULL && b->doc->url[0] != '\0') {
        request_navigation(b, b->doc->url, NAV_RELOAD);
        set_status(b, now, "Reloading...");
    }
}

void browser_desktop_home(struct browser *b, double now)
{
    if (b == NULL) {
        return;
    }
    request_navigation(b, "navinet://start", NAV_NORMAL);
    set_status(b, now, "Home");
}

void browser_desktop_navigate(struct browser *b, const char *url, double now)
{
    if (b == NULL || url == NULL || url[0] == '\0') {
        return;
    }
    request_navigation(b, url, NAV_NORMAL);
    set_status(b, now, "Opening...");
}

void browser_toggle_bookmark(struct browser *b, double now)
{
    if (b == NULL) {
        return;
    }
    const char *doc_url = (b->doc != NULL && b->doc->url != NULL) ? b->doc->url : "";
    struct url bookmark_url;
    char bookmark_err[64];
    bool bookmarkable =
        strncmp(doc_url, "http://", 7) == 0 ||
        strncmp(doc_url, "https://", 8) == 0 ||
        (url_parse_absolute(doc_url, &bookmark_url, bookmark_err,
                            sizeof(bookmark_err)) == 0 &&
         offline_url_is_pages(&bookmark_url));
    if (!bookmarkable) {
        set_status(b, now, "Cannot bookmark this page");
        return;
    }
    const char *title =
        (b->doc->title != NULL && b->doc->title[0] != '\0') ? b->doc->title : doc_url;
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
}

void browser_toggle_images(struct browser *b, double now)
{
    if (b == NULL) {
        return;
    }
    if (b->activity == BROWSER_ACTIVITY_LOADING) {
        set_status(b, now, "Loading...");
        return;
    }
    b->images_enabled = !b->images_enabled;
    settings_set_images_enabled(b->images_enabled);
    if (b->doc != NULL && b->doc->url != NULL && b->doc->url[0] != '\0') {
        request_navigation(b, b->doc->url, NAV_RELOAD);
    }
    set_status(b, now, b->images_enabled ? "Images on" : "Images off");
}

void browser_set_text_size_mode(struct browser *b, enum text_size_mode mode, double now)
{
    if (b == NULL || mode < TEXT_SIZE_COMPACT || mode > TEXT_SIZE_LARGE) {
        return;
    }
    if (mode != b->text_size) {
        b->text_size = mode;
        settings_set_text_size(mode);
        browser_relayout(b);
    }
    set_status(b, now, "Text size: %s", text_size_name(b->text_size));
}

void browser_request_download_current(struct browser *b, double now)
{
    if (b == NULL) {
        return;
    }
    const char *image_url = image_url_under_pointer(b);
    const char *target =
        image_url != NULL
            ? image_url
            : ((b->doc != NULL && b->doc->url != NULL) ? b->doc->url : "");
    if (strncmp(target, "http://", 7) != 0 &&
        strncmp(target, "https://", 8) != 0) {
        set_status(b, now, "Cannot download this page");
    } else if (!request_manual_download(b, target)) {
        set_status(b, now, "Download URL is too long");
    } else {
        set_status(b, now, "Downloading...");
    }
}

void browser_find_set(struct browser *b, const char *query, double now)
{
    if (b == NULL) {
        return;
    }
    size_t len = query != NULL ? strlen(query) : 0;
    if (len >= sizeof(b->find_query)) {
        len = sizeof(b->find_query) - 1;
    }
    dmfm_memcpy(b->find_query, query != NULL ? query : "", len);
    b->find_query[len] = '\0';
    b->find_editing = false;
    b->editing = false;
    browser_sync_viewport_for_osk(b);
    b->find_active = true;
    find_search(b);
    if (b->nfind_matches > 0) {
        find_scroll_to_current(b);
    }
    damage_viewport(b);
    if (b->nfind_matches <= 0) {
        set_status(b, now, "Find: no matches");
    } else {
        set_status(b, now, "Find: %d match%s%s", b->nfind_matches,
                   b->nfind_matches == 1 ? "" : "es",
                   b->find_truncated ? "+" : "");
    }
}

void browser_find_next(struct browser *b, double now)
{
    if (b == NULL || !b->find_active || b->nfind_matches <= 0) {
        return;
    }
    int old_current = b->find_current;
    damage_match_spans(b, old_current);
    b->find_current = (old_current + 1) % b->nfind_matches;
    damage_match_spans(b, b->find_current);
    find_scroll_to_current(b);
    (void)now;
}

void browser_find_close(struct browser *b, double now)
{
    find_close_results(b, now);
}

const char *browser_find_query(const struct browser *b)
{
    return b != NULL ? b->find_query : "";
}

int browser_find_count(const struct browser *b)
{
    return b != NULL ? b->nfind_matches : 0;
}

int browser_find_current(const struct browser *b)
{
    return b != NULL ? b->find_current : 0;
}

bool browser_find_truncated(const struct browser *b)
{
    return b != NULL && b->find_truncated;
}

bool browser_viewer_active(const struct browser *b)
{
    return b != NULL && b->viewer.active;
}

bool browser_viewer_overlay(const struct browser *b)
{
    return b != NULL && b->viewer.overlay;
}

void browser_viewer_zoom(struct browser *b, int direction)
{
    viewer_zoom_step(b, direction);
}

void browser_viewer_toggle_fit(struct browser *b)
{
    viewer_toggle_fit(b);
}

bool browser_viewer_pan(struct browser *b, int dx, int dy)
{
    if (!viewer_pan_by(b, dx, dy)) {
        return false;
    }
    damage_viewport(b);
    return true;
}

void browser_viewer_close(struct browser *b)
{
    if (b == NULL) {
        return;
    }
    if (b->viewer.overlay) {
        viewer_close_overlay(b);
    } else if (b->history_index > 0) {
        browser_desktop_go_back(b, b->last_now);
    } else {
        browser_desktop_home(b, b->last_now);
    }
}

const char *browser_document_url(const struct browser *b)
{
    return b != NULL && b->doc != NULL && b->doc->url != NULL ? b->doc->url : "";
}

const char *browser_document_title(const struct browser *b)
{
    return b != NULL && b->doc != NULL && b->doc->title != NULL ? b->doc->title : "";
}

const char *browser_status_text(const struct browser *b)
{
    if (b == NULL) {
        return "";
    }
    if (b->status[0] != '\0') {
        return b->status;
    }
    if (b->activity != BROWSER_ACTIVITY_NONE && b->activity_label[0] != '\0') {
        return b->activity_label;
    }
    if (b->hover_href != NULL) {
        return b->hover_href;
    }
    return "";
}

const char *browser_hover_url(const struct browser *b)
{
    return b != NULL && b->hover_href != NULL ? b->hover_href : "";
}

enum browser_activity browser_get_activity(const struct browser *b)
{
    return b != NULL ? b->activity : BROWSER_ACTIVITY_NONE;
}

int browser_history_count(const struct browser *b)
{
    return b != NULL ? b->history_count : 0;
}

int browser_history_index(const struct browser *b)
{
    return b != NULL ? b->history_index : -1;
}

const char *browser_history_url(const struct browser *b, int index)
{
    if (b == NULL || index < 0 || index >= b->history_count) {
        return "";
    }
    return b->history[index] != NULL ? b->history[index] : "";
}

enum text_size_mode browser_text_size(const struct browser *b)
{
    return b != NULL ? b->text_size : TEXT_SIZE_NORMAL;
}

int browser_theme_index(const struct browser *b)
{
    return b != NULL ? b->theme_index : 0;
}


bool browser_inline_edit_active(const struct browser *b)
{
    return b != NULL && b->inline_edit_active;
}

struct form_control *browser_inline_edit_control(const struct browser *b)
{
    return b != NULL && b->inline_edit_active ? b->inline_edit_control : NULL;
}

bool browser_inline_edit_begin(struct browser *b, struct form_control *control,
                                double now)
{
    return inline_edit_begin_internal(b, control, 0, 0, false, now);
}

bool browser_inline_edit_begin_at(struct browser *b, struct form_control *control,
                                   int x, int y, double now)
{
    return inline_edit_begin_internal(b, control, x, y, true, now);
}

void browser_inline_edit_insert(struct browser *b, const char *text, double now)
{
    inline_edit_insert_internal(b, text, text != NULL ? strlen(text) : 0, now);
}

void browser_inline_edit_backspace(struct browser *b, double now)
{
    if (b == NULL || !b->inline_edit_active) {
        return;
    }
    int s0 = 0;
    int s1 = 0;
    inline_edit_sel_range(b, &s0, &s1);
    if (s1 > s0) {
        inline_edit_delete_range(b, s0, s1, now);
        return;
    }
    if (b->inline_edit_cursor <= 0) {
        return;
    }
    int prev = inline_cp_prev(b->inline_edit_text, b->inline_edit_cursor);
    inline_edit_delete_range(b, prev, b->inline_edit_cursor, now);
}

void browser_inline_edit_delete(struct browser *b, double now)
{
    if (b == NULL || !b->inline_edit_active) {
        return;
    }
    int s0 = 0;
    int s1 = 0;
    inline_edit_sel_range(b, &s0, &s1);
    if (s1 > s0) {
        inline_edit_delete_range(b, s0, s1, now);
        return;
    }
    if (b->inline_edit_cursor >= (int)b->inline_edit_len) {
        return;
    }
    int next = inline_cp_next(b->inline_edit_text, (int)b->inline_edit_len,
                               b->inline_edit_cursor);
    inline_edit_delete_range(b, b->inline_edit_cursor, next, now);
}

bool browser_inline_edit_drag_to(struct browser *b, int x, int y, double now)
{
    if (b == NULL || !b->inline_edit_active) {
        return false;
    }
    int pos = 0;
    if (!inline_edit_point_pos(b, x, y, &pos)) {
        return false;
    }
    if (pos == b->inline_edit_cursor) {
        return false;
    }
    b->inline_edit_cursor = pos;
    DMFM_FREE(b->inline_edit_sel_text);
    b->inline_edit_sel_text = NULL;
    inline_edit_touch_caret(b, now);
    inline_edit_ensure_caret(b);
    inline_edit_damage(b);
    return true;
}

void browser_inline_edit_move_left(struct browser *b, bool extend, double now)
{
    if (b == NULL || !b->inline_edit_active) {
        return;
    }
    int s0 = 0;
    int s1 = 0;
    inline_edit_sel_range(b, &s0, &s1);
    if (!extend && s1 > s0) {
        inline_edit_move_to(b, s0, false, now);
        return;
    }
    int prev = inline_cp_prev(b->inline_edit_text, b->inline_edit_cursor);
    inline_edit_move_to(b, prev, extend, now);
}

void browser_inline_edit_move_right(struct browser *b, bool extend, double now)
{
    if (b == NULL || !b->inline_edit_active) {
        return;
    }
    int s0 = 0;
    int s1 = 0;
    inline_edit_sel_range(b, &s0, &s1);
    if (!extend && s1 > s0) {
        inline_edit_move_to(b, s1, false, now);
        return;
    }
    int next = inline_cp_next(b->inline_edit_text, (int)b->inline_edit_len,
                               b->inline_edit_cursor);
    inline_edit_move_to(b, next, extend, now);
}

void browser_inline_edit_move_up(struct browser *b, bool extend, double now)
{
    inline_edit_move_vertical(b, -1, extend, now);
}

void browser_inline_edit_move_down(struct browser *b, bool extend, double now)
{
    inline_edit_move_vertical(b, 1, extend, now);
}

void browser_inline_edit_home(struct browser *b, bool extend, double now)
{
    if (b == NULL || !b->inline_edit_active) {
        return;
    }
    const struct draw_op *op = inline_edit_op(b);
    if (op == NULL) {
        return;
    }
    inline_edit_rebuild_lines(b, op->w - 8 > 0 ? op->w - 8 : 1);
    int li = 0;
    int x = 0;
    inline_edit_line_of(b, b->inline_edit_cursor, &li, &x);
    (void)x;
    int pos = 0;
    if (li >= 0 && li < b->inline_edit_nlines) {
        pos = b->inline_edit_lines[li].start;
    }
    inline_edit_move_to(b, pos, extend, now);
}

void browser_inline_edit_end(struct browser *b, bool extend, double now)
{
    if (b == NULL || !b->inline_edit_active) {
        return;
    }
    const struct draw_op *op = inline_edit_op(b);
    if (op == NULL) {
        return;
    }
    inline_edit_rebuild_lines(b, op->w - 8 > 0 ? op->w - 8 : 1);
    int li = 0;
    int x = 0;
    inline_edit_line_of(b, b->inline_edit_cursor, &li, &x);
    (void)x;
    int pos = (int)b->inline_edit_len;
    if (li >= 0 && li < b->inline_edit_nlines) {
        pos = b->inline_edit_lines[li].end;
    }
    inline_edit_move_to(b, pos, extend, now);
}

void browser_inline_edit_select_all(struct browser *b)
{
    if (b == NULL || !b->inline_edit_active) {
        return;
    }
    b->inline_edit_anchor = 0;
    b->inline_edit_cursor = (int)b->inline_edit_len;
    DMFM_FREE(b->inline_edit_sel_text);
    b->inline_edit_sel_text = NULL;
    inline_edit_touch_caret(b, b->last_now);
    inline_edit_ensure_caret(b);
    inline_edit_damage(b);
}

const char *browser_inline_edit_selection_text(struct browser *b)
{
    if (b == NULL || !b->inline_edit_active) {
        return "";
    }
    DMFM_FREE(b->inline_edit_sel_text);
    b->inline_edit_sel_text = NULL;
    int s0 = 0;
    int s1 = 0;
    inline_edit_sel_range(b, &s0, &s1);
    size_t len = s1 > s0 ? (size_t)(s1 - s0) : 0;
    char *text = dmfm_malloc(len + 1);
    if (text == NULL) {
        return "";
    }
    if (len > 0) {
        dmfm_memcpy(text, b->inline_edit_text + s0, len);
    }
    text[len] = '\0';
    b->inline_edit_sel_text = text;
    return text;
}

const char *browser_inline_edit_text(const struct browser *b)
{
    if (b == NULL || !b->inline_edit_active || b->inline_edit_text == NULL) {
        return "";
    }
    return b->inline_edit_text;
}

void browser_inline_edit_replace_selection(struct browser *b, const char *text,
                                            double now)
{
    if (b == NULL || !b->inline_edit_active) {
        return;
    }
    size_t len = text != NULL ? strlen(text) : 0;
    if (len == 0) {
        int s0 = 0;
        int s1 = 0;
        inline_edit_sel_range(b, &s0, &s1);
        if (s1 > s0) {
            inline_edit_delete_range(b, s0, s1, now);
        }
        return;
    }
    inline_edit_insert_internal(b, text, len, now);
}

void browser_inline_edit_commit(struct browser *b, double now)
{
    inline_edit_commit_internal(b, now);
}

void browser_inline_edit_cancel(struct browser *b, double now)
{
    inline_edit_cancel_internal(b, now);
}

bool browser_inline_edit_next_field(struct browser *b, bool forward, double now)
{
    if (b == NULL || !b->inline_edit_active || b->doc == NULL) {
        return false;
    }
    struct form_control *current = b->inline_edit_control;
    struct form_control *flat_controls[512];
    int count = 0;
    for (int fi = 0; fi < b->doc->nforms; fi++) {
        struct form *form = b->doc->forms[fi];
        if (form == NULL) {
            continue;
        }
        for (int ci = 0; ci < form->ncontrols; ci++) {
            struct form_control *c = form->controls[ci];
            if (c == NULL) {
                continue;
            }
            if (count < 512) {
                flat_controls[count++] = c;
            }
        }
    }
    int cur = -1;
    for (int i = 0; i < count; i++) {
        if (flat_controls[i] == current) {
            cur = i;
            break;
        }
    }
    struct form_control *next = NULL;
    if (cur >= 0) {
        for (int step = 1; step <= count; step++) {
            int idx = forward ? (cur + step) % count : (cur - step + count * 2) % count;
            struct form_control *c = flat_controls[idx];
            if (c != current && !c->disabled && inline_edit_field_kind(c->kind)) {
                next = c;
                break;
            }
        }
    }
    inline_edit_commit_internal(b, now);
    if (next != NULL) {
        return inline_edit_begin_internal(b, next, 0, 0, false, now);
    }
    return false;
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
