#include "platform/dmfm.h"
#include "canvas/canvas.h"
#include "doc/document.h"
#include "form/form.h"
#include "layout/layout.h"
#include "ui/browser.h"
#include "ui/settings.h"
#include "ui/start_page.h"
#include "ui/theme.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DATA_DIR "build/host/theme-data"

static void send_key(struct browser *b, enum navinet_key key, bool pressed, double now)
{
    struct key_event ev;
    ev.key = key;
    ev.code = 0;
    ev.pressed = pressed;
    browser_handle_key(b, &ev, now);
}

static struct form *find_form_action(const struct document *doc, const char *action)
{
    for (int i = 0; i < doc->nforms; i++) {
        if (doc->forms[i]->action != NULL &&
            strcmp(doc->forms[i]->action, action) == 0) {
            return doc->forms[i];
        }
    }
    return NULL;
}

static struct form_control *find_control(struct form *form, const char *name)
{
    for (int i = 0; i < form->ncontrols; i++) {
        if (form->controls[i]->name != NULL &&
            strcmp(form->controls[i]->name, name) == 0) {
            return form->controls[i];
        }
    }
    return NULL;
}

static struct form_control *find_submit(struct form *form)
{
    for (int i = 0; i < form->ncontrols; i++) {
        if (form->controls[i]->kind == FC_SUBMIT) {
            return form->controls[i];
        }
    }
    return NULL;
}

static bool block_list_has_text(const struct block_list *list, const char *needle,
                                int depth)
{
    if (depth > 16) {
        return false;
    }
    for (int i = 0; i < list->nblocks; i++) {
        const struct block *b = &list->blocks[i];
        for (int r = 0; r < b->nruns; r++) {
            if (b->runs[r].text != NULL && strstr(b->runs[r].text, needle) != NULL) {
                return true;
            }
        }
        if (block_list_has_text(&b->children, needle, depth + 1)) {
            return true;
        }
        if (b->table != NULL) {
            if (block_list_has_text(&b->table->caption, needle, depth + 1)) {
                return true;
            }
            for (int tr = 0; tr < b->table->nrows; tr++) {
                for (int tc = 0; tc < b->table->rows[tr].ncells; tc++) {
                    if (block_list_has_text(&b->table->rows[tr].cells[tc].blocks, needle,
                                            depth + 1)) {
                        return true;
                    }
                }
            }
        }
    }
    return false;
}

static bool block_list_has_href(const struct block_list *list, const char *href,
                                int depth)
{
    if (depth > 16) {
        return false;
    }
    for (int i = 0; i < list->nblocks; i++) {
        const struct block *b = &list->blocks[i];
        for (int r = 0; r < b->nruns; r++) {
            if (b->runs[r].href != NULL && strcmp(b->runs[r].href, href) == 0) {
                return true;
            }
        }
        if (block_list_has_href(&b->children, href, depth + 1)) {
            return true;
        }
        if (b->table != NULL) {
            for (int tr = 0; tr < b->table->nrows; tr++) {
                for (int tc = 0; tc < b->table->rows[tr].ncells; tc++) {
                    if (block_list_has_href(&b->table->rows[tr].cells[tc].blocks, href,
                                            depth + 1)) {
                        return true;
                    }
                }
            }
        }
    }
    return false;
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

static bool has_rect_color(const struct layout *l, uint32_t rgb)
{
    for (int i = 0; i < l->nops; i++) {
        if (l->ops[i].type == OP_RECT && l->ops[i].color == rgb) {
            return true;
        }
    }
    return false;
}

static bool has_hline_color(const struct layout *l, uint32_t rgb)
{
    for (int i = 0; i < l->nops; i++) {
        if (l->ops[i].type == OP_HLINE && l->ops[i].color == rgb) {
            return true;
        }
    }
    return false;
}

static double channel_lum(uint32_t c)
{
    double v = (double)(c & 0xff) / 255.0;
    return v <= 0.04045 ? v / 12.92 : pow((v + 0.055) / 1.055, 2.4);
}

static double theme_contrast(uint32_t a, uint32_t b)
{
    double la = 0.2126 * channel_lum(a >> 16) + 0.7152 * channel_lum(a >> 8) +
                0.0722 * channel_lum(a);
    double lb = 0.2126 * channel_lum(b >> 16) + 0.7152 * channel_lum(b >> 8) +
                0.0722 * channel_lum(b);
    if (la < lb) {
        double t = la;
        la = lb;
        lb = t;
    }
    return (la + 0.05) / (lb + 0.05);
}

static void test_theme_table_and_settings(void)
{
    assert(ui_theme_count() == 40);
    const struct ui_theme *def = ui_theme_at(0);
    assert(def != NULL && strcmp(def->name, "Default") == 0);
    assert(!def->override_page_colors);
    assert(strcmp(ui_theme_name(0), "Default") == 0);
    int dracula = ui_theme_find("Dracula");
    int nord = ui_theme_find("Nord");
    assert(dracula > 0 && nord > 0 && dracula != nord);
    const struct ui_theme *d = ui_theme_at(dracula);
    assert(d->override_page_colors);
    assert(strcmp(d->name, "Dracula") == 0);
    assert(ui_theme_find("No Such Theme") == 0);
    for (int i = 0; i < ui_theme_count(); i++) {
        const struct ui_theme *t = ui_theme_at(i);
        assert(t->name != NULL && t->name[0] != '\0');
        assert(theme_contrast(t->text, t->page_bg) >= 2.0);
        assert(theme_contrast(t->chrome_text, t->chrome_bg) >= 3.0);
    }

    remove(DATA_DIR "/settings.txt");
    struct navinet_settings s;
    settings_load(&s);
    assert(s.images_enabled);
    assert(s.text_size == TEXT_SIZE_NORMAL);
    assert(s.font_family == FONT_FAMILY_TERMINUS);
    assert(s.theme_index == 0);

    s.images_enabled = false;
    s.text_size = TEXT_SIZE_LARGE;
    s.font_family = FONT_FAMILY_BIGBLUE_TERM;
    s.theme_index = dracula;
    settings_save(&s);
    struct navinet_settings loaded;
    settings_load(&loaded);
    assert(!loaded.images_enabled);
    assert(loaded.text_size == TEXT_SIZE_LARGE);
    assert(loaded.font_family == FONT_FAMILY_BIGBLUE_TERM);
    assert(loaded.theme_index == dracula);
    assert(!settings_images_enabled());
    assert(settings_text_size() == TEXT_SIZE_LARGE);
    assert(settings_font_family() == FONT_FAMILY_BIGBLUE_TERM);
    assert(settings_theme_index() == dracula);

    settings_set_font_family(FONT_FAMILY_PROGGY_CLEAN);
    assert(settings_font_family() == FONT_FAMILY_PROGGY_CLEAN);
    assert(settings_theme_index() == dracula);
    assert(settings_text_size() == TEXT_SIZE_LARGE);
    assert(!settings_images_enabled());
}

static void test_start_page_settings(void)
{
    remove(DATA_DIR "/settings.txt");
    struct navinet_settings s;
    settings_load(&s);
    s.images_enabled = false;
    s.text_size = TEXT_SIZE_COMPACT;
    s.font_family = FONT_FAMILY_BIGBLUE_TERM;
    s.theme_index = ui_theme_find("Dracula");
    settings_save(&s);

    struct document *doc = start_page_document();
    assert(doc != NULL);
    assert(doc->nforms == 2);
    assert(find_form_action(doc, "http://frogfind.com/") != NULL);
    struct form *settings_form = find_form_action(doc, "navinet://settings");
    assert(settings_form != NULL);
    struct form_control *font = find_control(settings_form, "font");
    struct form_control *size = find_control(settings_form, "text_size");
    struct form_control *images = find_control(settings_form, "images");
    struct form_control *apply = find_submit(settings_form);
    assert(font && font->kind == FC_SELECT);
    assert(size && size->kind == FC_SELECT);
    assert(images && images->kind == FC_SELECT);
    assert(apply && strcmp(form_control_label(apply), "Apply") == 0);
    assert(strcmp(form_control_selected_value(font), "2") == 0);
    assert(strcmp(form_control_selected_value(size), "0") == 0);
    assert(strcmp(form_control_selected_value(images), "0") == 0);
    assert(block_list_has_text(&doc->body, "Current theme: Dracula", 0));
    int nord = ui_theme_find("Nord");
    char href[64];
    snprintf(href, sizeof(href), "navinet://settings?theme=%d", nord);
    assert(block_list_has_href(&doc->body, href, 0));
    doc_free(doc);
    remove(DATA_DIR "/settings.txt");
}

static int find_control_op(const struct browser *b, const struct form_control *control)
{
    for (int i = 0; i < b->layout.nops; i++) {
        if (b->layout.ops[i].type == OP_CONTROL && b->layout.ops[i].control == control) {
            return i;
        }
    }
    return -1;
}

static void click_control(struct browser *b, const struct form_control *control, double now)
{
    int idx = find_control_op(b, control);
    assert(idx >= 0);
    const struct draw_op *op = &b->layout.ops[idx];
    int scroll = op->y - 30;
    if (scroll < 0) {
        scroll = 0;
    }
    browser_set_scroll(b, scroll);
    idx = find_control_op(b, control);
    op = &b->layout.ops[idx];
    b->pointer_x = op->x + op->w / 2 - b->viewport_x;
    b->pointer_y = op->y + op->h / 2 - b->scroll_y;
    browser_tick(b, now);
    assert(b->hover_control_op == idx);
    send_key(b, NK_A, true, now + 0.01);
    send_key(b, NK_A, false, now + 0.02);
}

static void click_href(struct browser *b, const char *href, double now)
{
    int idx = -1;
    for (int i = 0; i < b->layout.nops; i++) {
        const struct draw_op *op = &b->layout.ops[i];
        if (op->type == OP_TEXT && op->href != NULL && strcmp(op->href, href) == 0) {
            idx = i;
            break;
        }
    }
    assert(idx >= 0);
    const struct draw_op *op = &b->layout.ops[idx];
    browser_set_scroll(b, op->y - b->viewport_h / 2);
    op = &b->layout.ops[idx];
    b->pointer_x = op->x + op->w / 2 - b->viewport_x;
    b->pointer_y = op->y - op->font->ascent + 2 - b->scroll_y;
    browser_tick(b, now);
    assert(b->hover_href != NULL && strcmp(b->hover_href, href) == 0);
    send_key(b, NK_A, true, now + 0.01);
    send_key(b, NK_A, false, now + 0.02);
}

static void test_browser_settings_apply(void)
{
    remove(DATA_DIR "/settings.txt");
    struct document *doc = start_page_document();
    struct browser b;
    browser_init(&b, doc, 640, 480);
    assert(b.font_family == FONT_FAMILY_TERMINUS);
    assert(b.text_size == TEXT_SIZE_NORMAL);
    assert(b.images_enabled);
    assert(b.theme_index == 0);

    struct form *settings_form = find_form_action(doc, "navinet://settings");
    assert(settings_form != NULL);
    struct form_control *font = find_control(settings_form, "font");
    struct form_control *size = find_control(settings_form, "text_size");
    struct form_control *images = find_control(settings_form, "images");
    struct form_control *apply = find_submit(settings_form);
    form_control_select_option(font, 3);
    form_control_set_value(font, "3");
    form_control_select_option(size, 2);
    form_control_set_value(size, "2");
    form_control_select_option(images, 1);
    form_control_set_value(images, "0");
    click_control(&b, apply, 1.0);
    assert(b.font_family == FONT_FAMILY_DEPARTURE_MONO);
    assert(b.text_size == TEXT_SIZE_LARGE);
    assert(!b.images_enabled);
    assert(b.theme_index == 0);
    char pending[BROWSER_URL_MAX];
    assert(browser_take_pending(&b, pending, sizeof(pending)));
    assert(strcmp(pending, "navinet://start") == 0);
    assert(settings_font_family() == FONT_FAMILY_DEPARTURE_MONO);
    assert(settings_text_size() == TEXT_SIZE_LARGE);
    assert(!settings_images_enabled());
    assert(settings_theme_index() == 0);
    browser_free(&b);

    /* Click an internal theme link on a fresh start page. */
    doc = start_page_document();
    browser_init(&b, doc, 640, 480);
    int nord = ui_theme_find("Nord");
    char href[64];
    snprintf(href, sizeof(href), "navinet://settings?theme=%d", nord);
    click_href(&b, href, 2.0);
    assert(b.theme_index == nord);
    assert(settings_theme_index() == nord);
    assert(strstr(b.status, "Settings saved") != NULL);
    assert(browser_take_pending(&b, pending, sizeof(pending)));
    assert(strcmp(pending, "navinet://start") == 0);
    browser_free(&b);
    remove(DATA_DIR "/settings.txt");
}

static struct document *make_theme_test_doc(void)
{
    struct document *doc = doc_create("Theme Colors", "https://example.com/");
    doc->bg_color = DOC_COLOR_SET | 0x0000ffu;
    doc->text_color = DOC_COLOR_SET | 0x00ff00u;
    doc->link_color = DOC_COLOR_SET | 0xff0000u;
    doc_add_text(doc, BLOCK_P, STYLE_BODY, "PlainWord");
    doc_add_text(doc, BLOCK_P, STYLE_MUTED, "MutedWord");
    doc_add_text(doc, BLOCK_H2, STYLE_BODY, "HeadingWord");
    struct block *b = doc_add_block(doc, BLOCK_P);
    block_add_styled_run(b, "LinkWord", STYLE_LINK, 0, true, "https://example.com/x");
    b = doc_add_block(doc, BLOCK_P);
    block_add_styled_run(b, "FontWord", STYLE_BODY, DOC_COLOR_SET | 0x123456u, false, NULL);
    doc_add_text(doc, BLOCK_PRE, STYLE_CODE, "PreWord");
    doc_add_block(doc, BLOCK_HR);

    struct block *tblock = doc_add_block(doc, BLOCK_TABLE);
    struct table *table = table_create();
    assert(table != NULL);
    table->bg_color = DOC_COLOR_SET | 0x00abcdefu;
    struct table_row *row = table_add_row(table);
    struct table_cell *cell = table_row_add_cell(row);
    cell->bg_color = DOC_COLOR_SET | 0x00feddccu;
    struct block *cell_block = block_list_add(&cell->blocks, BLOCK_P);
    block_add_run(cell_block, "TableCellWord", STYLE_BODY);
    tblock->table = table;
    return doc;
}

static void test_theme_layout_override(void)
{
    struct document *doc = make_theme_test_doc();
    int dracula_idx = ui_theme_find("Dracula");
    const struct ui_theme *dracula = ui_theme_at(dracula_idx);
    const struct ui_theme *def = ui_theme_default();

    struct layout l;
    layout_init(&l);
    struct layout_options opts = {
        .text_size = TEXT_SIZE_NORMAL,
        .font_family = FONT_FAMILY_TERMINUS,
        .theme = def,
    };
    layout_document_opts(doc, 0, 0, 400, &opts, &l);
    assert(find_text_op(&l, "PlainWord")->color == 0x0000ff00u);
    assert(find_text_op(&l, "FontWord")->color == 0x00123456u);
    assert(find_text_op(&l, "LinkWord")->color == 0x00ff0000u);
    assert(find_text_op(&l, "MutedWord")->color == def->muted);
    assert(find_text_op(&l, "HeadingWord")->color == 0x0000ff00u);
    assert(has_rect_color(&l, def->pre_bg));
    assert(has_rect_color(&l, 0x00abcdefu));
    assert(has_rect_color(&l, 0x00feddccu));
    assert(has_hline_color(&l, def->pre_border));
    assert(has_hline_color(&l, def->rule));
    layout_free(&l);

    layout_init(&l);
    opts.theme = dracula;
    layout_document_opts(doc, 0, 0, 400, &opts, &l);
    assert(find_text_op(&l, "PlainWord")->color == dracula->text);
    assert(find_text_op(&l, "FontWord")->color == dracula->text);
    assert(find_text_op(&l, "LinkWord")->color == dracula->link);
    assert(find_text_op(&l, "MutedWord")->color == dracula->muted);
    assert(find_text_op(&l, "HeadingWord")->color == dracula->accent);
    assert(has_rect_color(&l, dracula->pre_bg));
    assert(!has_rect_color(&l, 0x00abcdefu));
    assert(!has_rect_color(&l, 0x00feddccu));
    assert(has_hline_color(&l, dracula->pre_border));
    assert(has_hline_color(&l, dracula->rule));
    layout_free(&l);
    doc_free(doc);
}

static void test_browser_theme_colors(void)
{
    remove(DATA_DIR "/settings.txt");
    int nord_idx = ui_theme_find("Nord");
    const struct ui_theme *nord = ui_theme_at(nord_idx);
    const struct ui_theme *def = ui_theme_default();
    struct navinet_settings s;
    settings_load(&s);
    s.theme_index = nord_idx;
    settings_save(&s);

    struct document *doc = doc_create("Theme Pixel", "https://example.com/");
    doc->bg_color = DOC_COLOR_SET | 0xff0000u;
    doc_add_text(doc, BLOCK_P, STYLE_BODY, "Hello");
    struct browser b;
    browser_init(&b, doc, 640, 480);
    uint32_t *pixels = dmfm_calloc(640 * 480, sizeof(uint32_t));
    assert(pixels != NULL);
    struct canvas canvas;
    canvas_init(&canvas, pixels, 640, 480);
    browser_render(&b, &canvas);
    int empty_y = b.viewport_y + b.viewport_h - 4;
    assert(pixels[empty_y * 640 + 300] == nord->page_bg);
    assert(pixels[0 * 640 + 0] == nord->chrome_bg);
    assert(pixels[(480 - 20 + 3) * 640 + 1] == nord->chrome_bg);
    DMFM_FREE(pixels);
    browser_free(&b);

    /* Default theme keeps site body background and default chrome. */
    settings_set_theme_index(0);
    doc = doc_create("Default Pixel", "https://example.com/");
    doc->bg_color = DOC_COLOR_SET | 0xff0000u;
    doc_add_text(doc, BLOCK_P, STYLE_BODY, "Hello");
    browser_init(&b, doc, 640, 480);
    pixels = dmfm_calloc(640 * 480, sizeof(uint32_t));
    assert(pixels != NULL);
    canvas_init(&canvas, pixels, 640, 480);
    browser_render(&b, &canvas);
    assert(pixels[empty_y * 640 + 300] == 0x00ff0000u);
    assert(pixels[0 * 640 + 0] == def->chrome_bg);
    DMFM_FREE(pixels);
    browser_free(&b);
    remove(DATA_DIR "/settings.txt");
}

int main(void)
{
    setenv("NAVINET_DATA_DIR", DATA_DIR, 1);
    test_theme_table_and_settings();
    test_start_page_settings();
    test_browser_settings_apply();
    test_theme_layout_override();
    test_browser_theme_colors();
    printf("test_theme: ok\n");
    return 0;
}
