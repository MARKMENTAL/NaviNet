#include "doc/document.h"
#include "layout/layout.h"
#include "ui/theme.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int count_text_ops(const struct layout *l)
{
    int n = 0;
    for (int i = 0; i < l->nops; i++) {
        if (l->ops[i].type == OP_TEXT && l->ops[i].len > 0) {
            n++;
        }
    }
    return n;
}

static int has_op(const struct layout *l, enum op_type type, uint32_t color)
{
    for (int i = 0; i < l->nops; i++) {
        if (l->ops[i].type == type && l->ops[i].color == color) {
            return 1;
        }
    }
    return 0;
}

int main(void)
{
    /* Wrapping: repeated words must produce multiple baselines. */
    struct document *doc = doc_create("test", "navinet://test");
    assert(doc != NULL);
    struct block *b = doc_add_block(doc, BLOCK_P);
    block_add_run(b,
                  "the quick brown fox jumps over the lazy dog and keeps running far away ",
                  STYLE_BODY);
    block_add_run(b, "link text", STYLE_LINK);

    struct layout l;
    layout_init(&l);
    layout_document(doc, 10, 0, 150, &l);
    assert(l.nops > 4);
    assert(l.height > 50);
    assert(has_op(&l, OP_HLINE, THEME_LINK));

    int baselines = 0;
    int last_y = -1;
    for (int i = 0; i < l.nops; i++) {
        if (l.ops[i].type == OP_TEXT && l.ops[i].len > 0 && l.ops[i].y != last_y) {
            baselines++;
            last_y = l.ops[i].y;
        }
    }
    assert(baselines >= 3);
    layout_free(&l);
    doc_free(doc);

    /* Over-long words hard-break at glyph boundaries. */
    doc = doc_create("test", "navinet://test");
    doc_add_text(doc, BLOCK_P, STYLE_BODY, "abcdefghijklmnopqrstuvwxyz0123456789");
    layout_init(&l);
    layout_document(doc, 0, 0, 72, &l);
    int text_ops = count_text_ops(&l);
    assert(text_ops >= 5);
    for (int i = 0; i < l.nops; i++) {
        if (l.ops[i].type == OP_TEXT) {
            assert(l.ops[i].w <= 72);
        }
    }
    layout_free(&l);
    doc_free(doc);

    /* Center alignment pushes a short line toward the middle. */
    doc = doc_create("test", "navinet://test");
    doc_add_text(doc, BLOCK_CENTER, STYLE_BODY, "abc");
    layout_init(&l);
    layout_document(doc, 10, 0, 300, &l);
    int found = 0;
    for (int i = 0; i < l.nops; i++) {
        if (l.ops[i].type == OP_TEXT) {
            assert(l.ops[i].x > 100);
            found = 1;
        }
    }
    assert(found);
    layout_free(&l);
    doc_free(doc);

    /* Pre blocks keep each source line and draw a background panel. */
    doc = doc_create("test", "navinet://test");
    doc_add_text(doc, BLOCK_PRE, STYLE_CODE, "one\ntwo\nthree");
    layout_init(&l);
    layout_document(doc, 0, 0, 300, &l);
    assert(count_text_ops(&l) == 3);
    assert(has_op(&l, OP_RECT, THEME_PRE_BG));
    layout_free(&l);
    doc_free(doc);

    /* Mixed font sizes on one line share the baseline and keep the taller line box. */
    doc = doc_create("test", "navinet://test");
    b = doc_add_block(doc, BLOCK_P);
    block_add_run(b, "big ", STYLE_BODY);
    block_add_run(b, "small", STYLE_SMALL);
    layout_init(&l);
    layout_document(doc, 0, 0, 300, &l);
    int first_y = -1;
    for (int i = 0; i < l.nops; i++) {
        if (l.ops[i].type == OP_TEXT) {
            if (first_y < 0) {
                first_y = l.ops[i].y;
            } else {
                assert(l.ops[i].y == first_y);
            }
        }
    }
    layout_free(&l);
    doc_free(doc);

    /* Terminal blocks render an OP_WINDOW around padded child content. */
    doc = doc_create("terminal", "navinet://test");
    struct block *win = doc_add_block(doc, BLOCK_TERMINAL);
    win->terminal_title = "void@abyss:~/badge-vault";
    struct block *inside = block_list_add(&win->children, BLOCK_P);
    block_add_run(inside, "inside the window", STYLE_BODY);
    layout_init(&l);
    layout_document(doc, 10, 0, 300, &l);
    int saw_window = 0;
    for (int i = 0; i < l.nops; i++) {
        if (l.ops[i].type == OP_WINDOW) {
            saw_window++;
            assert(strcmp(l.ops[i].text, "void@abyss:~/badge-vault") == 0);
            assert(l.ops[i].x == 10 && l.ops[i].w == 300);
            assert(l.ops[i].y >= 0);
            int title_h = layout_window_title_height(l.ops[i].font);
            int fill_h = layout_window_title_fill_height(l.ops[i].font);
            int btn = layout_window_button_size(l.ops[i].font);
            assert(fill_h > 0);
            assert(btn >= 6 && btn <= fill_h);
            int well = layout_window_button_well(btn);
            int max_inner = layout_window_maximize_inner_size(btn);
            int min_inner = layout_window_minimize_inner_size(btn);
            assert(well > 0);
            assert(max_inner >= min_inner);
            assert(max_inner <= well && min_inner <= well);
            assert(max_inner >= 1 && min_inner >= 1);
            int btn_y = layout_window_button_y(l.ops[i].font,
                                               l.ops[i].y + LAYOUT_WINDOW_BORDER);
            assert(btn_y >= l.ops[i].y + LAYOUT_WINDOW_BORDER +
                                LAYOUT_WINDOW_TITLE_BEVEL);
            assert(btn_y + btn <= l.ops[i].y + LAYOUT_WINDOW_BORDER + title_h -
                                         LAYOUT_WINDOW_TITLE_CREASE);
            assert(l.ops[i].h >= 2 * LAYOUT_WINDOW_BORDER + title_h +
                                       2 * LAYOUT_WINDOW_BODY_PAD);
            int child_found = 0;
            for (int j = 0; j < l.nops; j++) {
                if (l.ops[j].type == OP_TEXT && l.ops[j].len > 0) {
                    assert(l.ops[j].x >= l.ops[i].x + LAYOUT_WINDOW_BORDER +
                                              LAYOUT_WINDOW_BODY_PAD);
                    assert(l.ops[j].y > l.ops[i].y + LAYOUT_WINDOW_BORDER);
                    child_found++;
                }
            }
            assert(child_found > 0);
        }
    }
    assert(saw_window == 1);
    layout_free(&l);
    doc_free(doc);

    printf("test_layout: ok\n");
    return 0;
}
