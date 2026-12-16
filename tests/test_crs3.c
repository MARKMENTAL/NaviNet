#include "platform/dmfm.h"
#include "doc/document.h"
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
                       int max_steps, struct test_run *run)
{
    dmfm_memset(run, 0, sizeof(*run));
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

static void expect_ok(struct document *doc, const char *source, const char *expected)
{
    struct test_run run;
    bool ok = run_script(doc, source, true, 0, &run);
    if (!ok) {
        fprintf(stderr, "script failed (%d at %d:%d): %s\nsource:\n%s\n",
                run.status, run.line, run.col, run.error, source);
    }
    assert(ok);
    if (strcmp(run.output, expected) != 0) {
        fprintf(stderr, "output mismatch:\nexpected: [%s]\nactual:   [%s]\nsource:\n%s\n",
                expected, run.output, source);
    }
    assert(strcmp(run.output, expected) == 0);
}

static void expect_compile_error(struct document *doc, const char *source,
                                 const char *needle)
{
    struct test_run run;
    bool ok = run_script(doc, source, true, 0, &run);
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
    bool ok = run_script(doc, source, true, 0, &run);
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

static void test_vecs_and_arrays(void)
{
    struct document *doc = doc_create("CRS3", "navinet://crs3");

    expect_ok(doc,
              "mut v: Vec<i32> = vec![1, 2, 3];\n"
              "v.push(4);\n"
              "v[1] = 20;\n"
              "let first = v[0];\n"
              "let popped = v.pop();\n"
              "let got = v.get(1);\n"
              "let missing = v.get(99);\n"
              "let p = match popped { Some(x) => x, None => 0 };\n"
              "let g = match got { Some(x) => x, None => 0 };\n"
              "let m = match missing { Some(x) => x, None => -1 };\n"
              "document.write(str(v.len()) + \",\" + str(first) + \",\" + str(p) + \",\" + str(g) + \",\" + str(m));\n",
              "3,1,4,20,-1\n");

    expect_ok(doc,
              "let empty: Vec<i32> = vec![];\n"
              "mut built: Vec<i32> = Vec::new();\n"
              "built.push(7);\n"
              "built.push(8);\n"
              "built.insert(1, 9);\n"
              "let removed = built.remove(0);\n"
              "document.write(str(empty.is_empty()) + \",\" + str(built.len()) + \",\" + str(removed) + \",\" + str(built[0]) + str(built[1]));\n",
              "true,2,7,98\n");

    expect_ok(doc,
              "mut v: Vec<i32> = vec![3, 1, 4, 2];\n"
              "let even = v.iter().filter(|x| x % 2 == 0).map(|x| x * 10).collect();\n"
              "document.write(str(even.len()) + \":\" + str(even[0]) + \":\" + str(even[1]));\n"
              "document.write(str(v.iter().sum()) + \",\" + str(v.iter().map(|x| x + 1).sum()) + \",\" + str(v.iter().count()));\n"
              "let second = match v.iter().skip(1).find(|x| x > 2) { Some(x) => x, None => -1 };\n"
              "let taken = v.iter().skip(1).take(2).collect();\n"
              "document.write(str(second) + \":\" + str(taken[0]) + str(taken[1]));\n"
              "document.write(str(v.iter().any(|x| x == 4)) + \",\" + str(v.iter().all(|x| x > 0)) + \",\" + str(v.iter().all(|x| x > 1)));\n"
              "mut total: i32 = 0;\n"
              "v.iter().for_each(|x| { total = total + x; });\n"
              "document.write(str(total));\n",
              "2:40:20\n10,14,4\n4:14\ntrue,true,false\n10\n");

    expect_ok(doc,
              "mut a: [i32; 3] = [1, 2, 3];\n"
              "a[0] = 9;\n"
              "a.set(1, 8);\n"
              "let none = match a.get(5) { Some(x) => x, None => -1 };\n"
              "let some = match a.get(2) { Some(x) => x, None => -1 };\n"
              "document.write(str(a.len()) + \",\" + str(a.iter().sum()) + \",\" + str(a[0]) + str(a[1]) + str(a[2]) + \",\" + str(none) + \",\" + str(some));\n",
              "3,20,983,-1,3\n");

    expect_ok(doc,
              "mut fv: Vec<f64> = Vec::new();\n"
              "fv.push(1.5);\n"
              "fv.push(2.25);\n"
              "document.write(str(fv[0] + fv[1]) + \",\" + str(fv.iter().sum()));\n",
              "3.75,3.75\n");

    expect_ok(doc,
              "let items: Vec<(i32, i32)> = vec![(1, 2), (3, 4)];\n"
              "let sums = items.iter().map(|p| p.0 + p.1).collect();\n"
              "document.write(str(sums.len()) + \":\" + str(sums[0]) + \":\" + str(sums[1]) + \":\" + str(sums.iter().sum()));\n"
              "let grid: Vec<Vec<i32>> = vec![vec![1, 2], vec![3]];\n"
              "document.write(str(grid.len()) + \":\" + str(grid[1][0]) + \":\" + str(grid[0].len()));\n",
              "2:3:7:10\n2:3:2\n");

    expect_ok(doc,
              "fn bump(mut x: i32) -> i32 { x = x + 1; x }\n"
              "fn fill(mut v: Vec<i32>) { v.push(7); }\n"
              "fn triple(x: i32) -> i32 { x * 3 }\n"
              "mut v: Vec<i32> = vec![];\n"
              "fill(v);\n"
              "let mapped = v.iter().map(triple).collect();\n"
              "document.write(str(bump(4)) + \":\" + str(v.len()) + \":\" + str(v[0]) + \":\" + str(mapped[0]));\n",
              "5:1:7:21\n");
}

static void test_tuples_and_match(void)
{
    struct document *doc = doc_create("CRS3", "navinet://crs3");

    expect_ok(doc,
              "let t = (3, \"hi\");\n"
              "document.write(str(t.0) + \":\" + t.1);\n"
              "let p: (bool, Option<i32>) = (true, Some(3));\n"
              "let out = match p {\n"
              "    (true, Some(x)) => x,\n"
              "    (true, None) => 0,\n"
              "    (false, Some(x)) => -x,\n"
              "    (false, None) => -99\n"
              "};\n"
              "document.write(str(out));\n"
              "let q: (i32, i32) = (2, 7);\n"
              "document.write(str(match q { (a, b) => a * b }));\n",
              "3:hi\n3\n14\n");

    expect_ok(doc,
              "fn label(x: i32) -> String {\n"
              "    match x { 0 => \"zero\", 1 => \"one\", _ => \"many\" }\n"
              "}\n"
              "document.write(label(0) + \",\" + label(1) + \",\" + label(5));\n"
              "let flag = true;\n"
              "let b = match flag { true => 10, false => 20 };\n"
              "let s = \"abc\";\n"
              "let text = match s { \"abc\" => \"yes\", _ => \"no\" };\n"
              "document.write(str(b) + \":\" + text);\n"
              "fn letter(c: char) -> i32 { match c { 'a' => 1, 'b' => 2, _ => 0 } }\n"
              "document.write(str(letter('b')) + str(letter('z')));\n",
              "zero,one,many\n10:yes\n20\n");

    expect_ok(doc,
              "let a: Option<i32> = Some(5);\n"
              "let b: Option<i32> = None;\n"
              "let r: Result<i32, String> = Ok(7);\n"
              "let e: Result<i32, String> = Err(\"bad\");\n"
              "document.write(str(match a { Some(x) => x, None => 0 }));\n"
              "document.write(str(match b { Some(x) => x, None => -1 }));\n"
              "document.write(str(match r { Ok(x) => x, Err(msg) => -2 }));\n"
              "document.write(match e { Ok(x) => \"ok\", Err(msg) => msg });\n",
              "5\n-1\n7\nbad\n");

    expect_ok(doc,
              "fn maybe(x: i32) -> Option<i32> {\n"
              "    match x { 1 => Some(10), _ => None }\n"
              "}\n"
              "fn check(x: i32) -> Result<i32, String> {\n"
              "    if x > 0 { return Ok(x * 2); }\n"
              "    Err(\"negative\")\n"
              "}\n"
              "let m1 = match maybe(1) { Some(v) => str(v), None => \"none\" };\n"
              "let m2 = match maybe(2) { Some(v) => str(v), None => \"none\" };\n"
              "let r1 = match check(3) { Ok(v) => str(v), Err(msg) => msg };\n"
              "let r2 = match check(-1) { Ok(v) => str(v), Err(msg) => msg };\n"
              "document.write(m1 + \",\" + m2 + \",\" + r1 + \",\" + r2);\n",
              "10,none,6,negative\n");

    expect_ok(doc,
              "let o: Option<i32> = Some(3);\n"
              "let x = match o { None => None, Some(v) => Some(v + 1) };\n"
              "let y = match x { Some(v) => v, None => 0 };\n"
              "document.write(str(y));\n",
              "4\n");
}

static void test_maps(void)
{
    struct document *doc = doc_create("CRS3", "navinet://crs3");

    expect_ok(doc,
              "mut m: Map<String, i32> = Map::new();\n"
              "m.insert(\"a\", 1);\n"
              "m.insert(\"b\", 2);\n"
              "m.insert(\"a\", 5);\n"
              "document.write(str(m.len()) + \",\" + str(m.contains_key(\"b\")) + \",\" + str(m.contains_key(\"z\")));\n"
              "let a = match m.get(\"a\") { Some(x) => x, None => -1 };\n"
              "let z = match m.get(\"z\") { Some(x) => x, None => -1 };\n"
              "let removed = match m.remove(\"b\") { Some(x) => x, None => -1 };\n"
              "let b2 = match m.get(\"b\") { Some(x) => x, None => -1 };\n"
              "document.write(str(a) + \",\" + str(z) + \",\" + str(removed) + \",\" + str(b2) + \",\" + str(m.len()));\n"
              "m.insert(\"c\", 3);\n"
              "let pairs = m.iter().map(|p| p.0 + \"=\" + str(p.1)).collect();\n"
              "document.write(pairs[0] + \";\" + pairs[1]);\n",
              "2,true,false\n5,-1,2,-1,1\na=5;c=3\n");

    expect_ok(doc,
              "mut mm: Map<i32, String> = Map::new();\n"
              "mm.insert(1, \"one\");\n"
              "mm.insert(2, \"two\");\n"
              "let v = match mm.get(1) { Some(s) => s, None => \"none\" };\n"
              "let missing = match mm.get(9) { Some(s) => s, None => \"none\" };\n"
              "document.write(v + \",\" + missing + \",\" + str(mm.is_empty()));\n",
              "one,none,false\n");
}

static void test_compile_errors(void)
{
    struct document *doc = doc_create("CRS3", "navinet://crs3");

    expect_compile_error(doc,
                         "let v: Vec<i32> = vec![1];\n"
                         "v.push(2);\n",
                         "mutating method");
    expect_compile_error(doc,
                         "let v: Vec<i32> = vec![1];\n"
                         "v[0] = 2;\n",
                         "cannot assign through an immutable binding");
    expect_compile_error(doc,
                         "let v: Vec<i32> = vec![1];\n"
                         "let x = v.nonexistent();\n",
                         "unknown");
    expect_compile_error(doc, "let v = vec![];\n", "cannot infer Vec type");
    expect_compile_error(doc, "let v = Vec::new();\n", "cannot infer Vec type");
    expect_compile_error(doc, "let m = Map::new();\n", "cannot infer Map type");
    expect_compile_error(doc, "let o = None;\n", "cannot infer Option type");
    expect_compile_error(doc, "let r = Ok(1);\n", "cannot infer Result type");
    expect_compile_error(doc,
                         "let x = match true { true => 1 };\n",
                         "non-exhaustive match expression");
    expect_compile_error(doc,
                         "let o: Option<i32> = Some(1);\n"
                         "let x = match o { Some(v) => v };\n",
                         "non-exhaustive match expression");
    expect_compile_error(doc,
                         "let v: Vec<i32> = vec![1];\n"
                         "let r = v.iter().filter(|x| x + 1).collect();\n",
                         "expected bool");
    expect_compile_error(doc,
                         "let p: (bool, Option<i32>) = (true, Some(1));\n"
                         "let x = match p {\n"
                         "    (true, Some(v)) => v,\n"
                         "    (true, None) => 0,\n"
                         "    (false, Some(v)) => v\n"
                         "};\n",
                         "non-exhaustive match expression");
    expect_compile_error(doc,
                         "let a: [i32; 2] = [1, 2, 3];\n",
                         "let initializer");
    expect_compile_error(doc,
                         "let m: Map<Element, i32> = Map::new();\n",
                         "Map key type");
    expect_compile_error(doc,
                         "let v: Vec<i32> = vec![1, \"x\"];\n",
                         "collection element");
    expect_compile_error(doc,
                         "let a: [i32; 2] = [1, 2];\n"
                         "a.push(3);\n",
                         "unknown");
    expect_compile_error(doc,
                         "let t = (1, 2);\n"
                         "let x = t.2;\n",
                         "invalid tuple field");
    expect_compile_error(doc,
                         "let x = 5;\n"
                         "let y = x[0];\n",
                         "cannot index");
    expect_compile_error(doc,
                         "let v = vec![\"a\"];\n"
                         "let s = v.iter().sum();\n",
                         "sum() requires");
    expect_compile_error(doc,
                         "let v: Vec<i32> = vec![1];\n"
                         "let r = v.iter().map(|x: String| x).collect();\n",
                         "callback parameter");
    expect_compile_error(doc,
                         "let v: Vec<i32> = vec![1];\n"
                         "v.iter().for_each(|x| x + 1);\n",
                         "expected ()");
}

static void test_runtime_errors(void)
{
    struct document *doc = doc_create("CRS3", "navinet://crs3");

    expect_runtime_error(doc,
                         "let v: Vec<i32> = vec![1];\n"
                         "let x = v[2];\n",
                         "index out of bounds");
    expect_runtime_error(doc,
                         "let v: Vec<i32> = vec![2147483647, 1];\n"
                         "let s = v.iter().sum();\n",
                         "i32 arithmetic overflow");
    expect_runtime_error(doc,
                         "let v: Vec<i32> = vec![1];\n"
                         "let r = v.iter().map(|x| v[5]).collect();\n",
                         "index out of bounds");
}


static void test_event_persistent_collections(void)
{
    struct document *doc = doc_create("CRS3 events", "navinet://crs3-events");
    assert(doc != NULL);
    struct dom_element *el = doc_add_element(doc, "P", "target", 0);
    assert(el != NULL);

    const char *source =
        "let target = document.get_element_by_id(\"target\");\n"
        "mut v: Vec<i32> = vec![10];\n"
        "mut m: Map<String, i32> = Map::new();\n"
        "mut last: Option<i32> = None;\n"
        "target.on(\"click\", || {\n"
        "    v.push(v.len());\n"
        "    v[0] = v[0] + 1;\n"
        "    m.insert(\"n\", v.len());\n"
        "    last = Some(v.len() * 10);\n"
        "    let summary = match m.get(\"n\") { Some(x) => str(x), None => \"?\" };\n"
        "    let lv = match last { Some(x) => str(x), None => \"?\" };\n"
        "    document.write(\"v=\" + str(v.len()) + \" first=\" + str(v[0]) + \" map=\" + summary + \" last=\" + lv);\n"
        "});\n"
        "document.write(\"ready\");\n";

    struct crs_runtime rt;
    crs_runtime_init(&rt, doc);
    crs_runtime_set_capture(&rt, true);
    crs_runtime_clear_capture(&rt);
    struct crs_diag diag;
    int rc = crs_runtime_compile(&rt, source, &diag);
    if (rc != 0) {
        fprintf(stderr, "event compile failed: %s\n", diag.message);
    }
    assert(rc == 0);
    struct crs_vm_result result;
    rc = crs_runtime_run(&rt, &result);
    if (rc != 0) {
        fprintf(stderr, "event run failed: %s\n", result.error);
    }
    assert(rc == 0);
    assert(strcmp(crs_runtime_output(&rt), "ready\n") == 0);
    assert(rt.scratch_arena.live_bytes == 0);
    assert(rt.page_arena.peak_bytes > 0);

    crs_runtime_clear_capture(&rt);
    rc = crs_runtime_dispatch_event(&rt, "click", el->element_id, &result);
    if (rc != 0) {
        fprintf(stderr, "click 1 failed: %s\n", result.error);
    }
    assert(rc == 0);
    if (strcmp(crs_runtime_output(&rt),
               "v=2 first=11 map=2 last=20\n") != 0) {
        fprintf(stderr, "click 1 output: [%s]\n", crs_runtime_output(&rt));
    }
    assert(strcmp(crs_runtime_output(&rt),
                  "v=2 first=11 map=2 last=20\n") == 0);
    assert(rt.scratch_arena.live_bytes == 0);

    crs_runtime_clear_capture(&rt);
    rc = crs_runtime_dispatch_event(&rt, "click", el->element_id, &result);
    if (rc != 0) {
        fprintf(stderr, "click 2 failed: %s\n", result.error);
    }
    assert(rc == 0);
    if (strcmp(crs_runtime_output(&rt),
               "v=3 first=12 map=3 last=30\n") != 0) {
        fprintf(stderr, "click 2 output: [%s]\n", crs_runtime_output(&rt));
    }
    assert(strcmp(crs_runtime_output(&rt),
                  "v=3 first=12 map=3 last=30\n") == 0);
    assert(rt.scratch_arena.live_bytes == 0);

    crs_runtime_free(&rt);
    doc_free(doc);
}

static void test_shared_event_captures(void)
{
    struct document *doc = doc_create("CRS3 shared events", "navinet://crs3-shared");
    assert(doc != NULL);
    struct dom_element *a = doc_add_element(doc, "P", "a", 0);
    struct dom_element *b = doc_add_element(doc, "P", "b", 0);
    assert(a != NULL && b != NULL);

    const char *source =
        "let a = document.get_element_by_id(\"a\");\n"
        "let b = document.get_element_by_id(\"b\");\n"
        "mut v: Vec<i32> = vec![1];\n"
        "mut hits: i32 = 0;\n"
        "a.on(\"click\", || {\n"
        "    v.push(v.len() + 1);\n"
        "    hits = hits + 1;\n"
        "});\n"
        "b.on(\"click\", || {\n"
        "    document.write(\"len=\" + str(v.len()) + \" hits=\" + str(hits));\n"
        "});\n";

    struct crs_runtime rt;
    crs_runtime_init(&rt, doc);
    crs_runtime_set_capture(&rt, true);
    crs_runtime_clear_capture(&rt);
    struct crs_diag diag;
    assert(crs_runtime_compile(&rt, source, &diag) == 0);
    struct crs_vm_result result;
    assert(crs_runtime_run(&rt, &result) == 0);

    crs_runtime_clear_capture(&rt);
    assert(crs_runtime_dispatch_event(&rt, "click", a->element_id, &result) == 0);
    assert(crs_runtime_dispatch_event(&rt, "click", a->element_id, &result) == 0);
    assert(crs_runtime_dispatch_event(&rt, "click", b->element_id, &result) == 0);
    if (strcmp(crs_runtime_output(&rt), "len=3 hits=2\n") != 0) {
        fprintf(stderr, "shared capture output: [%s]\n", crs_runtime_output(&rt));
    }
    assert(strcmp(crs_runtime_output(&rt), "len=3 hits=2\n") == 0);
    assert(rt.scratch_arena.live_bytes == 0);

    crs_runtime_free(&rt);
    doc_free(doc);
}


static void test_playground_samples(void)
{
    const char *cases[][2] = {
        { "sample=collections&run=1", "evens=3 first=20\nsum=120\nfound=40\n" },
        { "sample=map&run=1", "entries=2\nada=12 zed=missing\nada:12 bob:7\n" },
        { "sample=match&run=1", "zero,even,odd\nok=5\nerr=nope\n" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        struct document *doc = playground_page_document(cases[i][0]);
        assert(doc != NULL);
        struct browser browser;
        browser_init(&browser, doc, 640, 480);
        struct dom_element *console_el = doc_get_element_by_dom_id(doc, "console");
        assert(console_el != NULL);
        char *text = block_text(doc_element_block(doc, console_el));
        if (strcmp(text, cases[i][1]) != 0) {
            fprintf(stderr, "playground %s output: [%s]\n", cases[i][0], text);
        }
        assert(strcmp(text, cases[i][1]) == 0);
        DMFM_FREE(text);
        browser_free(&browser);
    }
}

int main(void)
{
    setenv("NAVINET_DATA_DIR", "build/host/crs3-data", 1);
    remove("build/host/crs3-data/settings.txt");
    test_vecs_and_arrays();
    test_tuples_and_match();
    test_maps();
    test_compile_errors();
    test_runtime_errors();
    test_event_persistent_collections();
    test_shared_event_captures();
    test_playground_samples();
    printf("test_crs3: ok\n");
    return 0;
}
