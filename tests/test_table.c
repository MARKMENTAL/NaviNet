#include "platform/dmfm.h"
#include "doc/document.h"
#include "html/html_parse.h"
#include "layout/layout.h"

#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const struct draw_op *find_text(const struct layout *l, const char *text)
{
    size_t len = strlen(text);
    for (int i = 0; i < l->nops; i++) {
        const struct draw_op *op = &l->ops[i];
        if (op->type == OP_TEXT && op->len == (int)len &&
            memcmp(op->text, text, len) == 0) {
            return op;
        }
    }
    return NULL;
}

static const struct draw_op *find_rect_rgb(const struct layout *l, uint32_t rgb)
{
    for (int i = 0; i < l->nops; i++) {
        const struct draw_op *op = &l->ops[i];
        if (op->type == OP_RECT && op->color == rgb) {
            return op;
        }
    }
    return NULL;
}

static void test_table_structure(void)
{
    const char *html =
        "<table border=\"2\" cellpadding=\"3\" cellspacing=\"4\" width=\"100%\" "
        "align=\"center\" bgcolor=\"#eeeeee\">"
        "<caption>Caption Text</caption>"
        "<tr><th colspan=\"2\" align=\"left\">Header</th></tr>"
        "<tr><td rowspan=\"2\" width=\"80\" bgcolor=\"red\">A</td>"
        "<td valign=\"bottom\">B</td></tr>"
        "<tr><td>C</td></tr>"
        "</table>";
    struct document *doc = html_parse_document(html, strlen(html),
                                               "https://example.com/", "t");
    assert(doc != NULL);
    assert(doc->body.nblocks == 1);
    const struct block *block = &doc->body.blocks[0];
    assert(block->kind == BLOCK_TABLE);
    const struct table *t = block->table;
    assert(t != NULL);
    assert(t->border == 2);
    assert(t->cellpadding == 3);
    assert(t->cellspacing == 4);
    assert(t->width == 0 && t->width_pct == 100);
    assert(t->align == HALIGN_CENTER);
    assert(t->bg_color == (DOC_COLOR_SET | 0x00eeeeeeu));
    assert(t->caption.nblocks > 0);
    assert(t->nrows == 3);

    const struct table_row *r0 = &t->rows[0];
    assert(r0->ncells == 1);
    assert(r0->cells[0].colspan == 2);
    assert(r0->cells[0].align == HALIGN_LEFT);
    assert(t->rows[1].ncells == 2);
    assert(t->rows[1].cells[0].rowspan == 2);
    assert(t->rows[1].cells[0].width == 80);
    assert(t->rows[1].cells[0].bg_color == (DOC_COLOR_SET | 0x00ff0000u));
    assert(t->rows[1].cells[1].valign == VALIGN_BOTTOM);
    assert(t->rows[1].cells[0].blocks.nblocks > 0);
    assert(t->rows[2].ncells == 1);
    doc_free(doc);
}

static void test_table_grid_layout(void)
{
    const char *html =
        "<table cellpadding=\"2\" cellspacing=\"3\" width=\"200\">"
        "<tr><td bgcolor=\"#ff0000\">A</td><td bgcolor=\"#00ff00\">B</td></tr>"
        "<tr><td bgcolor=\"#0000ff\" colspan=\"2\">C</td></tr>"
        "</table>";
    struct document *doc = html_parse_document(html, strlen(html),
                                               "https://example.com/", "t");
    struct layout l;
    layout_init(&l);
    layout_document(doc, 0, 0, 300, &l);

    const struct draw_op *a = find_text(&l, "A");
    const struct draw_op *b = find_text(&l, "B");
    const struct draw_op *c = find_text(&l, "C");
    assert(a != NULL && b != NULL && c != NULL);
    assert(a->x < b->x);
    assert(c->y > a->y);
    assert(c->x == a->x);

    const struct draw_op *red = find_rect_rgb(&l, 0x00ff0000u);
    const struct draw_op *green = find_rect_rgb(&l, 0x0000ff00u);
    const struct draw_op *blue = find_rect_rgb(&l, 0x000000ffu);
    assert(red != NULL && green != NULL && blue != NULL);
    assert(red->x < green->x);
    assert(red->y == green->y);
    assert(blue->x == red->x);
    assert(blue->y > red->y);
    assert(blue->w > red->w);
    assert(l.height > 0);
    layout_free(&l);
    doc_free(doc);
}

static void test_rowspan_and_caption(void)
{
    const char *html =
        "<table cellpadding=\"1\" cellspacing=\"2\" border=\"1\">"
        "<caption>Cap</caption>"
        "<tr><td rowspan=\"2\" bgcolor=\"#ff0000\">Tall</td>"
        "<td bgcolor=\"#00ff00\">B</td></tr>"
        "<tr><td bgcolor=\"#0000ff\">C</td></tr>"
        "</table>";
    struct document *doc = html_parse_document(html, strlen(html),
                                               "https://example.com/", "t");
    struct layout l;
    layout_init(&l);
    layout_document(doc, 0, 0, 300, &l);

    const struct draw_op *cap = find_text(&l, "Cap");
    const struct draw_op *tall = find_text(&l, "Tall");
    const struct draw_op *b = find_text(&l, "B");
    const struct draw_op *c = find_text(&l, "C");
    assert(cap != NULL && tall != NULL && b != NULL && c != NULL);
    assert(cap->y < tall->y);

    const struct draw_op *red = find_rect_rgb(&l, 0x00ff0000u);
    const struct draw_op *green = find_rect_rgb(&l, 0x0000ff00u);
    const struct draw_op *blue = find_rect_rgb(&l, 0x000000ffu);
    assert(red != NULL && green != NULL && blue != NULL);
    assert(red->h > green->h);
    assert(blue->y > green->y);
    assert(blue->x > red->x);
    assert(blue->x >= red->x + red->w);
    layout_free(&l);
    doc_free(doc);
}

static void test_table_width_align(void)
{
    const char *html =
        "<table width=\"1000\" bgcolor=\"#eeeeee\"><tr><td>Text</td></tr></table>";
    struct document *doc = html_parse_document(html, strlen(html),
                                               "https://example.com/", "t");
    struct layout l;
    layout_init(&l);
    layout_document(doc, 0, 0, 300, &l);
    const struct draw_op *bg = find_rect_rgb(&l, 0x00eeeeeeu);
    assert(bg != NULL);
    assert(bg->w <= 300);
    assert(bg->x >= 0 && bg->x + bg->w <= 300);
    layout_free(&l);
    doc_free(doc);

    const char *centered =
        "<table width=\"100\" align=\"center\" bgcolor=\"#eeeeee\"><tr><td>X</td></tr></table>";
    doc = html_parse_document(centered, strlen(centered), "https://example.com/", "t");
    layout_init(&l);
    layout_document(doc, 0, 0, 300, &l);
    bg = find_rect_rgb(&l, 0x00eeeeeeu);
    assert(bg != NULL);
    assert(bg->x == 100);
    assert(bg->w == 100);
    layout_free(&l);
    doc_free(doc);
}

static void test_nested_table(void)
{
    const char *html =
        "<table cellpadding=\"1\"><tr><td>Outer"
        "<table border=\"1\"><tr><td>Inner</td></tr></table>"
        "</td></tr></table>";
    struct document *doc = html_parse_document(html, strlen(html),
                                               "https://example.com/", "t");
    struct layout l;
    layout_init(&l);
    layout_document(doc, 0, 0, 300, &l);
    const struct draw_op *outer = find_text(&l, "Outer");
    const struct draw_op *inner = find_text(&l, "Inner");
    assert(outer != NULL && inner != NULL);
    assert(inner->y > outer->y);
    layout_free(&l);
    doc_free(doc);
}

static void append_html(char *buf, size_t cap, size_t *used, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf + *used, cap - *used, fmt, ap);
    va_end(ap);
    assert(n > 0);
    assert(*used + (size_t)n < cap);
    *used += (size_t)n;
}

static void test_large_nested_table(void)
{
    size_t cap = 256 * 1024;
    char *html = dmfm_malloc(cap);
    assert(html != NULL);
    size_t used = 0;
    append_html(html, cap, &used,
                "<table border=\"1\" cellpadding=\"1\" cellspacing=\"0\" width=\"100%%\">"
                "<caption>Large table</caption>");
    for (int r = 0; r < 160; r++) {
        append_html(html, cap, &used, "<tr>");
        if (r % 8 == 0) {
            append_html(html, cap, &used, "<td rowspan=\"2\">span %d</td>", r);
        }
        append_html(html, cap, &used,
                    "<td>row %d</td><td colspan=\"2\">wide cell %d</td>"
                    "<td><table border=\"1\"><tr><td>nested %d a</td>"
                    "<td>nested %d b</td></tr></table></td><td>end%d</td></tr>",
                    r, r, r, r, r);
    }
    append_html(html, cap, &used, "</table>");

    struct document *doc = html_parse_document(html, used, "https://example.com/", "big");
    assert(doc != NULL);
    assert(doc->body.nblocks == 1);
    assert(doc->body.blocks[0].kind == BLOCK_TABLE);
    assert(doc->body.blocks[0].table->nrows == 160);

    struct layout l;
    layout_init(&l);
    layout_document(doc, 0, 0, 600, &l);
    assert(l.height > 1000);
    assert(l.nops > 1000);
    const struct draw_op *last = find_text(&l, "end159");
    assert(last != NULL);
    layout_free(&l);
    doc_free(doc);
    DMFM_FREE(html);
}

int main(void)
{
    test_table_structure();
    test_table_grid_layout();
    test_rowspan_and_caption();
    test_table_width_align();
    test_nested_table();
    test_large_nested_table();
    printf("test_table: ok\n");
    return 0;
}
