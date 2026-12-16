#include "platform/dmfm.h"
#include "doc/document.h"
#include "net/loader.h"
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
    char output[8192];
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

static void expect_ok(struct document *doc, const char *source, const char *expected)
{
    struct test_run run;
    bool ok = run_script(doc, source, true, &run);
    if (!ok) {
        fprintf(stderr, "script failed (%d at %d:%d): %s\nsource:\n%s\n",
                run.status, run.line, run.col, run.error, source);
    }
    assert(ok);
    if (strcmp(run.output, expected) != 0) {
        fprintf(stderr, "output mismatch:\nexpected: [%s]\nactual:   [%s]\n",
                expected, run.output);
    }
    assert(strcmp(run.output, expected) == 0);
}

static void expect_compile_error(struct document *doc, const char *source,
                                 const char *needle)
{
    struct test_run run;
    bool ok = run_script(doc, source, true, &run);
    if (ok || run.status != 1) {
        fprintf(stderr, "expected compile error, got status %d error [%s]\n%s\n",
                run.status, run.error, source);
    }
    assert(!ok && run.status == 1);
    if (strstr(run.error, needle) == NULL) {
        fprintf(stderr, "compile error [%s] does not contain [%s]\n", run.error, needle);
    }
    assert(strstr(run.error, needle) != NULL);
}

static void expect_runtime_error(struct document *doc, const char *source,
                                 const char *needle)
{
    struct test_run run;
    bool ok = run_script(doc, source, true, &run);
    if (ok || run.status != 2) {
        fprintf(stderr, "expected runtime error, got status %d error [%s]\n%s\n",
                run.status, run.error, source);
    }
    assert(!ok && run.status == 2);
    if (strstr(run.error, needle) == NULL) {
        fprintf(stderr, "runtime error [%s] does not contain [%s]\n", run.error, needle);
    }
    assert(strstr(run.error, needle) != NULL);
}

static char *block_text(const struct block *block)
{
    size_t cap = 256;
    size_t len = 0;
    char *out = dmfm_malloc(cap);
    assert(out != NULL);
    out[0] = '\0';
    if (block != NULL) {
        for (int i = 0; i < block->nruns; i++) {
            const char *text = block->runs[i].text != NULL ? block->runs[i].text : "";
            size_t tlen = strlen(text);
            if (len + tlen + 2 > cap) {
                while (len + tlen + 2 > cap) {
                    cap *= 2;
                }
                out = dmfm_realloc(out, cap);
                assert(out != NULL);
            }
            dmfm_memcpy(out + len, text, tlen);
            len += tlen;
            out[len] = '\0';
        }
    }
    return out;
}

static void test_compile_and_types(void)
{
    struct document *doc = doc_create("CRS5", "navinet://crs5");

    expect_compile_error(doc,
                         "let rng = rand::rng();\nrng.random();\n",
                         "immutable binding");
    expect_compile_error(doc,
                         "let mut rng = rand::rng();\n"
                         "let x: bool = rng.random_range(1..=100);\n",
                         "expected bool");
    expect_compile_error(doc,
                         "let mut rng = rand::rng();\n"
                         "let x = rng.random_range(1..2.0);\n",
                         "range bound");
    expect_compile_error(doc,
                         "let x = true..false;\n",
                         "range bounds must be i32 or f64");
    expect_compile_error(doc,
                         "let mut rng = rand::rng();\n"
                         "let x = rng.random_range(\"bad\");\n",
                         "Range<i32> or Range<f64>");
    expect_compile_error(doc,
                         "let mut rng = rand::rng();\n"
                         "let x = rng.random_bool(1);\n",
                         "expected f64");
    expect_compile_error(doc,
                         "let mut rng = rand::rng();\n"
                         "let x = rng.random_bool();\n",
                         "different number of arguments");
    expect_compile_error(doc,
                         "let mut rng = rand::rng();\n"
                         "let x = rng.random(1);\n",
                         "different number of arguments");
    expect_compile_error(doc,
                         "let mut rng = rand::rng();\n"
                         "let x = rng.unknown();\n",
                         "unknown Rng method");
    expect_compile_error(doc,
                         "let mut rng = rand::rng(1);\n",
                         "takes no arguments");
    expect_compile_error(doc,
                         "let mut rng = rand::foo();\n",
                         "unknown static method 'rand::foo'");

    expect_ok(doc,
              "let mut rng: Rng = rand::rng();\n"
              "let r: Range<i32> = 1..=10;\n"
              "let v: i32 = rng.random_range(r);\n"
              "let rf: Range<f64> = 0.0..1.0;\n"
              "let fv: f64 = rng.random_range(rf);\n"
              "document.write(str(v >= 1 && v <= 10 && fv >= 0.0 && fv < 1.0));\n",
              "true\n");

    expect_ok(doc,
              "let mut rng = rand::rng();\n"
              "fn bump(x: i32) -> i32 { x + 1 }\n"
              "let mut n: i32 = 0;\n"
              "while n < 20 {\n"
              "    let v = rng.random_range(1..=3);\n"
              "    if v < 1 || v > 3 { document.write(\"bad\"); }\n"
              "    n = n + 1;\n"
              "}\n"
              "document.write(str(bump(n)));\n",
              "21\n");

    doc_free(doc);
}

static void test_ranges_and_distributions(void)
{
    struct document *doc = doc_create("CRS5 ranges", "navinet://crs5");

    expect_ok(doc,
              "let mut rng = rand::rng();\n"
              "mut ok: bool = true;\n"
              "mut i: i32 = 0;\n"
              "while i < 300 {\n"
              "    let v = rng.random_range(1..=100);\n"
              "    if v < 1 || v > 100 { ok = false; }\n"
              "    i = i + 1;\n"
              "}\n"
              "let single = rng.random_range(5..=5);\n"
              "let exclusive = rng.random_range(1..2);\n"
              "let neg = rng.random_range(-5..=-1);\n"
              "let neg_ok = neg >= -5 && neg <= -1;\n"
              "document.write(str(ok) + \",\" + str(single) + \",\" + str(exclusive) + \",\" + str(neg_ok));\n",
              "true,5,1,true\n");

    expect_ok(doc,
              "let mut rng = rand::rng();\n"
              "mut ones: i32 = 0;\n"
              "mut twos: i32 = 0;\n"
              "mut bad: i32 = 0;\n"
              "mut i: i32 = 0;\n"
              "while i < 300 {\n"
              "    let v = rng.random_range(1..3);\n"
              "    if v == 1 { ones = ones + 1; }\n"
              "    else if v == 2 { twos = twos + 1; }\n"
              "    else { bad = bad + 1; }\n"
              "    i = i + 1;\n"
              "}\n"
              "document.write(str(ones > 0 && twos > 0 && bad == 0));\n",
              "true\n");

    expect_ok(doc,
              "let mut rng = rand::rng();\n"
              "mut ones: i32 = 0;\n"
              "mut twos: i32 = 0;\n"
              "mut threes: i32 = 0;\n"
              "mut bad: i32 = 0;\n"
              "mut i: i32 = 0;\n"
              "while i < 600 {\n"
              "    let v = rng.random_range(1..=3);\n"
              "    if v == 1 { ones = ones + 1; }\n"
              "    else if v == 2 { twos = twos + 1; }\n"
              "    else if v == 3 { threes = threes + 1; }\n"
              "    else { bad = bad + 1; }\n"
              "    i = i + 1;\n"
              "}\n"
              "document.write(str(ones > 0 && twos > 0 && threes > 0 && bad == 0));\n",
              "true\n");

    expect_ok(doc,
              "let mut rng = rand::rng();\n"
              "mut ok: bool = true;\n"
              "mut lo: bool = false;\n"
              "mut hi: bool = false;\n"
              "mut i: i32 = 0;\n"
              "while i < 300 {\n"
              "    let v = rng.random_range(0.0..1.0);\n"
              "    if v < 0.0 || v >= 1.0 { ok = false; }\n"
              "    if v < 0.25 { lo = true; }\n"
              "    if v > 0.75 { hi = true; }\n"
              "    i = i + 1;\n"
              "}\n"
              "let same = rng.random_range(1.5..=1.5);\n"
              "document.write(str(ok) + \",\" + str(lo) + \",\" + str(hi) + \",\" + str(same));\n",
              "true,true,true,1.5\n");

    expect_ok(doc,
              "let mut rng = rand::rng();\n"
              "mut ok: bool = true;\n"
              "mut saw_lo: bool = false;\n"
              "mut saw_mid: bool = false;\n"
              "mut saw_hi: bool = false;\n"
              "mut i: i32 = 0;\n"
              "while i < 800 {\n"
              "    let v: f64 = rng.random();\n"
              "    if v < 0.0 || v >= 1.0 { ok = false; }\n"
              "    if v < 0.33 { saw_lo = true; }\n"
              "    else if v < 0.66 { saw_mid = true; }\n"
              "    else { saw_hi = true; }\n"
              "    i = i + 1;\n"
              "}\n"
              "document.write(str(ok) + \",\" + str(saw_lo) + \",\" + str(saw_mid) + \",\" + str(saw_hi));\n",
              "true,true,true,true\n");

    expect_ok(doc,
              "let mut rng = rand::rng();\n"
              "let never = rng.random_bool(0.0);\n"
              "let always = rng.random_bool(1.0);\n"
              "mut heads: i32 = 0;\n"
              "mut tails: i32 = 0;\n"
              "mut i: i32 = 0;\n"
              "while i < 1000 {\n"
              "    if rng.random_bool(0.5) { heads = heads + 1; }\n"
              "    else { tails = tails + 1; }\n"
              "    i = i + 1;\n"
              "}\n"
              "document.write(str(never) + \",\" + str(always) + \",\" + str(heads > 300 && tails > 300));\n",
              "false,true,true\n");

    expect_ok(doc,
              "let mut a = rand::rng();\n"
              "let mut b = rand::rng();\n"
              "mut all_same: bool = true;\n"
              "mut i: i32 = 0;\n"
              "while i < 8 {\n"
              "    let x = a.random_range(1..=2000000000);\n"
              "    let y = b.random_range(1..=2000000000);\n"
              "    if x != y { all_same = false; }\n"
              "    i = i + 1;\n"
              "}\n"
              "document.write(str(all_same));\n",
              "false\n");

    doc_free(doc);
}

static void test_runtime_errors(void)
{
    struct document *doc = doc_create("CRS5 errors", "navinet://crs5-errors");
    expect_runtime_error(doc,
                         "let mut rng = rand::rng();\n"
                         "let x = rng.random_range(1..1);\n",
                         "non-empty range");
    expect_runtime_error(doc,
                         "let mut rng = rand::rng();\n"
                         "let x = rng.random_range(5..=4);\n",
                         "non-empty range");
    expect_runtime_error(doc,
                         "let mut rng = rand::rng();\n"
                         "let x = rng.random_range(2.0..2.0);\n",
                         "non-empty range");
    expect_runtime_error(doc,
                         "let mut rng = rand::rng();\n"
                         "let x = rng.random_range(2.0..=1.0);\n",
                         "non-empty range");
    expect_runtime_error(doc,
                         "let mut rng = rand::rng();\n"
                         "let x = rng.random_bool(-0.1);\n",
                         "between 0.0 and 1.0");
    expect_runtime_error(doc,
                         "let mut rng = rand::rng();\n"
                         "let x = rng.random_bool(1.1);\n",
                         "between 0.0 and 1.0");
    doc_free(doc);
}

static void test_rng_timer_persistence(void)
{
    struct document *doc = doc_create("CRS5 timers", "navinet://crs5-timers");
    assert(doc != NULL);
    struct crs_runtime rt;
    crs_runtime_init(&rt, doc);
    crs_runtime_set_capture(&rt, true);
    crs_runtime_clear_capture(&rt);
    crs_runtime_set_now(&rt, 0.0);
    const char *source =
        "let mut rng = rand::rng();\n"
        "mut changes: i32 = 0;\n"
        "mut last: i32 = 0;\n"
        "let timer = set_interval(100, || {\n"
        "    let v = rng.random_range(1..=2000000000);\n"
        "    if last != 0 && v != last { changes = changes + 1; }\n"
        "    last = v;\n"
        "    document.write(\"v=\" + str(v) + \" c=\" + str(changes));\n"
        "});\n"
        "set_timeout(450, || {\n"
        "    clear_timer(timer);\n"
        "    document.write(\"done\");\n"
        "});\n";
    struct crs_diag diag;
    assert(crs_runtime_compile(&rt, source, &diag) == 0);
    struct crs_vm_result result;
    assert(crs_runtime_run(&rt, &result) == 0);
    int fired = 0;
    for (int i = 1; i <= 5; i++) {
        double now = i * 0.1;
        if (i == 5) {
            now = 0.45;
        }
        assert(crs_runtime_tick(&rt, now, &result, &fired) == 0);
    }
    const char *out = crs_runtime_output(&rt);
    if (strstr(out, "done\n") == NULL || strstr(out, "c=3") == NULL) {
        fprintf(stderr, "timer rng output: [%s]\n", out);
    }
    assert(strstr(out, "done\n") != NULL);
    assert(strstr(out, "c=3") != NULL);
    assert(rt.host.timer_count == 0);
    assert(rt.scratch_arena.live_bytes == 0);
    assert(rt.page_arena.peak_bytes > 0);
    crs_runtime_free(&rt);
    doc_free(doc);
}

static char *run_race_page(void)
{
    char err[256];
    err[0] = '\0';
    struct document *doc = load_offline_url_document(
        "navinet://pages/gt_text_race.html", false, NULL, err, sizeof(err));
    if (doc == NULL) {
        fprintf(stderr, "race load failed: %s\n", err);
        assert(0);
    }
    struct browser b;
    browser_init(&b, doc, 640, 480);
    assert(b.script_runtime != NULL);
    for (int i = 1; i <= 60; i++) {
        browser_tick(&b, i * 0.25);
    }
    struct dom_element *status_el = doc_get_element_by_dom_id(doc, "race-status");
    struct dom_element *log_el = doc_get_element_by_dom_id(doc, "log");
    struct dom_element *board_el = doc_get_element_by_dom_id(doc, "standings");
    assert(status_el != NULL && log_el != NULL && board_el != NULL);
    char *status = block_text(doc_element_block(doc, status_el));
    char *log = block_text(doc_element_block(doc, log_el));
    char *board = block_text(doc_element_block(doc, board_el));
    assert(strcmp(status, "CHECKERED FLAG - RACE COMPLETE") == 0);
    assert(strstr(log, "Winner:") != NULL);
    assert(strstr(board, "FIN P5") != NULL);
    assert(b.script_runtime->host.timer_count == 0);
    assert(b.script_runtime->scratch_arena.live_bytes == 0);
    DMFM_FREE(status);
    size_t cap = strlen(board) + strlen(log) + 64;
    char *combined = dmfm_malloc(cap);
    assert(combined != NULL);
    snprintf(combined, cap, "%s\n%s", board, log);
    DMFM_FREE(board);
    DMFM_FREE(log);
    browser_free(&b);
    return combined;
}

static void test_race_fixture_randomized(void)
{
    setenv("NAVINET_PAGES_DIR", "tests/fixtures", 1);
    char *first = run_race_page();
    char *second = run_race_page();
    if (strcmp(first, second) == 0) {
        fprintf(stderr, "race fixture produced identical output twice:\n%s\n", first);
    }
    assert(strcmp(first, second) != 0);
    DMFM_FREE(first);
    DMFM_FREE(second);
}

static void test_playground_random_sample(void)
{
    struct document *doc = playground_page_document("sample=random&run=1");
    assert(doc != NULL);
    struct browser b;
    browser_init(&b, doc, 640, 480);
    struct dom_element *console_el = doc_get_element_by_dom_id(doc, "console");
    struct dom_element *status_el = doc_get_element_by_dom_id(doc, "status");
    assert(console_el != NULL && status_el != NULL);
    char *text = block_text(doc_element_block(doc, console_el));
    assert(strstr(text, "range 1..=100 =") != NULL);
    assert(strstr(text, "float =") != NULL);
    assert(strstr(text, "coin =") != NULL);
    DMFM_FREE(text);
    text = block_text(doc_element_block(doc, status_el));
    assert(strstr(text, "Ran OK") != NULL);
    DMFM_FREE(text);
    browser_free(&b);
}

int main(void)
{
    setenv("NAVINET_DATA_DIR", "build/host/crs5-data", 1);
    remove("build/host/crs5-data/settings.txt");

    test_compile_and_types();
    test_ranges_and_distributions();
    test_runtime_errors();
    test_rng_timer_persistence();
    test_race_fixture_randomized();
    test_playground_random_sample();
    printf("test_crs5: ok\n");
    return 0;
}
