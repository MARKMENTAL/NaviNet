#include "platform/dmfm.h"
#include "doc/document.h"
#include "form/form.h"
#include "html/html_parse.h"
#include "layout/layout.h"
#include "script/crs_runtime.h"
#include "ui/browser.h"
#include "ui/playground.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct test_run {
    int status;
    int line;
    int col;
    int steps;
    char error[200];
    char output[2048];
};

static bool run_script(struct document *doc, const char *source, bool capture,
                       struct test_run *run)
{
    dmfm_memset(run, 0, sizeof(*run));
    struct crs_runtime rt;
    crs_runtime_init(&rt, doc);
    crs_runtime_set_capture(&rt, capture);
    crs_runtime_clear_capture(&rt);
    struct crs_diag diag;
    if (crs_runtime_compile(&rt, source, &diag) != 0) {
        run->status = 1;
        run->line = diag.line;
        run->col = diag.col;
        snprintf(run->error, sizeof(run->error), "%s", diag.message);
        crs_runtime_free(&rt);
        return false;
    }
    struct crs_vm_result result;
    int rc = crs_runtime_run(&rt, &result);
    run->steps = result.steps;
    if (rc != 0) {
        run->status = 2;
        run->line = result.line;
        run->col = result.col;
        snprintf(run->error, sizeof(run->error), "%s", result.error);
        snprintf(run->output, sizeof(run->output), "%s", crs_runtime_output(&rt));
        crs_runtime_free(&rt);
        return false;
    }
    run->status = 0;
    snprintf(run->output, sizeof(run->output), "%s", crs_runtime_output(&rt));
    crs_runtime_free(&rt);
    return true;
}

static void append_text(char **out, size_t *len, size_t *cap, const char *text)
{
    if (text == NULL) {
        return;
    }
    size_t tlen = strlen(text);
    if (*len + tlen + 2 > *cap) {
        while (*len + tlen + 2 > *cap) {
            *cap *= 2;
        }
        *out = dmfm_realloc(*out, *cap);
        assert(*out != NULL);
    }
    dmfm_memcpy(*out + *len, text, tlen);
    *len += tlen;
    (*out)[*len] = '\0';
}

static void collect_list(const struct block_list *list, char **out, size_t *len,
                         size_t *cap, int depth)
{
    if (list == NULL || depth > 16) {
        return;
    }
    for (int i = 0; i < list->nblocks; i++) {
        const struct block *b = &list->blocks[i];
        for (int r = 0; r < b->nruns; r++) {
            append_text(out, len, cap, b->runs[r].text);
        }
        append_text(out, len, cap, "\n");
        collect_list(&b->children, out, len, cap, depth + 1);
        if (b->table != NULL) {
            collect_list(&b->table->caption, out, len, cap, depth + 1);
            for (int r = 0; r < b->table->nrows; r++) {
                for (int c = 0; c < b->table->rows[r].ncells; c++) {
                    collect_list(&b->table->rows[r].cells[c].blocks, out, len, cap,
                                 depth + 1);
                }
            }
        }
    }
}

static char *document_text(const struct document *doc)
{
    size_t cap = 2048;
    size_t len = 0;
    char *out = dmfm_malloc(cap);
    assert(out != NULL);
    out[0] = '\0';
    collect_list(&doc->body, &out, &len, &cap, 0);
    return out;
}

static char *block_text(const struct block *block)
{
    size_t cap = 256;
    size_t len = 0;
    char *out = dmfm_malloc(cap);
    assert(out != NULL);
    out[0] = '\0';
    if (block != NULL) {
        for (int r = 0; r < block->nruns; r++) {
            append_text(&out, &len, &cap, block->runs[r].text);
        }
    }
    return out;
}

static void send_key(struct browser *b, enum navinet_key key, bool pressed, double now)
{
    struct key_event ev;
    ev.key = key;
    ev.code = 0;
    ev.pressed = pressed;
    browser_handle_key(b, &ev, now);
}

static void tap_key(struct browser *b, enum navinet_key key, double now)
{
    send_key(b, key, true, now);
    send_key(b, key, false, now + 0.01);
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

static int find_element_op(const struct browser *b, uint32_t element_id)
{
    for (int i = 0; i < b->layout.nops; i++) {
        const struct draw_op *op = &b->layout.ops[i];
        if (op->element_id == element_id &&
            (op->type == OP_TEXT || op->type == OP_CONTROL || op->type == OP_IMAGE)) {
            return i;
        }
    }
    return -1;
}

static void point_at_op(struct browser *b, const struct draw_op *op)
{
    int target_scroll = op->y - 20;
    if (target_scroll < 0) {
        target_scroll = 0;
    }
    browser_set_scroll(b, target_scroll);
    int y;
    if (op->type == OP_TEXT && op->font != NULL) {
        y = op->y - op->font->ascent + op->font->line_height / 2;
    } else {
        y = op->y + op->h / 2;
    }
    b->pointer_x = op->x + op->w / 2 - b->viewport_x;
    b->pointer_y = y - b->scroll_y;
}

static void point_at_control(struct browser *b, const struct form_control *control)
{
    int idx = find_control_op(b, control);
    assert(idx >= 0);
    point_at_op(b, &b->layout.ops[idx]);
    idx = find_control_op(b, control);
    assert(idx >= 0);
}

static void test_closures_and_functions(void)
{
    struct document *doc = doc_create("Closures", "navinet://closures");
    struct test_run run;

    assert(run_script(doc,
                      "let double = |x| x * 2;\n"
                      "document.write(str(double(10)));\n",
                      true, &run));
    assert(strcmp(run.output, "20\n") == 0);

    assert(run_script(doc,
                      "fn inc(x: i32) -> i32 { x + 1 }\n"
                      "let f = inc;\n"
                      "fn apply(cb: fn(i32) -> i32, x: i32) -> i32 { cb(x) }\n"
                      "let d: fn(i32) -> i32 = |x| x * 2;\n"
                      "document.write(str(f(4)) + \",\" + str(apply(d, 5)));\n",
                      true, &run));
    assert(strcmp(run.output, "5,10\n") == 0);

    assert(run_script(doc,
                      "mut counter: i32 = 0;\n"
                      "let bump = || { counter = counter + 1; };\n"
                      "bump();\n"
                      "bump();\n"
                      "document.write(str(counter));\n",
                      true, &run));
    assert(strcmp(run.output, "2\n") == 0);

    assert(run_script(doc,
                      "fn make_adder(n: i32) -> fn(i32) -> i32 {\n"
                      "    |x| x + n\n"
                      "}\n"
                      "let add3 = make_adder(3);\n"
                      "document.write(str(add3(4)));\n",
                      true, &run));
    assert(strcmp(run.output, "7\n") == 0);

    assert(run_script(doc,
                      "fn make_counter() -> fn() -> i32 {\n"
                      "    mut n: i32 = 0;\n"
                      "    || { n = n + 1; n }\n"
                      "}\n"
                      "let c = make_counter();\n"
                      "c();\n"
                      "document.write(str(c()));\n",
                      true, &run));
    assert(strcmp(run.output, "2\n") == 0);

    assert(run_script(doc,
                      "mut fact = |n: i32| { return 1; };\n"
                      "fact = |n: i32| {\n"
                      "    if n <= 1 { return 1; }\n"
                      "    return n * fact(n - 1);\n"
                      "};\n"
                      "document.write(str(fact(5)));\n",
                      true, &run));
    assert(strcmp(run.output, "120\n") == 0);

    assert(run_script(doc,
                      "let x = |a: i32, b: i32| a + b;\n"
                      "document.write(str(x(2, 3)));\n",
                      true, &run));
    assert(strcmp(run.output, "5\n") == 0);

    /* Closure type-checking diagnostics. */
    const char *bad = "let x = |a: i32| a + 1;\nlet y: fn(i32) -> String = x;\n";
    assert(!run_script(doc, bad, true, &run));
    assert(run.status == 1);
    assert(strstr(run.error, "expected fn(i32) -> String") != NULL);

    const char *imm = "let n = 1;\nlet f = || { n = 2; };\n";
    assert(!run_script(doc, imm, true, &run));
    assert(run.status == 1);
    assert(strstr(run.error, "immutable") != NULL);

    doc_free(doc);
}

static struct document *event_doc(void)
{
    const char *html =
        "<html><body>"
        "<h1 id=\"heading\">Heading</h1>"
        "<p id=\"target\">Target</p>"
        "<form id=\"myform\" action=\"https://example.test/submitted\" method=\"GET\">"
        "<input id=\"cb\" name=\"cb\" type=\"checkbox\" value=\"yes\">"
        "<input id=\"txt\" name=\"txt\" type=\"text\" value=\"abc\" size=\"6\">"
        "<input id=\"go\" name=\"go\" type=\"submit\" value=\"Go\">"
        "</form>"
        "<script type=\"text/crustscript\">\n"
        "let heading = document.get_element_by_id(\"heading\");\n"
        "heading.on(\"mouseout\", || { document.write(\"ev_mouseout\"); });\n"
        "heading.on(\"mouseover\", || { document.write(\"ev_mouseover\"); });\n"
        "let target = document.get_element_by_id(\"target\");\n"
        "mut clicks: i32 = 0;\n"
        "target.on(\"click\", || {\n"
        "    clicks = clicks + 1;\n"
        "    target.set_text(\"Clicks=\" + str(clicks));\n"
        "    document.write(\"ev_click\");\n"
        "});\n"
        "target.on(\"load\", || { document.write(\"ev_load\"); });\n"
        "let cb = document.get_element_by_id(\"cb\");\n"
        "cb.on(\"change\", || { document.write(\"ev_change\"); });\n"
        "let txt = document.get_element_by_id(\"txt\");\n"
        "txt.on(\"focus\", || { document.write(\"ev_focus\"); });\n"
        "txt.on(\"blur\", || { document.write(\"ev_blur\"); });\n"
        "let form = document.get_element_by_id(\"myform\");\n"
        "form.on(\"submit\", || { document.write(\"ev_submit\"); });\n"
        "document.write(\"script_done\");\n"
        "</script>"
        "</body></html>";
    return html_parse_document(html, strlen(html), "https://example.test/page",
                               "Events");
}

static void test_events(void)
{
    struct document *doc = event_doc();
    assert(doc != NULL);
    struct browser b;
    browser_init(&b, doc, 640, 480);
    assert(b.script_runtime != NULL);
    char *all = document_text(doc);
    assert(strstr(all, "script_done") != NULL);
    assert(strstr(all, "ev_load") != NULL);
    DMFM_FREE(all);

    struct dom_element *target = doc_get_element_by_dom_id(doc, "target");
    struct dom_element *heading = doc_get_element_by_dom_id(doc, "heading");
    struct dom_element *cb = doc_get_element_by_dom_id(doc, "cb");
    struct dom_element *txt = doc_get_element_by_dom_id(doc, "txt");
    struct dom_element *form = doc_get_element_by_dom_id(doc, "myform");
    assert(target && heading && cb && txt && form);
    assert(cb->control != NULL && txt->control != NULL && form->form != NULL);

    /* Click callback twice: persistent mutable capture survives callbacks. */
    int idx = find_element_op(&b, target->element_id);
    assert(idx >= 0);
    point_at_op(&b, &b.layout.ops[idx]);
    tap_key(&b, NK_A, 2.0);
    tap_key(&b, NK_A, 2.1);
    all = document_text(doc);
    assert(strstr(all, "ev_click") != NULL);
    DMFM_FREE(all);
    struct block *tblock = doc_element_block(doc, target);
    char *ttext = block_text(tblock);
    assert(strcmp(ttext, "Clicks=2") == 0);
    DMFM_FREE(ttext);
    assert(b.script_runtime->scratch_arena.live_bytes == 0);
    assert(b.script_runtime->page_arena.peak_bytes > 0);

    /* Checkbox change event. */
    struct form_control *cb_ctrl = (struct form_control *)cb->control;
    point_at_control(&b, cb_ctrl);
    tap_key(&b, NK_A, 3.0);
    all = document_text(doc);
    assert(strstr(all, "ev_change") != NULL);
    DMFM_FREE(all);

    /* Focus/blur around control editing. */
    struct form_control *txt_ctrl = (struct form_control *)txt->control;
    point_at_control(&b, txt_ctrl);
    tap_key(&b, NK_A, 4.0);
    assert(browser_inline_edit_active(&b));
    all = document_text(doc);
    assert(strstr(all, "ev_focus") != NULL);
    DMFM_FREE(all);
    tap_key(&b, NK_X, 4.1);
    all = document_text(doc);
    assert(strstr(all, "ev_blur") != NULL);
    DMFM_FREE(all);

    /* Mouseover / mouseout on heading. */
    b.pointer_x = 2;
    b.pointer_y = b.viewport_h - 2;
    browser_tick(&b, 5.0);
    int hidx = find_element_op(&b, heading->element_id);
    assert(hidx >= 0);
    point_at_op(&b, &b.layout.ops[hidx]);
    browser_tick(&b, 5.1);
    all = document_text(doc);
    assert(strstr(all, "ev_mouseover") != NULL);
    DMFM_FREE(all);
    b.pointer_x = 2;
    b.pointer_y = b.viewport_h - 2;
    browser_tick(&b, 5.2);
    all = document_text(doc);
    assert(strstr(all, "ev_mouseout") != NULL);
    DMFM_FREE(all);

    /* Submit event fires when the form's submit control is activated. */
    struct form_control *submit_ctrl = NULL;
    for (int i = 0; i < form->form->ncontrols; i++) {
        if (form->form->controls[i]->kind == FC_SUBMIT) {
            submit_ctrl = form->form->controls[i];
            break;
        }
    }
    assert(submit_ctrl != NULL);
    point_at_control(&b, submit_ctrl);
    tap_key(&b, NK_A, 6.0);
    all = document_text(doc);
    assert(strstr(all, "ev_submit") != NULL);
    DMFM_FREE(all);
    char pending[BROWSER_URL_MAX];
    assert(browser_take_pending(&b, pending, sizeof(pending)));
    assert(strncmp(pending, "https://example.test/submitted?", 31) == 0);

    browser_free(&b);
}

static void test_event_errors(void)
{
    struct document *doc = doc_create("Event errors", "navinet://ev");
    assert(doc != NULL);
    struct dom_element *el = doc_add_element(doc, "P", "target", 0);
    struct block *block = doc_add_block(doc, BLOCK_P);
    doc_block_assign_element(block, el);
    const char *copy = doc_strdup_len(doc, "Target", 6);
    block_add_run(block, copy, STYLE_BODY);

    struct test_run run;
    assert(!run_script(doc, "document.get_element_by_id(\"target\").on(\"click\", 1);\n",
                       true, &run));
    assert(run.status == 1);
    assert(strstr(run.error, "method argument") != NULL);

    assert(!run_script(doc,
                       "document.get_element_by_id(\"target\").on(\"click\", |x| x);\n",
                       true, &run));
    assert(run.status == 1);
    assert(strstr(run.error, "closure has 1 parameter") != NULL);

    assert(!run_script(doc, "document.get_element_by_id(\"target\").on(\"bogus\", || {});\n",
                       true, &run));
    assert(run.status == 2);
    assert(strstr(run.error, "unsupported event") != NULL);
    doc_free(doc);
}

static void test_external_scripts(void)
{
    const char *html =
        "<html><body>"
        "<p id=\"out\">External test</p>"
        "<script type=\"text/crustscript\" src=\"main.crs\"></script>"
        "<script type=\"text/crustscript\">document.write(\"inline_after\");</script>"
        "</body></html>";
    struct document *doc = html_parse_document(html, strlen(html),
                                               "https://example.test/a/page.html",
                                               "External");
    assert(doc != NULL);
    assert(doc->nscripts == 2);
    assert(doc->scripts[0].external);
    assert(doc->scripts[0].source == NULL);
    assert(strcmp(doc->scripts[0].src_url, "https://example.test/a/main.crs") == 0);
    assert(!doc->scripts[1].external);
    assert(doc->scripts[1].source != NULL);
    assert(strstr(doc->scripts[1].source, "inline_after") != NULL);

    /* Simulate a successfully fetched external unit and verify document order. */
    const char *ext_src = "document.write(\"external_first\");";
    doc->scripts[0].source = doc_strdup_len(doc, ext_src, strlen(ext_src));
    struct browser b;
    browser_init(&b, doc, 640, 480);
    char *all = document_text(doc);
    const char *ext = strstr(all, "external_first");
    const char *inl = strstr(all, "inline_after");
    assert(ext != NULL && inl != NULL && ext < inl);
    DMFM_FREE(all);
    browser_free(&b);

    /* External load error is reported without crashing inline scripts. */
    doc = html_parse_document(html, strlen(html), "https://example.test/a/page.html",
                              "External error");
    assert(doc != NULL);
    doc->scripts[0].error = doc_strdup_len(doc, "fetch failed", 12);
    browser_init(&b, doc, 640, 480);
    all = document_text(doc);
    assert(strstr(all, "inline_after") != NULL);
    DMFM_FREE(all);
    browser_free(&b);

    /* Inline body is ignored when SRC is present. */
    const char *html2 =
        "<body><script type=\"text/crustscript\" src=\"/x.crs\">"
        "document.write(\"ignored\");</script></body>";
    doc = html_parse_document(html2, strlen(html2), "https://example.test/",
                              "SRC");
    assert(doc != NULL && doc->nscripts == 1);
    assert(doc->scripts[0].external && doc->scripts[0].source == NULL);
    doc_free(doc);
}

static void test_playground_event(void)
{
    struct document *doc = playground_page_document("sample=event&run=1");
    assert(doc != NULL);
    struct browser b;
    browser_init(&b, doc, 640, 480);
    struct dom_element *console_el = doc_get_element_by_dom_id(doc, "console");
    char *text = block_text(doc_element_block(doc, console_el));
    assert(strstr(text, "Handler ready") != NULL);
    DMFM_FREE(text);

    struct dom_element *target = doc_get_element_by_dom_id(doc, "target");
    assert(target != NULL);
    int idx = find_element_op(&b, target->element_id);
    assert(idx >= 0);
    point_at_op(&b, &b.layout.ops[idx]);
    tap_key(&b, NK_A, 2.0);
    struct block *tblock = doc_element_block(doc, target);
    text = block_text(tblock);
    assert(strcmp(text, "Clicked by CRustScript event!") == 0);
    DMFM_FREE(text);
    text = block_text(doc_element_block(doc, console_el));
    assert(strstr(text, "click event fired!") != NULL);
    DMFM_FREE(text);
    browser_free(&b);
}

int main(void)
{
    setenv("NAVINET_DATA_DIR", "build/host/crs2-data", 1);
    remove("build/host/crs2-data/settings.txt");

    test_closures_and_functions();
    test_events();
    test_event_errors();
    test_external_scripts();
    test_playground_event();
    printf("test_crs2: ok\n");
    return 0;
}
