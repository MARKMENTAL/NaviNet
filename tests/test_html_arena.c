#include "platform/dmfm.h"
#include "doc/document.h"
#include "form/form.h"
#include "html/html_parse.h"
#include "image/image.h"
#include "layout/layout.h"
#include "ui/start_page.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void append_text(char **buf, size_t *len, size_t *cap, const char *text)
{
    if (text == NULL) {
        return;
    }
    size_t n = strlen(text);
    if (*len + n + 2 > *cap) {
        while (*len + n + 2 > *cap) {
            *cap = *cap == 0 ? 4096 : *cap * 2;
        }
        *buf = dmfm_realloc(*buf, *cap);
        assert(*buf != NULL);
    }
    dmfm_memcpy(*buf + *len, text, n);
    *len += n;
    (*buf)[(*len)++] = '\n';
    (*buf)[*len] = '\0';
}

static void collect_blocks(const struct block_list *list, char **buf, size_t *len,
                           size_t *cap, int depth)
{
    if (list == NULL || depth > 16) {
        return;
    }
    for (int i = 0; i < list->nblocks; i++) {
        const struct block *b = &list->blocks[i];
        for (int r = 0; r < b->nruns; r++) {
            append_text(buf, len, cap, b->runs[r].text);
        }
        collect_blocks(&b->children, buf, len, cap, depth + 1);
        if (b->table != NULL) {
            collect_blocks(&b->table->caption, buf, len, cap, depth + 1);
            for (int tr = 0; tr < b->table->nrows; tr++) {
                const struct table_row *row = &b->table->rows[tr];
                for (int tc = 0; tc < row->ncells; tc++) {
                    collect_blocks(&row->cells[tc].blocks, buf, len, cap, depth + 1);
                }
            }
        }
    }
}

static char *document_text(const struct document *doc)
{
    char *buf = dmfm_malloc(4096);
    assert(buf != NULL);
    size_t len = 0;
    size_t cap = 4096;
    buf[0] = '\0';
    collect_blocks(&doc->body, &buf, &len, &cap, 0);
    return buf;
}

static const struct text_run *find_run_text(const struct document *doc,
                                            const char *needle)
{
    for (int i = 0; i < doc->body.nblocks; i++) {
        const struct block *b = &doc->body.blocks[i];
        for (int r = 0; r < b->nruns; r++) {
            if (b->runs[r].text != NULL && strstr(b->runs[r].text, needle) != NULL) {
                return &b->runs[r];
            }
        }
    }
    return NULL;
}

static int count_kind(const struct document *doc, enum block_kind kind)
{
    int count = 0;
    for (int i = 0; i < doc->body.nblocks; i++) {
        if (doc->body.blocks[i].kind == kind) {
            count++;
        }
    }
    return count;
}

static void test_arena_storage_and_cleanup(void)
{
    struct dmfm_stats before;
    dmfm_get_stats(&before);

    const size_t cap = 256 * 1024;
    char *html = dmfm_malloc(cap);
    assert(html != NULL);
    size_t used = 0;
    used += (size_t)snprintf(html + used, cap - used,
                             "<!doctype html><html><body>");
    for (int i = 0; i < 1200; i++) {
        int n = snprintf(html + used, cap - used,
                         "<p id=\"p%d\">Paragraph %d with <b>bold</b> and "
                         "<a href=\"/item/%d\">link</a> &amp; text.</p>",
                         i, i, i);
        assert(n > 0 && used + (size_t)n < cap);
        used += (size_t)n;
    }
    int n = snprintf(html + used, cap - used, "</body></html>");
    assert(n > 0);
    used += (size_t)n;

    struct document *doc = html_parse_document(html, used,
                                               "https://example.test/page", "large");
    assert(doc != NULL);
    assert(count_kind(doc, BLOCK_P) == 1200);
    assert(doc->nelements == 1200);
    size_t arena_bytes = doc_arena_allocated_bytes(doc);
    assert(arena_bytes > 0 && arena_bytes < 8u * 1024u * 1024u);
    assert(doc_arena_peak_bytes(doc) >= arena_bytes);
    struct dmfm_stats after;
    dmfm_get_stats(&after);
    size_t live_blocks = after.live_blocks > before.live_blocks
                             ? after.live_blocks - before.live_blocks
                             : 0;
    assert(live_blocks > 0 && live_blocks < 64);
    assert(after.live_bytes > before.live_bytes);
    assert(after.live_bytes - before.live_bytes >= arena_bytes);

    char *text = document_text(doc);
    assert(strstr(text, "Paragraph 0 with") != NULL);
    assert(strstr(text, "Paragraph 1199 with") != NULL);
    DMFM_FREE(text);

    struct layout l;
    layout_init(&l);
    layout_document(doc, 0, 0, 640, &l);
    assert(l.nops > 3000 && l.height > 10000);
    layout_free(&l);
    doc_free(doc);
    DMFM_FREE(html);
    struct dmfm_stats end;
    dmfm_get_stats(&end);
    assert(end.live_blocks == before.live_blocks);
    assert(end.live_bytes == before.live_bytes);

    /* The generated start page also lives in one document arena. */
    struct document *start = start_page_document();
    assert(start != NULL);
    assert(doc_arena_allocated_bytes(start) > 0);
    assert(doc_arena_peak_bytes(start) >= doc_arena_allocated_bytes(start));
    doc_free(start);
    dmfm_get_stats(&end);
    assert(end.live_blocks == before.live_blocks);
    assert(end.live_bytes == before.live_bytes);
}

static void test_entities_title_base_and_attrs(void)
{
    const char *html =
        "<!doctype html><html><head>"
        "<title>  Caf&eacute; &amp; Tea\n</title>"
        "<title>Second title</title>"
        "<base href=\"/root/page.html\">"
        "</head><body bgcolor=\"black\" text=\"#112233\" link=\"blue\" "
        "onload=\"document.forms[0].submit();\">"
        "<p id=\"p1\" title=\"A &amp; B &eacute;\">"
        "AT&amp;T &copy; 2026 &#169; &#x2603; &unknown; &amp &nbsp; caf&eacute; "
        "&#0;</p>"
        "<p><a href=\"rel/page?x=1&amp;y=2\">link</a></p>"
        "</body></html>";
    struct document *doc = html_parse_document(html, strlen(html),
                                               "https://example.test/base/page", "fb");
    assert(doc != NULL);
    assert(strcmp(doc->title, "Caf\xc3\xa9 & Tea") == 0);
    assert(strcmp(doc->url, "https://example.test/base/page") == 0);
    assert(doc->bg_color == (DOC_COLOR_SET | 0x000000u));
    assert(doc->text_color == (DOC_COLOR_SET | 0x112233u));
    assert(doc->link_color == (DOC_COLOR_SET | 0x0000ffu));
    assert(doc->body_onload != NULL &&
           strcmp(doc->body_onload, "document.forms[0].submit();") == 0);

    char *text = document_text(doc);
    assert(strstr(text, "AT&T \xc2\xa9 2026 \xc2\xa9 \xe2\x98\x83") != NULL);
    assert(strstr(text, "&unknown;") != NULL);
    assert(strstr(text, "& \xc2\xa0 caf\xc3\xa9") != NULL);
    assert(strstr(text, "\xef\xbf\xbd") != NULL); /* numeric &#0; replacement */
    DMFM_FREE(text);

    struct dom_element *p1 = doc_get_element_by_dom_id(doc, "p1");
    assert(p1 != NULL);
    const char *title_attr = doc_element_get_attribute(p1, "title");
    assert(title_attr != NULL && strcmp(title_attr, "A & B \xc3\xa9") == 0);
    const struct text_run *link = find_run_text(doc, "link");
    assert(link != NULL && link->href != NULL);
    assert(strcmp(link->href, "https://example.test/root/rel/page?x=1&y=2") == 0);
    doc_free(doc);

    /* A base element later in the document still affects earlier links. */
    const char *late =
        "<p><a href=\"x.html\">x</a></p><base href=\"https://cdn.test/late/page.html\">";
    doc = html_parse_document(late, strlen(late), "https://example.test/page", "t");
    assert(doc != NULL);
    link = find_run_text(doc, "x");
    assert(link != NULL && link->href != NULL);
    assert(strcmp(link->href, "https://cdn.test/late/x.html") == 0);
    doc_free(doc);
}

static void test_implicit_close_table_form_controls(void)
{
    const char *html =
        "<p>one<p>two"
        "<ul><li>first<li>second</ul>"
        "<h1>Head<h2>Sub"
        "<table id=\"tbl\"><caption>Cap</caption>"
        "<tr><th>H1<th>H2<tr><td>A<td>B<td>C</table>"
        "<form id=\"frm\" action=\"/s\" method=\"POST\">"
        "<select name=\"s\"><option>One<option value=\"2\" selected>Two"
        "<optgroup><option value=\"3\">Three</select>"
        "<textarea name=\"t\">line1\r\n&amp;<b>x</textarea>"
        "<button name=\"b\" value=\"go\">Press <b>Me</b></button>"
        "<input id=\"cb\" name=\"cb\" type=\"checkbox\" checked disabled>"
        "</form>";
    struct document *doc = html_parse_document(html, strlen(html),
                                               "https://example.test/page", "t");
    assert(doc != NULL);
    assert(count_kind(doc, BLOCK_P) >= 2);
    assert(count_kind(doc, BLOCK_LIST) == 2);
    assert(count_kind(doc, BLOCK_H1) == 1);
    assert(count_kind(doc, BLOCK_H2) == 1);

    int tables = 0;
    const struct table *table = NULL;
    for (int i = 0; i < doc->body.nblocks; i++) {
        if (doc->body.blocks[i].kind == BLOCK_TABLE) {
            tables++;
            table = doc->body.blocks[i].table;
        }
    }
    assert(tables == 1 && table != NULL);
    assert(table->caption.nblocks > 0);
    assert(table->nrows == 2);
    assert(table->rows[0].ncells == 2);
    assert(table->rows[1].ncells == 3);
    assert(table->rows[0].cells[0].align == HALIGN_CENTER);
    assert(table->rows[0].cells[0].blocks.nblocks > 0);
    char *text = document_text(doc);
    assert(strstr(text, "H1") != NULL && strstr(text, "H2") != NULL);
    assert(strstr(text, "A") != NULL && strstr(text, "C") != NULL);
    assert(strstr(text, "Press Me") == NULL); /* button label is control, not text */
    DMFM_FREE(text);

    assert(doc->nforms == 1);
    struct form *form = doc->forms[0];
    assert(strcmp(form->action, "/s") == 0);
    assert(strcmp(form->method, "post") == 0);
    struct dom_element *form_el = doc_get_element_by_dom_id(doc, "frm");
    assert(form_el != NULL && form_el->form == form && form->element_id != 0);

    struct form_control *sel = NULL;
    struct form_control *ta = NULL;
    struct form_control *btn = NULL;
    struct form_control *cb = NULL;
    for (int i = 0; i < form->ncontrols; i++) {
        struct form_control *c = form->controls[i];
        if (c->kind == FC_SELECT) sel = c;
        if (c->kind == FC_TEXTAREA) ta = c;
        if (c->name != NULL && strcmp(c->name, "b") == 0) btn = c;
        if (c->kind == FC_CHECKBOX) cb = c;
    }
    assert(sel != NULL && sel->noptions == 3);
    assert(strcmp(form_control_selected_text(sel), "Two") == 0);
    assert(strcmp(form_control_selected_value(sel), "2") == 0);
    assert(sel->options[0].default_selected == false);
    assert(sel->options[1].default_selected == true);
    assert(ta != NULL);
    assert(strcmp(ta->value, "line1\n&<b>x") == 0);
    assert(strcmp(ta->default_value, "line1\n&<b>x") == 0);
    assert(btn != NULL);
    assert(strcmp(form_control_label(btn), "Press Me") == 0);
    assert(strcmp(btn->value, "go") == 0);
    assert(cb != NULL && cb->checked && cb->default_checked && cb->disabled);
    struct dom_element *cb_el = doc_get_element_by_dom_id(doc, "cb");
    assert(cb_el != NULL && cb_el->control == cb && cb->element_id != 0);
    assert(strcmp(doc_element_get_attribute(cb_el, "name"), "cb") == 0);

    struct layout l;
    layout_init(&l);
    layout_document(doc, 0, 0, 400, &l);
    assert(l.nops > 0 && l.height > 0);
    layout_free(&l);
    doc_free(doc);

    /* Images dedupe, source validation and placeholder fallback. */
    const char *images =
        "<p><img src=\"pic.png\" alt=\"A\" width=\"10\" height=\"20\" border>"
        "<img src=\"pic.png\" alt=\"A\" width=\"10\" height=\"20\" border>"
        "<img src=\"mailto:x\" alt=\"bad\"><img alt=\"none\"></p>";
    doc = html_parse_document(images, strlen(images), "https://example.test/p", "t");
    assert(doc != NULL);
    assert(doc->nimages == 1);
    assert(strcmp(doc->images[0]->url, "https://example.test/pic.png") == 0);
    assert(doc->images[0]->attr_width == 10 && doc->images[0]->attr_height == 20);
    assert(doc->images[0]->border);
    assert(doc->images[0]->fallback != NULL &&
           strcmp(doc->images[0]->fallback, "[A]") == 0);
    text = document_text(doc);
    assert(strstr(text, "[bad]") != NULL);
    assert(strstr(text, "[none]") != NULL);
    DMFM_FREE(text);
    layout_init(&l);
    layout_document(doc, 0, 0, 300, &l);
    layout_free(&l);
    doc_free(doc);
}

static void test_scripts_and_malformed_limits(void)
{
    const char *html =
        "<html><head><title>Scripts</title><base href=\"/app/page.html\">"
        "<script type=\"text/crustscript\">\nlet a = 1;\n</script>"
        "</head><body>"
        "<script type=\"text/crustscript\" src=\"main.crs\">ignored()</script>"
        "<script type=\"text/crustscript\">document.write(\"ok\");</script>"
        "<script>ordinary()</script></body></html>";
    struct document *doc = html_parse_document(html, strlen(html),
                                               "https://example.test/page", "t");
    assert(doc != NULL && doc->nscripts == 3);
    assert(!doc->scripts[0].external && strstr(doc->scripts[0].source, "let a = 1") != NULL);
    assert(strchr(doc->scripts[0].source, '\r') == NULL);
    assert(doc->scripts[1].external && doc->scripts[1].source == NULL);
    assert(strcmp(doc->scripts[1].src_url, "https://example.test/app/main.crs") == 0);
    assert(!doc->scripts[2].external && strstr(doc->scripts[2].source, "document.write") != NULL);
    doc_free(doc);

    /* Deep nesting past the stack cap stays bounded and lays out. */
    const size_t deep_cap = 64 * 1024;
    char *deep = dmfm_malloc(deep_cap);
    assert(deep != NULL);
    size_t used = 0;
    for (int i = 0; i < 500; i++) {
        int n = snprintf(deep + used, deep_cap - used, "<div>");
        assert(n > 0);
        used += (size_t)n;
    }
    int n = snprintf(deep + used, deep_cap - used, "deep text");
    assert(n > 0);
    used += (size_t)n;
    for (int i = 0; i < 500; i++) {
        int m = snprintf(deep + used, deep_cap - used, "</div>");
        assert(m > 0);
        used += (size_t)m;
    }
    doc = html_parse_document(deep, used, "https://example.test/", "deep");
    assert(doc != NULL);
    assert(doc->body.nblocks <= 160);
    assert(doc_arena_allocated_bytes(doc) <= 8u * 1024u * 1024u);
    struct layout l;
    layout_init(&l);
    layout_document(doc, 0, 0, 320, &l);
    layout_free(&l);
    doc_free(doc);
    DMFM_FREE(deep);

    /* Large single text node is split into bounded chunks and loaded. */
    const size_t text_len = 100000;
    char *big = dmfm_malloc(text_len + 64);
    assert(big != NULL);
    used = (size_t)snprintf(big, text_len + 64, "<p>");
    dmfm_memset(big + used, 'x', text_len);
    used += text_len;
    big[used++] = '<';
    big[used++] = '/';
    big[used++] = 'p';
    big[used++] = '>';
    big[used] = '\0';
    doc = html_parse_document(big, used, "https://example.test/", "big");
    assert(doc != NULL);
    char *text = document_text(doc);
    size_t xs = 0;
    for (const char *p = text; *p != '\0'; p++) {
        if (*p == 'x') xs++;
    }
    assert(xs == text_len);
    DMFM_FREE(text);
    doc_free(doc);
    DMFM_FREE(big);

    /* Malformed markup, long attributes, duplicate attrs and attr caps. */
    char *weird = dmfm_malloc(120000);
    assert(weird != NULL);
    used = (size_t)snprintf(weird, 120000,
                            "<p title=\"unterminated <b>x</b>"
                            "<!-- unclosed comment");
    doc = html_parse_document(weird, used, "https://example.test/", "bad");
    assert(doc != NULL);
    doc_free(doc);
    used = (size_t)snprintf(weird, 120000, "<p ");
    for (int i = 0; i < 90; i++) {
        used += (size_t)snprintf(weird + used, 120000 - used,
                                 "a%d=\"v%d\" ", i, i);
    }
    used += (size_t)snprintf(weird + used, 120000 - used, ">text</p>");
    doc = html_parse_document(weird, used, "https://example.test/", "attrs");
    assert(doc != NULL);
    struct dom_element *el = doc_get_element_by_dom_id(doc, "none");
    assert(el == NULL);
    doc_free(doc);
    /* Build a genuinely long attribute without varargs truncation overhead. */
    used = (size_t)snprintf(weird, 120000, "<p title=\"");
    dmfm_memset(weird + used, 'a', 70000);
    used += 70000;
    used += (size_t)snprintf(weird + used, 120000 - used, "\">ok</p>");
    doc = html_parse_document(weird, used, "https://example.test/", "long");
    assert(doc != NULL);
    text = document_text(doc);
    assert(strstr(text, "ok") != NULL);
    DMFM_FREE(text);
    doc_free(doc);
    DMFM_FREE(weird);

    /* Limits: images, scripts and table rows stop at their caps cleanly. */
    size_t limit_cap = 256 * 1024;
    char *many = dmfm_malloc(limit_cap);
    assert(many != NULL);
    used = 0;
    for (int i = 0; i < 300; i++) {
        int m = snprintf(many + used, limit_cap - used, "<img src=\"i%d.png\">", i);
        assert(m > 0);
        used += (size_t)m;
    }
    for (int i = 0; i < 140; i++) {
        int m = snprintf(many + used, limit_cap - used,
                         "<script type=\"text/crustscript\">let x%d = 1;</script>", i);
        assert(m > 0);
        used += (size_t)m;
    }
    doc = html_parse_document(many, used, "https://example.test/", "limits");
    assert(doc != NULL);
    assert(doc->nimages == 256);
    assert(doc->nscripts == 128);
    doc_free(doc);
    DMFM_FREE(many);

    /* Oversized document arena returns a partial, safely clearable document. */
    size_t huge_len = 9u * 1024u * 1024u;
    char *huge = dmfm_malloc(huge_len + 16);
    assert(huge != NULL);
    huge[0] = '<';
    huge[1] = 'p';
    huge[2] = '>';
    dmfm_memset(huge + 3, 'z', huge_len);
    huge[huge_len + 3] = '\0';
    doc = html_parse_document(huge, huge_len + 3, "https://example.test/", "huge");
    assert(doc != NULL);
    assert(doc_arena_allocated_bytes(doc) <= 8u * 1024u * 1024u);
    layout_init(&l);
    layout_document(doc, 0, 0, 640, &l);
    layout_free(&l);
    doc_free(doc);
    DMFM_FREE(huge);
}


static void test_malformed_fuzz_documents(void)
{
    static const char *const chunks[] = {
        "<p>", "</p>", "<div id=\"x\">", "</div>", "<b>", "</b>",
        "<table>", "</table>", "<tr>", "<td>", "</td>", "<th>",
        "<form action=\"/x\" method=\"post\">", "</form>",
        "<input name=\"q\" value=\"v\">", "<select name=\"s\">",
        "<option value=\"1\">one", "<optgroup>", "</option>",
        "</select>", "<textarea name=\"t\">", "</textarea>",
        "<button name=\"b\">go</button>", "<script type=\"text/crustscript\">",
        "<script src=\"x.crs\">", "</script>", "<style>", "</style>",
        "<!-- comment -->", "<title>t</title>", "<base href=\"/b/page\">",
        "<img src=\"p.png\" alt=\"pic\">", "<br>", "<hr>",
        "<ul><li>", "</ul>", "<font color=\"red\" size=\"+2\">",
        "</font>", "<a href=\"next\">", "</a>", "text ",
        "&amp;", "&unknown;", "&#169;", "&#x2603;", "&", "<", ">",
        "\"", "'", "=", "/", " ", "\n",
    };
    uint32_t seed = 0x12345678u;
    char buf[1024];
    struct dmfm_stats before;
    dmfm_get_stats(&before);
    for (int iter = 0; iter < 400; iter++) {
        size_t len = 0;
        while (len < 800) {
            seed = seed * 1664525u + 1013904223u;
            const char *chunk = chunks[seed % (sizeof(chunks) / sizeof(chunks[0]))];
            size_t n = strlen(chunk);
            if (len + n >= sizeof(buf) - 1) {
                break;
            }
            dmfm_memcpy(buf + len, chunk, n);
            len += n;
            if (((seed >> 16) & 7u) == 0u) {
                buf[len++] = (char)('a' + (seed >> 24) % 26u);
            }
        }
        buf[len] = '\0';
        struct document *doc =
            html_parse_document(buf, len, "https://example.test/base/page", "fuzz");
        assert(doc != NULL);
        struct layout l;
        layout_init(&l);
        layout_document(doc, 0, 0, 320, &l);
        layout_free(&l);
        doc_free(doc);
    }
    struct dmfm_stats after;
    dmfm_get_stats(&after);
    assert(after.live_blocks == before.live_blocks);
    assert(after.live_bytes == before.live_bytes);
}

static void test_terminal_divs(void)
{
    const char *html =
        "<html><body>"
        "<div class=\"terminal\" id=\"win\">"
        "<div class=\"term-bar\"><span class=\"term-title\">void@abyss:~/badge-vault "
        "&mdash; ls -la</span><span class=\"win-controls\" aria-hidden=\"true\">"
        "<span class=\"win-btn min\">-</span><span class=\"win-btn max\">[]</span>"
        "<span class=\"win-btn close\">x</span></span></div>"
        "<div class=\"window-body badge-wall\">"
        "<img src=\"a.gif\" width=\"88\" height=\"31\">"
        "<img src=\"b.gif\" width=\"88\" height=\"31\">"
        "</div></div>"
        "<div class=\"plain\">ordinary div</div>"
        "</body></html>";
    struct document *doc = html_parse_document(html, strlen(html),
                                               "https://example.test/badges.html",
                                               "badges");
    assert(doc != NULL);
    assert(doc->body.nblocks == 2);
    struct block *win = &doc->body.blocks[0];
    assert(win->kind == BLOCK_TERMINAL);
    assert(win->terminal_title != NULL);
    assert(strcmp(win->terminal_title,
                  "void@abyss:~/badge-vault \xE2\x80\x94 ls -la") == 0);
    assert(win->children.nblocks >= 1);
    int images = 0;
    for (int i = 0; i < win->children.nblocks; i++) {
        struct block *b = &win->children.blocks[i];
        for (int r = 0; r < b->nruns; r++) {
            if (b->runs[r].image != NULL) {
                images++;
            }
        }
    }
    assert(images == 2);
    char *text = document_text(doc);
    assert(strstr(text, "ordinary div") != NULL);
    assert(strstr(text, "win-btn") == NULL);
    assert(strstr(text, "void@abyss") == NULL);
    DMFM_FREE(text);
    struct dom_element *el = doc_get_element_by_dom_id(doc, "win");
    assert(el != NULL && doc_element_block(doc, el) == win);
    assert(doc->body.blocks[1].kind == BLOCK_P);
    doc_free(doc);

    /* Multi-class terminal and missing chrome fall back to an empty title with
       content still collected in the window body. */
    const char *simple =
        "<div class=\"box terminal wide\"><p>inside</p></div>";
    doc = html_parse_document(simple, strlen(simple), "https://example.test/x", "x");
    assert(doc != NULL && doc->body.nblocks == 1);
    win = &doc->body.blocks[0];
    assert(win->kind == BLOCK_TERMINAL);
    assert(win->terminal_title == NULL);
    assert(win->children.nblocks >= 1);
    doc_free(doc);
}

int main(void)
{
    struct dmfm_stats base;
    dmfm_get_stats(&base);
    test_arena_storage_and_cleanup();
    test_entities_title_base_and_attrs();
    test_implicit_close_table_form_controls();
    test_scripts_and_malformed_limits();
    test_malformed_fuzz_documents();
    test_terminal_divs();
    struct dmfm_stats end;
    dmfm_get_stats(&end);
    assert(end.live_blocks == base.live_blocks);
    assert(end.live_bytes == base.live_bytes);
    printf("test_html_arena: ok\n");
    return 0;
}
