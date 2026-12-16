#include "platform/dmfm.h"
#include "doc/document.h"
#include "html/html_parse.h"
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
    char output[4096];
};

static bool run_script(struct document *doc, const char *source, bool capture,
                       struct test_run *run)
{
    dmfm_memset(run, 0, sizeof(*run));
    struct crs_runtime rt;
    crs_runtime_init(&rt, doc);
    crs_runtime_set_capture(&rt, capture);
    crs_runtime_clear_capture(&rt);
    crs_runtime_set_now(&rt, 0.0);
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

static void test_compile_diagnostics(void)
{
    struct document *doc = doc_create("Timers", "navinet://timers");
    assert(doc != NULL);
    struct test_run run;

    assert(!run_script(doc, "set_timeout();\n", true, &run));
    assert(run.status == 1);
    assert(strstr(run.error, "set_timeout() expects 2 arguments") != NULL);

    assert(!run_script(doc, "set_timeout(\"1\", || {});\n", true, &run));
    assert(run.status == 1);
    assert(strstr(run.error, "timer delay") != NULL);

    assert(!run_script(doc, "set_timeout(10, |x| x);\n", true, &run));
    assert(run.status == 1);
    assert(strstr(run.error, "closure has 1 parameter") != NULL);

    assert(!run_script(doc, "set_interval(10, || 1);\n", true, &run));
    assert(run.status == 1);
    assert(strstr(run.error, "function result") != NULL);

    assert(!run_script(doc, "clear_timer();\n", true, &run));
    assert(run.status == 1);
    assert(strstr(run.error, "clear_timer() expects 1 argument") != NULL);

    assert(!run_script(doc, "clear_timer(\"x\");\n", true, &run));
    assert(run.status == 1);
    assert(strstr(run.error, "timer id") != NULL);

    assert(!run_script(doc, "document.set_timeout(10, || {});\n", true, &run));
    assert(run.status == 1);
    assert(strstr(run.error, "unknown document method") != NULL);

    assert(run_script(doc,
                      "fn set_timeout(a: i32) -> i32 { a + 1 }\n"
                      "document.write(str(set_timeout(4)));\n",
                      true, &run));
    assert(strcmp(run.output, "5\n") == 0);

    assert(run_script(doc,
                      "let a = set_timeout(10, || {});\n"
                      "let b = set_interval(20, || {});\n"
                      "clear_timer(a);\n"
                      "clear_timer(b);\n"
                      "document.write(str(a) + \",\" + str(b));\n",
                      true, &run));
    assert(strcmp(run.output, "1,2\n") == 0);

    doc_free(doc);
}

static void start_runtime(struct crs_runtime *rt, struct document *doc,
                          const char *source, double now)
{
    crs_runtime_init(rt, doc);
    crs_runtime_set_capture(rt, true);
    crs_runtime_clear_capture(rt);
    crs_runtime_set_now(rt, now);
    struct crs_diag diag;
    if (crs_runtime_compile(rt, source, &diag) != 0) {
        fprintf(stderr, "compile failed at %d:%d: %s\n", diag.line, diag.col,
                diag.message);
        assert(0);
    }
    struct crs_vm_result result;
    if (crs_runtime_run(rt, &result) != 0) {
        fprintf(stderr, "run failed at %d:%d: %s\n", result.line, result.col,
                result.error);
        assert(0);
    }
}

static void test_schedule_timeout_interval_clear(void)
{
    struct document *doc = doc_create("Schedule", "navinet://schedule");
    assert(doc != NULL);
    struct crs_runtime rt;
    start_runtime(&rt, doc,
                  "set_timeout(100, || { document.write(\"timeout\"); });\n"
                  "let ticker = set_interval(200, || { document.write(\"interval\"); });\n"
                  "set_timeout(250, || {\n"
                  "    document.write(\"clear\");\n"
                  "    clear_timer(ticker);\n"
                  "});\n",
                  100.0);
    assert(strcmp(crs_runtime_output(&rt), "") == 0);
    assert(rt.host.timer_count == 3);

    struct crs_vm_result result;
    int fired = -1;
    assert(crs_runtime_tick(&rt, 100.05, &result, &fired) == 0);
    assert(fired == 0);
    assert(strcmp(crs_runtime_output(&rt), "") == 0);

    assert(crs_runtime_tick(&rt, 100.10, &result, &fired) == 0);
    assert(fired == 1);
    assert(strcmp(crs_runtime_output(&rt), "timeout\n") == 0);
    assert(rt.host.timer_count == 2);

    assert(crs_runtime_tick(&rt, 100.15, &result, &fired) == 0);
    assert(fired == 0);

    assert(crs_runtime_tick(&rt, 100.20, &result, &fired) == 0);
    assert(fired == 1);
    assert(strcmp(crs_runtime_output(&rt), "timeout\ninterval\n") == 0);

    assert(crs_runtime_tick(&rt, 100.25, &result, &fired) == 0);
    assert(fired == 1);
    assert(strcmp(crs_runtime_output(&rt), "timeout\ninterval\nclear\n") == 0);
    assert(rt.host.timer_count == 0);

    assert(crs_runtime_tick(&rt, 101.0, &result, &fired) == 0);
    assert(fired == 0);
    assert(strcmp(crs_runtime_output(&rt), "timeout\ninterval\nclear\n") == 0);
    assert(rt.scratch_arena.live_bytes == 0);

    crs_runtime_free(&rt);
    doc_free(doc);
}

static void test_clear_self_zero_delay_and_order(void)
{
    struct document *doc = doc_create("Self clear", "navinet://self");
    assert(doc != NULL);
    struct crs_runtime rt;
    start_runtime(&rt, doc,
                  "set_timeout(100, || { document.write(\"first\"); });\n"
                  "let victim = set_timeout(200, || { document.write(\"victim\"); });\n"
                  "set_timeout(100, || {\n"
                  "    clear_timer(victim);\n"
                  "    document.write(\"cancelled\");\n"
                  "});\n"
                  "set_timeout(0, || {\n"
                  "    clear_timer(12345);\n"
                  "    document.write(\"zero\");\n"
                  "});\n",
                  10.0);
    assert(strcmp(crs_runtime_output(&rt), "") == 0);
    assert(rt.host.timer_count == 4);

    struct crs_vm_result result;
    int fired = 0;
    assert(crs_runtime_tick(&rt, 10.0, &result, &fired) == 0);
    assert(fired == 1);
    assert(strcmp(crs_runtime_output(&rt), "zero\n") == 0);
    assert(rt.host.timer_count == 3);

    assert(crs_runtime_tick(&rt, 10.1, &result, &fired) == 0);
    assert(fired == 2);
    assert(strcmp(crs_runtime_output(&rt), "zero\nfirst\ncancelled\n") == 0);
    assert(rt.host.timer_count == 0);

    assert(crs_runtime_tick(&rt, 10.2, &result, &fired) == 0);
    assert(fired == 0);
    crs_runtime_free(&rt);

    start_runtime(&rt, doc,
                  "set_timeout(100, || { document.write(\"a\"); });\n"
                  "set_timeout(50, || { document.write(\"b\"); });\n"
                  "set_timeout(100, || { document.write(\"c\"); });\n",
                  0.0);
    assert(crs_runtime_tick(&rt, 0.1, &result, &fired) == 0);
    assert(fired == 3);
    assert(strcmp(crs_runtime_output(&rt), "b\na\nc\n") == 0);
    crs_runtime_free(&rt);
    doc_free(doc);
}

static void test_timer_caps_and_errors(void)
{
    struct document *doc = doc_create("Limits", "navinet://limits");
    assert(doc != NULL);
    struct crs_runtime rt;
    struct crs_vm_result result;
    int fired = 0;

    char source[4096];
    size_t len = 0;
    for (int i = 0; i < 20; i++) {
        int n = snprintf(source + len, sizeof(source) - len,
                         "set_timeout(0, || { document.write(\"x\"); });\n");
        assert(n > 0 && (size_t)n < sizeof(source) - len);
        len += (size_t)n;
    }
    start_runtime(&rt, doc, source, 0.0);
    assert(crs_runtime_tick(&rt, 0.0, &result, &fired) == 0);
    assert(fired == CRS_TIMER_TICK_MAX);
    assert(rt.host.timer_count == 4);
    assert(crs_runtime_tick(&rt, 0.0, &result, &fired) == 0);
    assert(fired == 4);
    assert(rt.host.timer_count == 0);
    const char *out = crs_runtime_output(&rt);
    assert(strlen(out) == 40);
    for (size_t i = 0; i < strlen(out); i += 2) {
        assert(out[i] == 'x' && out[i + 1] == '\n');
    }
    crs_runtime_free(&rt);

    len = 0;
    for (int i = 0; i < CRS_HOST_TIMER_MAX + 1; i++) {
        int n = snprintf(source + len, sizeof(source) - len,
                         "set_timeout(1000, || {});\n");
        assert(n > 0 && (size_t)n < sizeof(source) - len);
        len += (size_t)n;
    }
    crs_runtime_init(&rt, doc);
    crs_runtime_set_now(&rt, 0.0);
    struct crs_diag diag;
    assert(crs_runtime_compile(&rt, source, &diag) == 0);
    assert(crs_runtime_run(&rt, &result) != 0);
    assert(strstr(result.error, "too many timers") != NULL);
    assert(rt.host.timer_count == CRS_HOST_TIMER_MAX);
    crs_runtime_free(&rt);

    start_runtime(&rt, doc,
                  "set_interval(100, || {\n"
                  "    document.write(\"before\");\n"
                  "    document.get_element_by_id(\"missing\");\n"
                  "});\n",
                  0.0);
    assert(rt.host.timer_count == 1);
    assert(crs_runtime_tick(&rt, 0.1, &result, &fired) == -1);
    assert(fired == 1);
    assert(!result.ok);
    assert(strstr(result.error, "element not found") != NULL);
    assert(rt.host.timer_count == 0);
    assert(strcmp(crs_runtime_output(&rt), "before\n") == 0);
    assert(crs_runtime_tick(&rt, 0.2, &result, &fired) == 0);
    assert(fired == 0);
    crs_runtime_free(&rt);

    start_runtime(&rt, doc,
                  "set_timeout(50, || {\n"
                  "    document.get_element_by_id(\"nope\");\n"
                  "});\n",
                  0.0);
    assert(crs_runtime_tick(&rt, 0.05, &result, &fired) == -1);
    assert(fired == 1);
    assert(rt.host.timer_count == 0);
    crs_runtime_free(&rt);
    doc_free(doc);
}

static struct document *timer_page(void)
{
    const char *html =
        "<html><body>"
        "<p id=\"out\">start</p>"
        "<p id=\"clicks\">0</p>"
        "<script type=\"text/crustscript\">\n"
        "let out = document.get_element_by_id(\"out\");\n"
        "let clicks = document.get_element_by_id(\"clicks\");\n"
        "mut count: i32 = 0;\n"
        "clicks.on(\"click\", || {\n"
        "    count = count + 1;\n"
        "    clicks.set_text(\"events=\" + str(count));\n"
        "    document.write(\"event fired\");\n"
        "});\n"
        "let ticker = set_interval(100, || {\n"
        "    count = count + 1;\n"
        "    out.set_text(\"ticks=\" + str(count));\n"
        "    document.write(\"timer tick\");\n"
        "});\n"
        "set_timeout(250, || {\n"
        "    clear_timer(ticker);\n"
        "    out.set_text(\"done:\" + str(count));\n"
        "    document.write(\"timer done\");\n"
        "});\n"
        "</script>"
        "</body></html>";
    return html_parse_document(html, strlen(html), "https://example.test/timers",
                               "Timers");
}

static void test_browser_timers_dom_and_navigation(void)
{
    struct document *doc = timer_page();
    assert(doc != NULL);
    struct browser b;
    browser_init(&b, doc, 640, 480);
    assert(b.script_runtime != NULL);
    assert(b.script_runtime->host.timer_count == 2);
    struct dom_element *out = doc_get_element_by_dom_id(doc, "out");
    struct dom_element *clicks = doc_get_element_by_dom_id(doc, "clicks");
    assert(out != NULL && clicks != NULL);
    char *text = block_text(doc_element_block(doc, out));
    assert(strcmp(text, "start") == 0);
    DMFM_FREE(text);

    browser_tick(&b, 0.05);
    text = block_text(doc_element_block(doc, out));
    assert(strcmp(text, "start") == 0);
    DMFM_FREE(text);

    browser_tick(&b, 0.1);
    text = block_text(doc_element_block(doc, out));
    assert(strcmp(text, "ticks=1") == 0);
    DMFM_FREE(text);
    assert(b.dirty);

    /* Click event and timer share the same persistent counter capture. */
    int idx = find_element_op(&b, clicks->element_id);
    assert(idx >= 0);
    point_at_op(&b, &b.layout.ops[idx]);
    tap_key(&b, NK_A, 0.15);
    text = block_text(doc_element_block(doc, clicks));
    assert(strcmp(text, "events=2") == 0);
    DMFM_FREE(text);

    browser_tick(&b, 0.2);
    text = block_text(doc_element_block(doc, out));
    assert(strcmp(text, "ticks=3") == 0);
    DMFM_FREE(text);

    browser_tick(&b, 0.25);
    text = block_text(doc_element_block(doc, out));
    assert(strcmp(text, "done:3") == 0);
    DMFM_FREE(text);
    assert(b.script_runtime->host.timer_count == 0);

    /* Navigation cancels old timers and bases new ones on the browser clock. */
    const char *fresh_html =
        "<html><body><p id=\"fresh\">fresh</p>"
        "<script type=\"text/crustscript\">\n"
        "let fresh = document.get_element_by_id(\"fresh\");\n"
        "set_timeout(100, || { fresh.set_text(\"new fired\"); });\n"
        "set_timeout(300, || { fresh.set_text(\"editor timer\"); });\n"
        "</script></body></html>";
    struct document *fresh = html_parse_document(fresh_html, strlen(fresh_html),
                                                 "navinet://fresh", "Fresh");
    assert(fresh != NULL);
    browser_set_clock(&b, 5.0);
    browser_load_document(&b, fresh);
    assert(b.script_runtime != NULL);
    assert(b.script_runtime->host.timer_count == 2);
    struct dom_element *fresh_out = doc_get_element_by_dom_id(fresh, "fresh");
    assert(fresh_out != NULL);
    browser_tick(&b, 5.05);
    text = block_text(doc_element_block(fresh, fresh_out));
    assert(strcmp(text, "fresh") == 0);
    DMFM_FREE(text);
    browser_tick(&b, 5.1);
    text = block_text(doc_element_block(fresh, fresh_out));
    assert(strcmp(text, "new fired") == 0);
    DMFM_FREE(text);

    /* Timers still fire while the address editor is active. */
    browser_open_editor(&b);
    assert(b.editing);
    browser_tick(&b, 5.3);
    text = block_text(doc_element_block(fresh, fresh_out));
    assert(strcmp(text, "editor timer") == 0);
    DMFM_FREE(text);
    browser_free(&b);
}

static void test_playground_timer_sample(void)
{
    struct document *doc = playground_page_document("sample=timers&run=1");
    assert(doc != NULL);
    struct browser b;
    browser_init(&b, doc, 640, 480);
    assert(b.script_runtime != NULL);
    assert(b.script_runtime->host.timer_count == 3);
    struct dom_element *console_el = doc_get_element_by_dom_id(doc, "console");
    struct dom_element *target = doc_get_element_by_dom_id(doc, "target");
    struct dom_element *status = doc_get_element_by_dom_id(doc, "status");
    assert(console_el != NULL && target != NULL && status != NULL);
    char *text = block_text(doc_element_block(doc, console_el));
    assert(strstr(text, "Timer scheduled") != NULL);
    DMFM_FREE(text);

    browser_tick(&b, 0.15);
    text = block_text(doc_element_block(doc, console_el));
    assert(strstr(text, "timeout fired") != NULL);
    DMFM_FREE(text);
    text = block_text(doc_element_block(doc, target));
    assert(strcmp(text, "DOM target: waiting for a CRustScript update.") == 0);
    DMFM_FREE(text);

    browser_tick(&b, 0.30);
    text = block_text(doc_element_block(doc, target));
    assert(strcmp(text, "Timer ticks: 1") == 0);
    DMFM_FREE(text);
    text = block_text(doc_element_block(doc, status));
    assert(strstr(text, "Timer -") != NULL);
    DMFM_FREE(text);

    browser_tick(&b, 0.60);
    text = block_text(doc_element_block(doc, target));
    assert(strcmp(text, "Timer ticks: 2") == 0);
    DMFM_FREE(text);
    assert(b.script_runtime->host.timer_count == 2);

    browser_tick(&b, 0.65);
    text = block_text(doc_element_block(doc, console_el));
    assert(strstr(text, "interval cleared") != NULL);
    DMFM_FREE(text);
    assert(b.script_runtime->host.timer_count == 0);
    browser_free(&b);
}

int main(void)
{
    setenv("NAVINET_DATA_DIR", "build/host/crs4-data", 1);
    remove("build/host/crs4-data/settings.txt");

    test_compile_diagnostics();
    test_schedule_timeout_interval_clear();
    test_clear_self_zero_delay_and_order();
    test_timer_caps_and_errors();
    test_browser_timers_dom_and_navigation();
    test_playground_timer_sample();
    printf("test_crs4: ok\n");
    return 0;
}
