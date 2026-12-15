#include "doc/document.h"
#include "html/html_text.h"
#include "layout/layout.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *find_block_text(const struct document *doc, enum block_kind kind)
{
    for (int i = 0; i < doc->nblocks; i++) {
        if (doc->blocks[i].kind == kind && doc->blocks[i].nruns > 0) {
            return doc->blocks[i].runs[0].text;
        }
    }
    return NULL;
}

static int count_kind(const struct document *doc, enum block_kind kind)
{
    int n = 0;
    for (int i = 0; i < doc->nblocks; i++) {
        if (doc->blocks[i].kind == kind) {
            n++;
        }
    }
    return n;
}

static int find_run_style(const struct document *doc, const char *needle,
                          enum text_style *style_out)
{
    for (int i = 0; i < doc->nblocks; i++) {
        const struct block *b = &doc->blocks[i];
        for (int r = 0; r < b->nruns; r++) {
            if (strstr(b->runs[r].text, needle) != NULL) {
                if (style_out != NULL) {
                    *style_out = b->runs[r].style;
                }
                return 1;
            }
        }
    }
    return 0;
}

static char *collect_text(const struct document *doc)
{
    size_t cap = 4096;
    size_t len = 0;
    char *all = malloc(cap);
    assert(all != NULL);
    all[0] = '\0';
    for (int i = 0; i < doc->nblocks; i++) {
        const struct block *b = &doc->blocks[i];
        for (int r = 0; r < b->nruns; r++) {
            size_t rl = strlen(b->runs[r].text);
            if (len + rl + 2 >= cap) {
                cap *= 2;
                all = realloc(all, cap);
                assert(all != NULL);
            }
            memcpy(all + len, b->runs[r].text, rl);
            len += rl;
            all[len++] = '\n';
            all[len] = '\0';
        }
    }
    return all;
}

int main(void)
{
    const char *html =
        "<!doctype html><html><head><title>Test &amp; Page</title>"
        "<style>body { color: red; }</style>"
        "<script>alert(\"nope\");</script></head><body>"
        "<h1>Heading One</h1>"
        "<p>Hello <b>bold</b> and <a href=\"x\">a link</a> &amp; caf&eacute;. "
        "Line two<br>after break.</p>"
        "<ul><li>first item<li>second item</ul>"
        "<pre>  pre line 1\npre line 2</pre>"
        "<hr>"
        "<p><img alt=\"A picture\"> <small>tiny</small> &#169; 2026 &#x2603; &unknown;</p>"
        "<table><tr><th>H1</th><th>H2</th></tr><tr><td>a</td><td>b</td></tr></table>"
        "</body></html>";

    struct document *doc = html_to_document(html, strlen(html),
                                            "https://example.com/page",
                                            "Example Domain");
    assert(doc != NULL);
    assert(strcmp(doc->title, "Test & Page") == 0);
    assert(strcmp(doc->url, "https://example.com/page") == 0);

    const char *h1 = find_block_text(doc, BLOCK_H1);
    assert(h1 != NULL && strcmp(h1, "Heading One") == 0);
    assert(count_kind(doc, BLOCK_LIST) == 2);
    assert(count_kind(doc, BLOCK_HR) == 1);
    assert(count_kind(doc, BLOCK_PRE) == 1);

    const char *pre = find_block_text(doc, BLOCK_PRE);
    assert(pre != NULL && strstr(pre, "  pre line 1\npre line 2") != NULL);

    enum text_style style = STYLE_BODY;
    assert(find_run_style(doc, "bold", &style) && style == STYLE_BOLD);
    assert(find_run_style(doc, "a link", &style) && style == STYLE_LINK);
    assert(find_run_style(doc, "tiny", &style) && style == STYLE_SMALL);

    char *all = collect_text(doc);
    assert(strstr(all, "color: red") == NULL);
    assert(strstr(all, "alert") == NULL);
    assert(strstr(all, "caf\xc3\xa9") != NULL);
    assert(strstr(all, "[A picture]") != NULL);
    assert(strstr(all, "\xc2\xa9") != NULL);
    assert(strstr(all, "2026 ?") != NULL);
    assert(strstr(all, "&unknown;") != NULL);
    assert(strstr(all, "first item") != NULL);
    assert(strstr(all, "second item") != NULL);
    assert(strstr(all, "H1") != NULL && strstr(all, "H2") != NULL);
    free(all);

    /* The parsed document lays out cleanly. */
    struct layout l;
    layout_init(&l);
    layout_document(doc, 8, 0, 300, &l);
    assert(l.nops > 0);
    assert(l.height > 100);
    layout_free(&l);
    doc_free(doc);

    /* Malformed markup must not crash. */
    const char *bad = "<p>unclosed <b>bold <i>ital <div><td>x";
    doc = html_to_document(bad, strlen(bad), "https://example.com/", "bad");
    assert(doc != NULL);
    layout_init(&l);
    layout_document(doc, 0, 0, 200, &l);
    layout_free(&l);
    doc_free(doc);

    printf("test_html: ok\n");
    return 0;
}
