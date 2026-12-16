#include "platform/dmfm.h"
#include "doc/document.h"
#include "form/form.h"
#include "html/html_parse.h"
#include "image/image.h"
#include "net/loader.h"
#include "net/offline_pages.h"
#include "net/url.h"
#include "ui/browser.h"

#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

static void make_dirs(const char *path)
{
    char tmp[512];
    snprintf(tmp, sizeof(tmp), "%s", path);
    for (char *p = tmp + 1; *p != '\0'; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(tmp, 0755) != 0 && errno != EEXIST) {
                assert(0);
            }
            *p = '/';
        }
    }
    if (mkdir(tmp, 0755) != 0 && errno != EEXIST) {
        assert(0);
    }
}

static void write_file(const char *path, const void *data, size_t len)
{
    FILE *f = fopen(path, "wb");
    assert(f != NULL);
    if (len > 0) {
        assert(fwrite(data, 1, len, f) == len);
    }
    assert(fclose(f) == 0);
}

static void write_text(const char *path, const char *text)
{
    write_file(path, text, strlen(text));
}

static const unsigned char TINY_BMP[] = {
    0x42, 0x4d, 0x46, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x36, 0x00,
    0x00, 0x00, 0x28, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x02, 0x00,
    0x00, 0x00, 0x01, 0x00, 0x18, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00,
    0x00, 0x00, 0xc4, 0x0e, 0x00, 0x00, 0xc4, 0x0e, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0xff, 0xff, 0xff,
    0x00, 0x00, 0x00, 0x00, 0xff, 0x00, 0xff, 0x00, 0x00, 0x00,
};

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

static void collect_list_text(const struct block_list *list, char **out, size_t *len,
                              size_t *cap)
{
    if (list == NULL) {
        return;
    }
    for (int i = 0; i < list->nblocks; i++) {
        const struct block *b = &list->blocks[i];
        for (int r = 0; r < b->nruns; r++) {
            append_text(out, len, cap, b->runs[r].text);
        }
        collect_list_text(&b->children, out, len, cap);
        if (b->table != NULL) {
            collect_list_text(&b->table->caption, out, len, cap);
            for (int r = 0; r < b->table->nrows; r++) {
                for (int c = 0; c < b->table->rows[r].ncells; c++) {
                    collect_list_text(&b->table->rows[r].cells[c].blocks, out, len, cap);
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
    collect_list_text(&doc->body, &out, &len, &cap);
    return out;
}

static bool list_contains_href(const struct block_list *list, const char *needle)
{
    if (list == NULL) {
        return false;
    }
    for (int i = 0; i < list->nblocks; i++) {
        const struct block *b = &list->blocks[i];
        for (int r = 0; r < b->nruns; r++) {
            if (b->runs[r].href != NULL && strcmp(b->runs[r].href, needle) == 0) {
                return true;
            }
        }
        if (list_contains_href(&b->children, needle)) {
            return true;
        }
    }
    return false;
}

static void send_key(struct browser *b, enum navinet_key key, bool pressed, double now)
{
    struct key_event ev;
    ev.key = key;
    ev.code = 0;
    ev.pressed = pressed;
    browser_handle_key(b, &ev, now);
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

static void click_control(struct browser *b, const struct form_control *control,
                          double now)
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
    assert(idx >= 0);
    op = &b->layout.ops[idx];
    b->pointer_x = op->x + op->w / 2 - b->viewport_x;
    b->pointer_y = op->y + op->h / 2 - b->scroll_y;
    browser_tick(b, now);
    assert(b->hover_control_op == idx);
    send_key(b, NK_A, true, now + 0.01);
    send_key(b, NK_A, false, now + 0.02);
}

static char g_root[1024];
static char g_work[900];
static char g_data[1024];
static bool g_have_symlink = false;

static void setup_fixture_tree(void)
{
    const char *base = getenv("NAVINET_TEST_PAGES_DIR");
    if (base == NULL || base[0] == '\0') {
        base = "build/host";
    }
    snprintf(g_work, sizeof(g_work), "%s/odp1-test-%ld", base, (long)getpid());
    snprintf(g_root, sizeof(g_root), "%s/pages", g_work);
    snprintf(g_data, sizeof(g_data), "%s/data", g_work);
    make_dirs(g_work);
    make_dirs(g_root);
    make_dirs(g_data);
    assert(setenv("NAVINET_PAGES_DIR", g_root, 1) == 0);
    assert(setenv("NAVINET_DATA_DIR", g_data, 1) == 0);
    remove("build/host/unused");

    char path[1200];
    snprintf(path, sizeof(path), "%s/img", g_root);
    make_dirs(path);
    snprintf(path, sizeof(path), "%s/sub", g_root);
    make_dirs(path);
    snprintf(path, sizeof(path), "%s/scripts", g_root);
    make_dirs(path);
    snprintf(path, sizeof(path), "%s/indexdir", g_root);
    make_dirs(path);
    snprintf(path, sizeof(path), "%s/emptydir/subdir", g_root);
    make_dirs(path);

    const char *index_html =
        "<html><head><title>Offline Home</title></head><body>"
        "<h1 id=\"heading\">Offline Home</h1>"
        "<p id=\"scripted\">before</p>"
        "<img src=\"img/pic.bmp\" alt=\"pic\">"
        "<a href=\"sub/page.html\">Sub</a>"
        "<a href=\"sub/hello%20world.html\">Space</a>"
        "<script type=\"text/crustscript\" src=\"scripts/app.crs\"></script>"
        "</body></html>";
    snprintf(path, sizeof(path), "%s/index.html", g_root);
    write_text(path, index_html);
    snprintf(path, sizeof(path), "%s/sub/page.html", g_root);
    write_text(path, "<h1>Sub Page</h1><a href=\"../index.html\">Back</a>");
    snprintf(path, sizeof(path), "%s/sub/hello world.html", g_root);
    write_text(path, "<p>Hello offline world</p>");
    snprintf(path, sizeof(path), "%s/note.txt", g_root);
    write_text(path, "Offline text file\n");
    snprintf(path, sizeof(path), "%s/unknown.bin", g_root);
    write_file(path, "\x00\x01\x02\x03", 4);
    snprintf(path, sizeof(path), "%s/img/pic.bmp", g_root);
    write_file(path, TINY_BMP, sizeof(TINY_BMP));
    snprintf(path, sizeof(path), "%s/scripts/app.crs", g_root);
    write_text(path,
               "let target = document.get_element_by_id(\"scripted\");\n"
               "target.set_text(\"offline-crust-ok\");\n");
    snprintf(path, sizeof(path), "%s/indexdir/index.html", g_root);
    write_text(path, "<h1>Index Directory</h1>");
    snprintf(path, sizeof(path), "%s/emptydir/a.txt", g_root);
    write_text(path, "A");
    snprintf(path, sizeof(path), "%s/emptydir/b file.txt", g_root);
    write_text(path, "B");
    snprintf(path, sizeof(path), "%s/secret.html", g_work);
    write_text(path, "<h1>Sibling Secret</h1>");

    char link_path[1200];
    snprintf(link_path, sizeof(link_path), "%s/link_out", g_root);
    if (symlink("../secret.html", link_path) == 0) {
        g_have_symlink = true;
    }
    remove("build/host/odp1-test-dummy");
}

static void test_path_mapping_and_security(void)
{
    struct url u;
    char err[128];
    assert(url_parse_absolute("navinet://pages/sub/page.html", &u, err, sizeof(err)) == 0);
    assert(offline_url_is_pages(&u));
    assert(url_parse_absolute("navinet://start", &u, err, sizeof(err)) == 0);
    assert(!offline_url_is_pages(&u));
    assert(url_parse_absolute("https://example.com/a", &u, err, sizeof(err)) == 0);
    assert(!offline_url_is_pages(&u));

    char path[OFFLINE_PATH_MAX];
    char expected[1200];
    assert(offline_url_to_path("navinet://pages/sub/hello%20world.html?x=1", path,
                               sizeof(path), err, sizeof(err)) == 0);
    snprintf(expected, sizeof(expected), "%s/sub/hello world.html", g_root);
    assert(strcmp(path, expected) == 0);
    assert(offline_url_to_path("navinet://pages/", path, sizeof(path), err,
                               sizeof(err)) == 0);
    assert(strcmp(path, g_root) == 0);

    assert(offline_url_to_path("navinet://pages/../secret.html", path, sizeof(path),
                               err, sizeof(err)) != 0);
    assert(offline_url_to_path("navinet://pages/%2e%2e/secret.html", path,
                               sizeof(path), err, sizeof(err)) != 0);
    assert(offline_url_to_path("navinet://pages/sub/..%2f..%2fsecret.html", path,
                               sizeof(path), err, sizeof(err)) != 0);
    assert(offline_url_to_path("navinet://pages/sub%5cpage.html", path, sizeof(path),
                               err, sizeof(err)) != 0);

    struct document *doc =
        load_offline_url_document("navinet://pages/../secret.html", false, NULL, err,
                                  sizeof(err));
    assert(doc != NULL);
    assert(doc->title != NULL && strstr(doc->title, "Cannot load") != NULL);
    assert(!list_contains_href(&doc->body, "secret"));
    doc_free(doc);

    doc = load_offline_url_document("navinet://pages/missing.html", false, NULL, err,
                                    sizeof(err));
    assert(doc != NULL);
    assert(doc->title != NULL && strstr(doc->title, "Cannot load") != NULL);
    doc_free(doc);

    if (g_have_symlink) {
        doc = load_offline_url_document("navinet://pages/link_out", false, NULL, err,
                                        sizeof(err));
        assert(doc != NULL);
        assert(doc->title != NULL && strstr(doc->title, "Cannot load") != NULL);
        doc_free(doc);
    }
}

static void test_offline_pages(void)
{
    char err[256];
    struct document *doc = load_offline_url_document("navinet://pages/index.html", true,
                                                     NULL, err, sizeof(err));
    if (doc == NULL) {
        fprintf(stderr, "offline index load failed: %s\n", err);
    }
    assert(doc != NULL);
    assert(doc->url != NULL && strcmp(doc->url, "navinet://pages/index.html") == 0);
    assert(doc->nimages == 1);
    struct image *img = doc->images[0];
    assert(img->loaded && !img->failed && img->src_width == 2 && img->src_height == 2);
    assert(img->url != NULL && strcmp(img->url, "navinet://pages/img/pic.bmp") == 0);
    assert(list_contains_href(&doc->body, "navinet://pages/sub/page.html"));
    assert(list_contains_href(&doc->body, "navinet://pages/sub/hello%20world.html"));
    assert(doc->nscripts == 1);
    assert(doc->scripts[0].source != NULL);
    assert(strstr(doc->scripts[0].source, "offline-crust-ok") != NULL);

    struct browser b;
    browser_init(&b, doc, 640, 480);
    assert(!b.viewer.active);
    struct dom_element *scripted = doc_get_element_by_dom_id(doc, "scripted");
    assert(scripted != NULL);
    struct block *sblock = doc_element_block(doc, scripted);
    assert(sblock != NULL);
    size_t cap = 128;
    size_t len = 0;
    char *stext = dmfm_malloc(cap);
    assert(stext != NULL);
    stext[0] = '\0';
    for (int r = 0; r < sblock->nruns; r++) {
        append_text(&stext, &len, &cap, sblock->runs[r].text);
    }
    assert(strcmp(stext, "offline-crust-ok") == 0);
    DMFM_FREE(stext);
    browser_free(&b);

    /* Plain text page. */
    doc = load_offline_url_document("navinet://pages/note.txt", false, NULL, err,
                                    sizeof(err));
    assert(doc != NULL && doc->title != NULL && strcmp(doc->title, "note.txt") == 0);
    char *text = document_text(doc);
    assert(strstr(text, "Offline text file") != NULL);
    DMFM_FREE(text);
    doc_free(doc);

    /* Direct image URL opens JPBV1 viewer metadata. */
    doc = load_offline_url_document("navinet://pages/img/pic.bmp", false, NULL, err,
                                    sizeof(err));
    assert(doc != NULL && doc->viewer_image != NULL);
    assert(doc->viewer_image->loaded && doc->viewer_image->src_width == 2);
    doc_free(doc);

    /* Percent-encoded filename. */
    doc = load_offline_url_document("navinet://pages/sub/hello%20world.html", false,
                                    NULL, err, sizeof(err));
    assert(doc != NULL);
    text = document_text(doc);
    assert(strstr(text, "Hello offline world") != NULL);
    DMFM_FREE(text);
    doc_free(doc);

    /* Unsupported direct file type. */
    doc = load_offline_url_document("navinet://pages/unknown.bin", false, NULL, err,
                                    sizeof(err));
    assert(doc != NULL);
    assert(doc->title != NULL && strstr(doc->title, "Cannot load") != NULL);
    text = document_text(doc);
    assert(strstr(text, "Unsupported offline file type") != NULL);
    DMFM_FREE(text);
    doc_free(doc);

    /* Directory index.html takes precedence. */
    doc = load_offline_url_document("navinet://pages/indexdir", false, NULL, err,
                                    sizeof(err));
    assert(doc != NULL);
    assert(doc->url != NULL && strcmp(doc->url, "navinet://pages/indexdir/") == 0);
    text = document_text(doc);
    assert(strstr(text, "Index Directory") != NULL);
    DMFM_FREE(text);
    doc_free(doc);

    /* Directory listing fallback with parent/dir/file links and URL encoding. */
    doc = load_offline_url_document("navinet://pages/emptydir", false, NULL, err,
                                    sizeof(err));
    assert(doc != NULL);
    assert(doc->url != NULL && strcmp(doc->url, "navinet://pages/emptydir/") == 0);
    assert(doc->title != NULL && strcmp(doc->title, "Index of /emptydir/") == 0);
    assert(list_contains_href(&doc->body, "navinet://pages/"));
    assert(list_contains_href(&doc->body, "navinet://pages/emptydir/a.txt"));
    assert(list_contains_href(&doc->body, "navinet://pages/emptydir/b%20file.txt"));
    assert(list_contains_href(&doc->body, "navinet://pages/emptydir/subdir/"));
    text = document_text(doc);
    assert(strstr(text, "b file.txt") != NULL);
    DMFM_FREE(text);
    doc_free(doc);
}

static void test_offline_forms_and_bookmarks(void)
{
    const char *get_html =
        "<form action=\"form.html\" method=\"get\">"
        "<input name=\"q\" value=\"x\"><input type=\"submit\" value=\"Go\"></form>";
    struct document *doc = html_parse_document(get_html, strlen(get_html),
                                               "navinet://pages/form.html", "form");
    assert(doc != NULL);
    struct browser b;
    browser_init(&b, doc, 640, 480);
    struct form_control *submit = NULL;
    for (int i = 0; i < doc->forms[0]->ncontrols; i++) {
        if (doc->forms[0]->controls[i]->kind == FC_SUBMIT) {
            submit = doc->forms[0]->controls[i];
        }
    }
    assert(submit != NULL);
    click_control(&b, submit, 1.0);
    struct browser_request req;
    assert(browser_take_request(&b, &req));
    assert(req.method == BROWSER_METHOD_GET);
    assert(strcmp(req.url, "navinet://pages/form.html?q=x") == 0);
    browser_free(&b);

    const char *post_html =
        "<form action=\"form.html\" method=\"post\">"
        "<input name=\"q\" value=\"x\"><input type=\"submit\" value=\"Go\"></form>";
    doc = html_parse_document(post_html, strlen(post_html),
                              "navinet://pages/form.html", "form");
    assert(doc != NULL);
    browser_init(&b, doc, 640, 480);
    submit = NULL;
    for (int i = 0; i < doc->forms[0]->ncontrols; i++) {
        if (doc->forms[0]->controls[i]->kind == FC_SUBMIT) {
            submit = doc->forms[0]->controls[i];
        }
    }
    assert(submit != NULL);
    click_control(&b, submit, 2.0);
    assert(!browser_take_request(&b, &req));
    assert(strstr(b.status, "do not support POST") != NULL);
    browser_free(&b);

    /* Offline pages can be bookmarked. */
    char bookmarks_path[1200];
    snprintf(bookmarks_path, sizeof(bookmarks_path), "%s/bookmarks.txt", g_data);
    remove(bookmarks_path);
    doc = doc_create("Offline Page", "navinet://pages/index.html");
    assert(doc != NULL);
    browser_init(&b, doc, 640, 480);
    send_key(&b, NK_SELECT, true, 3.0);
    send_key(&b, NK_A, true, 3.01);
    send_key(&b, NK_A, false, 3.02);
    send_key(&b, NK_SELECT, false, 3.03);
    assert(strstr(b.status, "Bookmark added") != NULL);
    FILE *f = fopen(bookmarks_path, "rb");
    assert(f != NULL);
    char bbuf[512];
    size_t got = fread(bbuf, 1, sizeof(bbuf) - 1, f);
    fclose(f);
    bbuf[got] = '\0';
    assert(strstr(bbuf, "navinet://pages/index.html") != NULL);
    browser_free(&b);
}

int main(void)
{
    setup_fixture_tree();
    test_path_mapping_and_security();
    test_offline_pages();
    test_offline_forms_and_bookmarks();
    printf("test_offline_pages: ok\n");
    return 0;
}
