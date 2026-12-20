#include "desktop/motif_ui.h"

#include "desktop/clipboard.h"
#include "desktop/icons.h"
#include "desktop/x11_surface.h"
#include "platform/dmfm.h"
#include "platform/stackless.h"
#include "form/form.h"
#include "ui/browser.h"
#include "ui/theme.h"

#include <X11/StringDefs.h>
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <Xm/CascadeB.h>
#include <Xm/DrawingA.h>
#include <Xm/Form.h>
#include <Xm/Label.h>
#include <Xm/MessageB.h>
#include <Xm/Manager.h>
#include <Xm/Primitive.h>
#include <Xm/PushB.h>
#include <Xm/RowColumn.h>
#include <Xm/ScrollBar.h>
#include <Xm/Separator.h>
#include <Xm/Text.h>
#include <Xm/TextF.h>
#include <Xm/Xm.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef NAVINET_VERSION
#define NAVINET_VERSION "dev"
#endif

enum desktop_action {
    ACT_NONE = 0,
    ACT_BACK,
    ACT_FORWARD,
    ACT_RELOAD,
    ACT_HOME,
    ACT_SEARCH,
    ACT_START,
    ACT_BOOKMARKS,
    ACT_DOWNLOAD,
    ACT_STOP,
    ACT_SECURITY,
    ACT_SETTINGS,
    ACT_PLAYGROUND,
    ACT_OFFLINE,
    ACT_GO,
    ACT_HISTORY,
    ACT_OPEN_LOCATION,
    ACT_FIND,
    ACT_FIND_RUN,
    ACT_FIND_NEXT,
    ACT_FIND_CLOSE,
    ACT_CUT,
    ACT_COPY,
    ACT_PASTE,
    ACT_SELECT_ALL,
    ACT_TEXT_COMPACT,
    ACT_TEXT_NORMAL,
    ACT_TEXT_LARGE,
    ACT_TOGGLE_IMAGES,
    ACT_TOGGLE_BOOKMARK,
    ACT_ABOUT,
    ACT_HELP,
    ACT_QUIT,
};

struct desktop_ui {
    struct desktop_controller *dc;
    struct browser *browser;
    struct browser_session *session;
    XtAppContext app;
    Display *dpy;
    int screen;
    Widget shell;
    Widget root;
    Widget menu_bar;
    Widget toolbar;
    Widget location_form;
    Widget location_text;
    Widget go_button;
    Widget history_button;
    Widget personal_bar;
    Widget page_form;
    Widget drawing;
    Widget scrollbar;
    Widget status_form;
    Widget status_label;
    Widget security_label;
    Widget logo_label;

    struct desktop_surface surface;
    struct canvas canvas;
    bool surface_ready;
    unsigned long bg;
    Pixmap icons[15];
    Pixmap logo_pixmap;
    Widget tool_buttons[16];
    int tool_icons[16];
    int shown_theme;
    uint32_t theme_bg_rgb;
    uint32_t theme_fg_rgb;
    unsigned long bg_pix;
    unsigned long fg_pix;
    unsigned long dim_pix;
    unsigned long accent_pix;
    unsigned long field_bg_pix;
    unsigned long field_border_pix;
    unsigned long scroll_track_pix;
    unsigned long scroll_thumb_pix;
    unsigned long top_pix;
    unsigned long bottom_pix;

    char shown_url[BROWSER_URL_MAX];
    char shown_status[256];
    char shown_title[256];
    int shown_scroll;
    int shown_max;
    bool syncing_scroll;

    XtIntervalId frame_timer;
    XtIntervalId job_timer;
    XtInputId job_input;
    bool have_job_timer;
    bool have_job_input;

    Widget find_dialog;
    Widget find_text;
    Widget find_status;
    Widget message_dialog;

    Widget history_menu;
    Widget select_menu;
    struct form_control *select_control;
    struct form_control *pending_select;
    Widget focus_widget;

    bool viewer_dragging;
    int drag_x;
    int drag_y;
    bool page_pressed;
    bool press_on_field;
    bool field_dragging;
    int press_x;
    int press_y;
    bool drag_selecting;
    Widget paste_widget;
    int paste_kind;
    struct form_control *paste_inline_control;
    struct desktop_clipboard clipboard;
    Atom wm_delete;
    bool quit;
};

static double ui_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1000000000.0;
}

static void label_set(Widget w, const char *text)
{
    if (w == NULL) {
        return;
    }
    XmString s = XmStringCreateLocalized((String)(text != NULL ? text : ""));
    XtVaSetValues(w, XmNlabelString, s, NULL);
    XmStringFree(s);
}

static void ui_schedule_job(struct desktop_ui *ui);
static void ui_focus_later(struct desktop_ui *ui, Widget w);
static void ui_sync_and_render(struct desktop_ui *ui);
static void ui_refresh_chrome(struct desktop_ui *ui);
static void ui_apply_theme(struct desktop_ui *ui);
static void ui_create_icons(struct desktop_ui *ui, uint32_t bg_rgb, uint32_t fg_rgb);
static void theme_apply_widget(Widget w, struct desktop_ui *ui);
static void ui_render(struct desktop_ui *ui);
static void ui_perform_action(struct desktop_ui *ui, int action);
static void shell_key_cb(Widget w, XtPointer client, XEvent *ev, Boolean *cont);
static void text_key_cb(Widget w, XtPointer client, XEvent *ev, Boolean *cont);
static void ui_render(struct desktop_ui *ui);

static void ui_focus_timeout_cb(XtPointer client, XtIntervalId *id)
{
    (void)id;
    struct desktop_ui *ui = (struct desktop_ui *)client;
    if (ui->focus_widget != NULL && XtWindow(ui->focus_widget) != 0) {
        XSetInputFocus(ui->dpy, XtWindow(ui->focus_widget), RevertToParent,
                       CurrentTime);
        XFlush(ui->dpy);
    }
}

static void ui_focus_later(struct desktop_ui *ui, Widget w)
{
    ui->focus_widget = w;
    XtAppAddTimeOut(ui->app, 80, ui_focus_timeout_cb, ui);
}


static bool ui_is_text_widget(Widget w)
{
    return w != NULL && (XmIsTextField(w) || XmIsText(w));
}

static void ui_widget_insert_text(Widget w, const char *text)
{
    if (!ui_is_text_widget(w) || text == NULL) {
        return;
    }
    XmTextPosition start = 0;
    XmTextPosition end = 0;
    if (XmIsTextField(w)) {
        if (XmTextFieldGetSelectionPosition(w, &start, &end)) {
            XmTextFieldReplace(w, start, end, (char *)text);
        } else {
            XmTextPosition pos = XmTextFieldGetInsertionPosition(w);
            XmTextFieldInsert(w, pos, (char *)text);
        }
    } else {
        if (XmTextGetSelectionPosition(w, &start, &end)) {
            XmTextReplace(w, start, end, (char *)text);
        } else {
            XmTextPosition pos = XmTextGetInsertionPosition(w);
            XmTextInsert(w, pos, (char *)text);
        }
    }
}

static void ui_clipboard_paste_cb(void *ctx, const char *text, size_t len)
{
    struct desktop_ui *ui = (struct desktop_ui *)ctx;
    if (ui == NULL) {
        return;
    }
    if (text == NULL || len == 0) {
        browser_show_status(ui->browser, ui_now(), "Clipboard is empty");
        ui_refresh_chrome(ui);
        return;
    }
    char *copy = dmfm_malloc(len + 1);
    if (copy == NULL) {
        return;
    }
    dmfm_memcpy(copy, text, len);
    copy[len] = '\0';
    if (ui->paste_kind == 2) {
        if (browser_inline_edit_active(ui->browser) &&
            browser_inline_edit_control(ui->browser) == ui->paste_inline_control) {
            browser_inline_edit_replace_selection(ui->browser, copy, ui_now());
            ui_render(ui);
            ui_refresh_chrome(ui);
        }
    } else if (ui->paste_widget != NULL) {
        ui_widget_insert_text(ui->paste_widget, copy);
    }
    DMFM_FREE(copy);
    ui->paste_kind = 0;
    ui->paste_inline_control = NULL;
}

static void ui_widget_select_all(struct desktop_ui *ui, Widget w)
{
    if (!ui_is_text_widget(w)) {
        return;
    }
    if (XmIsTextField(w)) {
        char *all = XmTextFieldGetString(w);
        XmTextPosition len = all != NULL ? (XmTextPosition)strlen(all) : 0;
        if (all != NULL) {
            XtFree(all);
        }
        XmTextFieldSetSelection(w, 0, len, CurrentTime);
        XmTextFieldSetInsertionPosition(w, len);
    } else {
        char *all = XmTextGetString(w);
        XmTextPosition len = all != NULL ? (XmTextPosition)strlen(all) : 0;
        if (all != NULL) {
            XtFree(all);
        }
        XmTextSetSelection(w, 0, len, CurrentTime);
        XmTextSetInsertionPosition(w, len);
    }
    (void)ui;
}

static bool ui_widget_copy(struct desktop_ui *ui, Widget w, bool cut)
{
    if (!ui_is_text_widget(w)) {
        return false;
    }
    char *selected = NULL;
    XmTextPosition start = 0;
    XmTextPosition end = 0;
    bool has_sel = false;
    if (XmIsTextField(w)) {
        has_sel = XmTextFieldGetSelectionPosition(w, &start, &end);
        selected = has_sel ? XmTextFieldGetSelection(w) : NULL;
    } else {
        has_sel = XmTextGetSelectionPosition(w, &start, &end);
        selected = has_sel ? XmTextGetSelection(w) : NULL;
    }
    if (has_sel && selected != NULL) {
        desktop_clipboard_own(&ui->clipboard, selected, strlen(selected));
        XtFree(selected);
        if (cut) {
            if (XmIsTextField(w)) {
                XmTextFieldReplace(w, start, end, (char *)"");
            } else {
                XmTextReplace(w, start, end, (char *)"");
            }
        }
        return true;
    }
    if (cut) {
        return false;
    }
    char *all = XmIsTextField(w) ? XmTextFieldGetString(w) : XmTextGetString(w);
    if (all == NULL) {
        return false;
    }
    desktop_clipboard_own(&ui->clipboard, all, strlen(all));
    XtFree(all);
    return true;
}

static void ui_widget_paste(struct desktop_ui *ui, Widget w)
{
    if (!ui_is_text_widget(w)) {
        return;
    }
    ui->paste_widget = w;
    ui->paste_kind = 1;
    ui->paste_inline_control = NULL;
    desktop_clipboard_request_paste(&ui->clipboard);
}

static void ui_inline_paste(struct desktop_ui *ui)
{
    struct form_control *control = browser_inline_edit_control(ui->browser);
    if (control == NULL) {
        return;
    }
    ui->paste_widget = NULL;
    ui->paste_kind = 2;
    ui->paste_inline_control = control;
    desktop_clipboard_request_paste(&ui->clipboard);
}

static void text_key_cb(Widget w, XtPointer client, XEvent *ev, Boolean *cont)
{
    if (ev->type != KeyPress) {
        return;
    }
    struct desktop_ui *ui = (struct desktop_ui *)client;
    bool ctrl = (ev->xkey.state & ControlMask) != 0;
    if (!ctrl) {
        return;
    }
    KeySym key = XLookupKeysym(&ev->xkey, 0);
    if (key == XK_c) {
        ui_widget_copy(ui, w, false);
        *cont = False;
    } else if (key == XK_x) {
        ui_widget_copy(ui, w, true);
        *cont = False;
    } else if (key == XK_v) {
        ui_widget_paste(ui, w);
        *cont = False;
    } else if (key == XK_a) {
        ui_widget_select_all(ui, w);
        *cont = False;
    }
}

static void text_focus_in_cb(Widget w, XtPointer client, XEvent *ev, Boolean *cont)
{
    (void)w;
    (void)cont;
    struct desktop_ui *ui = (struct desktop_ui *)client;
    if (ev->type == FocusIn && browser_inline_edit_active(ui->browser)) {
        browser_inline_edit_commit(ui->browser, ui_now());
        ui_render(ui);
        ui_refresh_chrome(ui);
    }
}

static void clipboard_event_cb(Widget w, XtPointer client, XEvent *ev, Boolean *cont)
{
    (void)w;
    struct desktop_ui *ui = (struct desktop_ui *)client;
    if (desktop_clipboard_handle_event(&ui->clipboard, ev)) {
        *cont = False;
    }
}

static void ui_do_copy_action(struct desktop_ui *ui, bool cut)
{
    Widget focus = XmGetFocusWidget(ui->shell);
    if (ui_is_text_widget(focus)) {
        if (!ui_widget_copy(ui, focus, cut) && cut) {
            browser_show_status(ui->browser, ui_now(), "No selection");
        }
    } else if (browser_inline_edit_active(ui->browser)) {
        const char *selected = browser_inline_edit_selection_text(ui->browser);
        if (selected != NULL && selected[0] != '\0') {
            desktop_clipboard_own(&ui->clipboard, selected, strlen(selected));
            if (cut) {
                browser_inline_edit_replace_selection(ui->browser, "", ui_now());
                ui_render(ui);
            }
            browser_show_status(ui->browser, ui_now(),
                                cut ? "Cut selection" : "Copied selection");
        } else if (!cut) {
            const char *all = browser_inline_edit_text(ui->browser);
            desktop_clipboard_own(&ui->clipboard, all, strlen(all));
            browser_show_status(ui->browser, ui_now(), "Copied field");
        } else {
            browser_show_status(ui->browser, ui_now(), "No selection");
        }
    } else if (cut) {
        browser_show_status(ui->browser, ui_now(), "Cut is only available in text fields");
    } else if (browser_desktop_selection_active(ui->browser)) {
        const char *text = browser_desktop_selection_text(ui->browser);
        desktop_clipboard_own(&ui->clipboard, text, strlen(text));
        browser_show_status(ui->browser, ui_now(), "Copied selection");
    } else {
        const char *url = browser_hover_url(ui->browser);
        if (url == NULL || url[0] == '\0') {
            url = browser_document_url(ui->browser);
        }
        if (url != NULL && url[0] != '\0') {
            desktop_clipboard_own(&ui->clipboard, url, strlen(url));
            browser_show_status(ui->browser, ui_now(), "Copied URL");
        }
    }
    ui_refresh_chrome(ui);
}

static void ui_do_paste_action(struct desktop_ui *ui)
{
    Widget focus = XmGetFocusWidget(ui->shell);
    if (ui_is_text_widget(focus)) {
        ui_widget_paste(ui, focus);
    } else if (browser_inline_edit_active(ui->browser)) {
        ui_inline_paste(ui);
    } else {
        browser_show_status(ui->browser, ui_now(),
                            "Focus a text field to paste");
        ui_refresh_chrome(ui);
    }
}

static void ui_do_select_all_action(struct desktop_ui *ui)
{
    Widget focus = XmGetFocusWidget(ui->shell);
    if (ui_is_text_widget(focus)) {
        ui_widget_select_all(ui, focus);
    } else if (browser_inline_edit_active(ui->browser)) {
        browser_inline_edit_select_all(ui->browser);
        ui_render(ui);
        ui_refresh_chrome(ui);
    } else {
        browser_desktop_select_all(ui->browser);
        ui_render(ui);
        ui_refresh_chrome(ui);
    }
}

static bool ui_commit_inline(struct desktop_ui *ui)
{
    if (!browser_inline_edit_active(ui->browser)) {
        return false;
    }
    browser_inline_edit_commit(ui->browser, ui_now());
    ui_render(ui);
    ui_refresh_chrome(ui);
    return true;
}

static void ui_remove_job_watchers(struct desktop_ui *ui)
{
    if (ui->have_job_timer) {
        XtRemoveTimeOut(ui->job_timer);
        ui->job_timer = 0;
        ui->have_job_timer = false;
    }
    if (ui->have_job_input) {
        XtRemoveInput(ui->job_input);
        ui->job_input = 0;
        ui->have_job_input = false;
    }
}

static void ui_job_fired(struct desktop_ui *ui)
{
    ui_remove_job_watchers(ui);
    double now = ui_now();
    desktop_controller_pump(ui->dc, now, 4);
    if (ui->browser->dirty) {
        ui_render(ui);
    }
    ui_refresh_chrome(ui);
    ui_schedule_job(ui);
}

static void ui_job_timeout_cb(XtPointer client, XtIntervalId *id)
{
    (void)id;
    struct desktop_ui *ui = (struct desktop_ui *)client;
    ui->have_job_timer = false;
    ui->job_timer = 0;
    ui_job_fired(ui);
}

static void ui_job_input_cb(XtPointer client, int *source, XtInputId *id)
{
    (void)source;
    (void)id;
    struct desktop_ui *ui = (struct desktop_ui *)client;
    if (ui->have_job_input) {
        XtRemoveInput(ui->job_input);
        ui->job_input = 0;
        ui->have_job_input = false;
    }
    ui_job_fired(ui);
}

static void ui_schedule_job(struct desktop_ui *ui)
{
    ui_remove_job_watchers(ui);
    const struct sl_task *task = browser_session_wait_task(ui->session);
    if (task == NULL) {
        return;
    }
    if (task->wait_kind == SL_WAIT_FD) {
        uintptr_t mask = 0;
        if (task->wait_events & POLLIN) {
            mask |= (uintptr_t)XtInputReadMask;
        }
        if (task->wait_events & POLLOUT) {
            mask |= (uintptr_t)XtInputWriteMask;
        }
        if (mask == 0) {
            mask = (uintptr_t)XtInputReadMask;
        }
        ui->job_input = XtAppAddInput(ui->app, task->wait_fd, (XtPointer)mask,
                                      ui_job_input_cb, ui);
        ui->have_job_input = true;
        int64_t rem = task->wait_deadline_ms - (int64_t)(ui_now() * 1000.0);
        if (rem < 0) {
            rem = 0;
        }
        if (rem > 600000) {
            rem = 600000;
        }
        ui->job_timer = XtAppAddTimeOut(ui->app, (unsigned long)rem, ui_job_timeout_cb, ui);
        ui->have_job_timer = true;
    } else {
        ui->job_timer = XtAppAddTimeOut(ui->app, 1, ui_job_timeout_cb, ui);
        ui->have_job_timer = true;
    }
}

static void ui_resize_page(struct desktop_ui *ui, int width, int height)
{
    if (width < 16 || height < 16) {
        return;
    }
    if (ui->surface_ready && ui->surface.width == width &&
        ui->surface.height == height) {
        return;
    }
    desktop_surface_resize(&ui->surface, width, height);
    if (ui->surface.pixels == NULL) {
        return;
    }
    ui->surface_ready = true;
    browser_set_viewport_size(ui->browser, width, height);
    browser_invalidate_all(ui->browser);
    ui_render(ui);
}

static void ui_render(struct desktop_ui *ui)
{
    if (!ui->surface_ready || ui->surface.pixels == NULL) {
        return;
    }
    if (XtWindow(ui->drawing) == 0) {
        return;
    }
    canvas_init(&ui->canvas, ui->surface.pixels, ui->surface.width,
                ui->surface.height);
    browser_render_damage(ui->browser, &ui->canvas, NULL, 0);
    desktop_surface_present(&ui->surface, XtWindow(ui->drawing));
    XFlush(ui->dpy);
}

static void ui_update_scrollbar(struct desktop_ui *ui)
{
    if (ui->scrollbar == NULL) {
        return;
    }
    int max = ui->browser->max_scroll;
    int page = ui->browser->viewport_h;
    if (page < 1) {
        page = 1;
    }
    int maximum = max + page;
    ui->syncing_scroll = true;
    XtVaSetValues(ui->scrollbar, XmNmaximum, maximum, XmNsliderSize, page,
                  XmNvalue, ui->browser->scroll_y, NULL);
    ui->syncing_scroll = false;
    ui->shown_scroll = ui->browser->scroll_y;
    ui->shown_max = max;
}


static void ui_create_icons(struct desktop_ui *ui, uint32_t bg_rgb, uint32_t fg_rgb)
{
    for (int i = 0; i <= DESKTOP_ICON_OFFLINE; i++) {
        if (ui->icons[i] != 0) {
            XFreePixmap(ui->dpy, ui->icons[i]);
            ui->icons[i] = 0;
        }
    }
    for (int i = 0; i <= DESKTOP_ICON_OFFLINE; i++) {
        ui->icons[i] = desktop_icon_create(ui->dpy, ui->screen, (enum desktop_icon)i,
                                           bg_rgb, fg_rgb);
    }
    if (ui->logo_pixmap != 0) {
        XFreePixmap(ui->dpy, ui->logo_pixmap);
        ui->logo_pixmap = 0;
    }
    ui->logo_pixmap = desktop_logo_create(ui->dpy, ui->screen, bg_rgb);
    if (ui->logo_label != NULL && ui->logo_pixmap != 0) {
        XtVaSetValues(ui->logo_label, XmNlabelPixmap, ui->logo_pixmap, NULL);
    }
    for (int action = 0; action < 16; action++) {
        Widget button = ui->tool_buttons[action];
        int icon = ui->tool_icons[action];
        if (button != NULL && icon >= 0 && icon <= DESKTOP_ICON_OFFLINE &&
            ui->icons[icon] != 0) {
            XtVaSetValues(button, XmNlabelPixmap, ui->icons[icon], NULL);
        }
    }
    XFlush(ui->dpy);
}

static void theme_apply_widget(Widget w, struct desktop_ui *ui)
{
    if (w == NULL || w == ui->drawing) {
        return;
    }
    bool is_field = XtIsSubclass(w, xmTextFieldWidgetClass) ||
                    XtIsSubclass(w, xmTextWidgetClass);
    bool is_scroll = XtIsSubclass(w, xmScrollBarWidgetClass);
    bool is_button = XtIsSubclass(w, xmPushButtonWidgetClass) ||
                     XtIsSubclass(w, xmCascadeButtonWidgetClass);
    bool is_label = XtIsSubclass(w, xmLabelWidgetClass);
    bool is_sep = XtIsSubclass(w, xmSeparatorWidgetClass);
    if (is_field) {
        XtVaSetValues(w, XmNbackground, ui->field_bg_pix, XmNforeground, ui->fg_pix,
                      XmNhighlightColor, ui->accent_pix, XmNtopShadowColor,
                      ui->field_border_pix, XmNbottomShadowColor, ui->bottom_pix,
                      NULL);
    } else if (is_scroll) {
        XtVaSetValues(w, XmNbackground, ui->scroll_thumb_pix, XmNforeground,
                      ui->fg_pix, XmNtroughColor, ui->scroll_track_pix,
                      XmNtopShadowColor, ui->top_pix, XmNbottomShadowColor,
                      ui->bottom_pix, XmNhighlightColor, ui->accent_pix, NULL);
    } else if (is_button) {
        XtVaSetValues(w, XmNbackground, ui->bg_pix, XmNforeground, ui->fg_pix,
                      XmNtopShadowColor, ui->top_pix, XmNbottomShadowColor,
                      ui->bottom_pix, XmNselectColor, ui->accent_pix,
                      XmNarmColor, ui->accent_pix, XmNhighlightColor,
                      ui->accent_pix, NULL);
    } else if (is_label) {
        unsigned long fg = (w == ui->security_label) ? ui->accent_pix : ui->fg_pix;
        XtVaSetValues(w, XmNbackground, ui->bg_pix, XmNforeground, fg,
                      XmNtopShadowColor, ui->top_pix, XmNbottomShadowColor,
                      ui->bottom_pix, NULL);
    } else if (is_sep) {
        XtVaSetValues(w, XmNbackground, ui->bg_pix, XmNforeground, ui->dim_pix,
                      XmNtopShadowColor, ui->top_pix, XmNbottomShadowColor,
                      ui->bottom_pix, NULL);
    } else if (XmIsManager(w)) {
        XtVaSetValues(w, XmNbackground, ui->bg_pix, XmNforeground, ui->fg_pix,
                      NULL);
    } else if (XmIsPrimitive(w)) {
        XtVaSetValues(w, XmNbackground, ui->bg_pix, XmNforeground, ui->fg_pix,
                      XmNtopShadowColor, ui->top_pix, XmNbottomShadowColor,
                      ui->bottom_pix, NULL);
    }
    if (XtIsComposite(w)) {
        Cardinal n = 0;
        Widget *kids = NULL;
        XtVaGetValues(w, XtNchildren, &kids, XtNnumChildren, &n, NULL);
        for (Cardinal i = 0; i < n; i++) {
            theme_apply_widget(kids[i], ui);
        }
    }
}

static void ui_apply_theme(struct desktop_ui *ui)
{
    int index = browser_theme_index(ui->browser);
    const struct ui_theme *theme = ui_theme_at(index);
    ui->theme_bg_rgb = theme->chrome_bg;
    ui->theme_fg_rgb = theme->chrome_text;
    ui->bg_pix = desktop_color_alloc(ui->dpy, ui->screen, theme->chrome_bg);
    ui->fg_pix = desktop_color_alloc(ui->dpy, ui->screen, theme->chrome_text);
    ui->dim_pix = desktop_color_alloc(ui->dpy, ui->screen, theme->chrome_dim);
    ui->accent_pix = desktop_color_alloc(ui->dpy, ui->screen, theme->chrome_accent);
    ui->field_bg_pix = desktop_color_alloc(ui->dpy, ui->screen, theme->field_bg);
    ui->field_border_pix = desktop_color_alloc(ui->dpy, ui->screen, theme->field_border);
    ui->scroll_track_pix = desktop_color_alloc(ui->dpy, ui->screen, theme->scroll_track);
    ui->scroll_thumb_pix = desktop_color_alloc(ui->dpy, ui->screen, theme->scroll_thumb);
    ui->top_pix = desktop_color_alloc(ui->dpy, ui->screen, theme->chrome_bg2);
    ui->bottom_pix = ui->dim_pix;
    ui->bg = ui->bg_pix;
    theme_apply_widget(ui->root, ui);
    if (ui->find_dialog != NULL) {
        theme_apply_widget(ui->find_dialog, ui);
    }
    if (ui->message_dialog != NULL) {
        theme_apply_widget(ui->message_dialog, ui);
    }
    ui_create_icons(ui, ui->theme_bg_rgb, ui->theme_fg_rgb);
    ui->shown_theme = index;
}

static void ui_refresh_chrome(struct desktop_ui *ui)
{
    int theme_index = browser_theme_index(ui->browser);
    if (theme_index != ui->shown_theme) {
        ui_apply_theme(ui);
    }
    const char *url = browser_document_url(ui->browser);
    const char *title = browser_document_title(ui->browser);
    const char *status = browser_status_text(ui->browser);
    if (url != NULL && url[0] != '\0' && strcmp(url, ui->shown_url) != 0) {
        snprintf(ui->shown_url, sizeof(ui->shown_url), "%s", url);
        if (XmGetFocusWidget(ui->shell) != ui->location_text) {
            XmTextFieldSetString(ui->location_text, (char *)url);
        }
    }
    char full_status[256];
    if (status != NULL && status[0] != '\0') {
        snprintf(full_status, sizeof(full_status), "%s", status);
    } else if (browser_get_activity(ui->browser) != BROWSER_ACTIVITY_NONE) {
        snprintf(full_status, sizeof(full_status), "%s", "Loading...");
    } else if (url != NULL && url[0] != '\0') {
        snprintf(full_status, sizeof(full_status), "Document: Done");
    } else {
        snprintf(full_status, sizeof(full_status), "Ready");
    }
    if (strcmp(full_status, ui->shown_status) != 0) {
        snprintf(ui->shown_status, sizeof(ui->shown_status), "%s", full_status);
        label_set(ui->status_label, full_status);
    }
    char full_title[256];
    if (title != NULL && title[0] != '\0') {
        snprintf(full_title, sizeof(full_title), "NaviNet - %s", title);
    } else {
        snprintf(full_title, sizeof(full_title), "NaviNet");
    }
    if (strcmp(full_title, ui->shown_title) != 0) {
        snprintf(ui->shown_title, sizeof(ui->shown_title), "%s", full_title);
        XtVaSetValues(ui->shell, XmNtitle, ui->shown_title, NULL);
    }
    bool secure = url != NULL && strncmp(url, "https://", 8) == 0;
    label_set(ui->security_label, secure ? "HTTPS" : "HTTP");
    bool loading = browser_get_activity(ui->browser) != BROWSER_ACTIVITY_NONE;
    bool can_back = browser_history_index(ui->browser) > 0;
    bool can_fwd = browser_history_index(ui->browser) + 1 <
                   browser_history_count(ui->browser);
    if (ui->tool_buttons[ACT_BACK] != NULL) {
        XtVaSetValues(ui->tool_buttons[ACT_BACK], XmNsensitive, can_back, NULL);
    }
    if (ui->tool_buttons[ACT_FORWARD] != NULL) {
        XtVaSetValues(ui->tool_buttons[ACT_FORWARD], XmNsensitive, can_fwd, NULL);
    }
    if (ui->tool_buttons[ACT_STOP] != NULL) {
        XtVaSetValues(ui->tool_buttons[ACT_STOP], XmNsensitive, loading, NULL);
    }
    if (ui->browser->scroll_y != ui->shown_scroll ||
        ui->browser->max_scroll != ui->shown_max) {
        ui_update_scrollbar(ui);
    }
    if (ui->find_status != NULL && XtIsManaged(ui->find_dialog)) {
        char fbuf[160];
        int count = browser_find_count(ui->browser);
        if (count <= 0) {
            snprintf(fbuf, sizeof(fbuf), "No matches for \"%s\"",
                     browser_find_query(ui->browser));
        } else {
            snprintf(fbuf, sizeof(fbuf), "%d/%d%s  \"%s\"",
                     browser_find_current(ui->browser) + 1, count,
                     browser_find_truncated(ui->browser) ? "+" : "",
                     browser_find_query(ui->browser));
        }
        label_set(ui->find_status, fbuf);
    }
}

static void ui_sync_and_render(struct desktop_ui *ui)
{
    double now = ui_now();
    desktop_controller_sync(ui->dc, now);
    if (ui->browser->dirty) {
        ui_render(ui);
    }
    ui_refresh_chrome(ui);
    ui_schedule_job(ui);
}

static void ui_frame_cb(XtPointer client, XtIntervalId *id)
{
    (void)id;
    struct desktop_ui *ui = (struct desktop_ui *)client;
    ui->frame_timer = 0;
    ui_sync_and_render(ui);
    ui->frame_timer = XtAppAddTimeOut(ui->app, 33, ui_frame_cb, ui);
}

static void action_cb(Widget w, XtPointer client, XtPointer call)
{
    (void)call;
    struct desktop_ui *ui = (struct desktop_ui *)client;
    XtPointer data = NULL;
    XtVaGetValues(w, XmNuserData, &data, NULL);
    ui_perform_action(ui, (int)(intptr_t)data);
}

static Widget make_push(Widget parent, const char *name, const char *label, int action,
                        struct desktop_ui *ui)
{
    Widget w = XtVaCreateManagedWidget(
        name, xmPushButtonWidgetClass, parent, XmNlabelString,
        XmStringCreateLocalized((String)(label != NULL ? label : "")),
        XmNuserData, (XtPointer)(intptr_t)action, NULL);
    XtAddCallback(w, XmNactivateCallback, action_cb, ui);
    return w;
}

static Widget add_menu(Widget menu_bar, const char *label)
{
    Widget menu = XmCreatePulldownMenu(menu_bar, (char *)label, NULL, 0);
    XtVaCreateManagedWidget(
        label, xmCascadeButtonWidgetClass, menu_bar, XmNlabelString,
        XmStringCreateLocalized((String)label), XmNsubMenuId, menu, NULL);
    return menu;
}

static Widget add_menu_item(Widget menu, const char *label, int action,
                            struct desktop_ui *ui)
{
    Widget item = XtVaCreateManagedWidget(
        label, xmPushButtonWidgetClass, menu, XmNlabelString,
        XmStringCreateLocalized((String)label), XmNuserData,
        (XtPointer)(intptr_t)action, NULL);
    XtAddCallback(item, XmNactivateCallback, action_cb, ui);
    return item;
}

static Widget add_tool_button(Widget toolbar, const char *name, const char *label,
                              enum desktop_icon icon, int action,
                              struct desktop_ui *ui)
{
    Widget item = XtVaCreateManagedWidget(
        name, xmRowColumnWidgetClass, toolbar, XmNorientation, XmVERTICAL,
        XmNpacking, XmPACK_TIGHT, XmNmarginWidth, 0, XmNmarginHeight, 0,
        XmNspacing, 0, NULL);
    Widget button = XtVaCreateManagedWidget(
        name, xmPushButtonWidgetClass, item, XmNlabelType, XmPIXMAP,
        XmNlabelPixmap, ui->icons[icon], XmNmarginWidth, 3, XmNmarginHeight, 2,
        XmNuserData, (XtPointer)(intptr_t)action, NULL);
    XtAddCallback(button, XmNactivateCallback, action_cb, ui);
    XtVaCreateManagedWidget(
        name, xmLabelWidgetClass, item, XmNlabelString,
        XmStringCreateLocalized((String)label), XmNalignment, XmALIGNMENT_CENTER,
        NULL);
    if (action >= 0 && action < 16) {
        ui->tool_buttons[action] = button;
        ui->tool_icons[action] = (int)icon;
    }
    return button;
}

static void on_location_activate(Widget w, XtPointer client, XtPointer call)
{
    (void)call;
    struct desktop_ui *ui = (struct desktop_ui *)client;
    char *text = XmTextFieldGetString(w);
    if (text != NULL && text[0] != '\0') {
        desktop_controller_navigate(ui->dc, text, ui_now());
        ui_sync_and_render(ui);
    }
    if (text != NULL) {
        XtFree(text);
    }
}

static void on_scrollbar_changed(Widget w, XtPointer client, XtPointer call)
{
    (void)call;
    struct desktop_ui *ui = (struct desktop_ui *)client;
    if (ui->syncing_scroll) {
        return;
    }
    int value = 0;
    XtVaGetValues(w, XmNvalue, &value, NULL);
    if (value != ui->browser->scroll_y) {
        browser_set_scroll(ui->browser, value);
        ui_render(ui);
        ui_refresh_chrome(ui);
    }
}

static void ui_sync_scrollbar(Widget w, XtPointer client, XtPointer call)
{
    on_scrollbar_changed(w, client, call);
}

static void close_message_cb(Widget w, XtPointer client, XtPointer call)
{
    (void)client;
    (void)call;
    XtUnmanageChild(w);
}

static void show_message(struct desktop_ui *ui, const char *title, const char *message)
{
    if (ui->message_dialog != NULL) {
        XtDestroyWidget(ui->message_dialog);
        ui->message_dialog = NULL;
    }
    Widget dialog = XmCreateInformationDialog(ui->shell, "messageDialog", NULL, 0);
    ui->message_dialog = dialog;
    XtVaSetValues(dialog, XmNtitle, title,
                  XmNmessageString,
                  XmStringCreateLocalized((String)message), NULL);
    XtAddCallback(dialog, XmNokCallback, close_message_cb, ui);
    theme_apply_widget(dialog, ui);
    XtManageChild(dialog);
}

static void ui_show_find_dialog(struct desktop_ui *ui)
{
    if (ui->find_dialog == NULL) {
        Widget dialog = XmCreateFormDialog(ui->shell, "findDialog", NULL, 0);
        ui->find_dialog = dialog;
        XtVaSetValues(XtParent(dialog), XmNtitle, "Find", NULL);
        XtVaSetValues(dialog, XmNwidth, 380, XmNheight, 150, NULL);
        ui->find_text = XtVaCreateManagedWidget(
            "findText", xmTextFieldWidgetClass, dialog, XmNtopAttachment,
            XmATTACH_FORM, XmNleftAttachment, XmATTACH_FORM, XmNrightAttachment,
            XmATTACH_FORM, XmNtopOffset, 8, XmNleftOffset, 8, XmNrightOffset, 8,
            NULL);
        XtAddCallback(ui->find_text, XmNactivateCallback, action_cb, ui);
        XtAddEventHandler(ui->find_text, KeyPressMask, False, text_key_cb, ui);
        XtAddEventHandler(ui->find_text, FocusChangeMask, False,
                          text_focus_in_cb, ui);
        XtVaSetValues(ui->find_text, XmNuserData,
                      (XtPointer)(intptr_t)ACT_FIND_RUN, NULL);
        Widget buttons = XtVaCreateManagedWidget(
            "findButtons", xmRowColumnWidgetClass, dialog, XmNorientation,
            XmHORIZONTAL, XmNpacking, XmPACK_TIGHT, XmNtopAttachment,
            XmATTACH_WIDGET, XmNtopWidget, ui->find_text, XmNleftAttachment,
            XmATTACH_FORM, XmNtopOffset, 8, XmNleftOffset, 8, XmNspacing, 6, NULL);
        make_push(buttons, "findRun", "Find", ACT_FIND_RUN, ui);
        make_push(buttons, "findNext", "Next", ACT_FIND_NEXT, ui);
        make_push(buttons, "findClose", "Close", ACT_FIND_CLOSE, ui);
        ui->find_status = XtVaCreateManagedWidget(
            "findStatus", xmLabelWidgetClass, dialog, XmNtopAttachment,
            XmATTACH_WIDGET, XmNtopWidget, buttons, XmNleftAttachment,
            XmATTACH_FORM, XmNrightAttachment, XmATTACH_FORM, XmNtopOffset, 6,
            XmNleftOffset, 8, XmNrightOffset, 8, NULL);
        theme_apply_widget(dialog, ui);
    }
    XtManageChild(ui->find_dialog);
    XtSetKeyboardFocus(ui->find_dialog, ui->find_text);
    ui_focus_later(ui, ui->find_text);
}

static void ui_find_run(struct desktop_ui *ui)
{
    char *text = XmTextFieldGetString(ui->find_text);
    if (text != NULL && text[0] != '\0') {
        desktop_controller_find_set(ui->dc, text, ui_now());
    }
    if (text != NULL) {
        XtFree(text);
    }
    ui_sync_and_render(ui);
}

static void ui_find_close(struct desktop_ui *ui)
{
    desktop_controller_find_close(ui->dc, ui_now());
    if (ui->find_dialog != NULL) {
        XtUnmanageChild(ui->find_dialog);
    }
    ui_sync_and_render(ui);
}

static void ui_history_item_cb(Widget w, XtPointer client, XtPointer call)
{
    (void)call;
    struct desktop_ui *ui = (struct desktop_ui *)client;
    XtPointer data = NULL;
    XtVaGetValues(w, XmNuserData, &data, NULL);
    int index = (int)(intptr_t)data;
    const char *url = browser_history_url(ui->browser, index);
    if (url != NULL && url[0] != '\0') {
        desktop_controller_navigate(ui->dc, url, ui_now());
        ui_sync_and_render(ui);
    }
}

static void ui_show_history_menu(struct desktop_ui *ui, XEvent *ev)
{
    if (ui->history_menu != NULL) {
        XtDestroyWidget(ui->history_menu);
        ui->history_menu = NULL;
    }
    Widget menu = XmCreatePopupMenu(ui->shell, "historyMenu", NULL, 0);
    ui->history_menu = menu;
    int count = browser_history_count(ui->browser);
    int cur = browser_history_index(ui->browser);
    for (int i = 0; i < count; i++) {
        const char *url = browser_history_url(ui->browser, i);
        char label[300];
        snprintf(label, sizeof(label), "%s%s", i == cur ? "* " : "  ", url);
        Widget item = XtVaCreateManagedWidget(
            label, xmPushButtonWidgetClass, menu, XmNlabelString,
            XmStringCreateLocalized((String)label), XmNuserData,
            (XtPointer)(intptr_t)i, NULL);
        XtAddCallback(item, XmNactivateCallback, ui_history_item_cb, ui);
    }
    if (ev != NULL) {
        XmMenuPosition(menu, &ev->xbutton);
    }
    XtManageChild(menu);
}

static void ui_select_item_cb(Widget w, XtPointer client, XtPointer call)
{
    (void)call;
    struct desktop_ui *ui = (struct desktop_ui *)client;
    XtPointer data = NULL;
    XtVaGetValues(w, XmNuserData, &data, NULL);
    int index = (int)(intptr_t)data;
    if (ui->select_control != NULL) {
        browser_desktop_select_option(ui->browser, ui->select_control, index, ui_now());
    }
    if (ui->select_menu != NULL) {
        XtUnmanageChild(ui->select_menu);
    }
    ui_sync_and_render(ui);
}

static void ui_show_select_menu(struct desktop_ui *ui, struct form_control *control,
                                XEvent *ev)
{
    if (ui->select_menu != NULL) {
        XtDestroyWidget(ui->select_menu);
        ui->select_menu = NULL;
    }
    ui->select_control = control;
    Widget menu = XmCreatePopupMenu(ui->shell, "selectMenu", NULL, 0);
    ui->select_menu = menu;
    for (int i = 0; i < control->noptions; i++) {
        const char *txt = control->options[i].text != NULL
                              ? control->options[i].text
                              : control->options[i].value;
        if (txt == NULL) {
            txt = "";
        }
        Widget item = XtVaCreateManagedWidget(
            txt, xmPushButtonWidgetClass, menu, XmNlabelString,
            XmStringCreateLocalized((String)txt), XmNuserData,
            (XtPointer)(intptr_t)i, NULL);
        XtAddCallback(item, XmNactivateCallback, ui_select_item_cb, ui);
    }
    if (ev != NULL) {
        XmMenuPosition(menu, &ev->xbutton);
    }
    XtManageChild(menu);
}

static void ui_perform_action(struct desktop_ui *ui, int action)
{
    double now = ui_now();
    if (action != ACT_CUT && action != ACT_COPY && action != ACT_PASTE &&
        action != ACT_SELECT_ALL) {
        ui_commit_inline(ui);
    }
    switch (action) {
    case ACT_BACK:
        desktop_controller_back(ui->dc, now);
        break;
    case ACT_FORWARD:
        desktop_controller_forward(ui->dc, now);
        break;
    case ACT_RELOAD:
        desktop_controller_reload(ui->dc, now);
        break;
    case ACT_HOME:
    case ACT_START:
    case ACT_BOOKMARKS:
    case ACT_SETTINGS:
        desktop_controller_home(ui->dc, now);
        break;
    case ACT_SEARCH:
        desktop_controller_home(ui->dc, now);
        break;
    case ACT_PLAYGROUND:
        desktop_controller_navigate(ui->dc, "navinet://playground", now);
        break;
    case ACT_OFFLINE:
        desktop_controller_navigate(ui->dc, "navinet://pages/", now);
        break;
    case ACT_DOWNLOAD:
        desktop_controller_download(ui->dc, now);
        break;
    case ACT_STOP:
        desktop_controller_stop(ui->dc, now);
        break;
    case ACT_SECURITY: {
        const char *url = browser_document_url(ui->browser);
        bool secure = strncmp(url, "https://", 8) == 0;
        char msg[512];
        snprintf(msg, sizeof(msg), "%s\n\n%s", url,
                 secure ? "HTTPS connection (certificate verified when loaded)."
                        : "HTTP connection (not encrypted).");
        show_message(ui, "Security", msg);
        return;
    }
    case ACT_GO:
        on_location_activate(ui->location_text, ui, NULL);
        return;
    case ACT_HISTORY: {
        XEvent dummy;
        memset(&dummy, 0, sizeof(dummy));
        dummy.type = ButtonPress;
        dummy.xbutton.x_root = 20;
        dummy.xbutton.y_root = 20;
        ui_show_history_menu(ui, &dummy);
        return;
    }
    case ACT_OPEN_LOCATION: {
        char *current = XmTextFieldGetString(ui->location_text);
        XmTextFieldSetSelection(ui->location_text, 0,
                                (XmTextPosition)(current != NULL ? strlen(current) : 0),
                                CurrentTime);
        if (current != NULL) {
            XtFree(current);
        }
        XtSetKeyboardFocus(ui->shell, ui->location_text);
        return;
    }
    case ACT_FIND:
        ui_show_find_dialog(ui);
        return;
    case ACT_FIND_RUN:
        ui_find_run(ui);
        return;
    case ACT_FIND_NEXT:
        desktop_controller_find_next(ui->dc, now);
        ui_sync_and_render(ui);
        return;
    case ACT_FIND_CLOSE:
        ui_find_close(ui);
        return;
    case ACT_CUT:
        ui_do_copy_action(ui, true);
        return;
    case ACT_COPY:
        ui_do_copy_action(ui, false);
        return;
    case ACT_PASTE:
        ui_do_paste_action(ui);
        return;
    case ACT_SELECT_ALL:
        ui_do_select_all_action(ui);
        return;
    case ACT_TEXT_COMPACT:
        desktop_controller_text_size(ui->dc, TEXT_SIZE_COMPACT, now);
        break;
    case ACT_TEXT_NORMAL:
        desktop_controller_text_size(ui->dc, TEXT_SIZE_NORMAL, now);
        break;
    case ACT_TEXT_LARGE:
        desktop_controller_text_size(ui->dc, TEXT_SIZE_LARGE, now);
        break;
    case ACT_TOGGLE_IMAGES:
        desktop_controller_toggle_images(ui->dc, now);
        break;
    case ACT_TOGGLE_BOOKMARK:
        desktop_controller_toggle_bookmark(ui->dc, now);
        break;
    case ACT_ABOUT:
        show_message(ui, "About NaviNet",
                     "NaviNet " NAVINET_VERSION
                     " desktop\n\nA small HTML 3.2 browser with CRustScript,\n"
                     "Motif chrome and the shared NaviNet rendering engine.");
        return;
    case ACT_HELP:
        show_message(ui, "Controls",
                     "Alt+Left/Right  Back/Forward\nCtrl+R / F5      Reload\n"
                     "Ctrl+L           Location\nCtrl+F / Ctrl+G  Find / Find next\n"
                     "Esc              Stop loading / close viewer\n"
                     "Ctrl+D           Bookmark\nCtrl+S           Download page\n"
                     "Ctrl+Q           Quit\n\nMouse: click links/controls, wheel scrolls,\n"
                     "drag the image viewer to pan, wheel zooms.");
        return;
    case ACT_QUIT:
        ui->quit = true;
        return;
    default:
        return;
    }
    ui_sync_and_render(ui);
}


static void handle_inline_key(struct desktop_ui *ui, XEvent *ev, double now)
{
    bool ctrl = (ev->xkey.state & ControlMask) != 0;
    bool shift = (ev->xkey.state & ShiftMask) != 0;
    bool alt = (ev->xkey.state & Mod1Mask) != 0;
    KeySym key = XLookupKeysym(&ev->xkey, 0);
    char buf[32];
    dmfm_memset(buf, 0, sizeof(buf));
    KeySym lookup = NoSymbol;
    int n = XLookupString(&ev->xkey, buf, (int)sizeof(buf) - 1, &lookup, NULL);
    if (ctrl) {
        if (key == XK_c) {
            ui_do_copy_action(ui, false);
        } else if (key == XK_x) {
            ui_do_copy_action(ui, true);
        } else if (key == XK_v) {
            ui_do_paste_action(ui);
        } else if (key == XK_a) {
            ui_do_select_all_action(ui);
        } else if (key == XK_Home) {
            browser_inline_edit_select_all(ui->browser);
            ui_sync_and_render(ui);
        } else if (key == XK_End) {
            browser_inline_edit_select_all(ui->browser);
            ui_sync_and_render(ui);
        }
        return;
    }
    if (key == XK_BackSpace) {
        browser_inline_edit_backspace(ui->browser, now);
        ui_sync_and_render(ui);
    } else if (key == XK_Delete) {
        browser_inline_edit_delete(ui->browser, now);
        ui_sync_and_render(ui);
    } else if (key == XK_Left) {
        browser_inline_edit_move_left(ui->browser, shift, now);
        ui_sync_and_render(ui);
    } else if (key == XK_Right) {
        browser_inline_edit_move_right(ui->browser, shift, now);
        ui_sync_and_render(ui);
    } else if (key == XK_Up) {
        browser_inline_edit_move_up(ui->browser, shift, now);
        ui_sync_and_render(ui);
    } else if (key == XK_Down) {
        browser_inline_edit_move_down(ui->browser, shift, now);
        ui_sync_and_render(ui);
    } else if (key == XK_Home) {
        browser_inline_edit_home(ui->browser, shift, now);
        ui_sync_and_render(ui);
    } else if (key == XK_End) {
        browser_inline_edit_end(ui->browser, shift, now);
        ui_sync_and_render(ui);
    } else if (key == XK_Tab || key == XK_ISO_Left_Tab) {
        bool forward = !(shift || key == XK_ISO_Left_Tab);
        browser_inline_edit_next_field(ui->browser, forward, now);
        ui_sync_and_render(ui);
    } else if (key == XK_Return || key == XK_KP_Enter) {
        struct form_control *control = browser_inline_edit_control(ui->browser);
        if (control != NULL && control->kind == FC_TEXTAREA) {
            browser_inline_edit_insert(ui->browser, "\n", now);
        } else {
            browser_inline_edit_commit(ui->browser, now);
        }
        ui_sync_and_render(ui);
    } else if (key == XK_Escape) {
        browser_inline_edit_cancel(ui->browser, now);
        ui_sync_and_render(ui);
    } else if (!alt && n > 0 && (unsigned char)buf[0] >= 0x20 &&
               (unsigned char)buf[0] != 0x7f) {
        buf[sizeof(buf) - 1] = '\0';
        browser_inline_edit_insert(ui->browser, buf, now);
        ui_sync_and_render(ui);
    }
    (void)lookup;
}

static void drawing_event_cb(Widget w, XtPointer client, XEvent *ev, Boolean *cont)
{
    (void)w;
    struct desktop_ui *ui = (struct desktop_ui *)client;
    double now = ui_now();
    switch (ev->type) {
    case Expose:
        ui_render(ui);
        break;
    case ConfigureNotify:
        ui_resize_page(ui, ev->xconfigure.width, ev->xconfigure.height);
        break;
    case MotionNotify:
        if (ui->field_dragging && browser_inline_edit_active(ui->browser)) {
            if (browser_inline_edit_drag_to(ui->browser, ev->xmotion.x,
                                             ev->xmotion.y, now)) {
                ui_render(ui);
            }
            ui_refresh_chrome(ui);
            break;
        }
        if (ui->viewer_dragging && browser_viewer_active(ui->browser)) {
            int dx = ev->xmotion.x - ui->drag_x;
            int dy = ev->xmotion.y - ui->drag_y;
            ui->drag_x = ev->xmotion.x;
            ui->drag_y = ev->xmotion.y;
            if (browser_viewer_pan(ui->browser, dx, dy)) {
                ui_render(ui);
            }
        } else if (ui->page_pressed) {
            int dx = ev->xmotion.x - ui->press_x;
            int dy = ev->xmotion.y - ui->press_y;
            if (!ui->drag_selecting && !ui->press_on_field &&
                (abs(dx) > 4 || abs(dy) > 4)) {
                ui->drag_selecting = true;
                browser_desktop_selection_begin(ui->browser, ui->press_x,
                                                ui->press_y);
            }
            if (ui->drag_selecting) {
                browser_desktop_selection_update(ui->browser, ev->xmotion.x,
                                                 ev->xmotion.y);
                if (ui->browser->dirty) {
                    ui_render(ui);
                }
                ui_refresh_chrome(ui);
            }
        } else {
            browser_desktop_mouse_move(ui->browser, ev->xmotion.x, ev->xmotion.y, now);
            if (ui->browser->dirty) {
                ui_render(ui);
            }
            ui_refresh_chrome(ui);
        }
        break;
    case ButtonPress:
        XtSetKeyboardFocus(ui->shell, ui->drawing);
        XSetInputFocus(ui->dpy, XtWindow(ui->drawing), RevertToParent, CurrentTime);
        if (ev->xbutton.button == Button4) {
            if (browser_viewer_active(ui->browser)) {
                browser_viewer_zoom(ui->browser, 1);
            } else {
                browser_desktop_scroll(ui->browser, -48, now);
            }
            ui_render(ui);
            ui_refresh_chrome(ui);
            break;
        }
        if (ev->xbutton.button == Button5) {
            if (browser_viewer_active(ui->browser)) {
                browser_viewer_zoom(ui->browser, -1);
            } else {
                browser_desktop_scroll(ui->browser, 48, now);
            }
            ui_render(ui);
            ui_refresh_chrome(ui);
            break;
        }
        if (ev->xbutton.button == Button1) {
            if (browser_viewer_active(ui->browser)) {
                ui->viewer_dragging = true;
                ui->drag_x = ev->xbutton.x;
                ui->drag_y = ev->xbutton.y;
                break;
            }
            struct form_control *ctrl =
                browser_control_at(ui->browser, ev->xbutton.x, ev->xbutton.y);
            if (browser_inline_edit_active(ui->browser) &&
                ctrl != browser_inline_edit_control(ui->browser)) {
                ui_commit_inline(ui);
                ctrl = browser_control_at(ui->browser, ev->xbutton.x,
                                          ev->xbutton.y);
            }
            if (ctrl != NULL && ctrl->kind == FC_SELECT && !ctrl->disabled) {
                ui->pending_select = ctrl;
                break;
            }
            if (ctrl != NULL && !ctrl->disabled &&
                (ctrl->kind == FC_TEXT || ctrl->kind == FC_PASSWORD ||
                 ctrl->kind == FC_TEXTAREA)) {
                browser_desktop_click(ui->browser, ev->xbutton.x,
                                      ev->xbutton.y, now);
                ui->field_dragging = true;
                ui->press_on_field = true;
                ui->page_pressed = false;
                ui->drag_selecting = false;
                ui->press_x = ev->xbutton.x;
                ui->press_y = ev->xbutton.y;
                ui_render(ui);
                ui_refresh_chrome(ui);
                break;
            }
            ui->page_pressed = true;
            ui->press_on_field = false;
            ui->drag_selecting = false;
            ui->press_x = ev->xbutton.x;
            ui->press_y = ev->xbutton.y;
        }
        break;
    case ButtonRelease:
        if (ev->xbutton.button == Button1) {
            if (ui->field_dragging) {
                ui->field_dragging = false;
                if (browser_inline_edit_active(ui->browser)) {
                    browser_inline_edit_drag_to(ui->browser, ev->xbutton.x,
                                                 ev->xbutton.y, now);
                }
                ui_render(ui);
                ui_refresh_chrome(ui);
                break;
            }
            if (ui->pending_select != NULL) {
                struct form_control *ctrl = ui->pending_select;
                ui->pending_select = NULL;
                ui_show_select_menu(ui, ctrl, ev);
                break;
            }
            if (ui->page_pressed) {
                ui->page_pressed = false;
                bool was_field = ui->press_on_field;
                ui->press_on_field = false;
                if (ui->drag_selecting) {
                    ui->drag_selecting = false;
                    browser_desktop_selection_update(ui->browser, ev->xbutton.x,
                                                     ev->xbutton.y);
                    ui_render(ui);
                    ui_refresh_chrome(ui);
                    break;
                }
                (void)was_field;
                browser_desktop_click(ui->browser, ui->press_x, ui->press_y, now);
                ui_sync_and_render(ui);
            }
            ui->viewer_dragging = false;
        }
        break;
    case KeyPress: {
        if (browser_inline_edit_active(ui->browser)) {
            handle_inline_key(ui, ev, now);
            *cont = False;
            break;
        }
        KeySym key = XLookupKeysym(&ev->xkey, 0);
        if (browser_viewer_active(ui->browser)) {
            if (key == XK_plus || key == XK_equal) {
                browser_viewer_zoom(ui->browser, 1);
                ui_render(ui);
                ui_refresh_chrome(ui);
                break;
            }
            if (key == XK_minus) {
                browser_viewer_zoom(ui->browser, -1);
                ui_render(ui);
                ui_refresh_chrome(ui);
                break;
            }
            if (key == XK_0) {
                browser_viewer_toggle_fit(ui->browser);
                ui_render(ui);
                ui_refresh_chrome(ui);
                break;
            }
            if (key == XK_Escape) {
                browser_viewer_close(ui->browser);
                ui_sync_and_render(ui);
                break;
            }
        }
        if (key == XK_Up) {
            browser_desktop_scroll(ui->browser, -48, now);
        } else if (key == XK_Down) {
            browser_desktop_scroll(ui->browser, 48, now);
        } else if (key == XK_Page_Up) {
            browser_desktop_scroll(ui->browser, -ui->browser->viewport_h + 32, now);
        } else if (key == XK_Page_Down) {
            browser_desktop_scroll(ui->browser, ui->browser->viewport_h - 32, now);
        } else if (key == XK_Home) {
            browser_set_scroll(ui->browser, 0);
        } else if (key == XK_End) {
            browser_set_scroll(ui->browser, ui->browser->max_scroll);
        } else {
            break;
        }
        ui_render(ui);
        ui_refresh_chrome(ui);
        break;
    }
    default:
        break;
    }
}

static void shell_key_cb(Widget w, XtPointer client, XEvent *ev, Boolean *cont)
{
    (void)w;
    (void)cont;
    struct desktop_ui *ui = (struct desktop_ui *)client;
    if (ev->type != KeyPress) {
        return;
    }
    Widget focus = XmGetFocusWidget(ui->shell);
    if (focus == ui->location_text || focus == ui->find_text) {
        if (XLookupKeysym(&ev->xkey, 0) == XK_Escape) {
            if (focus == ui->find_text) {
                ui_find_close(ui);
            } else if (focus == ui->location_text) {
                XtSetKeyboardFocus(ui->shell, ui->drawing);
            }
        }
        return;
    }
    if (browser_inline_edit_active(ui->browser)) {
        return;
    }
    KeySym key = XLookupKeysym(&ev->xkey, 0);
    bool ctrl = (ev->xkey.state & ControlMask) != 0;
    bool alt = (ev->xkey.state & Mod1Mask) != 0;
    double now = ui_now();
    if (ctrl && key == XK_q) {
        ui->quit = true;
    } else if (ctrl && key == XK_l) {
        ui_perform_action(ui, ACT_OPEN_LOCATION);
    } else if (ctrl && key == XK_f) {
        ui_show_find_dialog(ui);
    } else if (ctrl && key == XK_g) {
        desktop_controller_find_next(ui->dc, now);
        ui_sync_and_render(ui);
    } else if (ctrl && key == XK_r) {
        ui_perform_action(ui, ACT_RELOAD);
    } else if (key == XK_F5) {
        ui_perform_action(ui, ACT_RELOAD);
    } else if (ctrl && key == XK_d) {
        ui_perform_action(ui, ACT_TOGGLE_BOOKMARK);
    } else if (ctrl && key == XK_s) {
        ui_perform_action(ui, ACT_DOWNLOAD);
    } else if (ctrl && key == XK_c) {
        ui_do_copy_action(ui, false);
    } else if (ctrl && key == XK_x) {
        ui_do_copy_action(ui, true);
    } else if (ctrl && key == XK_v) {
        ui_do_paste_action(ui);
    } else if (ctrl && key == XK_a) {
        ui_do_select_all_action(ui);
    } else if (key == XK_Escape) {
        if (browser_get_activity(ui->browser) != BROWSER_ACTIVITY_NONE) {
            ui_perform_action(ui, ACT_STOP);
        } else if (browser_viewer_active(ui->browser)) {
            browser_viewer_close(ui->browser);
            ui_sync_and_render(ui);
        } else if (browser_desktop_selection_active(ui->browser)) {
            browser_desktop_selection_clear(ui->browser);
            ui_render(ui);
            ui_refresh_chrome(ui);
        }
    } else if (alt && key == XK_Left) {
        ui_perform_action(ui, ACT_BACK);
    } else if (alt && key == XK_Right) {
        ui_perform_action(ui, ACT_FORWARD);
    }
}

static void wm_delete_cb(Widget w, XtPointer client, XEvent *ev, Boolean *cont)
{
    (void)w;
    (void)cont;
    struct desktop_ui *ui = (struct desktop_ui *)client;
    if (ev->type == ClientMessage &&
        (Atom)ev->xclient.data.l[0] == ui->wm_delete) {
        ui->quit = true;
    }
}

static void build_menus(struct desktop_ui *ui)
{
    ui->menu_bar = XmCreateMenuBar(ui->root, "menuBar", NULL, 0);
    XtVaSetValues(ui->menu_bar, XmNtopAttachment, XmATTACH_FORM,
                  XmNleftAttachment, XmATTACH_FORM, XmNrightAttachment,
                  XmATTACH_FORM, NULL);
    XtManageChild(ui->menu_bar);
    Widget file = add_menu(ui->menu_bar, "File");
    add_menu_item(file, "Open Location...", ACT_OPEN_LOCATION, ui);
    add_menu_item(file, "Download Page", ACT_DOWNLOAD, ui);
    XtVaCreateManagedWidget("sep", xmSeparatorWidgetClass, file, NULL);
    add_menu_item(file, "Quit", ACT_QUIT, ui);
    Widget edit = add_menu(ui->menu_bar, "Edit");
    add_menu_item(edit, "Cut", ACT_CUT, ui);
    add_menu_item(edit, "Copy", ACT_COPY, ui);
    add_menu_item(edit, "Paste", ACT_PASTE, ui);
    add_menu_item(edit, "Select All", ACT_SELECT_ALL, ui);
    XtVaCreateManagedWidget("sep", xmSeparatorWidgetClass, edit, NULL);
    add_menu_item(edit, "Find...", ACT_FIND, ui);
    add_menu_item(edit, "Find Next", ACT_FIND_NEXT, ui);
    add_menu_item(edit, "Close Find", ACT_FIND_CLOSE, ui);
    Widget view = add_menu(ui->menu_bar, "View");
    add_menu_item(view, "Reload", ACT_RELOAD, ui);
    add_menu_item(view, "Stop", ACT_STOP, ui);
    add_menu_item(view, "Toggle Images", ACT_TOGGLE_IMAGES, ui);
    XtVaCreateManagedWidget("sep", xmSeparatorWidgetClass, view, NULL);
    add_menu_item(view, "Text Size: Compact", ACT_TEXT_COMPACT, ui);
    add_menu_item(view, "Text Size: Normal", ACT_TEXT_NORMAL, ui);
    add_menu_item(view, "Text Size: Large", ACT_TEXT_LARGE, ui);
    Widget go = add_menu(ui->menu_bar, "Go");
    add_menu_item(go, "Back", ACT_BACK, ui);
    add_menu_item(go, "Forward", ACT_FORWARD, ui);
    add_menu_item(go, "Home", ACT_HOME, ui);
    add_menu_item(go, "Start Page", ACT_START, ui);
    add_menu_item(go, "Playground", ACT_PLAYGROUND, ui);
    add_menu_item(go, "Offline Pages", ACT_OFFLINE, ui);
    Widget comm = add_menu(ui->menu_bar, "NaviNet");
    add_menu_item(comm, "Start Page", ACT_START, ui);
    add_menu_item(comm, "Bookmarks", ACT_BOOKMARKS, ui);
    add_menu_item(comm, "Settings", ACT_SETTINGS, ui);
    add_menu_item(comm, "Toggle Bookmark", ACT_TOGGLE_BOOKMARK, ui);
    Widget help = add_menu(ui->menu_bar, "Help");
    add_menu_item(help, "Controls", ACT_HELP, ui);
    add_menu_item(help, "About NaviNet", ACT_ABOUT, ui);
}

static void build_toolbar(struct desktop_ui *ui)
{
    ui->toolbar = XtVaCreateManagedWidget(
        "toolbar", xmRowColumnWidgetClass, ui->root, XmNorientation, XmHORIZONTAL,
        XmNpacking, XmPACK_TIGHT, XmNspacing, 2, XmNmarginWidth, 4,
        XmNmarginHeight, 2, XmNtopAttachment, XmATTACH_WIDGET, XmNtopWidget,
        ui->menu_bar, XmNleftAttachment, XmATTACH_FORM, XmNrightAttachment,
        XmATTACH_FORM, NULL);
    add_tool_button(ui->toolbar, "back", "Back", DESKTOP_ICON_BACK, ACT_BACK, ui);
    add_tool_button(ui->toolbar, "forward", "Forward", DESKTOP_ICON_FORWARD,
                    ACT_FORWARD, ui);
    add_tool_button(ui->toolbar, "reload", "Reload", DESKTOP_ICON_RELOAD,
                    ACT_RELOAD, ui);
    add_tool_button(ui->toolbar, "home", "Home", DESKTOP_ICON_HOME, ACT_HOME, ui);
    add_tool_button(ui->toolbar, "search", "Search", DESKTOP_ICON_SEARCH,
                    ACT_SEARCH, ui);
    add_tool_button(ui->toolbar, "start", "Start", DESKTOP_ICON_START, ACT_START,
                    ui);
    add_tool_button(ui->toolbar, "bookmarks", "Bookmarks", DESKTOP_ICON_BOOKMARKS,
                    ACT_BOOKMARKS, ui);
    add_tool_button(ui->toolbar, "download", "Download", DESKTOP_ICON_DOWNLOAD,
                    ACT_DOWNLOAD, ui);
    add_tool_button(ui->toolbar, "stop", "Stop", DESKTOP_ICON_STOP, ACT_STOP, ui);
    add_tool_button(ui->toolbar, "security", "Security", DESKTOP_ICON_SECURITY,
                    ACT_SECURITY, ui);
    add_tool_button(ui->toolbar, "settings", "Settings", DESKTOP_ICON_SETTINGS,
                    ACT_SETTINGS, ui);
}

static void build_location_row(struct desktop_ui *ui)
{
    ui->location_form = XtVaCreateManagedWidget(
        "locationForm", xmFormWidgetClass, ui->root, XmNtopAttachment,
        XmATTACH_WIDGET, XmNtopWidget, ui->toolbar, XmNleftAttachment,
        XmATTACH_FORM, XmNrightAttachment, XmATTACH_FORM, NULL);
    Widget label = XtVaCreateManagedWidget(
        "locationLabel", xmLabelWidgetClass, ui->location_form, XmNlabelString,
        XmStringCreateLocalized((String)"Location:"), XmNleftAttachment,
        XmATTACH_FORM, XmNtopAttachment, XmATTACH_FORM, XmNbottomAttachment,
        XmATTACH_FORM, XmNleftOffset, 6, NULL);
    ui->logo_label = XtVaCreateManagedWidget(
        "logo", xmLabelWidgetClass, ui->location_form, XmNlabelType, XmPIXMAP,
        XmNlabelPixmap, ui->logo_pixmap, XmNrightAttachment,
        XmATTACH_FORM, XmNtopAttachment, XmATTACH_FORM, XmNbottomAttachment,
        XmATTACH_FORM, XmNrightOffset, 6, NULL);
    ui->go_button = make_push(ui->location_form, "go", "Go", ACT_GO, ui);
    XtVaSetValues(ui->go_button, XmNrightAttachment, XmATTACH_WIDGET,
                  XmNrightWidget, ui->logo_label, XmNtopAttachment,
                  XmATTACH_FORM, XmNbottomAttachment, XmATTACH_FORM,
                  XmNtopOffset, 2, XmNbottomOffset, 2, NULL);
    ui->history_button = make_push(ui->location_form, "history", "v", ACT_HISTORY, ui);
    XtVaSetValues(ui->history_button, XmNrightAttachment, XmATTACH_WIDGET,
                  XmNrightWidget, ui->go_button, XmNtopAttachment,
                  XmATTACH_FORM, XmNbottomAttachment, XmATTACH_FORM,
                  XmNtopOffset, 2, XmNbottomOffset, 2, NULL);
    ui->location_text = XtVaCreateManagedWidget(
        "locationText", xmTextFieldWidgetClass, ui->location_form,
        XmNleftAttachment, XmATTACH_WIDGET, XmNleftWidget, label,
        XmNrightAttachment, XmATTACH_WIDGET, XmNrightWidget,
        ui->history_button, XmNtopAttachment, XmATTACH_FORM,
        XmNbottomAttachment, XmATTACH_FORM, XmNtopOffset, 2, XmNbottomOffset,
        2, XmNleftOffset, 4, XmNrightOffset, 4, XmNcolumns, 60, NULL);
    XtAddCallback(ui->location_text, XmNactivateCallback, on_location_activate, ui);
    XtAddEventHandler(ui->location_text, KeyPressMask, False, text_key_cb, ui);
    XtAddEventHandler(ui->location_text, FocusChangeMask, False, text_focus_in_cb, ui);
}

static void build_personal_bar(struct desktop_ui *ui)
{
    ui->personal_bar = XtVaCreateManagedWidget(
        "personalBar", xmRowColumnWidgetClass, ui->root, XmNorientation,
        XmHORIZONTAL, XmNpacking, XmPACK_TIGHT, XmNspacing, 3, XmNmarginWidth,
        4, XmNmarginHeight, 1, XmNtopAttachment, XmATTACH_WIDGET,
        XmNtopWidget, ui->location_form, XmNleftAttachment, XmATTACH_FORM,
        XmNrightAttachment, XmATTACH_FORM, NULL);
    make_push(ui->personal_bar, "pBookmarks", "Bookmarks", ACT_BOOKMARKS, ui);
    make_push(ui->personal_bar, "pStart", "Start Page", ACT_START, ui);
    make_push(ui->personal_bar, "pPlayground", "Playground", ACT_PLAYGROUND, ui);
    make_push(ui->personal_bar, "pSettings", "Settings", ACT_SETTINGS, ui);
    make_push(ui->personal_bar, "pOffline", "Offline Pages", ACT_OFFLINE, ui);
}

static void build_page_area(struct desktop_ui *ui)
{
    ui->status_form = XtVaCreateManagedWidget(
        "statusForm", xmFormWidgetClass, ui->root, XmNbottomAttachment,
        XmATTACH_FORM, XmNleftAttachment, XmATTACH_FORM, XmNrightAttachment,
        XmATTACH_FORM, XmNheight, 22, NULL);
    ui->security_label = XtVaCreateManagedWidget(
        "security", xmLabelWidgetClass, ui->status_form, XmNlabelString,
        XmStringCreateLocalized((String)"HTTP"), XmNrightAttachment,
        XmATTACH_FORM, XmNtopAttachment, XmATTACH_FORM, XmNbottomAttachment,
        XmATTACH_FORM, XmNrightOffset, 6, NULL);
    ui->status_label = XtVaCreateManagedWidget(
        "status", xmLabelWidgetClass, ui->status_form, XmNlabelString,
        XmStringCreateLocalized((String)"Ready"), XmNalignment,
        XmALIGNMENT_BEGINNING, XmNleftAttachment, XmATTACH_FORM,
        XmNrightAttachment, XmATTACH_WIDGET, XmNrightWidget,
        ui->security_label, XmNtopAttachment, XmATTACH_FORM,
        XmNbottomAttachment, XmATTACH_FORM, XmNleftOffset, 6, XmNrightOffset,
        6, NULL);
    ui->page_form = XtVaCreateManagedWidget(
        "pageForm", xmFormWidgetClass, ui->root, XmNtopAttachment,
        XmATTACH_WIDGET, XmNtopWidget, ui->personal_bar, XmNbottomAttachment,
        XmATTACH_WIDGET, XmNbottomWidget, ui->status_form, XmNleftAttachment,
        XmATTACH_FORM, XmNrightAttachment, XmATTACH_FORM, NULL);
    ui->scrollbar = XmCreateScrollBar(ui->page_form, "vscroll", NULL, 0);
    XtVaSetValues(ui->scrollbar, XmNorientation, XmVERTICAL, XmNrightAttachment,
                  XmATTACH_FORM, XmNtopAttachment, XmATTACH_FORM,
                  XmNbottomAttachment, XmATTACH_FORM, XmNwidth, 16,
                  XmNminimum, 0, XmNmaximum, 100, XmNsliderSize, 50,
                  XmNvalue, 0, NULL);
    XtAddCallback(ui->scrollbar, XmNvalueChangedCallback, on_scrollbar_changed, ui);
    XtAddCallback(ui->scrollbar, XmNdragCallback, ui_sync_scrollbar, ui);
    XtManageChild(ui->scrollbar);
    ui->drawing = XmCreateDrawingArea(ui->page_form, "page", NULL, 0);
    XtVaSetValues(ui->drawing, XmNtopAttachment, XmATTACH_FORM,
                  XmNbottomAttachment, XmATTACH_FORM, XmNleftAttachment,
                  XmATTACH_FORM, XmNrightAttachment, XmATTACH_WIDGET,
                  XmNrightWidget, ui->scrollbar, XmNbackground, BlackPixel(ui->dpy, ui->screen),
                  XmNtraversalOn, True, NULL);
    XtManageChild(ui->drawing);
    XtAddEventHandler(ui->drawing,
                      ExposureMask | StructureNotifyMask | PointerMotionMask |
                          ButtonPressMask | ButtonReleaseMask | KeyPressMask,
                      False, drawing_event_cb, ui);
    XtAddEventHandler(ui->drawing, KeyPressMask, False, shell_key_cb, ui);
}

int desktop_motif_run(struct desktop_controller *dc, struct browser *browser,
                      struct browser_session *session, const char *start_url,
                      int width, int height)
{
    struct desktop_ui ui;
    dmfm_memset(&ui, 0, sizeof(ui));
    ui.dc = dc;
    ui.browser = browser;
    ui.session = session;

    char *argv_buf[2];
    argv_buf[0] = (char *)"navinet";
    argv_buf[1] = NULL;
    int argc = 1;
    ui.shell = XtVaAppInitialize(&ui.app, "NaviNet", NULL, 0, &argc, argv_buf, NULL,
                                 XmNtitle, "NaviNet", XmNwidth, width, XmNheight,
                                 height, XmNdeleteResponse, XmDO_NOTHING, NULL);
    if (ui.shell == NULL) {
        return 1;
    }
    ui.dpy = XtDisplay(ui.shell);
    ui.screen = XScreenNumberOfScreen(XtScreen(ui.shell));
    ui.root = XtVaCreateManagedWidget("root", xmFormWidgetClass, ui.shell, NULL);
    for (int i = 0; i < 16; i++) {
        ui.tool_icons[i] = -1;
    }
    if (desktop_surface_init(&ui.surface, ui.dpy, ui.screen) != 0) {
        XtDestroyWidget(ui.shell);
        XtDestroyApplicationContext(ui.app);
        return 1;
    }
    const struct ui_theme *initial_theme =
        ui_theme_at(browser_theme_index(browser));
    ui_create_icons(&ui, initial_theme->chrome_bg, initial_theme->chrome_text);

    build_menus(&ui);
    build_toolbar(&ui);
    build_location_row(&ui);
    build_personal_bar(&ui);
    build_page_area(&ui);
    ui_apply_theme(&ui);
    XtAddEventHandler(ui.shell, KeyPressMask, False, shell_key_cb, &ui);
    XtAddEventHandler(ui.shell, NoEventMask, True, wm_delete_cb, &ui);
    XtRealizeWidget(ui.shell);
    ui.wm_delete = XInternAtom(ui.dpy, "WM_DELETE_WINDOW", False);
    XSetWMProtocols(ui.dpy, XtWindow(ui.shell), &ui.wm_delete, 1);
    desktop_clipboard_init(&ui.clipboard, ui.dpy, XtWindow(ui.shell),
                           ui_clipboard_paste_cb, &ui);
    XtAddEventHandler(ui.shell, NoEventMask, True, clipboard_event_cb, &ui);
    XFlush(ui.dpy);

    if (start_url != NULL && start_url[0] != '\0') {
        desktop_controller_navigate(dc, start_url, ui_now());
    }
    ui_sync_and_render(&ui);
    ui.frame_timer = XtAppAddTimeOut(ui.app, 33, ui_frame_cb, &ui);

    while (!ui.quit) {
        XEvent event;
        XtAppNextEvent(ui.app, &event);
        XtDispatchEvent(&event);
    }

    ui_remove_job_watchers(&ui);
    if (ui.frame_timer != 0) {
        XtRemoveTimeOut(ui.frame_timer);
        ui.frame_timer = 0;
    }
    desktop_clipboard_free(&ui.clipboard);
    for (int i = 0; i <= DESKTOP_ICON_OFFLINE; i++) {
        if (ui.icons[i] != 0) {
            XFreePixmap(ui.dpy, ui.icons[i]);
        }
    }
    if (ui.logo_pixmap != 0) {
        XFreePixmap(ui.dpy, ui.logo_pixmap);
    }
    desktop_surface_free(&ui.surface);
    XtDestroyWidget(ui.shell);
    XtDestroyApplicationContext(ui.app);
    return 0;
}
