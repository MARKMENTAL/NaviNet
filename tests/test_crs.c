#include "platform/dmfm.h"
#include "doc/document.h"
#include "form/form.h"
#include "html/html_parse.h"
#include "script/crs_runtime.h"
#include "ui/browser.h"
#include "ui/playground.h"
#include "ui/session.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct test_run {
    int status; /* 0 ok, 1 compile error, 2 runtime error */
    int line;
    int col;
    int steps;
    char error[200];
    char output[2048];
};

static void clear_run(struct test_run *run)
{
    dmfm_memset(run, 0, sizeof(*run));
}

static bool run_script(struct document *doc, const char *source, bool capture,
                       int max_steps, struct test_run *run)
{
    clear_run(run);
    struct crs_runtime rt;
    crs_runtime_init(&rt, doc);
    crs_runtime_set_capture(&rt, capture);
    crs_runtime_clear_capture(&rt);
    if (max_steps > 0) {
        rt.max_steps = max_steps;
    }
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
    size_t cap = 1024;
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

static struct dom_element *add_element_block(struct document *doc, enum block_kind kind,
                                             const char *tag, const char *dom_id,
                                             const char *text)
{
    struct dom_element *el = doc_add_element(doc, tag, dom_id, 0);
    assert(el != NULL);
    struct block *block = doc_add_block(doc, kind);
    assert(block != NULL);
    doc_block_assign_element(block, el);
    if (text != NULL) {
        const char *copy = doc_strdup_len(doc, text, strlen(text));
        assert(copy != NULL);
        block_add_run(block, copy, STYLE_BODY);
    }
    return el;
}

static struct document *make_dom_doc(void)
{
    struct document *doc = doc_create("DOM Test", "navinet://test");
    assert(doc != NULL);
    add_element_block(doc, BLOCK_H1, "H1", "heading", "Old heading");
    add_element_block(doc, BLOCK_CONTAINER, "DIV", "box", NULL);
    return doc;
}

static void expect_compile_error(const char *source, const char *needle, int line)
{
    struct document *doc = doc_create("Err", "navinet://err");
    struct test_run run;
    assert(!run_script(doc, source, true, 0, &run));
    assert(run.status == 1);
    assert(strstr(run.error, needle) != NULL);
    if (line > 0) {
        assert(run.line == line);
    }
    assert(run.line > 0 && run.col > 0);
    doc_free(doc);
}

static void test_parser_and_checker(void)
{
    expect_compile_error("let x = ;", "expected expression", 1);
    expect_compile_error("let s = \"unterminated;", "unterminated string", 1);
    expect_compile_error("let x = 1;\nx = 2;", "immutable", 2);
    expect_compile_error("let x: i32 = \"no\";", "expected i32", 1);
    expect_compile_error("let x = 1 + true;", "arithmetic requires", 1);
    expect_compile_error("let x = missing;", "undefined variable", 1);
    expect_compile_error("let x = ghost(1);", "undefined function", 1);
    expect_compile_error("fn f(a: i32) -> i32 { return true; }", "return value", 1);
    expect_compile_error("fn f() {}\nfn f() {}", "duplicate function", 2);
    expect_compile_error("fn f(a: i32) {}\nlet x = f();", "expects 1 argument", 2);
    expect_compile_error("document.write(1);", "argument", 1);
    expect_compile_error("document.nope();", "unknown document method", 1);
    expect_compile_error("let x = document;", "cannot store document", 1);
    expect_compile_error("fn f() -> i32 {}", "must return i32", 1);
    expect_compile_error("fn f(a: i32) -> i32 { return a; }\nf(true);",
                         "function argument", 2);
    expect_compile_error("let x: bool = !1;", "unary '!' requires bool", 1);
    expect_compile_error("fn f(a: i32) -> i32 { return a; }\nlet y = f(1, 2);",
                         "expects 1 argument", 2);
    expect_compile_error("return 1;", "outside of a function", 1);
}

static void test_language_vm(void)
{
    struct document *doc = doc_create("VM", "navinet://vm");
    struct test_run run;

    assert(run_script(doc,
                      "// line comment\n/* block comment */\n"
                      "let msg: String = \"Hi\" + \"!\";\n"
                      "document.write(msg);\n",
                      true, 0, &run));
    assert(run.status == 0);
    assert(strcmp(run.output, "Hi!\n") == 0);

    assert(run_script(doc,
                      "fn add(a: i32, b: i32) -> i32 { a + b }\n"
                      "fn fact(n: i32) -> i32 {\n"
                      "    if n <= 1 { return 1; }\n"
                      "    return n * fact(n - 1);\n"
                      "}\n"
                      "let x = add(20, 22);\n"
                      "let f = fact(5);\n"
                      "document.write(str(x) + \",\" + str(f));\n",
                      true, 0, &run));
    assert(run.status == 0);
    assert(strcmp(run.output, "42,120\n") == 0);

    assert(run_script(doc,
                      "mut total: i32 = 0;\n"
                      "mut i: i32 = 1;\n"
                      "while i <= 5 {\n"
                      "    if i % 2 == 0 {\n"
                      "        total = total + i;\n"
                      "    } else {\n"
                      "        total = total + 1;\n"
                      "    }\n"
                      "    i = i + 1;\n"
                      "}\n"
                      "let a = false && (1 / 0 == 0);\n"
                      "let b = true || (1 / 0 == 0);\n"
                      "if !a && b { document.write(\"total=\" + str(total)); }\n",
                      true, 0, &run));
    assert(run.status == 0);
    assert(strcmp(run.output, "total=9\n") == 0);

    assert(run_script(doc,
                      "fn greet(name: String) -> String {\n"
                      "    return \"Hi, \" + name;\n"
                      "}\n"
                      "fn noop() {}\n"
                      "noop();\n"
                      "let f: f64 = 1.5 * 2.0;\n"
                      "let c: char = 'A';\n"
                      "if f > 2.9 && f < 3.1 && c == 'A' {\n"
                      "    document.write(greet(\"CRust\"));\n"
                      "}\n",
                      true, 0, &run));
    assert(run.status == 0);
    assert(strcmp(run.output, "Hi, CRust\n") == 0);

    assert(!run_script(doc,
                       "let x: i32 = 2147483647 + 1;\n"
                       "document.write(str(x));\n",
                       true, 0, &run));
    assert(run.status == 2);
    assert(strstr(run.error, "overflow") != NULL);

    assert(!run_script(doc, "let x = 5 / 0;\n", true, 0, &run));
    assert(run.status == 2);
    assert(strstr(run.error, "division by zero") != NULL);

    assert(!run_script(doc, "while true {}\n", true, 80, &run));
    assert(run.status == 2);
    assert(strstr(run.error, "step limit") != NULL);

    assert(!run_script(doc,
                       "fn down(n: i32) -> i32 {\n"
                       "    if n <= 0 { return 0; }\n"
                       "    return down(n - 1);\n"
                       "}\n"
                       "let x = down(100);\n",
                       true, 0, &run));
    assert(run.status == 2);
    assert(strstr(run.error, "call depth") != NULL);

    assert(run_script(doc, "let c: char = '\\n'; let s = \"a\\tb\";\ndocument.write(s);\n",
                      true, 0, &run));
    assert(run.status == 0);
    assert(strcmp(run.output, "a\tb\n") == 0);

    doc_free(doc);
}

static void test_dom_host(void)
{
    struct document *doc = make_dom_doc();
    struct test_run run;

    assert(run_script(doc,
                      "let h = document.get_element_by_id(\"heading\");\n"
                      "let old = h.get_text();\n"
                      "h.set_text(\"New heading\");\n"
                      "h.set_attribute(\"ALIGN\", \"CENTER\");\n"
                      "let align = h.get_attribute(\"align\");\n"
                      "let missing = h.get_attribute(\"nothing\");\n"
                      "document.write(old + \" -> \" + align + \" -> \" + h.get_text());\n"
                      "document.write(\"missing=[\" + missing + \"]\");\n",
                      true, 0, &run));
    assert(run.status == 0);
    assert(strstr(run.output, "Old heading -> CENTER -> New heading") != NULL);
    assert(strstr(run.output, "missing=[]") != NULL);
    struct dom_element *heading = doc_get_element_by_dom_id(doc, "heading");
    assert(heading != NULL);
    struct block *hblock = doc_element_block(doc, heading);
    assert(hblock != NULL);
    char *text = block_text(hblock);
    assert(strcmp(text, "New heading") == 0);
    DMFM_FREE(text);
    assert(strcmp(doc_element_get_attribute(heading, "align"), "CENTER") == 0);

    assert(run_script(doc,
                      "let h = document.get_element_by_id(\"heading\");\n"
                      "h.remove_attribute(\"align\");\n"
                      "h.set_visible(false);\n",
                      true, 0, &run));
    assert(run.status == 0);
    assert(doc_element_get_attribute(heading, "align") == NULL);
    assert(hblock->hidden);
    assert(run_script(doc,
                      "let h = document.get_element_by_id(\"heading\");\n"
                      "h.set_visible(true);\n",
                      true, 0, &run));
    assert(run.status == 0);
    assert(!hblock->hidden);

    int before_blocks = doc->body.nblocks;
    assert(run_script(doc, "document.write(\"normal output\");\n", false, 0, &run));
    assert(run.status == 0);
    assert(doc->body.nblocks == before_blocks + 1);
    const struct block *last = &doc->body.blocks[doc->body.nblocks - 1];
    text = block_text(last);
    assert(strcmp(text, "normal output") == 0);
    DMFM_FREE(text);

    assert(!run_script(doc, "let x = document.get_element_by_id(\"missing\");\n",
                       true, 0, &run));
    assert(run.status == 2);
    assert(strstr(run.error, "element not found") != NULL);

    assert(run_script(doc,
                      "let box = document.get_element_by_id(\"box\");\n"
                      "let p = document.create_element(\"P\");\n"
                      "p.set_text(\"child text\");\n"
                      "p.set_attribute(\"ID\", \"child\");\n"
                      "let c = p.get_text();\n"
                      "box.append_child(p);\n"
                      "document.write(c);\n",
                      true, 0, &run));
    assert(run.status == 0);
    assert(strcmp(run.output, "child text\n") == 0);
    struct dom_element *box = doc_get_element_by_dom_id(doc, "box");
    struct dom_element *child = doc_get_element_by_dom_id(doc, "child");
    assert(box != NULL && child != NULL);
    assert(child->parent == box->element_id);
    struct block *box_block = doc_element_block(doc, box);
    assert(box_block != NULL && box_block->kind == BLOCK_CONTAINER);
    assert(box_block->children.nblocks == 1);
    struct block *cblock = doc_element_block(doc, child);
    char *ctext = block_text(cblock);
    assert(strcmp(ctext, "child text") == 0);
    DMFM_FREE(ctext);

    assert(run_script(doc,
                      "let box = document.get_element_by_id(\"box\");\n"
                      "let child = document.get_element_by_id(\"child\");\n"
                      "box.remove_child(child);\n",
                      true, 0, &run));
    assert(run.status == 0);
    assert(box_block->children.nblocks == 0);
    assert(!child->attached);

    doc_free(doc);
}

static void test_terminal_dom(void)
{
    const char *html =
        "<div class=\"terminal\" id=\"win\">"
        "<div class=\"term-bar\"><span class=\"term-title\">Old title</span></div>"
        "<div class=\"window-body\"><p id=\"win-body\">Old body</p></div>"
        "</div>";
    struct document *doc = html_parse_document(html, strlen(html),
                                               "navinet://term", "Term");
    assert(doc != NULL);
    struct dom_element *slot = doc_add_element(doc, "DIV", "slot", 0);
    struct block *slot_block = doc_add_block(doc, BLOCK_CONTAINER);
    assert(slot != NULL && slot_block != NULL);
    doc_block_assign_element(slot_block, slot);
    struct test_run run;
    assert(run_script(doc,
                      "let win = document.get_element_by_id(\"win\");\n"
                      "let old = win.get_text();\n"
                      "win.set_text(\"Updated title\");\n"
                      "let body = document.get_element_by_id(\"win-body\");\n"
                      "body.set_text(\"Updated body\");\n"
                      "document.write(old + \" -> \" + win.get_text());\n"
                      "let crs_win = document.create_element(\"DIV\");\n"
                      "crs_win.set_attribute(\"CLASS\", \"terminal\");\n"
                      "crs_win.set_attribute(\"ID\", \"crs-win\");\n"
                      "crs_win.set_text(\"CRustScript title\");\n"
                      "let line = document.create_element(\"P\");\n"
                      "line.set_text(\"CRustScript body\");\n"
                      "crs_win.append_child(line);\n"
                      "let slot = document.get_element_by_id(\"slot\");\n"
                      "slot.append_child(crs_win);\n",
                      true, 0, &run));
    assert(run.status == 0);
    assert(strcmp(run.output, "Old title -> Updated title\n") == 0);
    struct dom_element *win = doc_get_element_by_dom_id(doc, "win");
    struct dom_element *body = doc_get_element_by_dom_id(doc, "win-body");
    struct dom_element *crs_win = doc_get_element_by_dom_id(doc, "crs-win");
    assert(win != NULL && body != NULL && slot != NULL && crs_win != NULL);
    struct block *win_block = doc_element_block(doc, win);
    assert(win_block != NULL && win_block->kind == BLOCK_TERMINAL);
    assert(win_block->terminal_title != NULL);
    assert(strcmp(win_block->terminal_title, "Updated title") == 0);
    assert(win_block->children.nblocks >= 1);
    char *text = block_text(doc_element_block(doc, body));
    assert(strcmp(text, "Updated body") == 0);
    DMFM_FREE(text);
    assert(doc_element_block(doc, slot) == slot_block);
    assert(slot_block->kind == BLOCK_CONTAINER);
    assert(slot_block->children.nblocks == 1);
    struct block *crs_block = doc_element_block(doc, crs_win);
    assert(crs_block != NULL && crs_block->kind == BLOCK_TERMINAL);
    assert(crs_block->terminal_title != NULL);
    assert(strcmp(crs_block->terminal_title, "CRustScript title") == 0);
    assert(crs_block->children.nblocks == 1);
    text = block_text(&crs_block->children.blocks[0]);
    assert(strcmp(text, "CRustScript body") == 0);
    DMFM_FREE(text);
    assert(crs_win->parent == slot->element_id);
    doc_free(doc);
}

static void test_playground_windows(void)
{
    struct document *doc = playground_page_document("sample=windows&run=0");
    assert(doc != NULL);
    char *all = document_text(doc);
    assert(strstr(all, "Custom HTML Windows") != NULL);
    assert(strstr(all, "<div class=\"terminal\"") != NULL);
    DMFM_FREE(all);
    assert(doc_get_element_by_dom_id(doc, "window-demo-target") != NULL);
    struct dom_element *win_el = doc_get_element_by_dom_id(doc, "html-window");
    assert(win_el != NULL);
    struct block *win_block = doc_element_block(doc, win_el);
    assert(win_block != NULL && win_block->kind == BLOCK_TERMINAL);
    assert(win_block->terminal_title != NULL);
    assert(strcmp(win_block->terminal_title, "html@playground:~/example") == 0);
    doc_free(doc);

    doc = playground_page_document("sample=windows&run=1");
    assert(doc != NULL);
    struct browser browser;
    browser_init(&browser, doc, 640, 480);
    struct dom_element *console_el = doc_get_element_by_dom_id(doc, "console");
    char *text = block_text(doc_element_block(doc, console_el));
    assert(strstr(text, "Updated HTML window title and body.") != NULL);
    assert(strstr(text, "Created a new terminal window with CRustScript.") != NULL);
    DMFM_FREE(text);
    win_el = doc_get_element_by_dom_id(doc, "html-window");
    win_block = doc_element_block(doc, win_el);
    assert(win_block != NULL && win_block->kind == BLOCK_TERMINAL);
    assert(win_block->terminal_title != NULL);
    assert(strcmp(win_block->terminal_title,
                  "html@playground:~/updated-by-crs") == 0);
    assert(win_block->children.nblocks >= 1);
    struct dom_element *body_el = doc_get_element_by_dom_id(doc, "html-window-body");
    assert(body_el != NULL);
    text = block_text(doc_element_block(doc, body_el));
    assert(strcmp(text, "Body updated by CRustScript; Motif chrome stays intact.") == 0);
    DMFM_FREE(text);
    struct dom_element *crs_win = doc_get_element_by_dom_id(doc, "crs-window");
    assert(crs_win != NULL);
    struct block *crs_block = doc_element_block(doc, crs_win);
    assert(crs_block != NULL && crs_block->kind == BLOCK_TERMINAL);
    assert(crs_block->terminal_title != NULL);
    assert(strcmp(crs_block->terminal_title,
                  "crs@playground:~/new-window") == 0);
    assert(crs_block->children.nblocks == 1);
    text = block_text(&crs_block->children.blocks[0]);
    assert(strcmp(text, "Created with create_element and class=terminal.") == 0);
    DMFM_FREE(text);
    int windows = 0;
    bool saw_crs_window = false;
    for (int i = 0; i < browser.layout.nops; i++) {
        const struct draw_op *op = &browser.layout.ops[i];
        if (op->type == OP_WINDOW) {
            windows++;
            if (op->text != NULL &&
                strcmp(op->text, "crs@playground:~/new-window") == 0) {
                saw_crs_window = true;
            }
        }
    }
    assert(windows >= 2);
    assert(saw_crs_window);
    browser_free(&browser);
}

static void test_inline_html_scripts(void)
{
    const char *html =
        "<html><body>"
        "<h1 id=\"heading\">Hello</h1>"
        "<p id=\"target\">Target initial</p>"
        "<script type=\"text/crustscript\">\n"
        "let h = document.get_element_by_id(\"heading\");\n"
        "h.set_text(\"Updated by inline script\");\n"
        "let t = document.get_element_by_id(\"target\");\n"
        "t.set_attribute(\"ALIGN\", \"CENTER\");\n"
        "document.write(\"script ran\");\n"
        "</script>"
        "<script>this is not crustscript and is ignored</script>"
        "<script type=\"text/crustscript\">\n"
        "let t = document.get_element_by_id(\"target\");\n"
        "t.set_text(\"Second script updated target\");\n"
        "</script>"
        "</body></html>";
    struct document *doc = html_parse_document(html, strlen(html),
                                               "http://example.test/script",
                                               "Script test");
    assert(doc != NULL);
    assert(doc->nscripts == 2);
    struct dom_element *heading = doc_get_element_by_dom_id(doc, "heading");
    struct dom_element *target = doc_get_element_by_dom_id(doc, "target");
    assert(heading != NULL && target != NULL);

    struct browser browser;
    browser_init(&browser, doc, 640, 480);
    struct block *hblock = doc_element_block(doc, heading);
    struct block *tblock = doc_element_block(doc, target);
    assert(hblock != NULL && tblock != NULL);
    char *htext = block_text(hblock);
    char *ttext = block_text(tblock);
    assert(strcmp(htext, "Updated by inline script") == 0);
    assert(strcmp(ttext, "Second script updated target") == 0);
    DMFM_FREE(htext);
    DMFM_FREE(ttext);
    assert(strcmp(doc_element_get_attribute(target, "ALIGN"), "CENTER") == 0);
    char *all = document_text(doc);
    assert(strstr(all, "script ran") != NULL);
    DMFM_FREE(all);
    browser_free(&browser);
}

static void test_playground(void)
{
    struct document *doc = playground_page_document(NULL);
    assert(doc != NULL);
    struct browser browser;
    browser_init(&browser, doc, 640, 480);
    struct dom_element *console_el = doc_get_element_by_dom_id(doc, "console");
    assert(console_el != NULL);
    struct block *console = doc_element_block(doc, console_el);
    char *text = block_text(console);
    assert(strstr(text, "Hello from CRustScript!") != NULL);
    DMFM_FREE(text);
    assert(doc->forms != NULL && doc->nforms >= 1 && doc->forms[0]->ncontrols >= 2);
    struct form_control *code = doc->forms[0]->controls[0];
    assert(code->kind == FC_TEXTAREA && code->value != NULL);
    assert(strstr(code->value, "document.write") != NULL);
    char *all = document_text(doc);
    assert(strstr(all, "Ran OK") != NULL);
    DMFM_FREE(all);
    browser_free(&browser);

    doc = playground_page_document("sample=dom&run=1");
    assert(doc != NULL);
    browser_init(&browser, doc, 640, 480);
    struct dom_element *target = doc_get_element_by_dom_id(doc, "target");
    assert(target != NULL);
    struct block *tblock = doc_element_block(doc, target);
    text = block_text(tblock);
    assert(strcmp(text, "Updated by CRustScript!") == 0);
    DMFM_FREE(text);
    console_el = doc_get_element_by_dom_id(doc, "console");
    text = block_text(doc_element_block(doc, console_el));
    assert(strstr(text, "Old text:") != NULL);
    assert(strstr(text, "New text: Updated by CRustScript!") != NULL);
    DMFM_FREE(text);
    browser_free(&browser);

    const char *encoded =
        "sample=hello&run=1";
    doc = playground_page_document(encoded);
    assert(doc != NULL);
    browser_init(&browser, doc, 640, 480);
    console_el = doc_get_element_by_dom_id(doc, "console");
    text = block_text(doc_element_block(doc, console_el));
    assert(strstr(text, "Hello from CRustScript!") != NULL);
    DMFM_FREE(text);
    browser_free(&browser);

    doc = playground_page_document("code=let%20x%20%3D%20%3B");
    assert(doc != NULL);
    browser_init(&browser, doc, 640, 480);
    console_el = doc_get_element_by_dom_id(doc, "console");
    text = block_text(doc_element_block(doc, console_el));
    assert(strstr(text, "Compile error") != NULL);
    DMFM_FREE(text);
    all = document_text(doc);
    assert(strstr(all, "Compile failed") != NULL);
    DMFM_FREE(all);
    browser_free(&browser);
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
    struct key_event ev;
    ev.key = NK_A;
    ev.code = 0;
    ev.pressed = true;
    browser_handle_key(b, &ev, now + 0.01);
    ev.pressed = false;
    browser_handle_key(b, &ev, now + 0.02);
}

static void test_playground_form_run(void)
{
    struct document *doc = playground_page_document("sample=hello&run=0");
    assert(doc != NULL);
    struct browser browser;
    browser_init(&browser, doc, 640, 480);
    struct form *form = doc->forms[0];
    struct form_control *code = form->controls[0];
    struct form_control *run = form->controls[1];
    assert(code->kind == FC_TEXTAREA && run->kind == FC_SUBMIT);
    form_control_set_value(code, "document.write(\"from run form\");");
    click_control(&browser, run, 2.0);
    struct browser_request pending;
    assert(browser_take_request(&browser, &pending));
    assert(strcmp(pending.url, "navinet://playground?run=1") == 0);
    const char *source = browser_pending_playground_source(&browser);
    assert(source != NULL);
    assert(strcmp(source, "document.write(\"from run form\");") == 0);
    struct browser_session session;
    browser_session_init(&session, 5000, false, NULL);
    browser_session_navigate(&session, &browser, pending.url, &pending, 3.0);
    assert(browser_pending_playground_source(&browser) == NULL);
    assert(browser.doc != NULL && browser.doc->forms != NULL &&
           browser.doc->nforms >= 1);
    struct form *result_form = browser.doc->forms[0];
    struct form_control *result_code = result_form->controls[0];
    assert(result_code->kind == FC_TEXTAREA);
    assert(result_code->value != NULL);
    assert(strcmp(result_code->value,
                  "document.write(\"from run form\");") == 0);
    struct dom_element *console_el = doc_get_element_by_dom_id(browser.doc, "console");
    assert(console_el != NULL);
    char *text = block_text(doc_element_block(browser.doc, console_el));
    assert(strstr(text, "from run form") != NULL);
    DMFM_FREE(text);
    browser_session_free(&session);
    browser_free(&browser);
}

static void test_playground_long_form_source(void)
{
    char script[4096];
    size_t len = 0;
    for (int i = 0; i < 50; i++) {
        len += (size_t)snprintf(script + len, sizeof(script) - len,
                                "// padding comment line %02d 012345678901234567890123456789\n",
                                i);
    }
    len += (size_t)snprintf(script + len, sizeof(script) - len,
                            "document.write(\"long script ok\");\n");
    assert(len > 900 && len < sizeof(script));

    struct document *doc = playground_page_document("sample=hello&run=0");
    assert(doc != NULL);
    struct browser browser;
    browser_init(&browser, doc, 640, 480);
    struct form *form = doc->forms[0];
    struct form_control *code = form->controls[0];
    struct form_control *run = form->controls[1];
    form_control_set_value(code, script);
    click_control(&browser, run, 2.0);
    assert(strstr(browser.status, "too long") == NULL);
    struct browser_request pending;
    assert(browser_take_request(&browser, &pending));
    assert(strcmp(pending.url, "navinet://playground?run=1") == 0);
    const char *source = browser_pending_playground_source(&browser);
    assert(source != NULL && strcmp(source, script) == 0);
    struct browser_session session;
    browser_session_init(&session, 5000, false, NULL);
    browser_session_navigate(&session, &browser, pending.url, &pending, 3.0);
    assert(browser.doc != NULL && browser.doc->forms != NULL &&
           browser.doc->nforms >= 1);
    struct form_control *result_code = browser.doc->forms[0]->controls[0];
    assert(result_code->value != NULL && strcmp(result_code->value, script) == 0);
    struct dom_element *console_el = doc_get_element_by_dom_id(browser.doc, "console");
    char *text = block_text(doc_element_block(browser.doc, console_el));
    assert(strstr(text, "long script ok") != NULL);
    DMFM_FREE(text);
    browser_session_free(&session);
    browser_free(&browser);

    /* Scripts beyond the CRustScript 64 KB limit are rejected before
       navigation instead of being truncated through a URL. */
    doc = playground_page_document("sample=hello&run=0");
    assert(doc != NULL);
    browser_init(&browser, doc, 640, 480);
    form = doc->forms[0];
    code = form->controls[0];
    run = form->controls[1];
    char *big = malloc(70000);
    assert(big != NULL);
    memset(big, 'a', 69999);
    big[69999] = '\0';
    form_control_set_value(code, big);
    free(big);
    click_control(&browser, run, 2.0);
    assert(strstr(browser.status, "64 KB") != NULL);
    assert(!browser_take_request(&browser, &pending));
    browser_free(&browser);
}

static void test_runtime_cleanup(void)
{
    struct document *doc = doc_create("Cleanup", "navinet://cleanup");
    assert(doc != NULL);
    struct dmfm_stats before;
    dmfm_get_stats(&before);
    struct test_run run;
    for (int i = 0; i < 4; i++) {
        assert(run_script(doc,
                          "fn twice(x: i32) -> i32 { x * 2 }\n"
                          "document.write(\"n=\" + str(twice(21)));\n",
                          true, 0, &run));
        assert(strcmp(run.output, "n=42\n") == 0);
    }
    struct dmfm_stats after;
    dmfm_get_stats(&after);
    assert(after.live_blocks == before.live_blocks);
    assert(after.live_bytes == before.live_bytes);
    doc_free(doc);
}

int main(void)
{
    setenv("NAVINET_DATA_DIR", "build/host/crs-data", 1);
    remove("build/host/crs-data/settings.txt");

    test_parser_and_checker();
    test_language_vm();
    test_dom_host();
    test_terminal_dom();
    test_inline_html_scripts();
    test_playground();
    test_playground_windows();
    test_playground_form_run();
    test_playground_long_form_source();
    test_runtime_cleanup();
    printf("test_crs: ok\n");
    return 0;
}
