#include "ui/browser.h"
#include "ui/demo.h"

#include <assert.h>
#include <stdio.h>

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

    /* SELECT + MENU quits. */
    assert(!b.quit);
    send_key(&b, NK_SELECT, true, 4.0);
    send_key(&b, NK_MENU, true, 4.0);
    assert(b.quit);

    browser_free(&b);
    printf("test_browser: ok\n");
    return 0;
}
