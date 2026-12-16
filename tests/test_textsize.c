#include "platform/dmfm.h"
#include "doc/document.h"
#include "form/form.h"
#include "image/image.h"
#include "layout/layout.h"
#include "ui/browser.h"
#include "ui/settings.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DATA_DIR "build/host/textsize-data"

static void send_key(struct browser *b, enum navinet_key key, bool pressed, double now)
{
    struct key_event ev;
    ev.key = key;
    ev.code = 0;
    ev.pressed = pressed;
    browser_handle_key(b, &ev, now);
}

static const struct draw_op *find_text_op(const struct layout *l, const char *text)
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

static void test_settings_roundtrip(void)
{
    remove(DATA_DIR "/settings.txt");
    assert(settings_images_enabled());
    assert(settings_text_size() == TEXT_SIZE_NORMAL);

    settings_set_images_enabled(false);
    assert(!settings_images_enabled());
    assert(settings_text_size() == TEXT_SIZE_NORMAL);

    settings_set_text_size(TEXT_SIZE_LARGE);
    assert(!settings_images_enabled());
    assert(settings_text_size() == TEXT_SIZE_LARGE);

    settings_set_images_enabled(true);
    assert(settings_images_enabled());
    assert(settings_text_size() == TEXT_SIZE_LARGE);

    settings_set_text_size(TEXT_SIZE_COMPACT);
    assert(settings_images_enabled());
    assert(settings_text_size() == TEXT_SIZE_COMPACT);

    settings_set_text_size((enum text_size_mode)99);
    assert(settings_text_size() == TEXT_SIZE_NORMAL);
    settings_set_images_enabled(true);
    remove(DATA_DIR "/settings.txt");
}

static struct document *make_preset_doc(void)
{
    struct document *doc = doc_create("Text Size Test", "https://example.com/");
    assert(doc != NULL);
    doc_add_text(doc, BLOCK_H1, STYLE_BODY, "H1Word");
    doc_add_text(doc, BLOCK_H2, STYLE_BODY, "H2Word");
    struct block *mixed = doc_add_block(doc, BLOCK_P);
    block_add_run(mixed, "BodyWord ", STYLE_BODY);
    block_add_run(mixed, "BoldWord ", STYLE_BOLD);
    block_add_run(mixed, "SmallWord ", STYLE_SMALL);
    block_add_run(mixed,
                  "The quick brown fox jumps over the lazy dog and keeps running "
                  "across the retro web so wrapping changes with each text size ",
                  STYLE_BODY);
    doc_add_text(doc, BLOCK_PRE, STYLE_CODE, "PreWord1\nPreWord2");
    return doc;
}

static void check_preset_fonts(enum text_size_mode mode)
{
    const struct layout_fonts *fonts = layout_fonts_for(mode);
    assert(fonts != NULL);
    struct document *doc = make_preset_doc();
    struct layout l;
    layout_init(&l);
    assert(layout_document_sized(doc, 0, 0, 300, mode, &l) == 0);
    assert(find_text_op(&l, "H1Word")->font == fonts->heading_bold);
    assert(find_text_op(&l, "H2Word")->font == fonts->body_bold);
    assert(find_text_op(&l, "BodyWord")->font == fonts->body);
    assert(find_text_op(&l, "BoldWord")->font == fonts->body_bold);
    assert(find_text_op(&l, "SmallWord")->font == fonts->small);
    assert(find_text_op(&l, "PreWord1")->font == fonts->small);
    layout_free(&l);
    doc_free(doc);
}

static void test_layout_presets(void)
{
    check_preset_fonts(TEXT_SIZE_COMPACT);
    check_preset_fonts(TEXT_SIZE_NORMAL);
    check_preset_fonts(TEXT_SIZE_LARGE);

    struct document *doc = make_preset_doc();
    int heights[3];
    const enum text_size_mode modes[3] = {
        TEXT_SIZE_COMPACT,
        TEXT_SIZE_NORMAL,
        TEXT_SIZE_LARGE,
    };
    for (int i = 0; i < 3; i++) {
        struct layout l;
        layout_init(&l);
        assert(layout_document_sized(doc, 0, 0, 300, modes[i], &l) == 0);
        heights[i] = l.height;
        layout_free(&l);
    }
    assert(heights[0] < heights[1]);
    assert(heights[1] < heights[2]);

    /* The old layout_document wrapper remains the Normal preset. */
    struct layout normal_layout;
    struct layout wrapper_layout;
    layout_init(&normal_layout);
    layout_init(&wrapper_layout);
    layout_document_sized(doc, 0, 0, 300, TEXT_SIZE_NORMAL, &normal_layout);
    layout_document(doc, 0, 0, 300, &wrapper_layout);
    assert(normal_layout.height == wrapper_layout.height);
    assert(normal_layout.nops == wrapper_layout.nops);
    layout_free(&normal_layout);
    layout_free(&wrapper_layout);

    struct layout bad;
    layout_init(&bad);
    assert(layout_document_sized(doc, 0, 0, 300, TEXT_SIZE_NORMAL, NULL) == -1);
    layout_free(&bad);
    doc_free(doc);
}

static int find_control_width(const struct layout *l, const struct form_control *ctrl)
{
    for (int i = 0; i < l->nops; i++) {
        if (l->ops[i].type == OP_CONTROL && l->ops[i].control == ctrl) {
            return l->ops[i].w;
        }
    }
    return -1;
}

static void test_fit_to_width(void)
{
    struct document *doc = doc_create("Fit Test", "https://example.com/");
    struct image *img = doc_add_image(doc);
    img->pixels = dmfm_calloc(1, sizeof(uint32_t));
    assert(img->pixels != NULL);
    img->src_width = 800;
    img->src_height = 400;
    img->loaded = true;
    struct block *img_block = doc_add_block(doc, BLOCK_P);
    block_add_image_run(img_block, img, NULL);

    struct block *table_block = doc_add_block(doc, BLOCK_TABLE);
    struct table *table = table_create();
    assert(table != NULL);
    table->width = 1000;
    table->border = 1;
    struct table_row *row = table_add_row(table);
    struct table_cell *cell = table_row_add_cell(row);
    struct block *cell_text = block_list_add(&cell->blocks, BLOCK_P);
    block_add_run(cell_text, "TableCell", STYLE_BODY);
    table_block->table = table;

    struct form *form = doc_add_form(doc);
    form_set_action(form, "http://frogfind.com/");
    form_set_method(form, "get");
    struct form_control *q = form_add_control(form, FC_TEXT);
    form_control_set_name(q, "q");
    form_control_set_value(q, "");
    q->size = 10;
    struct block *form_block = doc_add_block(doc, BLOCK_P);
    block_add_control_run(form_block, q);

    int widths[3];
    const enum text_size_mode modes[3] = {
        TEXT_SIZE_COMPACT,
        TEXT_SIZE_NORMAL,
        TEXT_SIZE_LARGE,
    };
    for (int i = 0; i < 3; i++) {
        struct layout l;
        layout_init(&l);
        layout_document_sized(doc, 0, 0, 200, modes[i], &l);
        int img_width = -1;
        for (int k = 0; k < l.nops; k++) {
            const struct draw_op *op = &l.ops[k];
            if (op->type == OP_IMAGE) {
                img_width = op->w;
            }
            if (op->type == OP_IMAGE || op->type == OP_RECT || op->type == OP_HLINE ||
                op->type == OP_CONTROL) {
                assert(op->x >= 0);
                assert(op->x + op->w <= 200);
            }
        }
        assert(img_width > 0 && img_width <= 200);
        widths[i] = find_control_width(&l, q);
        assert(widths[i] > 0 && widths[i] <= 200);
        layout_free(&l);
    }
    assert(widths[0] < widths[1]);
    assert(widths[1] < widths[2]);
    doc_free(doc);
}

static void test_browser_text_size_keys(void)
{
    remove(DATA_DIR "/settings.txt");
    struct document *doc = make_preset_doc();
    struct browser b;
    browser_init(&b, doc, 640, 480);
    assert(b.text_size == TEXT_SIZE_NORMAL);
    assert(settings_text_size() == TEXT_SIZE_NORMAL);
    int normal_height = b.layout.height;
    assert(normal_height > 0);

    send_key(&b, NK_L2, true, 1.0);
    send_key(&b, NK_L2, false, 1.01);
    assert(b.text_size == TEXT_SIZE_COMPACT);
    assert(settings_text_size() == TEXT_SIZE_COMPACT);
    assert(strstr(b.status, "Compact") != NULL);
    assert(b.layout.height < normal_height);

    int compact_height = b.layout.height;
    send_key(&b, NK_L2, true, 1.1);
    send_key(&b, NK_L2, false, 1.11);
    assert(b.text_size == TEXT_SIZE_COMPACT);
    assert(b.layout.height == compact_height);

    send_key(&b, NK_R2, true, 1.2);
    send_key(&b, NK_R2, false, 1.21);
    assert(b.text_size == TEXT_SIZE_NORMAL);
    assert(b.layout.height == normal_height);

    send_key(&b, NK_R2, true, 1.3);
    send_key(&b, NK_R2, false, 1.31);
    assert(b.text_size == TEXT_SIZE_LARGE);
    assert(settings_text_size() == TEXT_SIZE_LARGE);
    assert(strstr(b.status, "Large") != NULL);
    assert(b.layout.height > normal_height);
    int large_height = b.layout.height;

    send_key(&b, NK_R2, true, 1.4);
    send_key(&b, NK_R2, false, 1.41);
    assert(b.text_size == TEXT_SIZE_LARGE);
    assert(b.layout.height == large_height);

    /* Changing text size preserves the images setting. */
    settings_set_images_enabled(false);
    send_key(&b, NK_L2, true, 1.5);
    send_key(&b, NK_L2, false, 1.51);
    assert(b.text_size == TEXT_SIZE_NORMAL);
    assert(!settings_images_enabled());
    assert(settings_text_size() == TEXT_SIZE_NORMAL);
    settings_set_images_enabled(true);

    /* OSK L2/R2 still switch keyboard layers instead of page text size. */
    enum text_size_mode before = b.text_size;
    send_key(&b, NK_Y, true, 2.0);
    send_key(&b, NK_Y, false, 2.01);
    assert(b.editing);
    assert(b.osk_layer == 0);
    send_key(&b, NK_L2, true, 2.1);
    send_key(&b, NK_L2, false, 2.11);
    assert(b.osk_layer == 1);
    assert(b.text_size == before);
    send_key(&b, NK_R2, true, 2.2);
    send_key(&b, NK_R2, false, 2.21);
    assert(b.osk_layer == 0);
    assert(b.text_size == before);
    send_key(&b, NK_X, true, 2.3);
    send_key(&b, NK_X, false, 2.31);
    assert(!b.editing);
    browser_free(&b);

    /* New browsers load the persisted preset and layout with its fonts. */
    settings_set_text_size(TEXT_SIZE_LARGE);
    doc = make_preset_doc();
    browser_init(&b, doc, 640, 480);
    assert(b.text_size == TEXT_SIZE_LARGE);
    const struct draw_op *body = find_text_op(&b.layout, "BodyWord");
    assert(body != NULL);
    assert(body->font == layout_fonts_for(TEXT_SIZE_LARGE)->body);
    browser_free(&b);
    remove(DATA_DIR "/settings.txt");
}

int main(void)
{
    setenv("NAVINET_DATA_DIR", DATA_DIR, 1);
    test_settings_roundtrip();
    test_layout_presets();
    test_fit_to_width();
    test_browser_text_size_keys();
    printf("test_textsize: ok\n");
    return 0;
}
