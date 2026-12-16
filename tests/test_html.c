#include "platform/dmfm.h"
#include "doc/document.h"
#include "html/html_parse.h"
#include "layout/layout.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *find_block_text(const struct document *doc, enum block_kind kind)
{
    for (int i = 0; i < doc->body.nblocks; i++) {
        if (doc->body.blocks[i].kind == kind && doc->body.blocks[i].nruns > 0) {
            return doc->body.blocks[i].runs[0].text;
        }
    }
    return NULL;
}

static int count_kind(const struct document *doc, enum block_kind kind)
{
    int n = 0;
    for (int i = 0; i < doc->body.nblocks; i++) {
        if (doc->body.blocks[i].kind == kind) {
            n++;
        }
    }
    return n;
}

static const struct text_run *find_run(const struct document *doc, const char *needle,
                                       enum text_style *style_out)
{
    for (int i = 0; i < doc->body.nblocks; i++) {
        const struct block *b = &doc->body.blocks[i];
        for (int r = 0; r < b->nruns; r++) {
            if (strstr(b->runs[r].text, needle) != NULL) {
                if (style_out != NULL) {
                    *style_out = b->runs[r].style;
                }
                return &b->runs[r];
            }
        }
    }
    return NULL;
}

static void collect_append(char **all, size_t *len, size_t *cap, const char *text)
{
    if (text == NULL) {
        return;
    }
    size_t rl = strlen(text);
    if (*len + rl + 2 >= *cap) {
        *cap *= 2;
        *all = dmfm_realloc(*all, *cap);
        assert(*all != NULL);
    }
    dmfm_memcpy(*all + *len, text, rl);
    *len += rl;
    (*all)[(*len)++] = '\n';
    (*all)[*len] = '\0';
}

static void collect_block_list(const struct block_list *list, char **all, size_t *len,
                               size_t *cap, int depth)
{
    if (depth > 16) {
        return;
    }
    for (int i = 0; i < list->nblocks; i++) {
        const struct block *b = &list->blocks[i];
        for (int r = 0; r < b->nruns; r++) {
            collect_append(all, len, cap, b->runs[r].text);
        }
        collect_block_list(&b->children, all, len, cap, depth + 1);
        if (b->table != NULL) {
            collect_block_list(&b->table->caption, all, len, cap, depth + 1);
            for (int tr = 0; tr < b->table->nrows; tr++) {
                const struct table_row *row = &b->table->rows[tr];
                for (int tc = 0; tc < row->ncells; tc++) {
                    collect_block_list(&row->cells[tc].blocks, all, len, cap, depth + 1);
                }
            }
        }
    }
}

static char *collect_text(const struct document *doc)
{
    size_t cap = 4096;
    size_t len = 0;
    char *all = dmfm_malloc(cap);
    assert(all != NULL);
    all[0] = '\0';
    collect_block_list(&doc->body, &all, &len, &cap, 0);
    return all;
}
int main(void)
{
    const char *html =
        "<!doctype html><html><head><title>Test &amp; Page</title>"
        "<style>body { color: red; }</style>"
        "<script>alert(\"nope\");</script></head>"
        "<body bgcolor=\"#000000\" text=\"white\" link=\"red\">"
        "<h1>Heading One</h1>"
        "<p>Hello <b>bold</b> and <a href=\"x\">a link</a> &amp; caf&eacute;. "
        "Line two<br>after break.</p>"
        "<ul><li>first item<li>second item</ul>"
        "<pre>  pre line 1\npre line 2</pre>"
        "<hr>"
        "<p><img alt=\"A picture\"> <small>tiny</small> &#169; 2026 &#x2603; &unknown; "
        "<font color=\"#00ff00\">green</font></p>"
        "<table><tr><th>H1</th><th>H2</th></tr><tr><td>a</td><td>b</td></tr></table>"
        "</body></html>";

    struct document *doc = html_parse_document(html, strlen(html),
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

    assert(doc->bg_color == (DOC_COLOR_SET | 0x000000u));
    assert(doc->text_color == (DOC_COLOR_SET | 0xffffffu));
    assert(doc->link_color == (DOC_COLOR_SET | 0xff0000u));

    enum text_style style = STYLE_BODY;
    const struct text_run *run = find_run(doc, "bold", &style);
    assert(run != NULL && style == STYLE_BOLD);
    run = find_run(doc, "a link", &style);
    assert(run != NULL && style == STYLE_LINK);
    assert(run->href != NULL && strcmp(run->href, "https://example.com/x") == 0);
    run = find_run(doc, "tiny", &style);
    assert(run != NULL && style == STYLE_SMALL);
    run = find_run(doc, "green", &style);
    assert(run != NULL && run->color == (DOC_COLOR_SET | 0x00ff00u));

    char *all = collect_text(doc);
    assert(strstr(all, "color: red") == NULL);
    assert(strstr(all, "alert") == NULL);
    assert(strstr(all, "caf\xc3\xa9") != NULL);
    assert(strstr(all, "[A picture]") != NULL);
    assert(strstr(all, "\xc2\xa9") != NULL);
    assert(strstr(all, "2026 \xe2\x98\x83") != NULL);
    assert(strstr(all, "green") != NULL);
    assert(strstr(all, "&unknown;") != NULL);
    assert(strstr(all, "first item") != NULL);
    assert(strstr(all, "second item") != NULL);
    assert(strstr(all, "H1") != NULL && strstr(all, "H2") != NULL);
    DMFM_FREE(all);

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
    doc = html_parse_document(bad, strlen(bad), "https://example.com/", "bad");
    assert(doc != NULL);
    layout_init(&l);
    layout_document(doc, 0, 0, 200, &l);
    layout_free(&l);
    doc_free(doc);

    printf("test_html: ok\n");
    return 0;
}
