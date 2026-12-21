#ifndef NAVINET_UI_BROWSER_H
#define NAVINET_UI_BROWSER_H

#include "canvas/canvas.h"
#include "doc/document.h"
#include "layout/layout.h"
#include "platform/input.h"

#include <stdbool.h>
#include <stddef.h>

struct form_control;
struct crs_runtime;
struct image;

#define BROWSER_URL_MAX 2048
#define BROWSER_FORM_BODY_MAX 4096
#define BROWSER_HISTORY_MAX 32
#define BROWSER_DAMAGE_MAX 16
#define BROWSER_FIND_MAX 128
#define BROWSER_FIND_LIMIT 1024
#define BROWSER_FIND_MATCH_BG 0x00ffd54au
#define BROWSER_FIND_CURRENT_BG 0x00ff8c00u
#define BROWSER_FIND_FG 0x00000000u

struct browser_rect {
    int x;
    int y;
    int w;
    int h;
};

struct find_span {
    const struct draw_op *op;
    int byte_start;
    int byte_len;
    struct browser_rect rect; /* page coordinates */
};

struct find_match {
    struct find_span *spans;
    int nspans;
    int capacity;
};

enum browser_nav_mode {
    NAV_NORMAL = 0,
    NAV_BACK,
    NAV_FORWARD,
    NAV_RELOAD,
};

enum browser_request_method {
    BROWSER_METHOD_GET = 0,
    BROWSER_METHOD_POST,
};

enum browser_activity {
    BROWSER_ACTIVITY_NONE = 0,
    BROWSER_ACTIVITY_LOADING,
    BROWSER_ACTIVITY_DOWNLOADING,
};

struct browser_request {
    char url[BROWSER_URL_MAX];
    enum browser_request_method method;
    bool manual_download;
    char body[BROWSER_FORM_BODY_MAX];
    size_t body_len;
};

struct inline_edit_line {
    int start;
    int end;
    int next;
    int width;
};

struct image_viewer_state {
    bool active;
    bool overlay;
    bool fit;
    const struct image *image;
    int zoom_percent;
    int fit_percent;
    int pan_x;
    int pan_y;
};

struct browser {
    struct document *doc;
    struct layout layout;
    struct image_viewer_state viewer;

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
    struct browser_rect damage[BROWSER_DAMAGE_MAX];
    int ndamage;
    int drawn_pointer_x;
    int drawn_pointer_y;
    bool drawn_pointer_visible;
    int rendered_scroll_y;
    bool rendered_valid;
    bool scroll_shift_pending;

    char status[160];
    double status_until;
    double last_now;
    double script_now;
    enum browser_activity activity;
    char activity_label[96];
    bool stop_requested;
    bool desktop_mode;
    bool inline_edit_active;
    struct form_control *inline_edit_control;
    char *inline_edit_text;
    size_t inline_edit_len;
    size_t inline_edit_cap;
    int inline_edit_cursor;
    int inline_edit_anchor;
    int inline_edit_scroll_x;
    int inline_edit_scroll_line;
    bool inline_edit_caret_on;
    double inline_edit_blink_at;
    struct inline_edit_line *inline_edit_lines;
    int inline_edit_nlines;
    int inline_edit_lines_cap;
    int inline_edit_layout_width;
    char *inline_edit_sel_text;
    bool inline_edit_selecting;
    bool inline_edit_a_down;
    bool inline_edit_a_long_fired;
    bool inline_edit_a_focus_press;
    double inline_edit_a_press_at;
    char *clipboard_text;
    size_t clipboard_len;
    size_t clipboard_cap;
    bool desktop_sel_active;
    int desktop_sel_anchor_op;
    int desktop_sel_anchor_off;
    int desktop_sel_focus_op;
    int desktop_sel_focus_off;
    char *desktop_sel_text;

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

    /* KF/QSI double-tap state for L1 (top) and R1 (bottom). */
    double l1_tap_press;
    double l1_last_tap;
    double r1_tap_press;
    double r1_last_tap;
    bool l1_tap_suppress;
    bool r1_tap_suppress;

    bool editing;
    struct form_control *edit_control; /* non-NULL when editing a form field */
    bool find_active;
    bool find_editing;
    char find_query[BROWSER_FIND_MAX];
    int find_current;
    struct find_match *find_matches;
    int nfind_matches;
    int find_capacity;
    bool find_truncated;
    char edit_url[BROWSER_URL_MAX];
    int edit_cursor;
    int osk_row;
    int osk_col;
    int osk_layer;
    bool osk_shift;

    char pending_url[BROWSER_URL_MAX];
    bool has_pending;
    enum browser_request_method pending_method;
    bool pending_manual_download;
    char pending_body[BROWSER_FORM_BODY_MAX];
    size_t pending_body_len;
    char *pending_playground_source;
    enum browser_nav_mode nav_mode;
    bool images_enabled;
    enum text_size_mode text_size;
    enum font_family font_family;
    int theme_index;

    const char *hover_href;
    int hover_op;
    int hover_control_op;

    char *history[BROWSER_HISTORY_MAX];
    int history_count;
    int history_index;

    struct crs_runtime *script_runtime;
    uint32_t hover_event_element;
};

void browser_init(struct browser *b, struct document *doc, int screen_w, int screen_h);
void browser_free(struct browser *b);
void browser_set_clock(struct browser *b, double now);
void browser_set_scroll(struct browser *b, int y);
void browser_load_document(struct browser *b, struct document *doc);
void browser_commit_document(struct browser *b, struct document *doc);
bool browser_take_request(struct browser *b, struct browser_request *out);
bool browser_take_pending(struct browser *b, char *out, size_t outlen);
const char *browser_pending_playground_source(const struct browser *b);
void browser_clear_pending_playground_source(struct browser *b);
void browser_show_status(struct browser *b, double now, const char *message);
void browser_set_activity(struct browser *b, enum browser_activity activity,
                          const char *label, double now);
bool browser_take_stop_request(struct browser *b);
void browser_open_editor(struct browser *b);
bool browser_images_enabled(const struct browser *b);

void browser_handle_key(struct browser *b, const struct key_event *ev, double now);
void browser_tick(struct browser *b, double now);
void browser_render(struct browser *b, struct canvas *c);
/* Renders pending damage clipped to its rectangles, copies the rendered rects
 * to out (up to out_max), clears the damage list and returns the rect count. */
int browser_render_damage(struct browser *b, struct canvas *c,
                          struct browser_rect *out, int out_max);
/* Marks the whole screen dirty (used on load/relayout/tests). */
void browser_invalidate_all(struct browser *b);

/* Desktop/Motif frontend support.  Desktop mode renders only page content into
 * the supplied canvas; the Motif layer supplies chrome, scrollbars and status. */
void browser_init_desktop(struct browser *b, struct document *doc, int width, int height);
void browser_set_viewport_size(struct browser *b, int width, int height);
bool browser_is_desktop(const struct browser *b);
void browser_desktop_mouse_move(struct browser *b, int x, int y, double now);
void browser_desktop_click(struct browser *b, int x, int y, double now);
bool browser_desktop_scroll(struct browser *b, int dy, double now);
void browser_desktop_selection_begin(struct browser *b, int x, int y);
void browser_desktop_selection_update(struct browser *b, int x, int y);
void browser_desktop_selection_clear(struct browser *b);
void browser_desktop_select_all(struct browser *b);
bool browser_desktop_selection_active(const struct browser *b);
const char *browser_desktop_selection_text(struct browser *b);
struct form_control *browser_control_at(const struct browser *b, int x, int y);
bool browser_inline_edit_active(const struct browser *b);
struct form_control *browser_inline_edit_control(const struct browser *b);
bool browser_inline_edit_begin(struct browser *b, struct form_control *control,
                                double now);
bool browser_inline_edit_begin_at(struct browser *b, struct form_control *control,
                                   int x, int y, double now);
void browser_inline_edit_insert(struct browser *b, const char *text, double now);
void browser_inline_edit_backspace(struct browser *b, double now);
void browser_inline_edit_delete(struct browser *b, double now);
bool browser_inline_edit_drag_to(struct browser *b, int x, int y, double now);
void browser_inline_edit_move_left(struct browser *b, bool extend, double now);
void browser_inline_edit_move_right(struct browser *b, bool extend, double now);
void browser_inline_edit_move_up(struct browser *b, bool extend, double now);
void browser_inline_edit_move_down(struct browser *b, bool extend, double now);
void browser_inline_edit_home(struct browser *b, bool extend, double now);
void browser_inline_edit_end(struct browser *b, bool extend, double now);
void browser_inline_edit_select_all(struct browser *b);
const char *browser_inline_edit_selection_text(struct browser *b);
const char *browser_inline_edit_text(const struct browser *b);
void browser_inline_edit_replace_selection(struct browser *b, const char *text,
                                            double now);
void browser_inline_edit_commit(struct browser *b, double now);
void browser_inline_edit_cancel(struct browser *b, double now);
bool browser_inline_edit_next_field(struct browser *b, bool forward, double now);
void browser_desktop_select_option(struct browser *b, struct form_control *control,
                                   int index, double now);

void browser_desktop_go_back(struct browser *b, double now);
void browser_desktop_go_forward(struct browser *b, double now);
void browser_desktop_reload(struct browser *b, double now);
void browser_desktop_home(struct browser *b, double now);
void browser_desktop_navigate(struct browser *b, const char *url, double now);
void browser_toggle_bookmark(struct browser *b, double now);
void browser_toggle_images(struct browser *b, double now);
void browser_set_text_size_mode(struct browser *b, enum text_size_mode mode, double now);
void browser_request_download_current(struct browser *b, double now);

void browser_find_set(struct browser *b, const char *query, double now);
void browser_find_next(struct browser *b, double now);
void browser_find_close(struct browser *b, double now);
const char *browser_find_query(const struct browser *b);
int browser_find_count(const struct browser *b);
int browser_find_current(const struct browser *b);
bool browser_find_truncated(const struct browser *b);

bool browser_viewer_active(const struct browser *b);
bool browser_viewer_overlay(const struct browser *b);
void browser_viewer_zoom(struct browser *b, int direction);
void browser_viewer_toggle_fit(struct browser *b);
bool browser_viewer_pan(struct browser *b, int dx, int dy);
void browser_viewer_close(struct browser *b);

const char *browser_document_url(const struct browser *b);
const char *browser_document_title(const struct browser *b);
const char *browser_status_text(const struct browser *b);
const char *browser_hover_url(const struct browser *b);
enum browser_activity browser_get_activity(const struct browser *b);
int browser_history_count(const struct browser *b);
int browser_history_index(const struct browser *b);
const char *browser_history_url(const struct browser *b, int index);
enum text_size_mode browser_text_size(const struct browser *b);
int browser_theme_index(const struct browser *b);

#endif
