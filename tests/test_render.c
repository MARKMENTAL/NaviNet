#include "platform/dmfm.h"
#include "canvas/canvas.h"
#include "doc/document.h"
#include "form/form.h"
#include "image/image.h"
#include "layout/layout.h"
#include "html/html_parse.h"
#include "platform/fb.h"
#include "ui/browser.h"
#include "ui/theme.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define SCREEN_W 640
#define SCREEN_H 480

static void send_key(struct browser *b, enum navinet_key key, bool pressed, double now)
{
    struct key_event ev;
    ev.key = key;
    ev.code = 0;
    ev.pressed = pressed;
    browser_handle_key(b, &ev, now);
}

static void release_key(struct browser *b, enum navinet_key key, double now)
{
    send_key(b, key, false, now);
}

static int damage_area(const struct browser_rect *rects, int count)
{
    int area = 0;
    for (int i = 0; i < count; i++) {
        area += rects[i].w * rects[i].h;
    }
    return area;
}

static void check_full_equiv(struct browser *b, struct canvas *inc, struct canvas *full,
                             const uint32_t *inc_pix, const uint32_t *full_pix)
{
    (void)inc;
    browser_invalidate_all(b);
    browser_render(b, full);
    if (memcmp(inc_pix, full_pix, (size_t)SCREEN_W * SCREEN_H * sizeof(uint32_t)) != 0) {
        for (int y = 0; y < SCREEN_H; y++) {
            for (int x = 0; x < SCREEN_W; x++) {
                if (inc_pix[y * SCREEN_W + x] != full_pix[y * SCREEN_W + x]) {
                    fprintf(stderr,
                            "partial redraw mismatch at %d,%d: inc=%08x full=%08x\n", x,
                            y, inc_pix[y * SCREEN_W + x], full_pix[y * SCREEN_W + x]);
                    assert(0);
                }
            }
        }
    }
}

static int render_incremental(struct browser *b, struct canvas *inc,
                              struct browser_rect *rects)
{
    return browser_render_damage(b, inc, rects, BROWSER_DAMAGE_MAX);
}

static struct document *make_render_doc(void)
{
    struct document *doc = doc_create("Render Test", "https://example.com/render");
    assert(doc != NULL);
    doc_add_text(doc, BLOCK_H1, STYLE_BODY, "Render Test Page");

    struct block *links = doc_add_block(doc, BLOCK_P);
    block_add_run(links, "Links: ", STYLE_BODY);
    block_add_styled_run(links, "Link one", STYLE_LINK, 0, true,
                         "https://example.com/one");
    block_add_run(links, " and ", STYLE_BODY);
    block_add_styled_run(links, "Link two", STYLE_LINK, 0, true,
                         "https://example.com/two");

    struct image *img = doc_add_image(doc);
    assert(img != NULL);
    img->src_width = 32;
    img->src_height = 16;
    img->pixels = dmfm_calloc(32 * 16, sizeof(uint32_t));
    assert(img->pixels != NULL);
    for (int y = 0; y < 16; y++) {
        for (int x = 0; x < 32; x++) {
            img->pixels[y * 32 + x] = ((x * 8) << 16) | ((y * 16) << 8) | 0xffu;
        }
    }
    img->loaded = true;
    struct block *image_block = doc_add_block(doc, BLOCK_P);
    block_add_run(image_block, "Image: ", STYLE_BODY);
    block_add_image_run(image_block, img, NULL);

    for (int i = 0; i < 32; i++) {
        doc_add_text(doc, BLOCK_P, STYLE_BODY,
                     "Filler paragraph for scrolling and damage redraw tests.");
    }

    struct form *form = doc_add_form(doc);
    assert(form != NULL);
    form_set_action(form, "https://example.com/submit");
    form_set_method(form, "get");
    struct form_control *cb = form_add_control(form, FC_CHECKBOX);
    form_control_set_name(cb, "cb");
    form_control_set_value(cb, "yes");
    struct form_control *sel = form_add_control(form, FC_SELECT);
    form_control_set_name(sel, "s");
    form_control_add_option(sel, "First option", "1");
    form_control_add_option(sel, "Second option", "2");
    form_control_select_option(sel, 0);
    struct form_control *q = form_add_control(form, FC_TEXT);
    form_control_set_name(q, "q");
    form_control_set_value(q, "abc");
    q->size = 8;
    struct form_control *go = form_add_control(form, FC_SUBMIT);
    form_control_set_value(go, "Go");
    form_control_set_label(go, "Go");

    struct block *form_block = doc_add_block(doc, BLOCK_P);
    block_add_run(form_block, "Form: ", STYLE_BODY);
    block_add_control_run(form_block, cb);
    block_add_run(form_block, " ", STYLE_BODY);
    block_add_control_run(form_block, sel);
    block_add_run(form_block, " ", STYLE_BODY);
    block_add_control_run(form_block, q);
    block_add_run(form_block, " ", STYLE_BODY);
    block_add_control_run(form_block, go);

    return doc;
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

static void point_at_control(struct browser *b, const struct form_control *control,
                             double now)
{
    int idx = find_control_op(b, control);
    assert(idx >= 0);
    const struct draw_op *op = &b->layout.ops[idx];
    int target_scroll = op->y - 30;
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
}

static void test_render_equivalence(void)
{
    uint32_t *inc_pix = dmfm_calloc((size_t)SCREEN_W * SCREEN_H, sizeof(uint32_t));
    uint32_t *full_pix = dmfm_calloc((size_t)SCREEN_W * SCREEN_H, sizeof(uint32_t));
    assert(inc_pix != NULL && full_pix != NULL);
    struct canvas inc;
    struct canvas full;
    canvas_init(&inc, inc_pix, SCREEN_W, SCREEN_H);
    canvas_init(&full, full_pix, SCREEN_W, SCREEN_H);

    struct document *doc = make_render_doc();
    struct browser b;
    browser_init(&b, doc, SCREEN_W, SCREEN_H);
    struct browser_rect rects[BROWSER_DAMAGE_MAX];

    /* Initial invalidate renders the whole screen. */
    int n = render_incremental(&b, &inc, rects);
    assert(n == 1);
    assert(rects[0].x == 0 && rects[0].y == 0 && rects[0].w == SCREEN_W &&
           rects[0].h == SCREEN_H);
    check_full_equiv(&b, &inc, &full, inc_pix, full_pix);

    /* Pointer movement only damages the old/new pointer and status bar. */
    send_key(&b, NK_RIGHT, true, 1.0);
    browser_tick(&b, 1.0);
    browser_tick(&b, 1.033);
    release_key(&b, NK_RIGHT, 1.04);
    n = render_incremental(&b, &inc, rects);
    assert(n >= 1);
    assert(damage_area(rects, n) < SCREEN_W * (20 + 64));
    check_full_equiv(&b, &inc, &full, inc_pix, full_pix);

    /* Structured scroll via set_scroll and held R1. */
    browser_set_scroll(&b, 240);
    n = render_incremental(&b, &inc, rects);
    assert(n >= 1);
    check_full_equiv(&b, &inc, &full, inc_pix, full_pix);

    send_key(&b, NK_R1, true, 2.0);
    browser_tick(&b, 2.0);
    browser_tick(&b, 2.033);
    release_key(&b, NK_R1, 2.04);
    n = render_incremental(&b, &inc, rects);
    assert(n >= 1);
    check_full_equiv(&b, &inc, &full, inc_pix, full_pix);

    /* Hover a link, then move off it. */
    browser_set_scroll(&b, 0);
    n = render_incremental(&b, &inc, rects);
    assert(n >= 1);
    check_full_equiv(&b, &inc, &full, inc_pix, full_pix);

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
    b.pointer_x = link->x + link->w / 2 - b.viewport_x;
    b.pointer_y = link->y - link->font->ascent + 2 - b.scroll_y;
    browser_tick(&b, 3.0);
    assert(b.hover_href != NULL);
    n = render_incremental(&b, &inc, rects);
    assert(n >= 1);
    check_full_equiv(&b, &inc, &full, inc_pix, full_pix);

    /* Scrolling while a link is hovered must move/erase the hover outline and
     * pointer cleanly through the shifted backbuffer. */
    browser_set_scroll(&b, 57);
    n = render_incremental(&b, &inc, rects);
    assert(n >= 1);
    check_full_equiv(&b, &inc, &full, inc_pix, full_pix);
    browser_set_scroll(&b, 0);
    n = render_incremental(&b, &inc, rects);
    assert(n >= 1);
    check_full_equiv(&b, &inc, &full, inc_pix, full_pix);

    b.pointer_x = 40;
    b.pointer_y = b.viewport_h - 30;
    browser_tick(&b, 3.1);
    assert(b.hover_href == NULL);
    n = render_incremental(&b, &inc, rects);
    assert(n >= 1);
    check_full_equiv(&b, &inc, &full, inc_pix, full_pix);

    /* Address editor: open, type, move OSK selection, switch layer/shift,
     * cancel. */
    send_key(&b, NK_Y, true, 4.0);
    release_key(&b, NK_Y, 4.01);
    assert(b.editing);
    assert(b.viewport_h == SCREEN_H - 30 - 20 - 192);
    n = render_incremental(&b, &inc, rects);
    assert(n >= 1);
    check_full_equiv(&b, &inc, &full, inc_pix, full_pix);

    send_key(&b, NK_A, true, 4.1);
    release_key(&b, NK_A, 4.11);
    assert(strcmp(b.edit_url, "1") == 0);
    n = render_incremental(&b, &inc, rects);
    assert(n >= 1);
    check_full_equiv(&b, &inc, &full, inc_pix, full_pix);

    send_key(&b, NK_DOWN, true, 4.2);
    release_key(&b, NK_DOWN, 4.21);
    n = render_incremental(&b, &inc, rects);
    assert(n >= 1);
    check_full_equiv(&b, &inc, &full, inc_pix, full_pix);

    send_key(&b, NK_L2, true, 4.3);
    release_key(&b, NK_L2, 4.31);
    assert(b.osk_layer == 1);
    n = render_incremental(&b, &inc, rects);
    assert(n >= 1);
    check_full_equiv(&b, &inc, &full, inc_pix, full_pix);

    send_key(&b, NK_SELECT, true, 4.4);
    assert(b.osk_shift);
    n = render_incremental(&b, &inc, rects);
    assert(n >= 1);
    check_full_equiv(&b, &inc, &full, inc_pix, full_pix);
    release_key(&b, NK_SELECT, 4.41);

    send_key(&b, NK_X, true, 4.5);
    release_key(&b, NK_X, 4.51);
    assert(!b.editing);
    assert(b.viewport_h == SCREEN_H - 30 - 20);
    n = render_incremental(&b, &inc, rects);
    assert(n >= 1);
    check_full_equiv(&b, &inc, &full, inc_pix, full_pix);

    /* FI1 find: open, type via OSK, execute, cycle matches, close. */
    send_key(&b, NK_X, true, 4.6);
    release_key(&b, NK_X, 4.61);
    assert(b.find_active && b.find_editing && b.editing);
    assert(b.viewport_h == SCREEN_H - 30 - 20 - 192);
    n = render_incremental(&b, &inc, rects);
    assert(n >= 1);
    check_full_equiv(&b, &inc, &full, inc_pix, full_pix);

    send_key(&b, NK_DOWN, true, 4.62);
    release_key(&b, NK_DOWN, 4.621);
    send_key(&b, NK_RIGHT, true, 4.63);
    release_key(&b, NK_RIGHT, 4.631);
    send_key(&b, NK_RIGHT, true, 4.64);
    release_key(&b, NK_RIGHT, 4.641);
    send_key(&b, NK_A, true, 4.65);
    release_key(&b, NK_A, 4.651);
    assert(strcmp(b.edit_url, "e") == 0);
    n = render_incremental(&b, &inc, rects);
    assert(n >= 1);
    check_full_equiv(&b, &inc, &full, inc_pix, full_pix);

    send_key(&b, NK_B, true, 4.7);
    release_key(&b, NK_B, 4.701);
    assert(!b.editing && !b.find_editing);
    assert(b.find_active && b.nfind_matches > 0);
    assert(b.viewport_h == SCREEN_H - 30 - 20);
    n = render_incremental(&b, &inc, rects);
    assert(n >= 1);
    check_full_equiv(&b, &inc, &full, inc_pix, full_pix);

    int old_current = b.find_current;
    send_key(&b, NK_START, true, 4.8);
    release_key(&b, NK_START, 4.801);
    assert(b.find_current != old_current);
    n = render_incremental(&b, &inc, rects);
    assert(n >= 1);
    check_full_equiv(&b, &inc, &full, inc_pix, full_pix);

    send_key(&b, NK_B, true, 4.9);
    release_key(&b, NK_B, 4.901);
    assert(!b.find_active && !b.find_editing && b.nfind_matches == 0);
    n = render_incremental(&b, &inc, rects);
    assert(n >= 1);
    check_full_equiv(&b, &inc, &full, inc_pix, full_pix);

    struct form *form = doc->forms[0];
    struct form_control *cb = form->controls[0];
    struct form_control *sel = form->controls[1];
    struct form_control *q = form->controls[2];

    /* Checkbox toggle only damages its control rect and the status bar. */
    point_at_control(&b, cb, 5.0);
    n = render_incremental(&b, &inc, rects);
    assert(n >= 1);
    check_full_equiv(&b, &inc, &full, inc_pix, full_pix);
    send_key(&b, NK_A, true, 5.1);
    release_key(&b, NK_A, 5.11);
    assert(cb->checked);
    n = render_incremental(&b, &inc, rects);
    assert(n >= 1);
    assert(damage_area(rects, n) < SCREEN_W * 60);
    check_full_equiv(&b, &inc, &full, inc_pix, full_pix);

    /* Select cycle. */
    point_at_control(&b, sel, 6.0);
    n = render_incremental(&b, &inc, rects);
    assert(n >= 1);
    check_full_equiv(&b, &inc, &full, inc_pix, full_pix);
    send_key(&b, NK_A, true, 6.1);
    release_key(&b, NK_A, 6.11);
    assert(strcmp(form_control_selected_value(sel), "2") == 0);
    n = render_incremental(&b, &inc, rects);
    assert(n >= 1);
    check_full_equiv(&b, &inc, &full, inc_pix, full_pix);

    /* Text field edit through the OSK, then commit with B. */
    point_at_control(&b, q, 7.0);
    n = render_incremental(&b, &inc, rects);
    assert(n >= 1);
    check_full_equiv(&b, &inc, &full, inc_pix, full_pix);
    send_key(&b, NK_A, true, 7.1);
    release_key(&b, NK_A, 7.11);
    assert(!b.editing && browser_inline_edit_active(&b));
    n = render_incremental(&b, &inc, rects);
    assert(n >= 1);
    check_full_equiv(&b, &inc, &full, inc_pix, full_pix);
    send_key(&b, NK_A, true, 7.12);
    browser_tick(&b, 9.13);
    assert(b.inline_edit_selecting);
    release_key(&b, NK_A, 9.14);
    n = render_incremental(&b, &inc, rects);
    assert(n >= 1);
    check_full_equiv(&b, &inc, &full, inc_pix, full_pix);
    send_key(&b, NK_RIGHT, true, 9.15);
    release_key(&b, NK_RIGHT, 9.151);
    n = render_incremental(&b, &inc, rects);
    assert(n >= 1);
    check_full_equiv(&b, &inc, &full, inc_pix, full_pix);
    send_key(&b, NK_B, true, 9.16);
    release_key(&b, NK_B, 9.161);
    assert(!b.inline_edit_selecting);
    n = render_incremental(&b, &inc, rects);
    assert(n >= 1);
    check_full_equiv(&b, &inc, &full, inc_pix, full_pix);
    uint32_t *top_before = dmfm_malloc((size_t)SCREEN_W * 30 * sizeof(uint32_t));
    assert(top_before != NULL);
    memcpy(top_before, full_pix, (size_t)SCREEN_W * 30 * sizeof(uint32_t));
    send_key(&b, NK_A, true, 9.2);
    release_key(&b, NK_A, 9.21);
    assert(b.editing && b.edit_control == q);
    assert(b.viewport_h == SCREEN_H - 30 - 20 - 192);
    n = render_incremental(&b, &inc, rects);
    assert(n >= 1);
    check_full_equiv(&b, &inc, &full, inc_pix, full_pix);
    assert(memcmp(top_before, full_pix,
                  (size_t)SCREEN_W * 30 * sizeof(uint32_t)) == 0);
    DMFM_FREE(top_before);
    send_key(&b, NK_A, true, 9.3);
    release_key(&b, NK_A, 9.31);
    send_key(&b, NK_B, true, 9.4);
    release_key(&b, NK_B, 9.41);
    assert(!b.editing && !browser_inline_edit_active(&b));
    assert(b.viewport_h == SCREEN_H - 30 - 20);
    assert(strcmp(q->value, "abc1") == 0);
    n = render_incremental(&b, &inc, rects);
    assert(n >= 1);
    check_full_equiv(&b, &inc, &full, inc_pix, full_pix);

    /* Let hover settle after leaving the field edit, then check that status
     * message expiry redraws only the status bar. */
    browser_tick(&b, 9.5);
    n = render_incremental(&b, &inc, rects);
    assert(n >= 1);
    check_full_equiv(&b, &inc, &full, inc_pix, full_pix);

    browser_tick(&b, 20.0);
    n = render_incremental(&b, &inc, rects);
    assert(n == 1);
    assert(rects[0].x == 0 && rects[0].y == SCREEN_H - 20 && rects[0].w == SCREEN_W &&
           rects[0].h == 20);
    assert(b.status[0] == '\0');
    check_full_equiv(&b, &inc, &full, inc_pix, full_pix);

    browser_free(&b);
    DMFM_FREE(inc_pix);
    DMFM_FREE(full_pix);
}

static void test_fb_partial_present(void)
{
    enum { W = 32, H = 16 };
    uint32_t *back = dmfm_malloc((size_t)W * H * sizeof(uint32_t));
    uint32_t *mem = dmfm_malloc((size_t)W * H * sizeof(uint32_t));
    assert(back != NULL && mem != NULL);
    for (int i = 0; i < W * H; i++) {
        back[i] = 0x00100000u + (uint32_t)i;
        mem[i] = 0x00a5a5a5u;
    }
    struct fb fb;
    dmfm_memset(&fb, 0, sizeof(fb));
    fb.width = W;
    fb.height = H;
    fb.bpp = 32;
    fb.stride_bytes = W * 4;
    fb.back = back;
    fb.mem = (uint8_t *)mem;
    fb.rotate = false;

    fb_present_rect(&fb, 3, 4, 5, 6);
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            bool inside = x >= 3 && x < 8 && y >= 4 && y < 10;
            uint32_t expected = inside ? back[y * W + x] : 0x00a5a5a5u;
            assert(mem[y * W + x] == expected);
        }
    }

    for (int i = 0; i < W * H; i++) {
        mem[i] = 0x00a5a5a5u;
    }
    fb.rotate = true;
    fb_present_rect(&fb, 3, 4, 6, 5);
    for (int ly = 4; ly < 9; ly++) {
        for (int lx = 3; lx < 9; lx++) {
            int px = W - 1 - lx;
            int py = H - 1 - ly;
            assert(mem[py * W + px] == back[ly * W + lx]);
        }
    }
    int non_sentinel = 0;
    for (int i = 0; i < W * H; i++) {
        if (mem[i] != 0x00a5a5a5u) {
            non_sentinel++;
        }
    }
    assert(non_sentinel == 6 * 5);
    DMFM_FREE(back);
    DMFM_FREE(mem);
}

static uint32_t test_mix_color(uint32_t a, uint32_t b, int b_percent)
{
    int a_percent = 100 - b_percent;
    int ar = (int)((a >> 16) & 0xFFu);
    int ag = (int)((a >> 8) & 0xFFu);
    int ab = (int)(a & 0xFFu);
    int br = (int)((b >> 16) & 0xFFu);
    int bg = (int)((b >> 8) & 0xFFu);
    int bb = (int)(b & 0xFFu);
    int r = (ar * a_percent + br * b_percent + 50) / 100;
    int g = (ag * a_percent + bg * b_percent + 50) / 100;
    int bl = (ab * a_percent + bb * b_percent + 50) / 100;
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)bl;
}

static uint32_t test_outer_color(const struct ui_theme *theme)
{
    return test_mix_color(theme->chrome_bg, 0x00000000u, 70);
}

static uint32_t test_button_highlight(const struct ui_theme *theme)
{
    return test_mix_color(theme->button_bg, 0x00FFFFFFu, 42);
}

static uint32_t test_button_shadow(const struct ui_theme *theme)
{
    return test_mix_color(theme->button_bg, 0x00000000u, 52);
}

struct terminal_geom {
    int ix;
    int iy;
    int iw;
    int ih;
    int title_h;
    int fill_y;
    int fill_h;
    int btn;
    int btn_y;
    int opt_x;
    int min_x;
    int max_x;
    int track_x;
    int track_y;
    int track_w;
    int track_h;
};

static void terminal_geom_for(const struct draw_op *win, int sy,
                              struct terminal_geom *g)
{
    g->ix = win->x + LAYOUT_WINDOW_BORDER;
    g->iy = sy + LAYOUT_WINDOW_BORDER;
    g->iw = win->w - 2 * LAYOUT_WINDOW_BORDER;
    g->ih = win->h - 2 * LAYOUT_WINDOW_BORDER;
    g->title_h = layout_window_title_height(win->font);
    g->fill_y = g->iy + LAYOUT_WINDOW_TITLE_BEVEL;
    g->fill_h = layout_window_title_fill_height(win->font);
    g->btn = layout_window_button_size(win->font);
    if (g->btn > g->fill_h) {
        g->btn = g->fill_h;
    }
    g->btn_y = g->fill_y + (g->fill_h - g->btn) / 2;
    g->opt_x = g->ix + LAYOUT_WINDOW_BUTTON_MARGIN;
    g->max_x = g->ix + g->iw - LAYOUT_WINDOW_BUTTON_MARGIN - g->btn;
    g->min_x = g->max_x - LAYOUT_WINDOW_BUTTON_GAP - g->btn;
    g->track_x = g->opt_x + g->btn + LAYOUT_WINDOW_BUTTON_GAP;
    g->track_y = g->fill_y;
    g->track_w = g->min_x - LAYOUT_WINDOW_BUTTON_GAP - g->track_x;
    g->track_h = g->fill_h;
}

static void check_terminal_beveled_square(const uint32_t *pixels,
                                          const struct ui_theme *theme,
                                          int wx, int wy, int well_w,
                                          int size)
{
    assert(size > 0 && size <= well_w);
    int x0 = wx + (well_w - size) / 2;
    int y0 = wy + (well_w - size) / 2;
    uint32_t hi = test_button_highlight(theme);
    uint32_t sh = test_button_shadow(theme);
    assert(pixels[(size_t)y0 * SCREEN_W + (size_t)x0] == hi);
    assert(pixels[(size_t)y0 * SCREEN_W + (size_t)(x0 + size - 1)] == sh);
    assert(pixels[(size_t)(y0 + size - 1) * SCREEN_W + (size_t)x0] == sh);
    assert(pixels[(size_t)(y0 + size - 1) * SCREEN_W +
                  (size_t)(x0 + size - 1)] == sh);
    if (size > 2) {
        assert(pixels[(size_t)y0 * SCREEN_W + (size_t)(x0 + 1)] == hi);
        assert(pixels[(size_t)(y0 + 1) * SCREEN_W + (size_t)x0] == hi);
        assert(pixels[(size_t)(y0 + size - 1) * SCREEN_W +
                      (size_t)(x0 + 1)] == sh);
        assert(pixels[(size_t)(y0 + 1) * SCREEN_W +
                      (size_t)(x0 + size - 1)] == sh);
    }
    if (size >= 3) {
        assert(pixels[(size_t)(y0 + size / 2) * SCREEN_W +
                      (size_t)(x0 + size / 2)] == theme->button_bg);
    }
    /* The matte collar outside the inner square stays button_bg and the
       square is strictly bevel lines around a button_bg face. */
    for (int y = wy; y < wy + well_w; y++) {
        for (int x = wx; x < wx + well_w; x++) {
            uint32_t px = pixels[(size_t)y * SCREEN_W + (size_t)x];
            bool in_square = x >= x0 && x < x0 + size &&
                             y >= y0 && y < y0 + size;
            if (!in_square) {
                assert(px == theme->button_bg);
                continue;
            }
            assert(px != theme->button_fg);
            bool interior = x > x0 && x < x0 + size - 1 &&
                            y > y0 && y < y0 + size - 1;
            if (interior) {
                assert(px == theme->button_bg);
            } else {
                assert(px == hi || px == sh);
            }
        }
    }
}

static void check_terminal_button_icons(const uint32_t *pixels,
                                        const struct draw_op *win, int sy,
                                        const struct ui_theme *theme)
{
    struct terminal_geom g;
    terminal_geom_for(win, sy, &g);
    int xs[3] = { g.opt_x, g.min_x, g.max_x };
    int inset = layout_window_button_inset(g.btn);
    int well_w = g.btn - 2 * inset;
    assert(well_w == layout_window_button_well(g.btn));
    assert(well_w > 0);
    int min_inner = layout_window_minimize_inner_size(g.btn);
    int max_inner = layout_window_maximize_inner_size(g.btn);
    assert(min_inner > 0 && max_inner > min_inner);
    assert(max_inner <= well_w && min_inner <= well_w);
    for (int k = 0; k < 3; k++) {
        int bx = xs[k];
        assert(pixels[(size_t)g.btn_y * SCREEN_W + (size_t)bx] ==
               theme->button_border);
        int wx = bx + inset;
        int wy = g.btn_y + inset;
        assert(pixels[(size_t)wy * SCREEN_W + (size_t)wx] ==
               theme->button_bg);
        if (k == 0) {
            /* Motif Window Menu: one centered horizontal bar/rule. */
            int bar_w = well_w - 4;
            if (bar_w < 3) {
                bar_w = well_w;
            }
            if (bar_w > 8) {
                bar_w = 8;
            }
            if (bar_w < 1) {
                bar_w = 1;
            }
            int bar_h = well_w >= 10 ? 2 : 1;
            if (bar_h > well_w) {
                bar_h = well_w;
            }
            int bar_x = wx + (well_w - bar_w) / 2;
            int bar_y = wy + (well_w - bar_h) / 2;
            int inside = 0;
            int rows = 0;
            int min_x = SCREEN_W;
            int max_x = -1;
            int min_y = SCREEN_H;
            int max_y = -1;
            for (int y = wy; y < wy + well_w; y++) {
                bool row_has = false;
                for (int x = wx; x < wx + well_w; x++) {
                    if (pixels[(size_t)y * SCREEN_W + (size_t)x] ==
                        theme->button_fg) {
                        inside++;
                        row_has = true;
                        if (x < min_x) {
                            min_x = x;
                        }
                        if (x > max_x) {
                            max_x = x;
                        }
                        if (y < min_y) {
                            min_y = y;
                        }
                        if (y > max_y) {
                            max_y = y;
                        }
                    }
                }
                if (row_has) {
                    rows++;
                }
            }
            assert(inside == bar_w * bar_h);
            assert(rows == bar_h);
            assert(min_x == bar_x && max_x == bar_x + bar_w - 1);
            assert(min_y == bar_y && max_y == bar_y + bar_h - 1);
        } else if (k == 1) {
            /* Minimize: tiny centered raised beveled square/dot. */
            check_terminal_beveled_square(pixels, theme, wx, wy, well_w,
                                          min_inner);
        } else {
            /* Maximize: larger centered raised beveled square. */
            check_terminal_beveled_square(pixels, theme, wx, wy, well_w,
                                          max_inner);
        }
    }
    /* Only the Window Menu bar uses button_fg; all control pixels stay within
       their button wells (no glyph or bitmap escape). */
    int opt_wx = g.opt_x + inset;
    int opt_wy = g.btn_y + inset;
    for (int y = g.iy; y < g.iy + g.title_h; y++) {
        for (int x = g.ix; x < g.ix + g.iw; x++) {
            if (pixels[(size_t)y * SCREEN_W + (size_t)x] !=
                theme->button_fg) {
                continue;
            }
            assert(x >= opt_wx && x < opt_wx + well_w &&
                   y >= opt_wy && y < opt_wy + well_w);
        }
    }
}

static void check_terminal_title(const uint32_t *pixels,
                                 const struct draw_op *win, int sy,
                                 const struct ui_theme *theme, bool truncated)
{
    struct terminal_geom g;
    terminal_geom_for(win, sy, &g);
    int min_x = SCREEN_W;
    int max_x = -1;
    int min_y = SCREEN_H;
    int max_y = -1;
    int count = 0;
    for (int y = g.track_y; y < g.track_y + g.track_h; y++) {
        for (int x = g.track_x; x < g.track_x + g.track_w; x++) {
            if (pixels[(size_t)y * SCREEN_W + (size_t)x] ==
                theme->chrome_text) {
                count++;
                if (x < min_x) {
                    min_x = x;
                }
                if (x > max_x) {
                    max_x = x;
                }
                if (y < min_y) {
                    min_y = y;
                }
                if (y > max_y) {
                    max_y = y;
                }
            }
        }
    }
    assert(count > 0);
    assert(min_x >= g.track_x && max_x < g.track_x + g.track_w);
    assert(min_y >= g.track_y && max_y < g.track_y + g.track_h);
    int width = max_x - min_x + 1;
    if (truncated) {
        assert(width >= g.track_w - 8);
        assert(width <= g.track_w);
    } else {
        int center = (min_x + max_x + 1) / 2;
        int track_center = g.track_x + g.track_w / 2;
        assert(abs(center - track_center) <= 4);
    }
    /* Title ink is clipped strictly to the drag track, never over controls. */
    for (int y = g.iy; y < g.iy + g.title_h; y++) {
        for (int x = g.ix; x < g.ix + g.iw; x++) {
            if (x >= g.track_x && x < g.track_x + g.track_w) {
                continue;
            }
            assert(pixels[(size_t)y * SCREEN_W + (size_t)x] !=
                   theme->chrome_text);
        }
    }
}

static void test_terminal_window_render(void)
{
    const char *html =
        "<div class=\"terminal\"><div class=\"term-bar\">"
        "<span class=\"term-title\">TERM1 Window</span>"
        "<span class=\"win-controls\"><span class=\"win-btn min\">-</span>"
        "<span class=\"win-btn max\">[]</span><span class=\"win-btn close\">x</span>"
        "</span></div><div class=\"window-body\"><p>Window body text</p></div></div>";
    struct document *doc = html_parse_document(html, strlen(html),
                                               "https://example.test/term", "term");
    assert(doc != NULL);
    struct browser b;
    browser_init(&b, doc, SCREEN_W, SCREEN_H);
    int win_idx = -1;
    for (int i = 0; i < b.layout.nops; i++) {
        if (b.layout.ops[i].type == OP_WINDOW) {
            win_idx = i;
            break;
        }
    }
    assert(win_idx >= 0);
    const struct draw_op *win = &b.layout.ops[win_idx];
    assert(strcmp(win->text, "TERM1 Window") == 0);
    uint32_t *pixels = dmfm_calloc((size_t)SCREEN_W * SCREEN_H, sizeof(uint32_t));
    assert(pixels != NULL);
    struct canvas c;
    canvas_init(&c, pixels, SCREEN_W, SCREEN_H);
    browser_invalidate_all(&b);
    browser_render(&b, &c);
    int sy = b.viewport_y + win->y - b.scroll_y;
    struct terminal_geom g;
    terminal_geom_for(win, sy, &g);
    const struct ui_theme *theme = ui_theme_default();
    check_terminal_button_icons(pixels, win, sy, theme);
    check_terminal_title(pixels, win, sy, theme, false);
    /* Outer dark perimeter, chiseled matte, title bevels/crease and client. */
    assert(pixels[(size_t)sy * SCREEN_W + (size_t)(win->x + win->w / 2)] ==
           test_outer_color(theme));
    assert(pixels[(size_t)(sy + 1) * SCREEN_W + (size_t)(win->x + 2)] ==
           test_mix_color(theme->chrome_bg2, 0x00FFFFFFu, 42));
    assert(pixels[(size_t)g.iy * SCREEN_W + (size_t)(g.ix + g.iw / 2)] ==
           test_mix_color(theme->chrome_bg, 0x00FFFFFFu, 42));
    assert(pixels[(size_t)(g.fill_y + g.fill_h / 2) * SCREEN_W +
                  (size_t)(g.track_x + 2)] == theme->chrome_bg);
    assert(pixels[(size_t)(g.fill_y + g.fill_h) * SCREEN_W +
                  (size_t)(g.ix + g.iw / 2)] ==
           test_mix_color(theme->chrome_bg, 0x00000000u, 52));
    assert(pixels[(size_t)(g.iy + g.title_h - 1) * SCREEN_W +
                  (size_t)(g.ix + g.iw / 2)] == test_outer_color(theme));
    int body_y = g.iy + g.title_h + LAYOUT_WINDOW_BODY_PAD + 2;
    assert(pixels[(size_t)body_y * SCREEN_W + (size_t)(g.ix + 2)] ==
           theme->pre_bg);

    int dracula = ui_theme_find("Dracula");
    assert(dracula > 0);
    b.theme_index = dracula;
    browser_invalidate_all(&b);
    browser_render(&b, &c);
    theme = ui_theme_at(dracula);
    assert(pixels[(size_t)sy * SCREEN_W + (size_t)(win->x + win->w / 2)] ==
           test_outer_color(theme));
    assert(pixels[(size_t)(g.fill_y + g.fill_h / 2) * SCREEN_W +
                  (size_t)(g.track_x + 2)] == theme->chrome_bg);
    assert(pixels[(size_t)body_y * SCREEN_W + (size_t)(g.ix + 2)] ==
           theme->pre_bg);
    assert(pixels[(size_t)g.btn_y * SCREEN_W + (size_t)g.opt_x] ==
           theme->button_border);
    check_terminal_button_icons(pixels, win, sy, theme);
    check_terminal_title(pixels, win, sy, theme, false);
    browser_free(&b);

    /* A narrow track truncates the title with an ellipsis inside the drag
       rail, still clear of the Window Menu/Minimize/Maximize controls. */
    const char *long_html =
        "<div class=\"terminal\"><div class=\"term-bar\">"
        "<span class=\"term-title\">This is a deliberately very long terminal "
        "window title that should be truncated with an ellipsis inside the "
        "drag track</span></div><div class=\"window-body\"><p>Body</p></div></div>";
    struct document *doc_long = html_parse_document(long_html, strlen(long_html),
                                                    "https://example.test/term",
                                                    "term");
    assert(doc_long != NULL);
    browser_init(&b, doc_long, SCREEN_W, SCREEN_H);
    win_idx = -1;
    for (int i = 0; i < b.layout.nops; i++) {
        if (b.layout.ops[i].type == OP_WINDOW) {
            win_idx = i;
            break;
        }
    }
    assert(win_idx >= 0);
    win = &b.layout.ops[win_idx];
    browser_invalidate_all(&b);
    browser_render(&b, &c);
    sy = b.viewport_y + win->y - b.scroll_y;
    check_terminal_button_icons(pixels, win, sy, ui_theme_default());
    check_terminal_title(pixels, win, sy, ui_theme_default(), true);
    browser_free(&b);

    /* A Nerd font family uses the same pure-geometry nested bevel controls
       with no font glyph or bitmap dependency. */
    char tmpl[] = "/tmp/opencode/navinet_term_XXXXXX";
    char *dir = mkdtemp(tmpl);
    assert(dir != NULL);
    char settings_path[320];
    snprintf(settings_path, sizeof(settings_path), "%s/settings.txt", dir);
    FILE *sf = fopen(settings_path, "w");
    assert(sf != NULL);
    fputs("images=1\ntext_size=1\nfont=1\ntheme=Default\n", sf);
    fclose(sf);
    assert(setenv("NAVINET_DATA_DIR", dir, 1) == 0);
    struct document *doc2 = html_parse_document(html, strlen(html),
                                                "https://example.test/term", "term");
    assert(doc2 != NULL);
    browser_init(&b, doc2, SCREEN_W, SCREEN_H);
    win_idx = -1;
    for (int i = 0; i < b.layout.nops; i++) {
        if (b.layout.ops[i].type == OP_WINDOW) {
            win_idx = i;
            break;
        }
    }
    assert(win_idx >= 0);
    win = &b.layout.ops[win_idx];
    browser_invalidate_all(&b);
    browser_render(&b, &c);
    sy = b.viewport_y + win->y - b.scroll_y;
    check_terminal_button_icons(pixels, win, sy, ui_theme_default());
    check_terminal_title(pixels, win, sy, ui_theme_default(), false);
    browser_free(&b);
    unsetenv("NAVINET_DATA_DIR");
    remove(settings_path);
    rmdir(dir);
    DMFM_FREE(pixels);
}

int main(void)
{
    test_render_equivalence();
    test_terminal_window_render();
    test_fb_partial_present();
    printf("test_render: ok\n");
    return 0;
}
