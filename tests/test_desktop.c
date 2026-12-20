#include "platform/dmfm.h"
#include "canvas/canvas.h"
#include "desktop/desktop_controller.h"
#include "doc/document.h"
#include "form/form.h"
#include "html/html_parse.h"
#include "layout/layout.h"
#include "ui/browser.h"
#include "ui/session.h"
#include "ui/start_page.h"
#include "ui/theme.h"
#include "text/font.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const struct draw_op *find_op(const struct browser *b, int type,
                                     bool want_href, enum form_control_kind control_kind)
{
    for (int i = 0; i < b->layout.nops; i++) {
        const struct draw_op *op = &b->layout.ops[i];
        if ((int)op->type != type) {
            continue;
        }
        if (type == OP_TEXT && want_href && op->href == NULL) {
            continue;
        }
        if (type == OP_CONTROL &&
            (op->control == NULL || op->control->kind != control_kind)) {
            continue;
        }
        return op;
    }
    return NULL;
}

static void test_desktop_browser_api(void)
{
    char tmpl[] = "/tmp/opencode/navinet_test_XXXXXX";
    char *dir = mkdtemp(tmpl);
    assert(dir != NULL);
    assert(setenv("NAVINET_DATA_DIR", dir, 1) == 0);

    char html[8192];
    size_t used = (size_t)snprintf(
        html, sizeof(html),
        "<html><head><title>Desktop API</title></head><body>"
        "<p><a href=\"http://example.test/next\">Next page</a></p>"
        "<form action=\"/submit\" method=\"get\">"
        "<input type=\"text\" name=\"q\" value=\"old\">"
        "<select name=\"s\"><option>One</option><option>Two</option></select>"
        "</form>");
    for (int i = 0; i < 40; i++) {
        used += (size_t)snprintf(html + used, sizeof(html) - used,
                                 "<p>Paragraph %d for desktop scrolling and find.</p>",
                                 i);
    }
    snprintf(html + used, sizeof(html) - used, "</body></html>");
    struct document *doc =
        html_parse_document(html, strlen(html), "http://example.test/page.html",
                            "Desktop API");
    assert(doc != NULL);
    struct browser b;
    browser_init_desktop(&b, doc, 320, 240);
    assert(browser_is_desktop(&b));
    assert(browser_theme_index(&b) == 0);
    assert(b.viewport_x == 0 && b.viewport_y == 0);
    assert(b.viewport_w == 320 && b.viewport_h == 240);

    uint32_t *pixels = dmfm_calloc(320 * 240, sizeof(uint32_t));
    assert(pixels != NULL);
    struct canvas c;
    canvas_init(&c, pixels, 320, 240);
    browser_invalidate_all(&b);
    browser_render(&b, &c);
    bool non_black = false;
    for (int i = 0; i < 320 * 240; i++) {
        if (pixels[i] != 0) {
            non_black = true;
            break;
        }
    }
    assert(non_black);
    DMFM_FREE(pixels);

    /* Click a link. */
    const struct draw_op *link = find_op(&b, OP_TEXT, true, FC_TEXT);
    assert(link != NULL);
    int ly = link->y - (link->font != NULL ? link->font->ascent / 2 : 0);
    browser_desktop_click(&b, link->x + 2, ly, 1.0);
    struct browser_request req;
    assert(browser_take_request(&b, &req));
    assert(strcmp(req.url, "http://example.test/next") == 0);
    assert(req.method == BROWSER_METHOD_GET);

    /* Text form editing happens inline with no dialog request. */
    const struct draw_op *text = find_op(&b, OP_CONTROL, false, FC_TEXT);
    assert(text != NULL);
    struct form_control *text_ctrl = (struct form_control *)text->control;
    browser_desktop_click(&b, text->x + 4, text->y + text->h / 2, 2.0);
    assert(browser_desktop_edit_active(&b));
    assert(browser_desktop_edit_control(&b) == text_ctrl);
    browser_desktop_edit_select_all(&b);
    browser_desktop_edit_replace_selection(&b, "new value", 2.1);
    browser_desktop_edit_commit(&b, 2.1);
    assert(!browser_desktop_edit_active(&b));
    assert(text_ctrl->value != NULL && strcmp(text_ctrl->value, "new value") == 0);

    /* Select option API. */
    const struct draw_op *sel = find_op(&b, OP_CONTROL, false, FC_SELECT);
    assert(sel != NULL && sel->control != NULL && sel->control->noptions >= 2);
    browser_desktop_select_option(&b, (struct form_control *)sel->control, 1, 2.2);
    assert(strcmp(sel->control->value, "Two") == 0);

    /* Scrolling and viewport resize. */
    assert(b.max_scroll > 0);
    assert(browser_desktop_scroll(&b, 50, 2.3));
    assert(b.scroll_y > 0);
    int old_max = b.max_scroll;
    browser_set_viewport_size(&b, 200, 150);
    assert(b.viewport_w == 200 && b.viewport_h == 150);
    assert(b.max_scroll >= old_max);
    browser_set_viewport_size(&b, 320, 240);

    /* Find API. */
    browser_find_set(&b, "Paragraph", 3.0);
    assert(browser_find_count(&b) >= 10);
    int first = browser_find_current(&b);
    browser_find_next(&b, 3.1);
    assert(browser_find_current(&b) != first || browser_find_count(&b) == 1);
    browser_find_close(&b, 3.2);
    assert(browser_find_count(&b) == 0);
    assert(strcmp(browser_find_query(&b), "Paragraph") == 0);

    /* Page text selection. */
    browser_set_scroll(&b, 0);
    browser_desktop_select_all(&b);
    assert(browser_desktop_selection_active(&b));
    const char *all_text = browser_desktop_selection_text(&b);
    assert(strstr(all_text, "Next page") != NULL);
    assert(strstr(all_text, "Paragraph 0") != NULL);
    browser_desktop_selection_clear(&b);
    assert(!browser_desktop_selection_active(&b));
    assert(browser_desktop_selection_text(&b)[0] == '\0');

    const struct draw_op *para = NULL;
    for (int i = 0; i < b.layout.nops; i++) {
        const struct draw_op *op = &b.layout.ops[i];
        if (op->type == OP_TEXT && op->text != NULL &&
            strstr(op->text, "Paragraph 0") != NULL) {
            para = op;
            break;
        }
    }
    assert(para != NULL);
    int py = para->y - (para->font != NULL ? para->font->ascent / 2 : 0);
    browser_desktop_selection_begin(&b, para->x - 2, py);
    browser_desktop_selection_update(&b, para->x + para->w + 2, py);
    assert(browser_desktop_selection_active(&b));
    const char *sel_text = browser_desktop_selection_text(&b);
    assert(strstr(sel_text, "Paragraph") != NULL);
    browser_desktop_selection_clear(&b);

    /* Text size API. */
    browser_set_text_size_mode(&b, TEXT_SIZE_LARGE, 4.0);
    assert(browser_text_size(&b) == TEXT_SIZE_LARGE);
    browser_set_text_size_mode(&b, TEXT_SIZE_NORMAL, 4.1);
    assert(browser_text_size(&b) == TEXT_SIZE_NORMAL);

    browser_free(&b);
    unsetenv("NAVINET_DATA_DIR");
    rmdir(dir);
}

static void test_desktop_inline_edit_engine(void)
{
    char tmpl[] = "/tmp/opencode/navinet_inline_XXXXXX";
    char *dir = mkdtemp(tmpl);
    assert(dir != NULL);
    assert(setenv("NAVINET_DATA_DIR", dir, 1) == 0);
    const char *html =
        "<html><body><form action=\"/x\">"
        "<p><input type=\"text\" name=\"t\" value=\"abc\"></p>"
        "<p><input type=\"password\" name=\"p\" value=\"pw\"></p>"
        "<p><textarea name=\"a\" rows=\"3\" cols=\"12\"></textarea></p>"
        "<p><input type=\"text\" name=\"t2\" value=\"next\"></p>"
        "</form></body></html>";
    struct document *doc =
        html_parse_document(html, strlen(html), "http://example.test/form.html",
                            "Form");
    assert(doc != NULL);
    struct browser b;
    browser_init_desktop(&b, doc, 400, 300);
    struct form_control *text_ctrl = NULL;
    struct form_control *pass_ctrl = NULL;
    struct form_control *area_ctrl = NULL;
    for (int i = 0; i < b.layout.nops; i++) {
        const struct draw_op *op = &b.layout.ops[i];
        if (op->type != OP_CONTROL || op->control == NULL) {
            continue;
        }
        if (op->control->kind == FC_TEXT && text_ctrl == NULL) {
            text_ctrl = (struct form_control *)op->control;
        } else if (op->control->kind == FC_PASSWORD && pass_ctrl == NULL) {
            pass_ctrl = (struct form_control *)op->control;
        } else if (op->control->kind == FC_TEXTAREA && area_ctrl == NULL) {
            area_ctrl = (struct form_control *)op->control;
        }
    }
    assert(text_ctrl != NULL && pass_ctrl != NULL && area_ctrl != NULL);

    /* Basic insert, backspace, caret movement, selection and commit. */
    assert(browser_desktop_edit_begin(&b, text_ctrl, 1.0));
    assert(browser_desktop_edit_active(&b));
    assert(browser_desktop_edit_control(&b) == text_ctrl);
    browser_desktop_edit_insert(&b, "XY", 1.0);
    browser_desktop_edit_backspace(&b, 1.0);
    browser_desktop_edit_move_left(&b, false, 1.0);
    browser_desktop_edit_insert(&b, "Z", 1.0);
    browser_desktop_edit_select_all(&b);
    assert(strcmp(browser_desktop_edit_selection_text(&b), "abcZX") == 0);
    browser_desktop_edit_replace_selection(&b, "new", 1.0);
    browser_desktop_edit_commit(&b, 1.0);
    assert(!browser_desktop_edit_active(&b));
    assert(strcmp(text_ctrl->value, "new") == 0);

    /* Mouse drag selection inside an inline field. */
    const struct draw_op *top = NULL;
    for (int i = 0; i < b.layout.nops; i++) {
        const struct draw_op *op = &b.layout.ops[i];
        if (op->type == OP_CONTROL && op->control == text_ctrl) {
            top = op;
            break;
        }
    }
    assert(top != NULL);
    assert(browser_desktop_edit_begin_at(&b, text_ctrl, top->x + 4,
                                         top->y + top->h / 2, 1.5));
    assert(browser_desktop_edit_drag_to(&b, top->x + top->w - 2,
                                        top->y + top->h / 2, 1.5));
    assert(strcmp(browser_desktop_edit_selection_text(&b), "new") == 0);
    browser_desktop_edit_replace_selection(&b, "drag", 1.5);
    browser_desktop_edit_commit(&b, 1.5);
    assert(strcmp(text_ctrl->value, "drag") == 0);

    /* Cancel restores old value. */
    assert(browser_desktop_edit_begin(&b, text_ctrl, 2.0));
    browser_desktop_edit_insert(&b, "ignored", 2.0);
    browser_desktop_edit_cancel(&b, 2.0);
    assert(strcmp(text_ctrl->value, "drag") == 0);

    /* Password field keeps the real value internally. */
    assert(browser_desktop_edit_begin(&b, pass_ctrl, 3.0));
    browser_desktop_edit_select_all(&b);
    browser_desktop_edit_replace_selection(&b, "secret", 3.0);
    browser_desktop_edit_commit(&b, 3.0);
    assert(strcmp(pass_ctrl->value, "secret") == 0);

    /* Textarea multiline editing, newline, vertical movement and scrolling. */
    assert(browser_desktop_edit_begin(&b, area_ctrl, 4.0));
    browser_desktop_edit_insert(&b, "line1\nline2\nline3\nline4\nline5", 4.0);
    assert(browser_desktop_edit_active(&b));
    browser_desktop_edit_move_up(&b, false, 4.0);
    browser_desktop_edit_home(&b, false, 4.0);
    browser_desktop_edit_insert(&b, ">", 4.0);
    browser_desktop_edit_move_down(&b, false, 4.0);
    browser_desktop_edit_end(&b, false, 4.0);
    browser_desktop_edit_commit(&b, 4.0);
    assert(strstr(area_ctrl->value, "\n") != NULL);
    assert(strstr(area_ctrl->value, ">line4") != NULL);

    /* Tab/commit to next field, click-to-position and caret blinking. */
    assert(browser_desktop_edit_begin(&b, text_ctrl, 5.0));
    browser_desktop_edit_insert(&b, "!", 5.0);
    assert(browser_desktop_edit_next_field(&b, true, 5.0));
    assert(browser_desktop_edit_control(&b) != text_ctrl);
    assert(strcmp(text_ctrl->value, "drag!") == 0);
    browser_desktop_edit_commit(&b, 5.0);
    assert(browser_desktop_edit_begin_at(&b, text_ctrl, 0, 0, 6.0));
    bool initial_caret = b.desktop_inline_caret_on;
    browser_tick(&b, 6.6);
    assert(b.desktop_inline_caret_on != initial_caret);
    browser_tick(&b, 7.2);
    assert(b.desktop_inline_caret_on == initial_caret);
    browser_desktop_edit_cancel(&b, 7.2);

    browser_free(&b);
    unsetenv("NAVINET_DATA_DIR");
    rmdir(dir);
}

static void test_desktop_inline_scrolled_textarea(void)
{
    char tmpl[] = "/tmp/opencode/navinet_scroll_XXXXXX";
    char *dir = mkdtemp(tmpl);
    assert(dir != NULL);
    assert(setenv("NAVINET_DATA_DIR", dir, 1) == 0);
    char html[4096];
    size_t used = (size_t)snprintf(html, sizeof(html),
                                   "<html><body><form action=\"/x\">");
    for (int i = 0; i < 14; i++) {
        used += (size_t)snprintf(html + used, sizeof(html) - used,
                                 "<p>Filler paragraph %d to push the textarea down.</p>",
                                 i);
    }
    snprintf(html + used, sizeof(html) - used,
             "<p><textarea name=\"notes\" rows=\"4\" cols=\"24\">one\ntwo</textarea></p>"
             "</form></body></html>");
    struct document *doc =
        html_parse_document(html, strlen(html), "http://example.test/scroll.html",
                            "Scroll");
    assert(doc != NULL);
    struct browser b;
    browser_init_desktop(&b, doc, 320, 210);
    const struct draw_op *area = NULL;
    for (int i = 0; i < b.layout.nops; i++) {
        const struct draw_op *op = &b.layout.ops[i];
        if (op->type == OP_CONTROL && op->control != NULL &&
            op->control->kind == FC_TEXTAREA) {
            area = op;
            break;
        }
    }
    assert(area != NULL);
    int target_scroll = area->y - 20;
    if (target_scroll < 0) {
        target_scroll = 0;
    }
    if (target_scroll > b.max_scroll) {
        target_scroll = b.max_scroll;
    }
    assert(target_scroll > 20);
    browser_set_scroll(&b, target_scroll);
    struct form_control *ctrl = (struct form_control *)area->control;
    assert(browser_desktop_edit_begin(&b, ctrl, 1.0));
    browser_desktop_edit_select_all(&b);
    browser_desktop_edit_replace_selection(&b, "first\nsecond", 1.0);
    uint32_t *pixels = dmfm_calloc((size_t)320 * 210, sizeof(uint32_t));
    assert(pixels != NULL);
    struct canvas c;
    canvas_init(&c, pixels, 320, 210);
    browser_invalidate_all(&b);
    browser_render(&b, &c);
    int screen_y = area->y - b.scroll_y;
    assert(screen_y >= 0 && screen_y < 210);
    const struct ui_theme *theme = ui_theme_at(0);
    const struct font *f = layout_fonts_for_family(b.text_size, b.font_family)->small;
    int fg_count = 0;
    for (int y = area->y - b.scroll_y + 3;
         y < area->y - b.scroll_y + 3 + f->line_height && y < 210; y++) {
        for (int x = area->x + 3; x < area->x + area->w - 3 && x < 320; x++) {
            if (pixels[y * 320 + x] == theme->control_fg) {
                fg_count++;
            }
        }
    }
    assert(fg_count > 0);
    DMFM_FREE(pixels);

    /* Clicking inside the scrolled textarea maps to the second line. */
    browser_desktop_edit_commit(&b, 1.1);
    int click_y = screen_y + 2 + f->line_height + 4;
    browser_desktop_click(&b, area->x + 5, click_y, 1.2);
    assert(browser_desktop_edit_active(&b));
    assert(browser_desktop_edit_control(&b) == ctrl);
    browser_desktop_edit_insert(&b, "Z", 1.2);
    browser_desktop_edit_commit(&b, 1.3);
    assert(strstr(ctrl->value, "\nZsecond") != NULL);

    /* Page scrolling while active keeps the field content anchored. */
    assert(browser_desktop_edit_begin(&b, ctrl, 2.0));
    int old_scroll = b.scroll_y;
    browser_desktop_scroll(&b, -10, 2.0);
    assert(b.scroll_y != old_scroll);
    uint32_t *pixels2 = dmfm_calloc((size_t)320 * 210, sizeof(uint32_t));
    assert(pixels2 != NULL);
    canvas_init(&c, pixels2, 320, 210);
    browser_invalidate_all(&b);
    browser_render(&b, &c);
    int screen_y2 = area->y - b.scroll_y;
    int fg_count2 = 0;
    for (int y = screen_y2 + 3; y < screen_y2 + 3 + f->line_height && y < 210; y++) {
        for (int x = area->x + 3; x < area->x + area->w - 3 && x < 320; x++) {
            if (pixels2[y * 320 + x] == theme->control_fg) {
                fg_count2++;
            }
        }
    }
    assert(fg_count2 > 0);
    DMFM_FREE(pixels2);
    browser_desktop_edit_cancel(&b, 2.1);

    browser_free(&b);
    unsetenv("NAVINET_DATA_DIR");
    rmdir(dir);
}

static void test_desktop_controller(void)
{
    char tmpl[] = "/tmp/opencode/navinet_ctl_XXXXXX";
    char *dir = mkdtemp(tmpl);
    assert(dir != NULL);
    assert(setenv("NAVINET_DATA_DIR", dir, 1) == 0);

    struct browser_session session;
    browser_session_init(&session, 5000, false, NULL);
    struct document *doc = start_page_document();
    assert(doc != NULL);
    struct browser b;
    browser_init_desktop(&b, doc, 640, 400);
    struct desktop_controller dc;
    desktop_controller_init(&dc, &b, &session);

    desktop_controller_navigate(&dc, "navinet://playground", 1.0);
    assert(desktop_controller_sync(&dc, 1.0));
    assert(strncmp(browser_document_url(&b), "navinet://playground", 20) == 0);
    assert(strncmp(dc.location, "navinet://playground", 20) == 0);

    desktop_controller_home(&dc, 2.0);
    assert(desktop_controller_sync(&dc, 2.0));
    assert(strcmp(browser_document_url(&b), "navinet://start") == 0);

    desktop_controller_text_size(&dc, TEXT_SIZE_COMPACT, 2.1);
    assert(browser_text_size(&b) == TEXT_SIZE_COMPACT);
    desktop_controller_text_size(&dc, TEXT_SIZE_NORMAL, 2.2);
    assert(browser_text_size(&b) == TEXT_SIZE_NORMAL);

    browser_session_free(&session);
    browser_free(&b);
    unsetenv("NAVINET_DATA_DIR");
    rmdir(dir);
}

int main(void)
{
    test_desktop_browser_api();
    test_desktop_inline_edit_engine();
    test_desktop_inline_scrolled_textarea();
    test_desktop_controller();
    printf("test_desktop: ok\n");
    return 0;
}
