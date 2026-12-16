#include "ui/playground.h"

#include "form/form.h"
#include "platform/dmfm.h"
#include "script/crs_runtime.h"

#include <ctype.h>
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

static struct dom_element *add_element_text(struct document *doc, enum block_kind kind,
                                            const char *tag, const char *dom_id,
                                            enum text_style style, const char *text)
{
    struct dom_element *el = doc_add_element(doc, tag, dom_id, 0);
    struct block *block = doc_add_block(doc, kind);
    if (block == NULL) {
        return el;
    }
    if (el != NULL) {
        doc_block_assign_element(block, el);
    }
    const char *copy = own(doc, text);
    if (copy != NULL) {
        block_add_run(block, copy, style);
    }
    return el;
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

static void set_status_line(struct document *doc, const char *text, uint32_t color)
{
    const char *copy = own(doc, text);
    if (copy == NULL) {
        return;
    }
    struct block *block = doc_add_block(doc, BLOCK_P);
    if (block != NULL) {
        struct text_run *run = NULL;
        block_add_styled_run(block, copy, STYLE_MUTED, color, false, NULL);
        (void)run;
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
}

static char *format_console_failure(struct dmfm_arena *arena, const char *prefix,
                                    int line, int col, const char *message,
                                    const char *captured)
{
    size_t cap = strlen(prefix) + strlen(message) +
                 (captured != NULL ? strlen(captured) : 0) + 96;
    char *out = dmfm_arena_alloc(arena, cap);
    if (out == NULL) {
        return NULL;
    }
    if (captured != NULL && captured[0] != '\0') {
        snprintf(out, cap, "%s", captured);
        size_t used = strlen(out);
        snprintf(out + used, cap - used, "%s at %d:%d: %s", prefix, line, col, message);
    } else {
        snprintf(out, cap, "%s at %d:%d: %s", prefix, line, col, message);
    }
    return out;
}

struct document *playground_page_document(const char *query_string)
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
    if (has_code) {
        source = decoded_code;
    } else if (has_sample) {
        source = find_sample(sample_name)->source;
    }
    bool should_run = has_code || !has_run || (run_value[0] != '\0' &&
                                              strcmp(run_value, "0") != 0);

    struct document *doc = doc_create("NaviNet - CRustScript Playground",
                                      "navinet://playground");
    if (doc == NULL) {
        return NULL;
    }
    build_base_document(doc, source);

    struct dom_element *console_el = doc_get_element_by_dom_id(doc, "console");
    char status[200];
    status[0] = '\0';
    uint32_t status_color = DOC_COLOR_SET | 0x005b6672u;

    if (should_run && console_el != NULL) {
        struct crs_runtime runtime;
        crs_runtime_init(&runtime, doc);
        crs_runtime_set_capture(&runtime, true);
        crs_runtime_clear_capture(&runtime);

        struct crs_diag diag;
        char *console_text = NULL;
        struct dmfm_arena format_arena;
        dmfm_arena_init(&format_arena);
        struct crs_runtime_stats stats;
        dmfm_memset(&stats, 0, sizeof(stats));

        if (strlen(source) > 65536u) {
            console_text = format_console_failure(&format_arena, "Compile error", 0, 0,
                                                  "script is too large", NULL);
            status_color = DOC_COLOR_SET | 0x00b3261eu;
            snprintf(status, sizeof(status), "Script rejected: exceeds 64 KB limit");
        } else if (crs_runtime_compile(&runtime, source, &diag) != 0) {
            console_text = format_console_failure(&format_arena, "Compile error",
                                                  diag.line, diag.col, diag.message,
                                                  NULL);
            status_color = DOC_COLOR_SET | 0x00b3261eu;
            snprintf(status, sizeof(status), "Compile failed at line %d, column %d",
                     diag.line, diag.col);
        } else {
            struct crs_vm_result result;
            if (crs_runtime_run(&runtime, &result) != 0) {
                console_text = format_console_failure(&format_arena, "Runtime error",
                                                      result.line, result.col,
                                                      result.error,
                                                      crs_runtime_output(&runtime));
                status_color = DOC_COLOR_SET | 0x00b3261eu;
                snprintf(status, sizeof(status), "Runtime error after %d steps",
                         result.steps);
            } else {
                const char *out = crs_runtime_output(&runtime);
                if (out[0] == '\0') {
                    console_text = crs_arena_strdup_len(&format_arena, "(no output)", 11);
                } else {
                    size_t len = strlen(out);
                    console_text = crs_arena_strdup_len(&format_arena, out, len);
                }
                crs_runtime_get_stats(&runtime, &stats);
                snprintf(status, sizeof(status),
                         "Ran OK - %d steps - script scratch peak %zu B",
                         result.steps, stats.scratch_peak_bytes);
            }
        }
        if (console_text != NULL) {
            doc_element_set_text(doc, console_el, console_text);
        }
        dmfm_arena_free(&format_arena);
        crs_runtime_free(&runtime);
    }
    if (status[0] == '\0') {
        snprintf(status, sizeof(status), "Ready");
    }
    set_status_line(doc, status, status_color);
    return doc;
}
