#include "ui/start_page.h"

#include "form/form.h"
#include "platform/log.h"
#include "ui/bookmarks.h"
#include "ui/settings.h"
#include "ui/theme.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef NAVINET_VERSION
#define NAVINET_VERSION "dev"
#endif

static const char *own(struct document *doc, const char *text)
{
    if (text == NULL) {
        text = "";
    }
    return doc_strdup_len(doc, text, strlen(text));
}

static void add_text(struct document *doc, enum block_kind kind, enum text_style style,
                     const char *text)
{
    const char *copy = own(doc, text);
    if (copy != NULL) {
        doc_add_text(doc, kind, style, copy);
    }
}

static void add_link_block(struct document *doc, enum block_kind kind,
                           const char *title, const char *url)
{
    const char *title_copy = own(doc, title != NULL && title[0] != '\0' ? title : url);
    const char *url_copy = own(doc, url);
    if (title_copy == NULL || url_copy == NULL) {
        return;
    }
    struct block *block = doc_add_block(doc, kind);
    if (block != NULL) {
        block_add_styled_run(block, title_copy, STYLE_LINK, 0, true, url_copy);
    }
}

static void add_quick_link(struct document *doc, const char *title, const char *url)
{
    add_link_block(doc, BLOCK_LIST, title, url);
}

static struct form_control *add_select_control(struct form *form, const char *name,
                                                const char *const *labels,
                                                const char *const *values, int count,
                                                int selected)
{
    struct form_control *control = form_add_control(form, FC_SELECT);
    if (control == NULL) {
        return NULL;
    }
    form_control_set_name(control, name);
    for (int i = 0; i < count; i++) {
        form_control_add_option(control, labels[i], values[i]);
    }
    if (selected < 0 || selected >= count) {
        selected = 0;
    }
    form_control_select_option(control, selected);
    for (int i = 0; i < control->noptions; i++) {
        control->options[i].default_selected = control->options[i].selected;
    }
    form_control_set_value(control, values[selected]);
    form_control_set_default_value(control, values[selected]);
    return control;
}

static struct form_control *add_text_input(struct form *form, const char *name,
                                           int size)
{
    struct form_control *control = form_add_control(form, FC_TEXT);
    if (control == NULL) {
        return NULL;
    }
    form_control_set_name(control, name);
    form_control_set_value(control, "");
    form_control_set_default_value(control, "");
    control->size = size;
    return control;
}

static struct form_control *add_submit(struct form *form, const char *label)
{
    struct form_control *control = form_add_control(form, FC_SUBMIT);
    if (control == NULL) {
        return NULL;
    }
    form_control_set_value(control, label);
    form_control_set_default_value(control, label);
    form_control_set_label(control, label);
    return control;
}

static void add_settings_form(struct document *doc, const struct navinet_settings *settings)
{
    static const char *const font_labels[] = {
        "Terminus",
        "ProggyClean CE Nerd",
        "BigBlueTermPlus Nerd",
        "DepartureMono Nerd",
    };
    static const char *const font_values[] = {"0", "1", "2", "3"};
    static const char *const size_labels[] = {"Compact", "Normal", "Large"};
    static const char *const size_values[] = {"0", "1", "2"};
    static const char *const image_labels[] = {"On", "Off"};
    static const char *const image_values[] = {"1", "0"};

    add_text(doc, BLOCK_H2, STYLE_BODY, "Settings");
    struct form *form = doc_add_form(doc);
    if (form != NULL) {
        form_set_action(form, "navinet://settings");
        form_set_method(form, "get");

        int font_sel = (int)settings->font_family;
        if (font_sel < 0 || font_sel > 3) {
            font_sel = 0;
        }
        struct form_control *font = add_select_control(
            form, "font", font_labels, font_values, 4, font_sel);
        struct form_control *size = add_select_control(
            form, "text_size", size_labels, size_values, 3, (int)settings->text_size);
        struct form_control *images = add_select_control(
            form, "images", image_labels, image_values, 2,
            settings->images_enabled ? 0 : 1);
        struct form_control *apply = add_submit(form, "Apply");

        struct block *row = doc_add_block(doc, BLOCK_P);
        if (row != NULL) {
            block_add_run(row, "Font: ", STYLE_BODY);
            block_add_control_run(row, font);
        }
        row = doc_add_block(doc, BLOCK_P);
        if (row != NULL) {
            block_add_run(row, "Text size: ", STYLE_BODY);
            block_add_control_run(row, size);
        }
        row = doc_add_block(doc, BLOCK_P);
        if (row != NULL) {
            block_add_run(row, "Images: ", STYLE_BODY);
            block_add_control_run(row, images);
            block_add_run(row, " ", STYLE_BODY);
            block_add_control_run(row, apply);
        }
    }
    add_text(doc, BLOCK_P, STYLE_MUTED,
             "Apply saves font, text size and image settings. "
             "Choose a theme below to recolor the page, header and footer.");
}

static void add_theme_links(struct document *doc, int current_theme)
{
    char current[160];
    snprintf(current, sizeof(current), "Current theme: %s",
             ui_theme_name(current_theme));
    add_text(doc, BLOCK_P, STYLE_MUTED, current);

    struct block *table_block = doc_add_block(doc, BLOCK_TABLE);
    if (table_block == NULL) {
        return;
    }
    struct table *table = doc_table_create(doc);
    if (table == NULL) {
        return;
    }
    table->border = 0;
    table->cellpadding = 1;
    table->cellspacing = 0;
    table->width_pct = 100;
    table_block->table = table;

    int count = ui_theme_count();
    for (int base = 0; base < count; base += 2) {
        struct table_row *row = table_add_row(table);
        if (row == NULL) {
            break;
        }
        for (int col = 0; col < 2 && base + col < count; col++) {
            int idx = base + col;
            struct table_cell *cell = table_row_add_cell(row);
            if (cell == NULL) {
                continue;
            }
            struct block *line = block_list_add(&cell->blocks, BLOCK_P);
            if (line == NULL) {
                continue;
            }
            const char *name = ui_theme_name(idx);
            const char *copy = own(doc, name);
            if (idx == current_theme) {
                block_add_run(line, copy, STYLE_BOLD);
            } else {
                char href_buf[64];
                snprintf(href_buf, sizeof(href_buf), "navinet://settings?theme=%d", idx);
                const char *href = own(doc, href_buf);
                if (href != NULL) {
                    block_add_styled_run(line, copy, STYLE_LINK, 0, true, href);
                }
            }
        }
    }
}

struct document *start_page_document(void)
{
    struct navinet_settings settings;
    settings_load(&settings);

    struct document *doc = doc_create("NaviNet - Start", "navinet://start");
    if (doc == NULL) {
        log_error("cannot allocate start page document");
        return NULL;
    }

    add_text(doc, BLOCK_H1, STYLE_BODY, "NaviNet");
    add_text(doc, BLOCK_CENTER, STYLE_MUTED,
             "A Pocket PC-spirited browser for the retro web");
    doc_add_block(doc, BLOCK_HR);

    add_text(doc, BLOCK_H2, STYLE_BODY, "Search");
    struct form *form = doc_add_form(doc);
    if (form != NULL) {
        form_set_action(form, "http://frogfind.com/");
        form_set_method(form, "get");
        struct form_control *q = add_text_input(form, "q", 20);
        struct form_control *submit = add_submit(form, "Search");
        struct block *search = doc_add_block(doc, BLOCK_P);
        if (search != NULL) {
            block_add_run(search, "Search FrogFind: ", STYLE_BODY);
            block_add_control_run(search, q);
            block_add_run(search, " ", STYLE_BODY);
            block_add_control_run(search, submit);
        }
    }
    add_text(doc, BLOCK_P, STYLE_MUTED,
             "FrogFind returns lightweight pages for the vintage web. "
             "Searches are sent as a GET request to frogfind.com.");
    doc_add_block(doc, BLOCK_HR);

    add_settings_form(doc, &settings);
    doc_add_block(doc, BLOCK_HR);

    add_text(doc, BLOCK_H2, STYLE_BODY, "Bookmarks");
    struct bookmark_list bookmarks;
    bookmarks_init(&bookmarks);
    bookmarks_load(&bookmarks);
    if (bookmarks.count == 0) {
        add_text(doc, BLOCK_P, STYLE_MUTED,
                 "No bookmarks yet. Open a page and press SELECT+A to bookmark it.");
    } else {
        for (int i = 0; i < bookmarks.count; i++) {
            const struct bookmark *bm = &bookmarks.items[i];
            add_link_block(doc, BLOCK_LIST, bm->title, bm->url);
        }
        add_text(doc, BLOCK_P, STYLE_MUTED,
                 "Press SELECT+A on a page to add or remove its bookmark.");
    }
    bookmarks_free(&bookmarks);
    doc_add_block(doc, BLOCK_HR);

    add_text(doc, BLOCK_H2, STYLE_BODY, "Quick links");
    add_quick_link(doc, "FrogFind", "http://frogfind.com/");
    add_quick_link(doc, "Hacker News", "https://news.ycombinator.com/");
    add_quick_link(doc, "Example", "https://example.com/");
    add_quick_link(doc, "CRustScript Playground", "navinet://playground");
    add_quick_link(doc, "info.cern.ch",
                   "http://info.cern.ch/hypertext/WWW/TheProject.html");
    doc_add_block(doc, BLOCK_HR);

    add_text(doc, BLOCK_H2, STYLE_BODY, "Themes");
    add_theme_links(doc, settings.theme_index);
    doc_add_block(doc, BLOCK_HR);

    char footer[96];
    snprintf(footer, sizeof(footer), "NaviNet %s · 640×480 · Terminus 4.49.1",
             NAVINET_VERSION);
    add_text(doc, BLOCK_CENTER, STYLE_MUTED, footer);

    return doc;
}
