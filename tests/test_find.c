#include "platform/dmfm.h"
#include "canvas/canvas.h"
#include "ui/browser.h"
#include "ui/osk.h"
#include "ui/settings.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static double test_now = 1.0;

static void send_key(struct browser *b, enum navinet_key key, bool pressed, double now)
{
    struct key_event ev;
    ev.key = key;
    ev.code = 0;
    ev.pressed = pressed;
    browser_handle_key(b, &ev, now);
}

static void tap(struct browser *b, enum navinet_key key)
{
    send_key(b, key, true, test_now);
    send_key(b, key, false, test_now + 0.005);
    test_now += 0.02;
}

static struct document *make_find_doc(void)
{
    struct document *doc = doc_create("Find Test", "https://example.com/find");
    assert(doc != NULL);
    doc_add_text(doc, BLOCK_H1, STYLE_BODY, "Alpha beta alpha");

    struct block *p = doc_add_block(doc, BLOCK_P);
    block_add_run(p, "First alpha", STYLE_BODY);
    p = doc_add_block(doc, BLOCK_P);
    block_add_run(p, "second test here", STYLE_BODY);

    for (int i = 0; i < 24; i++) {
        doc_add_text(doc, BLOCK_P, STYLE_BODY,
                     "Filler paragraph for find highlight and scroll tests.");
    }
    doc_add_text(doc, BLOCK_P, STYLE_BODY, "Final alpha word");
    return doc;
}

static void osk_type_char(struct browser *b, char ch)
{
    if (ch == ' ') {
        tap(b, NK_Y);
        return;
    }
    char want[2] = { ch, '\0' };
    int target_row = -1;
    int target_col = -1;
    for (int row = 0; row < OSK_ROWS && target_row < 0; row++) {
        for (int col = 0; col < OSK_COLS; col++) {
            char text[24];
            osk_key_text(&osk_layers[0][row][col], false, text, sizeof(text));
            if (strcmp(text, want) == 0) {
                target_row = row;
                target_col = col;
                break;
            }
        }
    }
    assert(target_row >= 0 && target_col >= 0);
    while (b->osk_row != target_row) {
        tap(b, NK_DOWN);
    }
    while (b->osk_col != target_col) {
        tap(b, NK_RIGHT);
    }
    tap(b, NK_A);
}

static void osk_backspace(struct browser *b)
{
    b->osk_row = 0;
    b->osk_col = 10;
    tap(b, NK_A);
}

static void type_query(struct browser *b, const char *text)
{
    for (size_t i = 0; text[i] != '\0'; i++) {
        osk_type_char(b, text[i]);
    }
    assert(strcmp(b->edit_url, text) == 0);
}

static void count_highlight_pixels(struct browser *b, int *current, int *other)
{
    enum { W = 640, H = 480 };
    uint32_t *pixels = dmfm_calloc((size_t)W * H, sizeof(uint32_t));
    assert(pixels != NULL);
    struct canvas c;
    canvas_init(&c, pixels, W, H);
    browser_invalidate_all(b);
    browser_render(b, &c);
    *current = 0;
    *other = 0;
    for (int i = 0; i < W * H; i++) {
        if (pixels[i] == BROWSER_FIND_CURRENT_BG) {
            (*current)++;
        } else if (pixels[i] == BROWSER_FIND_MATCH_BG) {
            (*other)++;
        }
    }
    DMFM_FREE(pixels);
}

static void assert_match_visible(const struct browser *b, int index)
{
    assert(index >= 0 && index < b->nfind_matches);
    const struct find_match *m = &b->find_matches[index];
    assert(m->nspans > 0);
    int min_y = m->spans[0].rect.y;
    int max_y = min_y + m->spans[0].rect.h;
    for (int i = 1; i < m->nspans; i++) {
        if (m->spans[i].rect.y < min_y) {
            min_y = m->spans[i].rect.y;
        }
        if (m->spans[i].rect.y + m->spans[i].rect.h > max_y) {
            max_y = m->spans[i].rect.y + m->spans[i].rect.h;
        }
    }
    assert(max_y > b->scroll_y);
    assert(min_y < b->scroll_y + b->viewport_h);
}

int main(void)
{
    setenv("NAVINET_DATA_DIR", "build/host/find-data", 1);
    remove("build/host/find-data/settings.txt");

    struct document *doc = make_find_doc();
    struct browser b;
    browser_init(&b, doc, 640, 480);
    assert(b.max_scroll > 0);

    char pending[BROWSER_URL_MAX];
    assert(!browser_take_pending(&b, pending, sizeof(pending)));

    /* X opens the find editor, not the address editor. */
    tap(&b, NK_X);
    assert(b.find_active);
    assert(b.find_editing);
    assert(b.editing);
    assert(b.edit_control == NULL);
    assert(b.edit_url[0] == '\0');

    /* START is a no-op in the find editor; empty B done shows a status hint. */
    tap(&b, NK_START);
    assert(b.find_editing && b.editing);
    assert(b.status[0] == '\0');
    tap(&b, NK_B);
    assert(b.find_editing && b.editing);
    assert(b.nfind_matches == 0);
    assert(strstr(b.status, "Enter find text") != NULL);

    /* Type "alpha" through the OSK and execute the search with B done. */
    type_query(&b, "alpha");
    tap(&b, NK_B);
    assert(!b.find_editing && !b.editing);
    assert(b.find_active);
    assert(strcmp(b.find_query, "alpha") == 0);
    assert(b.nfind_matches == 4);
    assert(!b.find_truncated);
    assert(b.find_current == 0);

    for (int i = 0; i < b.nfind_matches; i++) {
        const struct find_match *m = &b.find_matches[i];
        assert(m->nspans == 1);
        const struct find_span *sp = &m->spans[0];
        assert(sp->op != NULL && sp->op->type == OP_TEXT);
        assert(sp->byte_start >= 0 && sp->byte_len == 5);
        assert(sp->byte_start + sp->byte_len <= sp->op->len);
        assert(strncasecmp(sp->op->text + sp->byte_start, "alpha", 5) == 0);
        assert(sp->rect.w > 0 && sp->rect.h > 0);
    }

    /* Current match is orange; other visible matches are amber; text is dark. */
    int current_px = 0;
    int other_px = 0;
    count_highlight_pixels(&b, &current_px, &other_px);
    assert(current_px > 0);
    assert(other_px > 0);

    /* START cycles matches and scrolls the active match into view. */
    assert_match_visible(&b, b.find_current);
    tap(&b, NK_START);
    assert(b.find_current == 1);
    assert_match_visible(&b, b.find_current);
    tap(&b, NK_START);
    assert(b.find_current == 2);
    assert_match_visible(&b, b.find_current);
    tap(&b, NK_START);
    assert(b.find_current == 3);
    assert(b.scroll_y > 0);
    assert_match_visible(&b, b.find_current);
    tap(&b, NK_START);
    assert(b.find_current == 0);
    assert_match_visible(&b, b.find_current);
    assert(b.scroll_y == 0);

    /* B closes find and clears highlights without going back in history. */
    tap(&b, NK_B);
    assert(!b.find_active && !b.find_editing && !b.editing);
    assert(b.nfind_matches == 0);
    assert(b.find_matches == NULL);
    assert(b.history_index == 0);
    assert(strstr(b.status, "No previous page") == NULL);
    assert(!browser_take_pending(&b, pending, sizeof(pending)));
    current_px = 0;
    other_px = 0;
    count_highlight_pixels(&b, &current_px, &other_px);
    assert(current_px == 0 && other_px == 0);

    /* Reopening find pre-fills the previous query; replace it with a phrase
     * that spans two text ops (across a synthetic line/block separator). */
    tap(&b, NK_X);
    assert(b.find_active && b.find_editing);
    assert(strcmp(b.edit_url, "alpha") == 0);
    for (int i = 0; i < 5; i++) {
        osk_backspace(&b);
    }
    assert(b.edit_url[0] == '\0');
    type_query(&b, "alpha second");
    tap(&b, NK_B);
    assert(b.find_active && !b.find_editing);
    assert(strcmp(b.find_query, "alpha second") == 0);
    assert(b.nfind_matches == 1);
    assert(b.find_matches[0].nspans == 2);
    assert(b.find_matches[0].spans[0].op != b.find_matches[0].spans[1].op);
    assert(strncmp(b.find_matches[0].spans[0].op->text +
                       b.find_matches[0].spans[0].byte_start,
                   "alpha", 5) == 0);
    assert(strncmp(b.find_matches[0].spans[1].op->text +
                       b.find_matches[0].spans[1].byte_start,
                   "second", 6) == 0);
    tap(&b, NK_B);
    assert(!b.find_active && b.nfind_matches == 0);

    /* Y still opens the address editor and clears find state; X cancels. */
    tap(&b, NK_Y);
    assert(b.editing && !b.find_editing && !b.find_active);
    assert(b.edit_url[0] == '\0');
    assert(b.find_query[0] == '\0');
    tap(&b, NK_X);
    assert(!b.editing && !b.find_active);

    /* No-match search stays in the find view; START is a no-op; B closes. */
    tap(&b, NK_X);
    assert(b.find_active && b.find_editing);
    assert(b.edit_url[0] == '\0');
    type_query(&b, "zzz");
    tap(&b, NK_B);
    assert(b.find_active && !b.find_editing && !b.editing);
    assert(strcmp(b.find_query, "zzz") == 0);
    assert(b.nfind_matches == 0);
    assert(b.find_current == 0);
    tap(&b, NK_START);
    assert(b.find_current == 0);
    assert(b.find_active);
    tap(&b, NK_B);
    assert(!b.find_active && b.nfind_matches == 0);

    /* SELECT+X still toggles images and never opens find. */
    assert(b.images_enabled);
    send_key(&b, NK_SELECT, true, test_now);
    tap(&b, NK_X);
    send_key(&b, NK_SELECT, false, test_now);
    test_now += 0.02;
    assert(!b.images_enabled);
    assert(!b.find_active && !b.find_editing);
    assert(browser_take_pending(&b, pending, sizeof(pending)));
    assert(strcmp(pending, "https://example.com/find") == 0);

    /* Loading a new document clears any active find state. */
    tap(&b, NK_X);
    assert(b.find_editing);
    assert(strcmp(b.edit_url, "zzz") == 0);
    for (int i = 0; i < 3; i++) {
        osk_backspace(&b);
    }
    type_query(&b, "alpha");
    tap(&b, NK_B);
    assert(b.find_active && b.nfind_matches > 0);
    browser_load_document(&b, make_find_doc());
    assert(!b.find_active && !b.find_editing);
    assert(b.nfind_matches == 0);
    assert(b.find_matches == NULL);
    assert(b.find_query[0] == '\0');

    browser_free(&b);
    printf("test_find: ok\n");
    return 0;
}
