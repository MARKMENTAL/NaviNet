#include "platform/dmfm.h"
#include "canvas/canvas.h"
#include "doc/document.h"
#include "form/form.h"
#include "html/html_parse.h"
#include "layout/layout.h"
#include "text/font.h"
#include "ui/browser.h"
#include "ui/theme.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void send_key(struct browser *b, enum navinet_key key, bool pressed, double now)
{
    struct key_event ev;
    ev.key = key;
    ev.code = 0;
    ev.pressed = pressed;
    browser_handle_key(b, &ev, now);
}

static struct form_control *find_named(struct form *form, const char *name)
{
    for (int i = 0; i < form->ncontrols; i++) {
        struct form_control *control = form->controls[i];
        if (control->name != NULL && strcmp(control->name, name) == 0) {
            return control;
        }
    }
    return NULL;
}

static int find_control_op(const struct browser *b, const struct form_control *control)
{
    for (int i = 0; i < b->layout.nops; i++) {
        const struct draw_op *op = &b->layout.ops[i];
        if (op->type == OP_CONTROL && op->control == control) {
            return i;
        }
    }
    return -1;
}

static void click_control(struct browser *b, const struct form_control *control, double now)
{
    int idx = find_control_op(b, control);
    assert(idx >= 0);
    const struct draw_op *op = &b->layout.ops[idx];
    int target_scroll = op->y - 20;
    if (target_scroll < 0) {
        target_scroll = 0;
    }
    browser_set_scroll(b, target_scroll);
    idx = find_control_op(b, control);
    op = &b->layout.ops[idx];
    b->pointer_x = op->x + op->w / 2 - b->viewport_x;
    b->pointer_y = op->y + op->h / 2 - b->scroll_y;
    browser_tick(b, now);
    assert(b->hover_control_op == idx);
    send_key(b, NK_A, true, now + 0.01);
    send_key(b, NK_A, false, now + 0.02);
}

static void test_form_parse(void)
{
    const char *html =
        "<form action=\"/search\" method=\"GET\">"
        "<input type=\"text\" name=\"q\" value=\"hello\" size=\"12\">"
        "<input type=\"password\" name=\"pw\" value=\"secret\" size=\"8\">"
        "<input type=\"hidden\" name=\"mode\" value=\"basic\">"
        "<input type=\"checkbox\" name=\"cb\" value=\"yes\" checked>"
        "<input type=\"checkbox\" name=\"cb2\" value=\"no\">"
        "<input type=\"radio\" name=\"r\" value=\"a\" checked>"
        "<input type=\"radio\" name=\"r\" value=\"b\">"
        "<select name=\"sel\"><option>One</option>"
        "<option value=\"2\" selected>Two</option></select>"
        "<textarea name=\"msg\" rows=\"2\" cols=\"10\">hi</textarea>"
        "<input type=\"submit\" name=\"go\" value=\"Search\">"
        "<input type=\"reset\" value=\"Clear\">"
        "<button name=\"btn\" value=\"custom\">Press me</button>"
        "<input type=\"text\" name=\"dis\" value=\"x\" disabled>"
        "<input type=\"text\" name=\"nosize\">"
        "</form>";
    struct document *doc = html_parse_document(html, strlen(html),
                                               "https://example.com/page", "form");
    assert(doc != NULL);
    assert(doc->nforms == 1);
    struct form *form = doc->forms[0];
    assert(strcmp(form->action, "/search") == 0);
    assert(strcmp(form->method, "get") == 0);

    struct form_control *q = find_named(form, "q");
    assert(q != NULL && q->kind == FC_TEXT);
    assert(strcmp(q->value, "hello") == 0);
    assert(strcmp(q->default_value, "hello") == 0);
    assert(q->size == 12);
    struct form_control *pw = find_named(form, "pw");
    assert(pw != NULL && pw->kind == FC_PASSWORD);
    assert(strcmp(pw->value, "secret") == 0);
    struct form_control *mode = find_named(form, "mode");
    assert(mode != NULL && mode->kind == FC_HIDDEN);
    assert(strcmp(mode->value, "basic") == 0);
    struct form_control *cb = find_named(form, "cb");
    assert(cb != NULL && cb->kind == FC_CHECKBOX);
    assert(cb->checked && cb->default_checked);
    assert(strcmp(cb->value, "yes") == 0);
    struct form_control *cb2 = find_named(form, "cb2");
    assert(cb2 != NULL && !cb2->checked);
    int radios = 0;
    for (int i = 0; i < form->ncontrols; i++) {
        struct form_control *control = form->controls[i];
        if (control->kind == FC_RADIO) {
            radios++;
            if (strcmp(control->value, "a") == 0) {
                assert(control->checked && control->default_checked);
            } else {
                assert(strcmp(control->value, "b") == 0);
                assert(!control->checked);
            }
        }
    }
    assert(radios == 2);
    struct form_control *sel = find_named(form, "sel");
    assert(sel != NULL && sel->kind == FC_SELECT);
    assert(sel->noptions == 2);
    assert(strcmp(form_control_selected_text(sel), "Two") == 0);
    assert(strcmp(form_control_selected_value(sel), "2") == 0);
    assert(strcmp(sel->value, "2") == 0);
    struct form_control *msg = find_named(form, "msg");
    assert(msg != NULL && msg->kind == FC_TEXTAREA);
    assert(msg->rows == 2 && msg->cols == 10);
    assert(strstr(msg->value, "hi") != NULL);
    struct form_control *go = find_named(form, "go");
    assert(go != NULL && go->kind == FC_SUBMIT);
    assert(strcmp(form_control_label(go), "Search") == 0);
    struct form_control *btn = find_named(form, "btn");
    assert(btn != NULL && btn->kind == FC_SUBMIT);
    assert(strcmp(form_control_label(btn), "Press me") == 0);
    assert(strcmp(btn->value, "custom") == 0);
    struct form_control *dis = find_named(form, "dis");
    assert(dis != NULL && dis->disabled);
    struct form_control *nosize = find_named(form, "nosize");
    assert(nosize != NULL && nosize->size == 20);

    /* Hidden controls are not laid out; all visible controls are OP_CONTROL. */
    struct layout l;
    layout_init(&l);
    layout_document(doc, 0, 0, 300, &l);
    int visible = 0;
    int controls = 0;
    for (int i = 0; i < form->ncontrols; i++) {
        if (form->controls[i]->kind != FC_HIDDEN) {
            visible++;
        }
    }
    for (int i = 0; i < l.nops; i++) {
        if (l.ops[i].type == OP_CONTROL) {
            assert(l.ops[i].control != mode);
            assert(l.ops[i].w > 0 && l.ops[i].h > 0);
            controls++;
        }
    }
    assert(controls == visible);
    layout_free(&l);
    doc_free(doc);
}

static void test_form_query(void)
{
    struct form *form = form_create();
    struct form_control *token = form_add_control(form, FC_HIDDEN);
    form_control_set_name(token, "token");
    form_control_set_value(token, "a b&c=d");
    struct form_control *q = form_add_control(form, FC_TEXT);
    form_control_set_name(q, "q");
    form_control_set_value(q, "hello world/\xc3\xa9?");
    struct form_control *pw = form_add_control(form, FC_PASSWORD);
    form_control_set_name(pw, "pw");
    form_control_set_value(pw, "s3cr=t");
    struct form_control *noname = form_add_control(form, FC_TEXT);
    form_control_set_value(noname, "ignored");
    struct form_control *dis = form_add_control(form, FC_TEXT);
    form_control_set_name(dis, "dis");
    form_control_set_value(dis, "ignored");
    dis->disabled = true;
    struct form_control *cb = form_add_control(form, FC_CHECKBOX);
    form_control_set_name(cb, "cb");
    form_control_set_value(cb, "yes&no");
    cb->checked = true;
    struct form_control *cb2 = form_add_control(form, FC_CHECKBOX);
    form_control_set_name(cb2, "cb2");
    form_control_set_value(cb2, "no");
    struct form_control *r1 = form_add_control(form, FC_RADIO);
    form_control_set_name(r1, "r");
    form_control_set_value(r1, "one");
    r1->checked = true;
    struct form_control *r2 = form_add_control(form, FC_RADIO);
    form_control_set_name(r2, "r");
    form_control_set_value(r2, "two");
    struct form_control *sel = form_add_control(form, FC_SELECT);
    form_control_set_name(sel, "sel");
    form_control_add_option(sel, "A", "alpha");
    form_control_add_option(sel, "B", "beta");
    form_control_select_option(sel, 1);
    struct form_control *msg = form_add_control(form, FC_TEXTAREA);
    form_control_set_name(msg, "msg");
    form_control_set_value(msg, "line1\nline2");
    struct form_control *go = form_add_control(form, FC_SUBMIT);
    form_control_set_name(go, "go");
    form_control_set_value(go, "Go Now");
    struct form_control *other = form_add_control(form, FC_SUBMIT);
    form_control_set_name(other, "other");
    form_control_set_value(other, "Other");
    struct form_control *reset = form_add_control(form, FC_RESET);
    form_control_set_name(reset, "rst");
    form_control_set_value(reset, "Reset");
    struct form_control *button = form_add_control(form, FC_BUTTON);
    form_control_set_name(button, "btn");
    form_control_set_value(button, "Button");

    char query[1024];
    assert(form_build_query(form, go, query, sizeof(query)) == 0);
    assert(strcmp(query,
                  "token=a+b%26c%3Dd&q=hello+world%2F%C3%A9%3F&pw=s3cr%3Dt"
                  "&cb=yes%26no&r=one&sel=beta&msg=line1%0Aline2&go=Go+Now") == 0);

    /* Unchecked checkbox/radio with default value uses "on". */
    cb->checked = false;
    r1->checked = false;
    cb2->checked = true;
    form_control_set_value(cb2, NULL);
    r2->checked = true;
    form_control_set_value(r2, NULL);
    assert(form_build_query(form, NULL, query, sizeof(query)) == 0);
    assert(strcmp(query,
                  "token=a+b%26c%3Dd&q=hello+world%2F%C3%A9%3F&pw=s3cr%3Dt"
                  "&cb2=on&r=on&sel=beta&msg=line1%0Aline2") == 0);

    /* Small buffers fail cleanly without overflowing. */
    char tiny[8];
    assert(form_build_query(form, go, tiny, sizeof(tiny)) == -1);
    form_free(form);
}

static void test_form_interaction(void)
{
    const char *html =
        "<form action=\"/submit\" method=\"get\">"
        "<p>Text <input type=\"text\" name=\"q\" value=\"abc\" size=\"10\"></p>"
        "<p>Pass <input type=\"password\" name=\"pw\" value=\"old\" size=\"8\"></p>"
        "<p><input type=\"checkbox\" name=\"cb\" value=\"yes\">"
        "<input type=\"radio\" name=\"r\" value=\"a\" checked>"
        "<input type=\"radio\" name=\"r\" value=\"b\"></p>"
        "<p><select name=\"s\"><option value=\"1\">One</option>"
        "<option value=\"2\">Two</option></select></p>"
        "<p><textarea name=\"t\" rows=\"2\" cols=\"8\">line</textarea></p>"
        "<p><input type=\"submit\" name=\"go\" value=\"Go\">"
        "<input type=\"reset\" value=\"Reset\">"
        "<input type=\"text\" name=\"dis\" value=\"x\" disabled></p>"
        "</form>";
    struct document *doc = html_parse_document(html, strlen(html),
                                               "https://example.com/search?old=1", "form");
    assert(doc != NULL && doc->nforms == 1);
    struct form *form = doc->forms[0];
    struct form_control *q = find_named(form, "q");
    struct form_control *pw = find_named(form, "pw");
    struct form_control *cb = find_named(form, "cb");
    struct form_control *r1 = NULL;
    struct form_control *r2 = NULL;
    for (int i = 0; i < form->ncontrols; i++) {
        struct form_control *control = form->controls[i];
        if (control->kind == FC_RADIO) {
            if (strcmp(control->value, "a") == 0) r1 = control;
            if (strcmp(control->value, "b") == 0) r2 = control;
        }
    }
    struct form_control *sel = find_named(form, "s");
    struct form_control *ta = find_named(form, "t");
    struct form_control *go = find_named(form, "go");
    struct form_control *reset = NULL;
    for (int i = 0; i < form->ncontrols; i++) {
        if (form->controls[i]->kind == FC_RESET) {
            reset = form->controls[i];
        }
    }
    struct form_control *dis = find_named(form, "dis");
    assert(q && pw && cb && r1 && r2 && sel && ta && go && reset && dis);

    struct browser b;
    browser_init(&b, doc, 640, 480);
    uint32_t *pixels = dmfm_calloc(640 * 480, sizeof(uint32_t));
    assert(pixels != NULL);
    struct canvas canvas;
    canvas_init(&canvas, pixels, 640, 480);

    /* A tap on a text control places the block cursor; a second A opens the OSK. */
    click_control(&b, q, 1.0);
    assert(!b.editing);
    assert(browser_inline_edit_active(&b));
    assert(browser_inline_edit_control(&b) == q);
    assert(strcmp(browser_inline_edit_text(&b), "abc") == 0);
    send_key(&b, NK_A, true, 1.03);
    send_key(&b, NK_A, false, 1.04);
    assert(b.editing);
    assert(b.edit_control == q);
    assert(strcmp(browser_inline_edit_text(&b), "abc") == 0);
    send_key(&b, NK_LEFT, true, 1.1); /* wrap row 0 to DEL */
    send_key(&b, NK_LEFT, false, 1.11);
    assert(b.osk_row == 0 && b.osk_col == 10);
    send_key(&b, NK_A, true, 1.12);
    send_key(&b, NK_A, false, 1.13);
    assert(strcmp(browser_inline_edit_text(&b), "ab") == 0);
    send_key(&b, NK_RIGHT, true, 1.14);
    send_key(&b, NK_RIGHT, false, 1.15);
    assert(b.osk_col == 0);
    send_key(&b, NK_A, true, 1.16); /* US OSK starts on '1'. */
    send_key(&b, NK_A, false, 1.17);
    assert(strcmp(browser_inline_edit_text(&b), "ab1") == 0);
    send_key(&b, NK_B, true, 1.18);
    send_key(&b, NK_B, false, 1.19);
    assert(!b.editing);
    assert(!browser_inline_edit_active(&b));
    assert(strcmp(q->value, "ab1") == 0);

    /* Password editing is cancelled with X and leaves the value intact. */
    click_control(&b, pw, 2.0);
    assert(!b.editing && browser_inline_edit_active(&b));
    send_key(&b, NK_A, true, 2.02);
    send_key(&b, NK_A, false, 2.03);
    assert(b.editing && b.edit_control == pw);
    send_key(&b, NK_LEFT, true, 2.1);
    send_key(&b, NK_LEFT, false, 2.11);
    send_key(&b, NK_A, true, 2.12);
    send_key(&b, NK_A, false, 2.13);
    assert(strcmp(browser_inline_edit_text(&b), "ol") == 0);
    send_key(&b, NK_X, true, 2.14);
    send_key(&b, NK_X, false, 2.15);
    assert(!b.editing && !browser_inline_edit_active(&b));
    assert(strcmp(pw->value, "old") == 0);

    /* Textarea editing. */
    click_control(&b, ta, 3.0);
    assert(!b.editing && browser_inline_edit_active(&b));
    send_key(&b, NK_A, true, 3.02);
    send_key(&b, NK_A, false, 3.03);
    assert(b.editing && b.edit_control == ta);
    assert(strcmp(browser_inline_edit_text(&b), "line") == 0);
    send_key(&b, NK_MENU, true, 3.1);
    send_key(&b, NK_MENU, false, 3.11);
    assert(!b.editing && !browser_inline_edit_active(&b));

    /* Checkbox toggles, radio selects exclusively, select cycles. */
    assert(!cb->checked);
    click_control(&b, cb, 4.0);
    assert(cb->checked);
    click_control(&b, r2, 5.0);
    assert(r2->checked && !r1->checked);
    assert(strcmp(form_control_selected_value(sel), "1") == 0);
    click_control(&b, sel, 6.0);
    assert(strcmp(form_control_selected_value(sel), "2") == 0);
    assert(strcmp(form_control_selected_text(sel), "Two") == 0);
    click_control(&b, sel, 6.5);
    assert(strcmp(form_control_selected_value(sel), "1") == 0);

    /* Disabled controls ignore activation. */
    click_control(&b, dis, 7.0);
    assert(!b.editing);
    assert(strstr(b.status, "disabled") != NULL);

    /* Render the resulting controls (text, password, checkbox, radio, select,
     * textarea, buttons) to a canvas without errors. */
    browser_render(&b, &canvas);

    /* Reset restores defaults. */
    click_control(&b, reset, 8.0);
    assert(strcmp(q->value, "abc") == 0);
    assert(!cb->checked);
    assert(r1->checked && !r2->checked);
    assert(strcmp(form_control_selected_value(sel), "1") == 0);
    assert(strcmp(ta->value, "line") == 0);

    /* GET submission replaces the action query and encodes controls. */
    form_control_set_value(q, "hello world");
    click_control(&b, cb, 9.0);
    click_control(&b, go, 10.0);
    char pending[BROWSER_URL_MAX];
    assert(browser_take_pending(&b, pending, sizeof(pending)));
    assert(strcmp(pending,
                  "https://example.com/submit"
                  "?q=hello+world&pw=old&cb=yes&r=a&s=1&t=line&go=Go") == 0);

    browser_render(&b, &canvas);
    DMFM_FREE(pixels);
    browser_free(&b);

    /* Empty action submits to the current page URL. */
    const char *noaction =
        "<form method=\"get\"><input name=\"q\" value=\"x\">"
        "<input type=\"submit\" value=\"Go\"></form>";
    doc = html_parse_document(noaction, strlen(noaction),
                              "https://example.com/page?old=1", "form");
    assert(doc != NULL && doc->nforms == 1);
    form = doc->forms[0];
    struct form_control *q2 = find_named(form, "q");
    struct form_control *submit_btn = NULL;
    for (int i = 0; i < form->ncontrols; i++) {
        if (form->controls[i]->kind == FC_SUBMIT &&
            strcmp(form_control_label(form->controls[i]), "Go") == 0) {
            submit_btn = form->controls[i];
        }
    }
    assert(q2 != NULL && submit_btn != NULL);
    browser_init(&b, doc, 640, 480);
    click_control(&b, submit_btn, 11.0);
    struct browser_request get_req;
    assert(browser_take_request(&b, &get_req));
    assert(get_req.method == BROWSER_METHOD_GET);
    assert(get_req.body_len == 0);
    assert(strcmp(get_req.url, "https://example.com/page?q=x") == 0);
    browser_free(&b);

    /* POST submission preserves the action query and queues a body separately. */
    const char *post_html =
        "<form action=\"/post?old=1#frag\" method=\"post\">"
        "<input name=\"q\" value=\"x\">"
        "<input type=\"submit\" name=\"go\" value=\"Send\"></form>";
    doc = html_parse_document(post_html, strlen(post_html),
                              "https://example.com/page", "form");
    assert(doc != NULL && doc->nforms == 1);
    form = doc->forms[0];
    struct form_control *go2 = find_named(form, "go");
    assert(go2 != NULL);
    browser_init(&b, doc, 640, 480);
    click_control(&b, go2, 12.0);
    assert(!browser_take_pending(&b, pending, sizeof(pending)));
    struct browser_request req;
    assert(browser_take_request(&b, &req));
    assert(req.method == BROWSER_METHOD_POST);
    assert(strcmp(req.url, "https://example.com/post?old=1") == 0);
    assert(strcmp(req.body, "q=x&go=Send") == 0);
    assert(req.body_len == strlen(req.body));
    assert(!browser_take_request(&b, &req));
    assert(strstr(b.status, "Submitting") != NULL);
    browser_free(&b);

    /* POST with an empty action keeps the current page query in the URL. */
    const char *post_default =
        "<form method=\"post\"><input name=\"q\" value=\"x\">"
        "<input type=\"submit\" value=\"Go\"></form>";
    doc = html_parse_document(post_default, strlen(post_default),
                              "https://example.com/page?old=1", "form");
    assert(doc != NULL && doc->nforms == 1);
    form = doc->forms[0];
    struct form_control *post_submit = NULL;
    for (int i = 0; i < form->ncontrols; i++) {
        if (form->controls[i]->kind == FC_SUBMIT) {
            post_submit = form->controls[i];
        }
    }
    assert(post_submit != NULL);
    browser_init(&b, doc, 640, 480);
    click_control(&b, post_submit, 12.1);
    assert(browser_take_request(&b, &req));
    assert(req.method == BROWSER_METHOD_POST);
    assert(strcmp(req.url, "https://example.com/page?old=1") == 0);
    assert(strcmp(req.body, "q=x") == 0);
    assert(req.body_len == 3);
    browser_free(&b);

    /* Oversized POST bodies are rejected before navigation. */
    doc = html_parse_document(post_default, strlen(post_default),
                              "https://example.com/page", "form");
    assert(doc != NULL && doc->nforms == 1);
    form = doc->forms[0];
    struct form_control *big_q = find_named(form, "q");
    post_submit = NULL;
    for (int i = 0; i < form->ncontrols; i++) {
        if (form->controls[i]->kind == FC_SUBMIT) {
            post_submit = form->controls[i];
        }
    }
    assert(big_q != NULL && post_submit != NULL);
    char *huge = dmfm_malloc(5001);
    assert(huge != NULL);
    dmfm_memset(huge, 'a', 5000);
    huge[5000] = '\0';
    form_control_set_value(big_q, huge);
    DMFM_FREE(huge);
    browser_init(&b, doc, 640, 480);
    click_control(&b, post_submit, 12.2);
    assert(!browser_take_request(&b, &req));
    assert(strstr(b.status, "too long") != NULL);
    browser_free(&b);

    /* Unsupported form action scheme is reported, not navigated. */
    const char *bad_html =
        "<form action=\"mailto:user@example.com\" method=\"get\">"
        "<input name=\"q\" value=\"x\"><input type=\"submit\" value=\"Go\"></form>";
    doc = html_parse_document(bad_html, strlen(bad_html),
                              "https://example.com/page", "form");
    assert(doc != NULL && doc->nforms == 1);
    form = doc->forms[0];
    struct form_control *go3 = NULL;
    for (int i = 0; i < form->ncontrols; i++) {
        if (form->controls[i]->kind == FC_SUBMIT) {
            go3 = form->controls[i];
        }
    }
    assert(go3 != NULL);
    browser_init(&b, doc, 640, 480);
    click_control(&b, go3, 13.0);
    assert(!browser_take_pending(&b, pending, sizeof(pending)));
    assert(b.status[0] != '\0');
    browser_free(&b);
}


static void test_inline_selection_clipboard(void)
{
    const char *html =
        "<form action=\"/s\" method=\"get\">"
        "<p><input type=\"text\" name=\"a\" value=\"abc\" size=\"12\"></p>"
        "<p><input type=\"text\" name=\"b\" value=\"xy\" size=\"12\"></p>"
        "<p><textarea name=\"t\" rows=\"2\" cols=\"10\">one\ntwo</textarea></p>"
        "</form>";
    struct document *doc = html_parse_document(html, strlen(html),
                                               "https://example.com/form", "form");
    assert(doc != NULL && doc->nforms == 1);
    struct form *form = doc->forms[0];
    struct form_control *a = find_named(form, "a");
    struct form_control *bfield = find_named(form, "b");
    struct form_control *ta = find_named(form, "t");
    assert(a && bfield && ta);

    struct browser b;
    browser_init(&b, doc, 640, 480);
    click_control(&b, a, 1.0);
    assert(!b.editing && browser_inline_edit_active(&b));
    assert(browser_inline_edit_control(&b) == a);
    assert(strcmp(browser_inline_edit_text(&b), "abc") == 0);
    assert(!b.inline_edit_selecting);
    assert(!b.inline_edit_a_focus_press);

    for (int i = 0; i < 10; i++) {
        send_key(&b, NK_LEFT, true, 1.1 + i * 0.01);
        send_key(&b, NK_LEFT, false, 1.105 + i * 0.01);
    }
    assert(b.inline_edit_cursor == 0);

    /* Holding A for less than two seconds does not enter selection mode. */
    send_key(&b, NK_A, true, 2.0);
    browser_tick(&b, 3.9);
    assert(!b.inline_edit_selecting);
    browser_tick(&b, 4.01);
    assert(b.inline_edit_selecting);
    send_key(&b, NK_A, false, 4.02);
    assert(b.inline_edit_selecting);

    /* Empty clipboard paste reports a status message. */
    send_key(&b, NK_R1, true, 4.03);
    send_key(&b, NK_R1, false, 4.04);
    assert(strstr(b.status, "Clipboard is empty") != NULL);

    /* Extend selection to "ab", copy with L1, exit with B. */
    send_key(&b, NK_RIGHT, true, 4.1);
    send_key(&b, NK_RIGHT, false, 4.11);
    send_key(&b, NK_RIGHT, true, 4.12);
    send_key(&b, NK_RIGHT, false, 4.13);
    assert(strcmp(browser_inline_edit_selection_text(&b), "ab") == 0);
    send_key(&b, NK_L1, true, 4.2);
    send_key(&b, NK_L1, false, 4.21);
    assert(b.clipboard_text != NULL && strcmp(b.clipboard_text, "ab") == 0);
    assert(strstr(b.status, "Copied selection") != NULL);
    send_key(&b, NK_B, true, 4.3);
    send_key(&b, NK_B, false, 4.31);
    assert(!b.inline_edit_selecting);
    assert(b.inline_edit_cursor == 2);
    assert(strcmp(browser_inline_edit_selection_text(&b), "") == 0);

    /* Select "abc" and paste over it, then commit the field with B. */
    for (int i = 0; i < 2; i++) {
        send_key(&b, NK_LEFT, true, 4.4 + i * 0.01);
        send_key(&b, NK_LEFT, false, 4.405 + i * 0.01);
    }
    assert(b.inline_edit_cursor == 0);
    send_key(&b, NK_A, true, 5.0);
    browser_tick(&b, 7.01);
    assert(b.inline_edit_selecting);
    send_key(&b, NK_A, false, 7.02);
    for (int i = 0; i < 3; i++) {
        send_key(&b, NK_RIGHT, true, 7.1 + i * 0.01);
        send_key(&b, NK_RIGHT, false, 7.105 + i * 0.01);
    }
    assert(strcmp(browser_inline_edit_selection_text(&b), "abc") == 0);
    send_key(&b, NK_R1, true, 7.2);
    send_key(&b, NK_R1, false, 7.21);
    assert(strcmp(browser_inline_edit_text(&b), "ab") == 0);
    send_key(&b, NK_B, true, 7.3);
    send_key(&b, NK_B, false, 7.31);
    assert(!b.inline_edit_selecting);
    send_key(&b, NK_B, true, 7.4);
    send_key(&b, NK_B, false, 7.41);
    assert(!browser_inline_edit_active(&b));
    assert(strcmp(a->value, "ab") == 0);

    /* Paste at the start of another field without an active selection. */
    click_control(&b, bfield, 8.0);
    assert(!b.editing && browser_inline_edit_active(&b));
    for (int i = 0; i < 10; i++) {
        send_key(&b, NK_LEFT, true, 8.1 + i * 0.01);
        send_key(&b, NK_LEFT, false, 8.105 + i * 0.01);
    }
    assert(b.inline_edit_cursor == 0);
    send_key(&b, NK_A, true, 9.0);
    browser_tick(&b, 11.01);
    assert(b.inline_edit_selecting);
    send_key(&b, NK_A, false, 11.02);
    send_key(&b, NK_R1, true, 11.1);
    send_key(&b, NK_R1, false, 11.11);
    assert(strcmp(browser_inline_edit_text(&b), "abxy") == 0);
    send_key(&b, NK_B, true, 11.2);
    send_key(&b, NK_B, false, 11.21);
    send_key(&b, NK_B, true, 11.3);
    send_key(&b, NK_B, false, 11.31);
    assert(strcmp(bfield->value, "abxy") == 0);

    /* Selection survives opening the OSK; typing replaces it. */
    click_control(&b, ta, 12.0);
    assert(!b.editing && browser_inline_edit_active(&b));
    for (int i = 0; i < 20; i++) {
        send_key(&b, NK_LEFT, true, 12.1 + i * 0.005);
        send_key(&b, NK_LEFT, false, 12.102 + i * 0.005);
    }
    assert(b.inline_edit_cursor == 0);
    send_key(&b, NK_A, true, 13.0);
    browser_tick(&b, 15.01);
    assert(b.inline_edit_selecting);
    send_key(&b, NK_A, false, 15.02);
    for (int i = 0; i < 3; i++) {
        send_key(&b, NK_RIGHT, true, 15.1 + i * 0.01);
        send_key(&b, NK_RIGHT, false, 15.105 + i * 0.01);
    }
    assert(strcmp(browser_inline_edit_selection_text(&b), "one") == 0);
    send_key(&b, NK_A, true, 15.2);
    send_key(&b, NK_A, false, 15.21);
    assert(b.editing && b.edit_control == ta);
    assert(strcmp(browser_inline_edit_selection_text(&b), "one") == 0);
    send_key(&b, NK_A, true, 15.3); /* US OSK starts on '1'. */
    send_key(&b, NK_A, false, 15.31);
    assert(strcmp(browser_inline_edit_text(&b), "1\ntwo") == 0);
    send_key(&b, NK_B, true, 15.4);
    send_key(&b, NK_B, false, 15.41);
    assert(!b.editing && !browser_inline_edit_active(&b));
    assert(strcmp(ta->value, "1\ntwo") == 0);

    /* The in-app clipboard survives page loads until browser_free. */
    const char *html2 = "<form action=\"/x\"><input name=\"c\" value=\"z\"></form>";
    struct document *doc2 = html_parse_document(html2, strlen(html2),
                                                "https://example.com/next", "next");
    assert(doc2 != NULL);
    browser_load_document(&b, doc2);
    assert(b.clipboard_text != NULL && strcmp(b.clipboard_text, "ab") == 0);

    browser_free(&b);
}

static void test_inline_block_cursor_paste(void)
{
    const char *html =
        "<form action=\"/s\" method=\"get\">"
        "<p><textarea name=\"t\" rows=\"4\" cols=\"12\">abcd</textarea></p>"
        "<p><input type=\"text\" name=\"s\" value=\"xy\" size=\"10\"></p>"
        "</form>";
    struct document *doc = html_parse_document(html, strlen(html),
                                               "https://example.com/paste",
                                               "paste");
    assert(doc != NULL && doc->nforms == 1);
    struct form *form = doc->forms[0];
    struct form_control *ta = find_named(form, "t");
    struct form_control *single = find_named(form, "s");
    assert(ta && single);

    struct browser b;
    browser_init(&b, doc, 640, 480);
    click_control(&b, ta, 1.0);
    assert(!b.editing && browser_inline_edit_active(&b));
    for (int i = 0; i < 10; i++) {
        send_key(&b, NK_LEFT, true, 1.1 + i * 0.01);
        send_key(&b, NK_LEFT, false, 1.105 + i * 0.01);
    }
    assert(b.inline_edit_cursor == 0);

    /* Empty clipboard paste in block-cursor mode reports a status message. */
    send_key(&b, NK_R1, true, 1.2);
    send_key(&b, NK_R1, false, 1.21);
    assert(strstr(b.status, "Clipboard is empty") != NULL);
    assert(strcmp(browser_inline_edit_text(&b), "abcd") == 0);
    assert(!b.inline_edit_selecting);

    /* Insert a newline, copy "ab", return to the line after the newline and
     * paste at the block cursor. */
    send_key(&b, NK_START, true, 1.3);
    send_key(&b, NK_START, false, 1.31);
    assert(strcmp(browser_inline_edit_text(&b), "\nabcd") == 0);
    assert(b.inline_edit_cursor == 1);
    send_key(&b, NK_A, true, 2.0);
    browser_tick(&b, 4.01);
    assert(b.inline_edit_selecting);
    send_key(&b, NK_A, false, 4.02);
    send_key(&b, NK_RIGHT, true, 4.1);
    send_key(&b, NK_RIGHT, false, 4.11);
    send_key(&b, NK_RIGHT, true, 4.12);
    send_key(&b, NK_RIGHT, false, 4.13);
    assert(strcmp(browser_inline_edit_selection_text(&b), "ab") == 0);
    send_key(&b, NK_L1, true, 4.2);
    send_key(&b, NK_L1, false, 4.21);
    assert(b.clipboard_text != NULL && strcmp(b.clipboard_text, "ab") == 0);
    send_key(&b, NK_B, true, 4.3);
    send_key(&b, NK_B, false, 4.31);
    assert(!b.inline_edit_selecting);
    for (int i = 0; i < 2; i++) {
        send_key(&b, NK_LEFT, true, 4.4 + i * 0.01);
        send_key(&b, NK_LEFT, false, 4.405 + i * 0.01);
    }
    assert(b.inline_edit_cursor == 1);
    send_key(&b, NK_R1, true, 4.5);
    send_key(&b, NK_R1, false, 4.51);
    assert(strcmp(browser_inline_edit_text(&b), "\nababcd") == 0);
    assert(b.inline_edit_cursor == 3);
    assert(!b.inline_edit_selecting);
    assert(b.inline_edit_nlines == 2);
    assert(b.inline_edit_lines[0].start == 0 && b.inline_edit_lines[0].end == 0);
    assert(b.inline_edit_lines[1].start == 1 && b.inline_edit_lines[1].end == 7);

    /* Copy a multi-line selection ("\nab") and paste it at the end of the
     * textarea in block-cursor mode. */
    for (int i = 0; i < 10; i++) {
        send_key(&b, NK_LEFT, true, 5.1 + i * 0.01);
        send_key(&b, NK_LEFT, false, 5.105 + i * 0.01);
    }
    assert(b.inline_edit_cursor == 0);
    send_key(&b, NK_A, true, 6.0);
    browser_tick(&b, 8.01);
    assert(b.inline_edit_selecting);
    send_key(&b, NK_A, false, 8.02);
    for (int i = 0; i < 3; i++) {
        send_key(&b, NK_RIGHT, true, 8.1 + i * 0.01);
        send_key(&b, NK_RIGHT, false, 8.105 + i * 0.01);
    }
    assert(strcmp(browser_inline_edit_selection_text(&b), "\nab") == 0);
    send_key(&b, NK_L1, true, 8.2);
    send_key(&b, NK_L1, false, 8.21);
    assert(strcmp(b.clipboard_text, "\nab") == 0);
    send_key(&b, NK_B, true, 8.3);
    send_key(&b, NK_B, false, 8.31);
    for (int i = 0; i < 10; i++) {
        send_key(&b, NK_RIGHT, true, 8.4 + i * 0.01);
        send_key(&b, NK_RIGHT, false, 8.405 + i * 0.01);
    }
    assert(b.inline_edit_cursor == 7);
    send_key(&b, NK_R1, true, 8.6);
    send_key(&b, NK_R1, false, 8.61);
    assert(strcmp(browser_inline_edit_text(&b), "\nababcd\nab") == 0);
    assert(b.inline_edit_cursor == 10);
    assert(b.inline_edit_nlines == 3);
    assert(b.inline_edit_lines[1].start == 1 && b.inline_edit_lines[1].end == 7);
    assert(b.inline_edit_lines[2].start == 8 && b.inline_edit_lines[2].end == 10);
    send_key(&b, NK_B, true, 8.7);
    send_key(&b, NK_B, false, 8.71);
    assert(!browser_inline_edit_active(&b));
    assert(strcmp(ta->value, "\nababcd\nab") == 0);

    /* Pasting the multi-line clipboard into a single-line field follows its
     * block cursor and sanitizes newlines to spaces. */
    click_control(&b, single, 9.0);
    assert(!b.editing && browser_inline_edit_active(&b));
    for (int i = 0; i < 10; i++) {
        send_key(&b, NK_LEFT, true, 9.1 + i * 0.01);
        send_key(&b, NK_LEFT, false, 9.105 + i * 0.01);
    }
    assert(b.inline_edit_cursor == 0);
    send_key(&b, NK_R1, true, 9.3);
    send_key(&b, NK_R1, false, 9.31);
    assert(strcmp(browser_inline_edit_text(&b), " abxy") == 0);
    assert(strchr(browser_inline_edit_text(&b), '\n') == NULL);
    assert(b.inline_edit_cursor == 3);
    assert(!b.inline_edit_selecting);
    send_key(&b, NK_B, true, 9.4);
    send_key(&b, NK_B, false, 9.41);
    assert(!browser_inline_edit_active(&b));
    assert(strcmp(single->value, " abxy") == 0);

    browser_free(&b);
}

static void test_inline_block_cursor_newline(void)
{
    const char *html =
        "<form action=\"/s\" method=\"get\">"
        "<p><textarea name=\"t\" rows=\"3\" cols=\"10\">abcd</textarea></p>"
        "<p><input type=\"text\" name=\"s\" value=\"xy\" size=\"10\"></p>"
        "</form>";
    struct document *doc = html_parse_document(html, strlen(html),
                                               "https://example.com/newline",
                                               "newline");
    assert(doc != NULL && doc->nforms == 1);
    struct form *form = doc->forms[0];
    struct form_control *ta = find_named(form, "t");
    struct form_control *single = find_named(form, "s");
    assert(ta && single);

    struct browser b;
    browser_init(&b, doc, 640, 480);
    click_control(&b, ta, 1.0);
    assert(!b.editing && browser_inline_edit_active(&b));
    for (int i = 0; i < 10; i++) {
        send_key(&b, NK_LEFT, true, 1.1 + i * 0.01);
        send_key(&b, NK_LEFT, false, 1.105 + i * 0.01);
    }
    assert(b.inline_edit_cursor == 0);

    /* START in block-cursor mode inserts a newline at the cursor. */
    send_key(&b, NK_START, true, 1.3);
    send_key(&b, NK_START, false, 1.31);
    assert(strcmp(browser_inline_edit_text(&b), "\nabcd") == 0);
    assert(strchr(browser_inline_edit_text(&b), '\r') == NULL);
    assert(b.inline_edit_cursor == 1);
    assert(!b.inline_edit_selecting);
    assert(b.inline_edit_nlines == 2);
    assert(b.inline_edit_lines[0].start == 0 &&
           b.inline_edit_lines[0].end == 0 &&
           b.inline_edit_lines[0].next == 1);
    assert(b.inline_edit_lines[1].start == 1 && b.inline_edit_lines[1].end == 5);

    /* A second START inserts another newline between the letters. */
    send_key(&b, NK_RIGHT, true, 1.4);
    send_key(&b, NK_RIGHT, false, 1.41);
    send_key(&b, NK_RIGHT, true, 1.42);
    send_key(&b, NK_RIGHT, false, 1.43);
    assert(b.inline_edit_cursor == 3);
    send_key(&b, NK_START, true, 1.5);
    send_key(&b, NK_START, false, 1.51);
    assert(strcmp(browser_inline_edit_text(&b), "\nab\ncd") == 0);
    assert(b.inline_edit_cursor == 4);
    assert(b.inline_edit_nlines == 3);
    assert(b.inline_edit_lines[1].start == 1 && b.inline_edit_lines[1].end == 3);
    assert(b.inline_edit_lines[2].start == 4 && b.inline_edit_lines[2].end == 6);

    /* D-pad vertical movement crosses the inserted newline. */
    send_key(&b, NK_UP, true, 1.6);
    send_key(&b, NK_UP, false, 1.61);
    assert(b.inline_edit_cursor == 1);
    send_key(&b, NK_DOWN, true, 1.62);
    send_key(&b, NK_DOWN, false, 1.63);
    assert(b.inline_edit_cursor == 4);

    /* The text after the newlines renders on the next rows. */
    uint32_t *pixels = dmfm_calloc((size_t)640 * 480, sizeof(uint32_t));
    assert(pixels != NULL);
    struct canvas c;
    canvas_init(&c, pixels, 640, 480);
    browser_invalidate_all(&b);
    browser_render(&b, &c);
    int idx = find_control_op(&b, ta);
    assert(idx >= 0);
    const struct draw_op *op = &b.layout.ops[idx];
    const struct ui_theme *theme = ui_theme_at(b.theme_index);
    const struct font *f =
        layout_fonts_for_family(b.text_size, b.font_family)->small;
    int screen_y = b.viewport_y + op->y - b.scroll_y;
    int inner_x = op->x + 4;
    int inner_y = screen_y + 2;
    int row_fg[3] = { 0, 0, 0 };
    for (int row = 0; row < 3; row++) {
        int y0 = inner_y + row * f->line_height;
        for (int y = y0; y < y0 + f->line_height && y < 480; y++) {
            for (int x = inner_x; x < op->x + op->w - 4 && x < 640; x++) {
                if (y >= 0 && pixels[y * 640 + x] == theme->control_fg) {
                    row_fg[row]++;
                }
            }
        }
    }
    assert(row_fg[0] == 0);
    assert(row_fg[1] > 0);
    assert(row_fg[2] > 0);

    /* Selection-mode START is a no-op and preserves the selection. */
    send_key(&b, NK_A, true, 2.0);
    browser_tick(&b, 4.01);
    assert(b.inline_edit_selecting);
    send_key(&b, NK_A, false, 4.02);
    send_key(&b, NK_RIGHT, true, 4.1);
    send_key(&b, NK_RIGHT, false, 4.11);
    assert(strcmp(browser_inline_edit_selection_text(&b), "c") == 0);
    send_key(&b, NK_START, true, 4.2);
    send_key(&b, NK_START, false, 4.21);
    assert(strcmp(browser_inline_edit_text(&b), "\nab\ncd") == 0);
    assert(strcmp(browser_inline_edit_selection_text(&b), "c") == 0);
    assert(b.inline_edit_selecting);

    send_key(&b, NK_B, true, 4.3);
    send_key(&b, NK_B, false, 4.31);
    assert(!b.inline_edit_selecting);
    send_key(&b, NK_B, true, 4.4);
    send_key(&b, NK_B, false, 4.41);
    assert(!browser_inline_edit_active(&b));
    assert(strcmp(ta->value, "\nab\ncd") == 0);
    assert(strchr(ta->value, '\r') == NULL);

    /* The committed newlines are encoded as %0A in form submissions. */
    char query[512];
    assert(form_build_query(form, NULL, query, sizeof(query)) == 0);
    assert(strstr(query, "t=%0Aab%0Acd") != NULL);

    /* Committed non-inline rendering also keeps the line rows. */
    browser_invalidate_all(&b);
    browser_render(&b, &c);
    row_fg[0] = row_fg[1] = row_fg[2] = 0;
    for (int row = 0; row < 3; row++) {
        int y0 = inner_y + row * f->line_height;
        for (int y = y0; y < y0 + f->line_height && y < 480; y++) {
            for (int x = inner_x; x < op->x + op->w - 4 && x < 640; x++) {
                if (y >= 0 && pixels[y * 640 + x] == theme->control_fg) {
                    row_fg[row]++;
                }
            }
        }
    }
    assert(row_fg[0] == 0);
    assert(row_fg[1] > 0);
    assert(row_fg[2] > 0);
    DMFM_FREE(pixels);

    /* START on a single-line field is a no-op. */
    click_control(&b, single, 5.0);
    assert(!b.editing && browser_inline_edit_active(&b));
    for (int i = 0; i < 10; i++) {
        send_key(&b, NK_LEFT, true, 5.1 + i * 0.01);
        send_key(&b, NK_LEFT, false, 5.105 + i * 0.01);
    }
    assert(b.inline_edit_cursor == 0);
    send_key(&b, NK_START, true, 5.3);
    send_key(&b, NK_START, false, 5.31);
    assert(strcmp(browser_inline_edit_text(&b), "xy") == 0);
    assert(b.inline_edit_cursor == 0);
    assert(!b.inline_edit_selecting);
    send_key(&b, NK_B, true, 5.4);
    send_key(&b, NK_B, false, 5.41);
    assert(!browser_inline_edit_active(&b));
    assert(strcmp(single->value, "xy") == 0);

    browser_free(&b);
}

static void test_osk_viewport_scroll(void)
{
    char html[8192];
    size_t used = (size_t)snprintf(html, sizeof(html),
                                   "<form action=\"/s\" method=\"get\">");
    for (int i = 0; i < 16; i++) {
        used += (size_t)snprintf(html + used, sizeof(html) - used,
                                 "<p>Filler paragraph %d to push the field down.</p>",
                                 i);
    }
    snprintf(html + used, sizeof(html) - used,
             "<p><textarea name=\"t\" rows=\"3\" cols=\"12\">line</textarea></p>"
             "</form>");
    struct document *doc = html_parse_document(html, strlen(html),
                                               "https://example.com/view",
                                               "view");
    assert(doc != NULL && doc->nforms == 1);
    struct form_control *ta = find_named(doc->forms[0], "t");
    assert(ta != NULL);

    struct browser b;
    browser_init(&b, doc, 640, 480);
    assert(b.viewport_h == 430);
    int idx = find_control_op(&b, ta);
    assert(idx >= 0);
    const struct draw_op *op = &b.layout.ops[idx];
    browser_set_scroll(&b, b.max_scroll);
    b.pointer_x = op->x + op->w / 2 - b.viewport_x;
    b.pointer_y = op->y + op->h / 2 - b.scroll_y;
    browser_tick(&b, 1.0);
    assert(b.hover_control_op == idx);
    send_key(&b, NK_A, true, 1.01);
    send_key(&b, NK_A, false, 1.02);
    assert(!b.editing && browser_inline_edit_active(&b));
    int old_scroll = b.scroll_y;
    int bottom_before = b.viewport_y + op->y + op->h - b.scroll_y;
    assert(bottom_before > b.screen_h - 20 - 192);

    /* Opening the OSK reserves the keyboard area and scrolls the field into
     * the visible viewport above it. */
    send_key(&b, NK_A, true, 1.03);
    send_key(&b, NK_A, false, 1.04);
    assert(b.editing);
    assert(b.viewport_h == 238);
    assert(b.scroll_y > old_scroll);
    int top_after = b.viewport_y + op->y - b.scroll_y;
    int bottom_after = top_after + op->h;
    assert(top_after >= b.viewport_y);
    assert(bottom_after <= b.viewport_y + b.viewport_h);

    send_key(&b, NK_B, true, 1.1);
    send_key(&b, NK_B, false, 1.11);
    assert(!b.editing && !browser_inline_edit_active(&b));
    assert(b.viewport_h == 430);
    browser_free(&b);

    /* A textarea taller than the OSK viewport keeps its active caret line
     * visible above the keyboard. */
    char tall_html[2048];
    size_t tall_used = (size_t)snprintf(tall_html, sizeof(tall_html),
                                        "<form action=\"/s\"><p><textarea name=\"t\" rows=\"20\" cols=\"12\">");
    for (int i = 0; i < 30; i++) {
        tall_used += (size_t)snprintf(tall_html + tall_used,
                                      sizeof(tall_html) - tall_used,
                                      "%sline%d", i == 0 ? "" : "\n", i);
    }
    snprintf(tall_html + tall_used, sizeof(tall_html) - tall_used,
             "</textarea></p></form>");
    struct document *tall_doc =
        html_parse_document(tall_html, strlen(tall_html),
                            "https://example.com/tall", "tall");
    assert(tall_doc != NULL && tall_doc->nforms == 1);
    struct form_control *tall = find_named(tall_doc->forms[0], "t");
    assert(tall != NULL);
    browser_init(&b, tall_doc, 640, 480);
    click_control(&b, tall, 2.0);
    assert(!b.editing && browser_inline_edit_active(&b));
    for (int i = 0; i < 300; i++) {
        send_key(&b, NK_RIGHT, true, 2.1 + i * 0.001);
        send_key(&b, NK_RIGHT, false, 2.1005 + i * 0.001);
    }
    send_key(&b, NK_A, true, 3.0);
    send_key(&b, NK_A, false, 3.01);
    assert(b.editing);
    assert(b.viewport_h == 238);
    idx = find_control_op(&b, tall);
    assert(idx >= 0);
    op = &b.layout.ops[idx];
    const struct font *f =
        layout_fonts_for_family(b.text_size, b.font_family)->small;
    int line_idx = b.inline_edit_nlines - 1;
    for (int i = 0; i < b.inline_edit_nlines; i++) {
        if (b.inline_edit_cursor >= b.inline_edit_lines[i].start &&
            b.inline_edit_cursor <= b.inline_edit_lines[i].end) {
            line_idx = i;
            break;
        }
    }
    int row = line_idx - b.inline_edit_scroll_line;
    if (row < 0) {
        row = 0;
    }
    int caret_top = b.viewport_y + op->y + 2 + row * f->line_height - b.scroll_y;
    assert(caret_top >= b.viewport_y);
    assert(caret_top + f->line_height <= b.viewport_y + b.viewport_h);
    send_key(&b, NK_B, true, 3.1);
    send_key(&b, NK_B, false, 3.11);
    assert(!b.editing && !browser_inline_edit_active(&b));
    assert(b.viewport_h == 430);
    browser_free(&b);
}

static void test_inline_selection_x_delete(void)
{
    const char *html =
        "<form action=\"/s\" method=\"get\">"
        "<p><textarea name=\"t\" rows=\"3\" cols=\"10\">ab\ncd</textarea></p>"
        "<p><input type=\"text\" name=\"s\" value=\"xy\" size=\"10\"></p>"
        "<p><input type=\"text\" name=\"k\" value=\"keep\" size=\"10\"></p>"
        "</form>";
    struct document *doc = html_parse_document(html, strlen(html),
                                               "https://example.com/xdelete",
                                               "xdelete");
    assert(doc != NULL && doc->nforms == 1);
    struct form *form = doc->forms[0];
    struct form_control *ta = find_named(form, "t");
    struct form_control *single = find_named(form, "s");
    struct form_control *keep = find_named(form, "k");
    assert(ta && single && keep);

    struct browser b;
    browser_init(&b, doc, 640, 480);

    /* X deletes a highlighted selection spanning a newline in selection mode
     * without cancelling the field edit. */
    click_control(&b, ta, 1.0);
    for (int i = 0; i < 10; i++) {
        send_key(&b, NK_LEFT, true, 1.1 + i * 0.01);
        send_key(&b, NK_LEFT, false, 1.105 + i * 0.01);
    }
    assert(b.inline_edit_cursor == 0);
    send_key(&b, NK_A, true, 2.0);
    browser_tick(&b, 4.01);
    assert(b.inline_edit_selecting);
    send_key(&b, NK_A, false, 4.02);
    for (int i = 0; i < 3; i++) {
        send_key(&b, NK_RIGHT, true, 4.1 + i * 0.01);
        send_key(&b, NK_RIGHT, false, 4.105 + i * 0.01);
    }
    assert(strcmp(browser_inline_edit_selection_text(&b), "ab\n") == 0);
    send_key(&b, NK_X, true, 4.2);
    send_key(&b, NK_X, false, 4.21);
    assert(browser_inline_edit_active(&b));
    assert(b.inline_edit_selecting);
    assert(strcmp(browser_inline_edit_text(&b), "cd") == 0);
    assert(b.inline_edit_cursor == 0 && b.inline_edit_anchor == 0);
    assert(strstr(b.status, "Deleted selection") != NULL);
    send_key(&b, NK_B, true, 4.3);
    send_key(&b, NK_B, false, 4.31);
    assert(!b.inline_edit_selecting);
    send_key(&b, NK_B, true, 4.4);
    send_key(&b, NK_B, false, 4.41);
    assert(!browser_inline_edit_active(&b));
    assert(strcmp(ta->value, "cd") == 0);

    /* Single-line selection deletion behaves the same way. */
    click_control(&b, single, 5.0);
    for (int i = 0; i < 10; i++) {
        send_key(&b, NK_LEFT, true, 5.1 + i * 0.01);
        send_key(&b, NK_LEFT, false, 5.105 + i * 0.01);
    }
    send_key(&b, NK_A, true, 6.0);
    browser_tick(&b, 8.01);
    send_key(&b, NK_A, false, 8.02);
    send_key(&b, NK_RIGHT, true, 8.1);
    send_key(&b, NK_RIGHT, false, 8.11);
    assert(strcmp(browser_inline_edit_selection_text(&b), "x") == 0);
    send_key(&b, NK_X, true, 8.2);
    send_key(&b, NK_X, false, 8.21);
    assert(b.inline_edit_selecting);
    assert(strcmp(browser_inline_edit_text(&b), "y") == 0);
    send_key(&b, NK_B, true, 8.3);
    send_key(&b, NK_B, false, 8.31);
    send_key(&b, NK_B, true, 8.4);
    send_key(&b, NK_B, false, 8.41);
    assert(strcmp(single->value, "y") == 0);

    /* X with no highlighted text still cancels the field edit. */
    click_control(&b, keep, 9.0);
    send_key(&b, NK_A, true, 10.0);
    browser_tick(&b, 12.01);
    assert(b.inline_edit_selecting);
    send_key(&b, NK_A, false, 12.02);
    send_key(&b, NK_X, true, 12.1);
    send_key(&b, NK_X, false, 12.11);
    assert(!browser_inline_edit_active(&b));
    assert(strcmp(keep->value, "keep") == 0);

    /* MENU still cancels even with a highlighted selection. */
    click_control(&b, keep, 13.0);
    for (int i = 0; i < 10; i++) {
        send_key(&b, NK_LEFT, true, 13.1 + i * 0.01);
        send_key(&b, NK_LEFT, false, 13.105 + i * 0.01);
    }
    send_key(&b, NK_A, true, 14.0);
    browser_tick(&b, 16.01);
    send_key(&b, NK_A, false, 16.02);
    send_key(&b, NK_RIGHT, true, 16.1);
    send_key(&b, NK_RIGHT, false, 16.11);
    send_key(&b, NK_MENU, true, 16.2);
    send_key(&b, NK_MENU, false, 16.21);
    assert(!browser_inline_edit_active(&b));
    assert(strcmp(keep->value, "keep") == 0);

    browser_free(&b);
}

static void test_osk_newline_del_done(void)
{
    const char *html =
        "<form action=\"/s\" method=\"get\">"
        "<p><textarea name=\"t\" rows=\"3\" cols=\"10\">ab</textarea></p>"
        "<p><input type=\"text\" name=\"s\" value=\"xy\" size=\"10\"></p>"
        "</form>";
    struct document *doc = html_parse_document(html, strlen(html),
                                               "https://example.com/osk",
                                               "osk");
    assert(doc != NULL && doc->nforms == 1);
    struct form *form = doc->forms[0];
    struct form_control *ta = find_named(form, "t");
    struct form_control *single = find_named(form, "s");
    assert(ta && single);

    struct browser b;
    browser_init(&b, doc, 640, 480);
    click_control(&b, ta, 1.0);
    assert(!b.editing && browser_inline_edit_active(&b));
    send_key(&b, NK_A, true, 1.03);
    send_key(&b, NK_A, false, 1.04);
    assert(b.editing && b.edit_control == ta);
    for (int i = 0; i < 10; i++) {
        send_key(&b, NK_L1, true, 1.1 + i * 0.005);
        send_key(&b, NK_L1, false, 1.102 + i * 0.005);
    }
    assert(b.inline_edit_cursor == 0);

    /* START inserts a newline while the OSK is open on a textarea. */
    send_key(&b, NK_START, true, 1.2);
    send_key(&b, NK_START, false, 1.21);
    assert(b.editing);
    assert(strcmp(browser_inline_edit_text(&b), "\nab") == 0);
    assert(b.inline_edit_cursor == 1);
    assert(strchr(browser_inline_edit_text(&b), '\r') == NULL);
    assert(b.inline_edit_nlines == 2);
    assert(b.inline_edit_lines[0].start == 0 &&
           b.inline_edit_lines[0].end == 0 &&
           b.inline_edit_lines[0].next == 1);
    assert(b.inline_edit_lines[1].start == 1 &&
           b.inline_edit_lines[1].end == 3);

    /* DEL key (row 0 col 10) deletes the inserted newline. */
    send_key(&b, NK_LEFT, true, 1.3);
    send_key(&b, NK_LEFT, false, 1.31);
    assert(b.osk_row == 0 && b.osk_col == 10);
    send_key(&b, NK_A, true, 1.32);
    send_key(&b, NK_A, false, 1.33);
    assert(strcmp(browser_inline_edit_text(&b), "ab") == 0);
    assert(b.inline_edit_cursor == 0);
    assert(b.inline_edit_nlines == 1);
    assert(b.inline_edit_lines[0].start == 0 &&
           b.inline_edit_lines[0].end == 2);

    /* B commits/done while the OSK is open. */
    send_key(&b, NK_B, true, 1.4);
    send_key(&b, NK_B, false, 1.41);
    assert(!b.editing && !browser_inline_edit_active(&b));
    assert(strcmp(ta->value, "ab") == 0);

    /* START is a no-op while typing in a single-line field. */
    click_control(&b, single, 2.0);
    assert(!b.editing && browser_inline_edit_active(&b));
    send_key(&b, NK_A, true, 2.03);
    send_key(&b, NK_A, false, 2.04);
    assert(b.editing && b.edit_control == single);
    send_key(&b, NK_START, true, 2.1);
    send_key(&b, NK_START, false, 2.11);
    assert(b.editing);
    assert(strcmp(browser_inline_edit_text(&b), "xy") == 0);
    send_key(&b, NK_B, true, 2.2);
    send_key(&b, NK_B, false, 2.21);
    assert(!b.editing && !browser_inline_edit_active(&b));
    assert(strcmp(single->value, "xy") == 0);

    browser_free(&b);
}

static void test_onload_compat(void)
{
    /* Exact loading-page pattern: body onload submits a hidden POST form. */
    const char *loading_html =
        "<html><head><title>Generating Image...</title></head>"
        "<body onload=\"document.forms[0].submit();\">"
        "<h1>Generating Your Image...</h1>"
        "<form method=\"post\" action=\"generate.php\">"
        "<input type=\"hidden\" name=\"prompt\" value=\"a &amp; b\">"
        "<input type=\"hidden\" name=\"size\" value=\"512\">"
        "</form></body></html>";
    struct document *doc = html_parse_document(loading_html, strlen(loading_html),
                                               "http://example.com/app/loading.php",
                                               "loading");
    assert(doc != NULL && doc->nforms == 1);
    assert(doc->body_onload != NULL);
    assert(strcmp(doc->body_onload, "document.forms[0].submit();") == 0);

    struct browser b;
    browser_init(&b, doc, 640, 480);
    struct browser_request req;
    assert(browser_take_request(&b, &req));
    assert(req.method == BROWSER_METHOD_POST);
    assert(strcmp(req.url, "http://example.com/app/generate.php") == 0);
    assert(strcmp(req.body, "prompt=a+%26+b&size=512") == 0);
    assert(req.body_len == strlen(req.body));
    assert(strstr(b.status, "Submitting") != NULL);
    assert(!browser_take_request(&b, &req));
    browser_free(&b);

    /* Id/name lookup, whitespace, both quote styles, and multiple statements. */
    const char *named_html =
        "<html><body onload=\"\n document.forms [ 'first' ] . submit ( ) ;\n"
        "document.forms[&quot;second&quot;] . submit ( ) ; \n\">"
        "<form id=\"first\" action=\"/one\" method=\"get\">"
        "<input name=\"x\" value=\"1\"></form>"
        "<form name=\"second\" action=\"/two\" method=\"post\">"
        "<input name=\"y\" value=\"2\"></form>"
        "</body></html>";
    doc = html_parse_document(named_html, strlen(named_html),
                              "https://example.com/page", "named");
    assert(doc != NULL && doc->nforms == 2);
    browser_init(&b, doc, 640, 480);
    assert(browser_take_request(&b, &req));
    assert(req.method == BROWSER_METHOD_POST);
    assert(strcmp(req.url, "https://example.com/two") == 0);
    assert(strcmp(req.body, "y=2") == 0);
    assert(!browser_take_request(&b, &req));
    browser_free(&b);

    /* GET auto-submit through the browser_commit_document load path. */
    const char *get_html =
        "<html><body onload=\"document.forms[0].submit()\">"
        "<form action=\"/search?old=1\" method=\"get\">"
        "<input name=\"q\" value=\"hello world\"></form>"
        "</body></html>";
    struct document *start = doc_create("Start", "navinet://start");
    assert(start != NULL);
    browser_init(&b, start, 640, 480);
    doc = html_parse_document(get_html, strlen(get_html),
                              "https://example.com/form", "get");
    assert(doc != NULL);
    browser_commit_document(&b, doc);
    assert(browser_take_request(&b, &req));
    assert(req.method == BROWSER_METHOD_GET);
    assert(strcmp(req.url, "https://example.com/search?q=hello+world") == 0);
    assert(req.body_len == 0);
    browser_free(&b);

    /* Unsupported or malformed onload expressions do not navigate. */
    const char *ignored = "<html><body onload=\"%s\">"
                          "<form action=\"/x\" method=\"get\">"
                          "<input name=\"q\" value=\"1\"></form>"
                          "</body></html>";
    const char *bad_exprs[] = {
        "alert('x');",
        "document.forms[3].submit();",
        "document.forms['missing'].submit();",
        "document.forms[0].submit(",
        "window.onload = function(){ document.forms[0].submit(); };",
        "document.forms[0].submit(); bogus();",
    };
    for (size_t i = 0; i < sizeof(bad_exprs) / sizeof(bad_exprs[0]); i++) {
        char buf[512];
        snprintf(buf, sizeof(buf), ignored, bad_exprs[i]);
        doc = html_parse_document(buf, strlen(buf), "https://example.com/page", "bad");
        assert(doc != NULL && doc->nforms == 1);
        browser_init(&b, doc, 640, 480);
        assert(!browser_take_request(&b, &req));
        browser_free(&b);
    }
}

int main(void)
{
    test_form_parse();
    test_form_query();
    test_form_interaction();
    test_inline_selection_clipboard();
    test_inline_block_cursor_paste();
    test_inline_block_cursor_newline();
    test_osk_newline_del_done();
    test_osk_viewport_scroll();
    test_inline_selection_x_delete();
    test_onload_compat();
    printf("test_form: ok\n");
    return 0;
}
