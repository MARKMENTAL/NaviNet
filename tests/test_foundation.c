#include "platform/dmfm.h"
#include "canvas/canvas.h"
#include "doc/document.h"
#include "form/form.h"
#include "image/image.h"
#include "layout/layout.h"
#include "ui/browser.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int op_is_text(const struct draw_op *op, const char *text)
{
    size_t len = strlen(text);
    return op->type == OP_TEXT && op->len == (int)len &&
           memcmp(op->text, text, len) == 0;
}

static void mark_loaded(struct image *img, int w, int h)
{
    img->pixels = dmfm_calloc((size_t)w * (size_t)h, sizeof(uint32_t));
    assert(img->pixels != NULL);
    img->src_width = w;
    img->src_height = h;
    img->loaded = true;
}

static int find_op(const struct layout *l, enum op_type type, int nth)
{
    int found = 0;
    for (int i = 0; i < l->nops; i++) {
        if (l->ops[i].type == type) {
            if (found == nth) {
                return i;
            }
            found++;
        }
    }
    return -1;
}

static void test_recursive_blocks(void)
{
    struct document *doc = doc_create("t", "https://example.com/");
    struct block *container = doc_add_block(doc, BLOCK_CONTAINER);
    assert(container != NULL);
    struct block *child = block_list_add(&container->children, BLOCK_P);
    assert(child != NULL);
    block_add_run(child, "inside", STYLE_BODY);
    struct block *child2 = block_list_add(&container->children, BLOCK_H2);
    block_add_run(child2, "heading", STYLE_BODY);

    struct layout l;
    layout_init(&l);
    layout_document(doc, 10, 0, 300, &l);
    assert(l.nops > 0);
    int saw_inside = 0;
    int saw_heading = 0;
    for (int i = 0; i < l.nops; i++) {
        if (op_is_text(&l.ops[i], "inside")) {
            assert(l.ops[i].x == 22); /* container indent 12 */
            saw_inside = 1;
        }
        if (op_is_text(&l.ops[i], "heading")) {
            assert(l.ops[i].x == 22);
            saw_heading = 1;
        }
    }
    assert(saw_inside && saw_heading);
    assert(l.height > 40);
    layout_free(&l);
    doc_free(doc);
}

static void test_inline_image(void)
{
    struct document *doc = doc_create("t", "https://example.com/");
    struct image *img = doc_add_image(doc);
    assert(img != NULL);
    mark_loaded(img, 40, 20);
    struct block *b = doc_add_block(doc, BLOCK_P);
    block_add_run(b, "before", STYLE_BODY);
    block_add_image_run(b, img, "https://example.com/pic.png");
    block_add_run(b, " after", STYLE_BODY);

    struct layout l;
    layout_init(&l);
    layout_document(doc, 0, 0, 300, &l);
    int img_i = find_op(&l, OP_IMAGE, 0);
    assert(img_i >= 0);
    const struct draw_op *iop = &l.ops[img_i];
    assert(iop->w == 40 && iop->h == 20);
    assert(iop->image == img);
    assert(iop->href != NULL && strcmp(iop->href, "https://example.com/pic.png") == 0);

    int before_i = -1;
    int after_i = -1;
    for (int i = 0; i < l.nops; i++) {
        if (op_is_text(&l.ops[i], "before")) {
            before_i = i;
        }
        if (op_is_text(&l.ops[i], "after")) {
            after_i = i;
        }
    }
    assert(before_i >= 0 && after_i >= 0);
    /* The image bottom sits on the shared text baseline. */
    assert(iop->y + iop->h == l.ops[before_i].y);
    assert(l.ops[before_i].x < iop->x);
    assert(l.ops[after_i].x > iop->x);
    layout_free(&l);
    doc_free(doc);
}

static void test_float_image(void)
{
    struct document *doc = doc_create("t", "https://example.com/");
    struct image *img = doc_add_image(doc);
    mark_loaded(img, 100, 50);
    img->align = 'L';
    struct block *b = doc_add_block(doc, BLOCK_P);
    block_add_image_run(b, img, NULL);
    for (int i = 0; i < 40; i++) {
        block_add_run(b, "word ", STYLE_BODY);
    }

    struct layout l;
    layout_init(&l);
    layout_document(doc, 0, 0, 300, &l);
    int img_i = find_op(&l, OP_IMAGE, 0);
    assert(img_i >= 0);
    assert(l.ops[img_i].x == 0);
    assert(l.ops[img_i].y == 8); /* PAGE_PAD_TOP */
    int saw_shifted = 0;
    int saw_unshifted = 0;
    for (int i = 0; i < l.nops; i++) {
        if (l.ops[i].type != OP_TEXT || l.ops[i].len == 0) {
            continue;
        }
        if (l.ops[i].x >= 100) {
            saw_shifted = 1;
        }
        if (l.ops[i].x == 0) {
            saw_unshifted = 1;
        }
    }
    assert(saw_shifted);
    assert(saw_unshifted);
    layout_free(&l);
    doc_free(doc);
}

static void test_form_control_runs(void)
{
    struct document *doc = doc_create("t", "https://example.com/");
    struct form *form = doc_add_form(doc);
    assert(form != NULL);
    struct form_control *text = form_add_control(form, FC_TEXT);
    form_control_set_name(text, "q");
    form_control_set_value(text, "hello");
    text->size = 10;
    struct form_control *hidden = form_add_control(form, FC_HIDDEN);
    form_control_set_name(hidden, "secret");
    struct form_control *submit = form_add_control(form, FC_SUBMIT);
    form_control_set_value(submit, "Go");

    struct block *b = doc_add_block(doc, BLOCK_P);
    block_add_run(b, "Search:", STYLE_BODY);
    block_add_control_run(b, hidden);
    block_add_control_run(b, text);
    block_add_control_run(b, submit);

    struct layout l;
    layout_init(&l);
    layout_document(doc, 0, 0, 320, &l);
    int controls = 0;
    for (int i = 0; i < l.nops; i++) {
        if (l.ops[i].type == OP_CONTROL) {
            controls++;
            assert(l.ops[i].control != NULL);
            assert(l.ops[i].w > 0 && l.ops[i].h > 0);
            assert(l.ops[i].control != hidden);
        }
    }
    assert(controls == 2);
    layout_free(&l);
    doc_free(doc);
}

static void test_canvas_blit(void)
{
    uint32_t pix[64];
    struct canvas c;
    canvas_init(&c, pix, 8, 8);
    canvas_clear(&c, 0x00202020u);

    uint32_t src[4] = {
        0xffff0000u, /* red opaque */
        0xff00ff00u, /* green opaque */
        0x800000ffu, /* half-transparent blue */
        0x00000000u, /* transparent */
    };
    canvas_blit_image(&c, src, 2, 2, 1, 1, 4, 4);
    assert(pix[1 * 8 + 1] == 0x00ff0000u);
    assert(pix[1 * 8 + 3] == 0x0000ff00u);
    assert(pix[3 * 8 + 1] != 0x00202020u);
    assert(pix[3 * 8 + 3] == 0x00202020u);

    /* Clipping suppresses pixels outside the clip rectangle. */
    canvas_clear(&c, 0);
    canvas_set_clip(&c, 0, 0, 2, 2);
    canvas_blit_image(&c, src, 2, 2, 1, 1, 4, 4);
    assert(pix[1 * 8 + 1] == 0x00ff0000u);
    assert(pix[3 * 8 + 3] == 0u);
    canvas_reset_clip(&c);
}

static void test_browser_image_hover(void)
{
    struct document *doc = doc_create("t", "https://example.com/");
    struct image *img = doc_add_image(doc);
    mark_loaded(img, 40, 20);
    struct block *b = doc_add_block(doc, BLOCK_P);
    block_add_image_run(b, img, "https://example.com/img");

    struct browser br;
    browser_init(&br, doc, 640, 480);
    int img_i = find_op(&br.layout, OP_IMAGE, 0);
    assert(img_i >= 0);
    const struct draw_op *op = &br.layout.ops[img_i];
    br.pointer_x = op->x + 5 - br.viewport_x;
    br.pointer_y = op->y + 5 - br.scroll_y;
    browser_tick(&br, 5.0);
    assert(br.hover_href != NULL);
    assert(strcmp(br.hover_href, "https://example.com/img") == 0);

    struct key_event ev;
    ev.key = NK_A;
    ev.code = 0;
    ev.pressed = true;
    browser_handle_key(&br, &ev, 5.1);
    ev.pressed = false;
    browser_handle_key(&br, &ev, 5.11);
    char pending[BROWSER_URL_MAX];
    assert(browser_take_pending(&br, pending, sizeof(pending)));
    assert(strcmp(pending, "https://example.com/img") == 0);
    browser_free(&br);
}

int main(void)
{
    test_recursive_blocks();
    test_inline_image();
    test_float_image();
    test_form_control_runs();
    test_canvas_blit();
    test_browser_image_hover();
    printf("test_foundation: ok\n");
    return 0;
}
