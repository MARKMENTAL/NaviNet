#include "ui/browser.h"
#include "ui/demo.h"
#include "ui/osk.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static void send_key(struct browser *b, enum navinet_key key, bool pressed, double now)
{
    struct key_event ev;
    ev.key = key;
    ev.code = 0;
    ev.pressed = pressed;
    browser_handle_key(b, &ev, now);
}

int main(void)
{
    struct document *doc = demo_document();
    assert(doc != NULL);

    struct browser b;
    browser_init(&b, doc, 640, 480);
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

    /* OSK editor: QWERTY layer, type "a.com", shift, backspace, cursor, layer, GO. */
    assert(strcmp(osk_layers[0][0][0].label, "q") == 0);
    assert(strcmp(osk_layers[0][0][9].label, "p") == 0);
    assert(strcmp(osk_layers[0][1][0].label, "a") == 0);
    assert(strcmp(osk_layers[0][2][0].label, "z") == 0);

    send_key(&b, NK_Y, true, 3.7);
    send_key(&b, NK_Y, false, 3.71);
    assert(b.editing);
    assert(b.edit_url[0] == '\0');

    /* Initial selection is "q"; move down to row 1 col 0 ("a") and type. */
    send_key(&b, NK_DOWN, true, 3.715);
    send_key(&b, NK_DOWN, false, 3.718);
    send_key(&b, NK_A, true, 3.72);
    send_key(&b, NK_A, false, 3.73);
    assert(strcmp(b.edit_url, "a") == 0);

    /* Row 1 col 0 -> row 4 col 0 (SHIFT) -> col 1 (.com). */
    for (int i = 0; i < 3; i++) {
        send_key(&b, NK_DOWN, true, 3.74 + i * 0.01);
        send_key(&b, NK_DOWN, false, 3.745 + i * 0.01);
    }
    send_key(&b, NK_RIGHT, true, 3.8);
    send_key(&b, NK_RIGHT, false, 3.805);
    send_key(&b, NK_A, true, 3.81);
    send_key(&b, NK_A, false, 3.815);
    assert(strcmp(b.edit_url, "a.com") == 0);

    /* One-shot shift, then row 4 col 1 -> row 1 col 1 -> col 0 ("a"). */
    send_key(&b, NK_SELECT, true, 3.82);
    send_key(&b, NK_SELECT, false, 3.825);
    assert(b.osk_shift);
    for (int i = 0; i < 3; i++) {
        send_key(&b, NK_UP, true, 3.83 + i * 0.01);
        send_key(&b, NK_UP, false, 3.835 + i * 0.01);
    }
    send_key(&b, NK_LEFT, true, 3.88);
    send_key(&b, NK_LEFT, false, 3.885);
    send_key(&b, NK_A, true, 3.89);
    send_key(&b, NK_A, false, 3.895);
    assert(strcmp(b.edit_url, "a.comA") == 0);
    assert(!b.osk_shift);

    send_key(&b, NK_B, true, 3.90);
    send_key(&b, NK_B, false, 3.905);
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

    send_key(&b, NK_START, true, 3.95);
    send_key(&b, NK_START, false, 3.955);
    assert(!b.editing);
    assert(browser_take_pending(&b, pending, sizeof(pending)));
    assert(strcmp(pending, "a.com") == 0);

    /* X cancels the editor. */
    send_key(&b, NK_Y, true, 3.96);
    send_key(&b, NK_Y, false, 3.965);
    assert(b.editing);
    send_key(&b, NK_X, true, 3.97);
    send_key(&b, NK_X, false, 3.975);
    assert(!b.editing);

    /* SELECT + MENU quits. */
    assert(!b.quit);
    send_key(&b, NK_SELECT, true, 4.0);
    send_key(&b, NK_MENU, true, 4.0);
    assert(b.quit);

    browser_free(&b);
    printf("test_browser: ok\n");
    return 0;
}
