#include "platform/dmfm.h"
#include "image/image.h"
#include "net/loader.h"
#include "ui/browser.h"
#include "ui/osk.h"
#include "ui/settings.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void send_key(struct browser *b, enum navinet_key key, bool pressed, double now)
{
    struct key_event ev;
    ev.key = key;
    ev.code = 0;
    ev.pressed = pressed;
    browser_handle_key(b, &ev, now);
}

static struct document *test_page_document(void)
{
    struct document *doc = doc_create("NaviNet Test", "navinet://start");
    if (doc == NULL) {
        return NULL;
    }
    struct block *link = doc_add_block(doc, BLOCK_P);
    block_add_run(link, "Go to ", STYLE_BODY);
    block_add_styled_run(link, "example", STYLE_LINK, 0, true,
                         "https://example.com/link");
    block_add_run(link, " or keep scrolling.", STYLE_BODY);
    for (int i = 0; i < 40; i++) {
        doc_add_text(doc, BLOCK_P, STYLE_BODY,
                     "Filler paragraph for scrolling and history tests.");
    }
    return doc;
}

static void test_manual_download_combo(void)
{
    /* Plain Y still opens the address editor. */
    struct document *doc = doc_create("Page", "http://example.com/page.html");
    assert(doc != NULL);
    struct browser b;
    browser_init(&b, doc, 640, 480);
    send_key(&b, NK_Y, true, 1.0);
    send_key(&b, NK_Y, false, 1.01);
    assert(b.editing);
    browser_free(&b);

    /* SELECT + Y queues a manual download of the current page. */
    doc = doc_create("Page", "http://example.com/page.html");
    assert(doc != NULL);
    browser_init(&b, doc, 640, 480);
    send_key(&b, NK_SELECT, true, 2.0);
    send_key(&b, NK_Y, true, 2.01);
    send_key(&b, NK_Y, false, 2.02);
    send_key(&b, NK_SELECT, false, 2.03);
    assert(!b.editing);
    struct browser_request req;
    assert(browser_take_request(&b, &req));
    assert(req.method == BROWSER_METHOD_GET);
    assert(req.manual_download);
    assert(strcmp(req.url, "http://example.com/page.html") == 0);
    assert(strstr(b.status, "Downloading") != NULL);
    assert(!browser_take_request(&b, &req));
    browser_free(&b);

    /* SELECT + Y over an inline image targets the image URL. */
    doc = doc_create("Gallery", "http://example.com/gallery.html");
    assert(doc != NULL);
    struct image *img = doc_add_image(doc);
    assert(img != NULL);
    img->src_width = 20;
    img->src_height = 10;
    img->pixels = dmfm_calloc(20 * 10, sizeof(uint32_t));
    assert(img->pixels != NULL);
    img->loaded = true;
    image_set_url(img, "http://example.com/pic.png");
    struct block *block = doc_add_block(doc, BLOCK_P);
    assert(block != NULL);
    block_add_image_run(block, img, NULL);
    browser_init(&b, doc, 640, 480);
    int idx = -1;
    for (int i = 0; i < b.layout.nops; i++) {
        if (b.layout.ops[i].type == OP_IMAGE) {
            idx = i;
            break;
        }
    }
    assert(idx >= 0);
    const struct draw_op *op = &b.layout.ops[idx];
    b.pointer_x = op->x + op->w / 2 - b.viewport_x;
    b.pointer_y = op->y + op->h / 2 - b.scroll_y;
    browser_tick(&b, 3.0);
    send_key(&b, NK_SELECT, true, 3.1);
    send_key(&b, NK_Y, true, 3.11);
    send_key(&b, NK_Y, false, 3.12);
    send_key(&b, NK_SELECT, false, 3.13);
    assert(!b.editing);
    assert(browser_take_request(&b, &req));
    assert(req.manual_download);
    assert(strcmp(req.url, "http://example.com/pic.png") == 0);
    browser_free(&b);

    /* Internal pages cannot be downloaded. */
    doc = doc_create("Home", "navinet://start");
    assert(doc != NULL);
    browser_init(&b, doc, 640, 480);
    send_key(&b, NK_SELECT, true, 4.0);
    send_key(&b, NK_Y, true, 4.01);
    send_key(&b, NK_Y, false, 4.02);
    send_key(&b, NK_SELECT, false, 4.03);
    assert(!browser_take_request(&b, &req));
    assert(strstr(b.status, "Cannot download") != NULL);
    browser_free(&b);
}

int main(void)
{
    setenv("NAVINET_DATA_DIR", "build/host/browser-data", 1);
    remove("build/host/browser-data/settings.txt");

    struct document *doc = test_page_document();
    assert(doc != NULL);

    struct browser b;
    browser_init(&b, doc, 640, 480);
    assert(b.images_enabled);
    assert(b.viewport_h > 300);
    assert(b.max_scroll > 0);
    assert(b.pointer_x > 0 && b.pointer_y > 0);

    /* Pointer moves while a direction is held and accelerates. */
    int x0 = b.pointer_x;
    send_key(&b, NK_RIGHT, true, 1.0);
    browser_tick(&b, 1.0);
    browser_tick(&b, 1.033);
    assert(b.pointer_x > x0);
    send_key(&b, NK_RIGHT, false, 1.04);
    int x1 = b.pointer_x;
    browser_tick(&b, 1.07);
    assert(b.pointer_x == x1);

    /* SELECT + R1 pages down; R1 alone scrolls. */
    send_key(&b, NK_SELECT, true, 2.0);
    send_key(&b, NK_R1, true, 2.0);
    int s1 = b.scroll_y;
    assert(s1 > 0);
    send_key(&b, NK_R1, false, 2.01);
    send_key(&b, NK_SELECT, false, 2.02);

    send_key(&b, NK_R1, true, 3.0);
    browser_tick(&b, 3.0);
    browser_tick(&b, 3.033);
    assert(b.scroll_y > s1);
    send_key(&b, NK_R1, false, 3.04);

    /* Scrolling clamps to the document end and back to the top. */
    browser_set_scroll(&b, 1000000);
    assert(b.scroll_y == b.max_scroll);
    browser_set_scroll(&b, -100);
    assert(b.scroll_y == 0);

    /* Millions of pixels of input does not produce stray positions. */
    browser_set_scroll(&b, 50);
    assert(b.scroll_y == 50);

    /* Reload and Home queue navigations that main consumes. */
    char pending[BROWSER_URL_MAX];
    assert(!browser_take_pending(&b, pending, sizeof(pending)));
    send_key(&b, NK_START, true, 3.5);
    send_key(&b, NK_START, false, 3.51);
    assert(browser_take_pending(&b, pending, sizeof(pending)));
    assert(strcmp(pending, "navinet://start") == 0);
    send_key(&b, NK_MENU, true, 3.6);
    send_key(&b, NK_MENU, false, 3.61);
    assert(browser_take_pending(&b, pending, sizeof(pending)));
    assert(strcmp(pending, "navinet://start") == 0);

    /* OSK editor: US layout, type "a.com", shift, backspace, cursor, layer, GO. */
    assert(strcmp(osk_layers[0][0][0].label, "1") == 0);
    assert(strcmp(osk_layers[0][0][9].label, "0") == 0);
    assert(strcmp(osk_layers[0][0][10].label, "DEL") == 0);
    assert(osk_layers[0][0][10].backspace);
    assert(osk_row_cols(0) == 11 && osk_row_cols(1) == 10);
    assert(strcmp(osk_layers[0][1][0].label, "q") == 0);
    assert(strcmp(osk_layers[0][1][9].label, "p") == 0);
    assert(strcmp(osk_layers[0][2][0].label, "a") == 0);
    assert(strcmp(osk_layers[0][2][9].label, ";") == 0);
    assert(strcmp(osk_layers[0][3][0].label, "z") == 0);
    assert(strcmp(osk_layers[0][3][9].label, "/") == 0);
    char keybuf[16];
    osk_key_label(&osk_layers[0][0][10], false, keybuf, sizeof(keybuf));
    assert(strcmp(keybuf, "DEL") == 0);
    osk_key_text(&osk_layers[0][0][10], false, keybuf, sizeof(keybuf));
    assert(keybuf[0] == '\0');
    osk_key_text(&osk_layers[0][0][0], false, keybuf, sizeof(keybuf));
    assert(strcmp(keybuf, "1") == 0);
    osk_key_text(&osk_layers[0][0][0], true, keybuf, sizeof(keybuf));
    assert(strcmp(keybuf, "!") == 0);
    osk_key_label(&osk_layers[0][0][8], true, keybuf, sizeof(keybuf));
    assert(strcmp(keybuf, "(") == 0);
    osk_key_text(&osk_layers[0][2][9], true, keybuf, sizeof(keybuf));
    assert(strcmp(keybuf, ":") == 0);
    osk_key_text(&osk_layers[0][3][7], true, keybuf, sizeof(keybuf));
    assert(strcmp(keybuf, "<") == 0);
    osk_key_text(&osk_layers[0][3][8], true, keybuf, sizeof(keybuf));
    assert(strcmp(keybuf, ">") == 0);
    osk_key_text(&osk_layers[0][3][9], true, keybuf, sizeof(keybuf));
    assert(strcmp(keybuf, "?") == 0);

    send_key(&b, NK_Y, true, 3.7);
    send_key(&b, NK_Y, false, 3.71);
    assert(b.editing);
    assert(b.edit_url[0] == '\0');

    /* Initial selection is row 0 col 0 ("1"); type it, then use the DEL key
     * to the right of 0 (wrap left from col 0). */
    send_key(&b, NK_A, true, 3.712);
    send_key(&b, NK_A, false, 3.713);
    assert(strcmp(b.edit_url, "1") == 0);
    send_key(&b, NK_LEFT, true, 3.714);
    send_key(&b, NK_LEFT, false, 3.715);
    assert(b.osk_row == 0 && b.osk_col == 10);
    send_key(&b, NK_A, true, 3.716);
    send_key(&b, NK_A, false, 3.717);
    assert(b.edit_url[0] == '\0');
    send_key(&b, NK_RIGHT, true, 3.718);
    send_key(&b, NK_RIGHT, false, 3.719);
    assert(b.osk_col == 0);

    /* Move down to row 2 col 0 ("a") and type. */
    for (int i = 0; i < 2; i++) {
        send_key(&b, NK_DOWN, true, 3.72 + i * 0.01);
        send_key(&b, NK_DOWN, false, 3.722 + i * 0.01);
    }
    send_key(&b, NK_A, true, 3.72);
    send_key(&b, NK_A, false, 3.73);
    assert(strcmp(b.edit_url, "a") == 0);

    /* Row 2 col 0 -> row 4 col 0 (SHIFT) -> col 1 (.com). */
    for (int i = 0; i < 2; i++) {
        send_key(&b, NK_DOWN, true, 3.74 + i * 0.01);
        send_key(&b, NK_DOWN, false, 3.745 + i * 0.01);
    }
    send_key(&b, NK_RIGHT, true, 3.8);
    send_key(&b, NK_RIGHT, false, 3.805);
    send_key(&b, NK_A, true, 3.81);
    send_key(&b, NK_A, false, 3.815);
    assert(strcmp(b.edit_url, "a.com") == 0);

    /* One-shot shift, then row 4 col 1 -> row 2 col 1 -> col 0 ("a"). */
    send_key(&b, NK_SELECT, true, 3.82);
    send_key(&b, NK_SELECT, false, 3.825);
    assert(b.osk_shift);
    for (int i = 0; i < 2; i++) {
        send_key(&b, NK_UP, true, 3.83 + i * 0.01);
        send_key(&b, NK_UP, false, 3.835 + i * 0.01);
    }
    send_key(&b, NK_LEFT, true, 3.88);
    send_key(&b, NK_LEFT, false, 3.885);
    send_key(&b, NK_A, true, 3.89);
    send_key(&b, NK_A, false, 3.895);
    assert(strcmp(b.edit_url, "a.comA") == 0);
    assert(!b.osk_shift);

    for (int i = 0; i < 2; i++) {
        send_key(&b, NK_UP, true, 3.90 + i * 0.01);
        send_key(&b, NK_UP, false, 3.902 + i * 0.01);
    }
    send_key(&b, NK_LEFT, true, 3.905);
    send_key(&b, NK_LEFT, false, 3.906);
    assert(b.osk_row == 0 && b.osk_col == 10);
    send_key(&b, NK_A, true, 3.907);
    send_key(&b, NK_A, false, 3.908);
    assert(strcmp(b.edit_url, "a.com") == 0);

    send_key(&b, NK_L1, true, 3.91);
    send_key(&b, NK_L1, false, 3.915);
    assert(b.edit_cursor == 4);
    send_key(&b, NK_R1, true, 3.92);
    send_key(&b, NK_R1, false, 3.925);
    assert(b.edit_cursor == 5);
    send_key(&b, NK_L2, true, 3.93);
    send_key(&b, NK_L2, false, 3.935);
    assert(b.osk_layer == 1);
    send_key(&b, NK_L2, true, 3.94);
    send_key(&b, NK_L2, false, 3.945);
    assert(b.osk_layer == 0);

    /* START is a no-op in the address editor; B confirms/goes. */
    send_key(&b, NK_START, true, 3.95);
    send_key(&b, NK_START, false, 3.955);
    assert(b.editing);
    assert(!browser_take_pending(&b, pending, sizeof(pending)));
    send_key(&b, NK_B, true, 3.96);
    send_key(&b, NK_B, false, 3.965);
    assert(!b.editing);
    assert(browser_take_pending(&b, pending, sizeof(pending)));
    assert(strcmp(pending, "a.com") == 0);

    /* X cancels the editor. */
    send_key(&b, NK_Y, true, 3.97);
    send_key(&b, NK_Y, false, 3.975);
    assert(b.editing);
    send_key(&b, NK_X, true, 3.98);
    send_key(&b, NK_X, false, 3.985);
    assert(!b.editing);

    /* Hover and click a link on the demo page. */
    int link_op = -1;
    for (int i = 0; i < b.layout.nops; i++) {
        const struct draw_op *op = &b.layout.ops[i];
        if (op->type == OP_TEXT && op->href != NULL) {
            link_op = i;
            break;
        }
    }
    assert(link_op >= 0);
    const struct draw_op *link = &b.layout.ops[link_op];
    char link_url[BROWSER_URL_MAX];
    snprintf(link_url, sizeof(link_url), "%s", link->href);
    browser_set_scroll(&b, link->y - b.viewport_h / 2);
    b.pointer_x = link->x + link->w / 2;
    b.pointer_y = link->y - link->font->ascent + 2 - b.scroll_y;
    browser_tick(&b, 5.0);
    assert(b.hover_href != NULL && strcmp(b.hover_href, link_url) == 0);

    send_key(&b, NK_A, true, 5.1);
    send_key(&b, NK_A, false, 5.11);
    assert(browser_take_pending(&b, pending, sizeof(pending)));
    assert(strcmp(pending, link_url) == 0);
    browser_commit_document(&b, message_document(link_url, "Example", "linked page"));
    assert(b.history_count == 2 && b.history_index == 1);
    assert(strcmp(b.history[1], link_url) == 0);

    /* Back and forward navigate through history. */
    send_key(&b, NK_B, true, 5.2);
    send_key(&b, NK_B, false, 5.21);
    assert(browser_take_pending(&b, pending, sizeof(pending)));
    assert(strcmp(pending, "navinet://start") == 0);
    browser_commit_document(&b, test_page_document());
    assert(b.history_count == 2 && b.history_index == 0);

    send_key(&b, NK_SELECT, true, 5.3);
    send_key(&b, NK_B, true, 5.31);
    send_key(&b, NK_B, false, 5.32);
    send_key(&b, NK_SELECT, false, 5.33);
    assert(browser_take_pending(&b, pending, sizeof(pending)));
    assert(strcmp(pending, link_url) == 0);
    browser_commit_document(&b, message_document(link_url, "Example", "forward"));
    assert(b.history_count == 2 && b.history_index == 1);

    /* Reload replaces the current history entry. */
    send_key(&b, NK_START, true, 5.4);
    send_key(&b, NK_START, false, 5.41);
    assert(browser_take_pending(&b, pending, sizeof(pending)));
    assert(strcmp(pending, link_url) == 0);
    browser_commit_document(&b, message_document(link_url, "Example", "reload"));
    assert(b.history_count == 2 && b.history_index == 1);

    /* Going back and then navigating normally drops the forward entry. */
    send_key(&b, NK_B, true, 5.5);
    send_key(&b, NK_B, false, 5.51);
    assert(browser_take_pending(&b, pending, sizeof(pending)));
    browser_commit_document(&b, test_page_document());
    assert(b.history_index == 0);
    b.nav_mode = NAV_NORMAL;
    browser_commit_document(&b,
                            message_document("https://other.example/", "Other", "x"));
    assert(b.history_count == 2 && b.history_index == 1);
    assert(strcmp(b.history[1], "https://other.example/") == 0);

    /* SELECT + X toggles images, persists the setting and reloads. */
    assert(b.images_enabled);
    send_key(&b, NK_SELECT, true, 5.6);
    send_key(&b, NK_X, true, 5.61);
    send_key(&b, NK_X, false, 5.62);
    send_key(&b, NK_SELECT, false, 5.63);
    assert(!b.images_enabled);
    assert(!settings_images_enabled());
    assert(browser_take_pending(&b, pending, sizeof(pending)));
    assert(strcmp(pending, "https://other.example/") == 0);

    send_key(&b, NK_SELECT, true, 5.7);
    send_key(&b, NK_X, true, 5.71);
    send_key(&b, NK_X, false, 5.72);
    send_key(&b, NK_SELECT, false, 5.73);
    assert(b.images_enabled);
    assert(settings_images_enabled());
    assert(browser_take_pending(&b, pending, sizeof(pending)));
    assert(strcmp(pending, "https://other.example/") == 0);

    /* QSI1: double-tap L1 jumps to top, double-tap R1 jumps to bottom. */
    browser_commit_document(&b, test_page_document());
    assert(b.max_scroll > 0);
    int max_scroll = b.max_scroll;
    browser_set_scroll(&b, max_scroll / 2);

    send_key(&b, NK_L1, true, 10.0);
    send_key(&b, NK_L1, false, 10.03);
    send_key(&b, NK_L1, true, 10.10);
    send_key(&b, NK_L1, false, 10.13);
    assert(b.scroll_y == 0);
    assert(strstr(b.status, "Top") != NULL);
    assert(!b.held_l1);

    browser_set_scroll(&b, 200);
    send_key(&b, NK_R1, true, 10.2);
    send_key(&b, NK_R1, false, 10.23);
    send_key(&b, NK_R1, true, 10.30);
    send_key(&b, NK_R1, false, 10.33);
    assert(b.scroll_y == max_scroll);
    assert(strstr(b.status, "Bottom") != NULL);
    assert(!b.held_r1);

    /* A long hold is not a tap. */
    browser_set_scroll(&b, 150);
    send_key(&b, NK_L1, true, 10.4);
    send_key(&b, NK_L1, false, 10.75);
    send_key(&b, NK_L1, true, 10.8);
    send_key(&b, NK_L1, false, 10.83);
    assert(b.scroll_y == 150);

    /* Two taps spaced beyond the double-tap window do not jump. */
    browser_set_scroll(&b, 150);
    send_key(&b, NK_R1, true, 10.9);
    send_key(&b, NK_R1, false, 10.93);
    send_key(&b, NK_R1, true, 11.4);
    send_key(&b, NK_R1, false, 11.43);
    assert(b.scroll_y == 150);

    /* SELECT + L1 still pages and does not trigger quick-scroll. */
    browser_set_scroll(&b, max_scroll);
    send_key(&b, NK_L1, true, 11.6);
    send_key(&b, NK_L1, false, 11.63);
    send_key(&b, NK_SELECT, true, 11.65);
    send_key(&b, NK_L1, true, 11.66);
    send_key(&b, NK_L1, false, 11.67);
    send_key(&b, NK_SELECT, false, 11.68);
    int expected_page = max_scroll - (b.viewport_h - 32);
    if (expected_page < 0) {
        expected_page = 0;
    }
    assert(b.scroll_y == expected_page);
    assert(expected_page > 0);
    assert(strstr(b.status, "page up") != NULL);

    /* SELECT + MENU quits. */
    assert(!b.quit);
    send_key(&b, NK_SELECT, true, 4.0);
    send_key(&b, NK_MENU, true, 4.0);
    assert(b.quit);

    browser_free(&b);
    test_manual_download_combo();
    printf("test_browser: ok\n");
    return 0;
}
