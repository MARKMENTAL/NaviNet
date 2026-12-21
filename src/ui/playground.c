#include "ui/playground.h"

#include "form/form.h"
#include "platform/dmfm.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct crs_sample {
    const char *name;
    const char *title;
    const char *source;
};

static const struct crs_sample g_samples[] = {
    {
        "hello",
        "Hello console",
        "document.write(\"Hello from CRustScript!\");\n"
        "document.write(\"This console ran inside NaviNet.\");\n",
    },
    {
        "functions",
        "Functions & recursion",
        "fn add(a: i32, b: i32) -> i32 {\n"
        "    a + b\n"
        "}\n"
        "fn factorial(n: i32) -> i32 {\n"
        "    mut result: i32 = 1;\n"
        "    mut i: i32 = 2;\n"
        "    while i <= n {\n"
        "        result = result * i;\n"
        "        i = i + 1;\n"
        "    }\n"
        "    return result;\n"
        "}\n"
        "let x = add(20, 22);\n"
        "document.write(\"add = \" + str(x));\n"
        "document.write(\"5! = \" + str(factorial(5)));\n",
    },
    {
        "loop",
        "Loop & branches",
        "mut total: i32 = 0;\n"
        "mut i: i32 = 1;\n"
        "while i <= 10 {\n"
        "    if i % 2 == 0 {\n"
        "        total = total + i;\n"
        "    }\n"
        "    i = i + 1;\n"
        "}\n"
        "document.write(\"Even sum: \" + str(total));\n",
    },
    {
        "dom",
        "DOM update",
        "let target = document.get_element_by_id(\"target\");\n"
        "let old = target.get_text();\n"
        "target.set_text(\"Updated by CRustScript!\");\n"
        "target.set_attribute(\"ALIGN\", \"CENTER\");\n"
        "target.set_visible(true);\n"
        "document.write(\"Old text: \" + old);\n"
        "document.write(\"New text: \" + target.get_text());\n",
    },
    {
        "create",
        "Create & append DOM",
        "let target = document.get_element_by_id(\"target\");\n"
        "let child = document.create_element(\"P\");\n"
        "child.set_text(\"A new paragraph created by CRustScript.\");\n"
        "target.append_child(child);\n"
        "document.write(\"Appended a child paragraph after target.\");\n",
    },
    {
        "windows",
        "Custom HTML Windows",
        "// HTML windows are DIVs with class=\"terminal\".\n"
        "let win = document.get_element_by_id(\"html-window\");\n"
        "let body = document.get_element_by_id(\"html-window-body\");\n"
        "win.set_text(\"html@playground:~/updated-by-crs\");\n"
        "body.set_text(\"Body updated by CRustScript; Motif chrome stays intact.\");\n"
        "document.write(\"Updated HTML window title and body.\");\n"
        "let crs_win = document.create_element(\"DIV\");\n"
        "crs_win.set_attribute(\"CLASS\", \"terminal\");\n"
        "crs_win.set_attribute(\"ID\", \"crs-window\");\n"
        "crs_win.set_text(\"crs@playground:~/new-window\");\n"
        "let line = document.create_element(\"P\");\n"
        "line.set_text(\"Created with create_element and class=terminal.\");\n"
        "crs_win.append_child(line);\n"
        "let slot = document.get_element_by_id(\"window-demo-target\");\n"
        "slot.append_child(crs_win);\n"
        "document.write(\"Created a new terminal window with CRustScript.\");\n",
    },
    {
        "event",
        "Click event",
        "let target = document.get_element_by_id(\"target\");\n"
        "target.on(\"click\", || {\n"
        "    target.set_text(\"Clicked by CRustScript event!\");\n"
        "    document.write(\"click event fired!\");\n"
        "});\n"
        "document.write(\"Handler ready. Press A over the DOM target.\");\n",
    },
    {
        "collections",
        "Vec & iterators",
        "let nums: Vec<i32> = vec![1, 2, 3, 4, 5, 6];\n"
        "let evens = nums.iter().filter(|x| x % 2 == 0).map(|x| x * 10).collect();\n"
        "document.write(\"evens=\" + str(evens.len()) + \" first=\" + str(evens[0]));\n"
        "document.write(\"sum=\" + str(evens.iter().sum()));\n"
        "let found = match evens.iter().find(|x| x > 25) { Some(x) => x, None => -1 };\n"
        "document.write(\"found=\" + str(found));\n",
    },
    {
        "map",
        "Map lookup",
        "mut scores: Map<String, i32> = Map::new();\n"
        "scores.insert(\"ada\", 10);\n"
        "scores.insert(\"bob\", 7);\n"
        "scores.insert(\"ada\", 12);\n"
        "let ada = match scores.get(\"ada\") { Some(v) => str(v), None => \"missing\" };\n"
        "let zed = match scores.get(\"zed\") { Some(v) => str(v), None => \"missing\" };\n"
        "document.write(\"entries=\" + str(scores.len()));\n"
        "document.write(\"ada=\" + ada + \" zed=\" + zed);\n"
        "let pairs = scores.iter().map(|p| p.0 + \":\" + str(p.1)).collect();\n"
        "document.write(pairs[0] + \" \" + pairs[1]);\n",
    },
    {
        "match",
        "Option, Result & match",
        "fn describe(x: i32) -> String {\n"
        "    match x {\n"
        "        0 => \"zero\",\n"
        "        _ => match x % 2 { 0 => \"even\", _ => \"odd\" }\n"
        "    }\n"
        "}\n"
        "let ok: Result<i32, String> = Ok(5);\n"
        "let bad: Result<i32, String> = Err(\"nope\");\n"
        "document.write(describe(0) + \",\" + describe(4) + \",\" + describe(3));\n"
        "document.write(match ok { Ok(v) => \"ok=\" + str(v), Err(e) => e });\n"
        "document.write(match bad { Ok(v) => str(v), Err(e) => \"err=\" + e });\n",
    },
    {
        "timers",
        "Timers",
        "let target = document.get_element_by_id(\"target\");\n"
        "document.write(\"Timer scheduled. Waiting for ticks...\");\n"
        "set_timeout(150, || {\n"
        "    document.write(\"timeout fired\");\n"
        "});\n"
        "mut ticks: i32 = 0;\n"
        "let timer = set_interval(300, || {\n"
        "    ticks = ticks + 1;\n"
        "    target.set_text(\"Timer ticks: \" + str(ticks));\n"
        "    document.write(\"tick \" + str(ticks));\n"
        "});\n"
        "set_timeout(650, || {\n"
        "    clear_timer(timer);\n"
        "    document.write(\"interval cleared\");\n"
        "});\n",
    },
    {
        "random",
        "Random numbers",
        "let mut rng = rand::rng();\n"
        "let n = rng.random_range(1..=100);\n"
        "let f = rng.random();\n"
        "let coin = rng.random_bool(0.5);\n"
        "document.write(\"range 1..=100 = \" + str(n));\n"
        "document.write(\"float = \" + str(f));\n"
        "document.write(\"coin = \" + str(coin));\n",
    },
};

static const struct crs_sample *find_sample(const char *name)
{
    for (size_t i = 0; i < sizeof(g_samples) / sizeof(g_samples[0]); i++) {
        if (name != NULL && strcmp(g_samples[i].name, name) == 0) {
            return &g_samples[i];
        }
    }
    return &g_samples[0];
}

static int hex_value(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

static bool query_get_decoded(const char *query, const char *key, char *out, size_t cap)
{
    if (query == NULL || key == NULL || out == NULL || cap == 0) {
        return false;
    }
    if (*query == '?') {
        query++;
    }
    size_t klen = strlen(key);
    const char *p = query;
    while (*p != '\0') {
        const char *amp = strchr(p, '&');
        size_t seg_len = amp != NULL ? (size_t)(amp - p) : strlen(p);
        if (seg_len > klen && strncmp(p, key, klen) == 0 && p[klen] == '=') {
            size_t at = 0;
            const char *v = p + klen + 1;
            const char *end = p + seg_len;
            while (v < end && at + 1 < cap) {
                char c = *v++;
                if (c == '+') {
                    out[at++] = ' ';
                } else if (c == '%' && v + 1 < end) {
                    int hi = hex_value(v[0]);
                    int lo = hex_value(v[1]);
                    if (hi >= 0 && lo >= 0) {
                        out[at++] = (char)((hi << 4) | lo);
                        v += 2;
                    } else {
                        out[at++] = c;
                    }
                } else {
                    out[at++] = c;
                }
            }
            out[at] = '\0';
            return true;
        }
        if (amp == NULL) {
            break;
        }
        p = amp + 1;
    }
    return false;
}

static const char *own(struct document *doc, const char *text)
{
    if (text == NULL) {
        text = "";
    }
    return doc_strdup_len(doc, text, strlen(text));
}

static void add_text_block(struct document *doc, enum block_kind kind,
                           enum text_style style, const char *text)
{
    const char *copy = own(doc, text);
    if (copy != NULL) {
        doc_add_text(doc, kind, style, copy);
    }
}

static void add_element_text(struct document *doc, enum block_kind kind,
                             const char *tag, const char *dom_id,
                             enum text_style style, const char *text)
{
    struct dom_element *el = doc_add_element(doc, tag, dom_id, 0);
    struct block *block = doc_add_block(doc, kind);
    if (block == NULL) {
        return;
    }
    if (el != NULL) {
        doc_block_assign_element(block, el);
    }
    const char *copy = own(doc, text);
    if (copy != NULL) {
        block_add_run(block, copy, style);
    }
}

static void add_terminal_window(struct document *doc, const char *dom_id,
                                const char *title, const char *body_id,
                                const char *body_text)
{
    struct dom_element *el = doc_add_element(doc, "DIV", dom_id, 0);
    if (el != NULL) {
        doc_element_set_attribute(el, "CLASS", "terminal");
    }
    struct block *win = doc_add_block(doc, BLOCK_TERMINAL);
    if (win == NULL) {
        return;
    }
    win->terminal_title = own(doc, title);
    if (el != NULL) {
        doc_block_assign_element(win, el);
    }
    struct block *body = block_list_add(&win->children, BLOCK_P);
    if (body == NULL) {
        return;
    }
    if (body_id != NULL) {
        struct dom_element *body_el = doc_add_element(doc, "P", body_id, 0);
        if (body_el != NULL) {
            doc_block_assign_element(body, body_el);
        }
    }
    const char *copy = own(doc, body_text);
    if (copy != NULL) {
        block_add_run(body, copy, STYLE_BODY);
    }
}

static void add_link_block(struct document *doc, const char *title, const char *url)
{
    const char *title_copy = own(doc, title);
    const char *url_copy = own(doc, url);
    if (title_copy == NULL || url_copy == NULL) {
        return;
    }
    struct block *block = doc_add_block(doc, BLOCK_LIST);
    if (block != NULL) {
        block_add_styled_run(block, title_copy, STYLE_LINK, 0, true, url_copy);
    }
}

static void build_base_document(struct document *doc, const char *source)
{
    add_text_block(doc, BLOCK_H1, STYLE_BODY, "CRustScript Playground");
    add_text_block(doc, BLOCK_P, STYLE_MUTED,
                   "CRustScript is NaviNet's small Rust-inspired browser scripting "
                   "language. Edit the script below with A/Y, then press Run.");
    add_text_block(doc, BLOCK_P, STYLE_MUTED,
                   "The console below captures document.write() output. The DOM demo "
                   "target can be changed with get_element_by_id().");
    add_text_block(doc, BLOCK_H2, STYLE_BODY, "Samples");
    for (size_t i = 0; i < sizeof(g_samples) / sizeof(g_samples[0]); i++) {
        char url[160];
        snprintf(url, sizeof(url), "navinet://playground?sample=%s&run=1",
                 g_samples[i].name);
        add_link_block(doc, g_samples[i].title, url);
    }
    add_text_block(doc, BLOCK_H2, STYLE_BODY, "Script");
    struct form *form = doc_add_form(doc);
    if (form != NULL) {
        form_set_action(form, "navinet://playground");
        form_set_method(form, "get");
        struct form_control *code = form_add_control(form, FC_TEXTAREA);
        if (code != NULL) {
            form_control_set_name(code, "code");
            form_control_set_value(code, source);
            form_control_set_default_value(code, source);
            code->rows = 10;
            code->cols = 36;
        }
        struct form_control *run = form_add_control(form, FC_SUBMIT);
        if (run != NULL) {
            form_control_set_name(run, "run");
            form_control_set_value(run, "Run");
            form_control_set_default_value(run, "Run");
            form_control_set_label(run, "Run");
        }
        struct block *row = doc_add_block(doc, BLOCK_P);
        if (row != NULL && code != NULL) {
            block_add_run(row, "Code: ", STYLE_BODY);
            block_add_control_run(row, code);
        }
        row = doc_add_block(doc, BLOCK_P);
        if (row != NULL && run != NULL) {
            block_add_control_run(row, run);
            block_add_run(row, "  (runs synchronously)", STYLE_MUTED);
        }
    }
    add_text_block(doc, BLOCK_H2, STYLE_BODY, "Console");
    add_element_text(doc, BLOCK_PRE, "PRE", "console", STYLE_CODE,
                     "(Run a script to see output.)");
    add_text_block(doc, BLOCK_H2, STYLE_BODY, "DOM target");
    add_element_text(doc, BLOCK_P, "P", "target", STYLE_BODY,
                     "DOM target: waiting for a CRustScript update.");
    add_element_text(doc, BLOCK_P, "P", "status", STYLE_MUTED, "Ready");
    add_text_block(doc, BLOCK_H2, STYLE_BODY, "Custom HTML Windows");
    add_text_block(doc, BLOCK_P, STYLE_BODY,
                   "Use a div with class=\"terminal\" to get the Motif window "
                   "chrome. .term-title supplies the title bar text and "
                   ".window-body holds the client content; .win-controls/.win-btn "
                   "markup is optional and ignored because NaviNet draws the controls.");
    add_text_block(doc, BLOCK_PRE, STYLE_CODE,
                   "<div class=\"terminal\" id=\"html-window\">\n"
                   "  <div class=\"term-bar\">\n"
                   "    <span class=\"term-title\">html@playground:~/example</span>\n"
                   "  </div>\n"
                   "  <div class=\"window-body\">\n"
                   "    <p id=\"html-window-body\">A Motif window written in HTML.</p>\n"
                   "  </div>\n"
                   "</div>");
    add_terminal_window(doc, "html-window", "html@playground:~/example",
                        "html-window-body", "A Motif window written in HTML.");
    add_text_block(doc, BLOCK_P, STYLE_MUTED,
                   "CRustScript-created window target (run the Custom HTML Windows sample):");
    struct dom_element *slot_el = doc_add_element(doc, "DIV", "window-demo-target", 0);
    struct block *slot = doc_add_block(doc, BLOCK_CONTAINER);
    if (slot != NULL && slot_el != NULL) {
        doc_block_assign_element(slot, slot_el);
    }
}

struct document *playground_page_document_with_source(const char *query_string,
                                                      const char *source_override)
{
    char decoded_code[1024];
    decoded_code[0] = '\0';
    bool has_code = query_get_decoded(query_string, "code", decoded_code,
                                      sizeof(decoded_code));
    char sample_name[32];
    sample_name[0] = '\0';
    bool has_sample = query_get_decoded(query_string, "sample", sample_name,
                                        sizeof(sample_name));
    char run_value[16];
    run_value[0] = '\0';
    bool has_run = query_get_decoded(query_string, "run", run_value, sizeof(run_value));

    const char *source = g_samples[0].source;
    bool override_source = source_override != NULL;
    if (override_source) {
        source = source_override;
    } else if (has_code) {
        source = decoded_code;
    } else if (has_sample) {
        source = find_sample(sample_name)->source;
    }
    bool should_run = override_source || has_code || !has_run ||
                      (run_value[0] != '\0' && strcmp(run_value, "0") != 0);

    struct document *doc = doc_create("NaviNet - CRustScript Playground",
                                      "navinet://playground");
    if (doc == NULL) {
        return NULL;
    }
    build_base_document(doc, source);
    if (should_run) {
        doc_add_script(doc, source);
    }
    return doc;
}

struct document *playground_page_document(const char *query_string)
{
    return playground_page_document_with_source(query_string, NULL);
}
