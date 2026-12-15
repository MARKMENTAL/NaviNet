#include "ui/start_page.h"

#include "form/form.h"
#include "platform/log.h"
#include "ui/bookmarks.h"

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

struct document *start_page_document(void)
{
    struct document *doc = doc_create("NaviNet - Start", "navinet://start");
    if (doc == NULL) {
        log_error("cannot allocate start page document");
        return NULL;
    }

    add_text(doc, BLOCK_H1, STYLE_BODY, "NaviNet");
    add_text(doc, BLOCK_CENTER, STYLE_MUTED,
             "A small HTML 3.2 browser for the Miyoo Mini Plus");
    doc_add_block(doc, BLOCK_HR);

    add_text(doc, BLOCK_H2, STYLE_BODY, "Search");
    struct form *form = doc_add_form(doc);
    if (form != NULL) {
        form_set_action(form, "http://frogfind.com/");
        form_set_method(form, "get");
        struct form_control *q = form_add_control(form, FC_TEXT);
        if (q != NULL) {
            form_control_set_name(q, "q");
            form_control_set_value(q, "");
            form_control_set_default_value(q, "");
            q->size = 20;
        }
        struct form_control *submit = form_add_control(form, FC_SUBMIT);
        if (submit != NULL) {
            form_control_set_value(submit, "Search");
            form_control_set_default_value(submit, "Search");
            form_control_set_label(submit, "Search");
        }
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
    add_quick_link(doc, "info.cern.ch",
                   "http://info.cern.ch/hypertext/WWW/TheProject.html");
    doc_add_block(doc, BLOCK_HR);
    char footer[96];
    snprintf(footer, sizeof(footer), "NaviNet %s · 640×480 · Terminus 4.49.1",
             NAVINET_VERSION);
    add_text(doc, BLOCK_CENTER, STYLE_MUTED, footer);

    return doc;
}
