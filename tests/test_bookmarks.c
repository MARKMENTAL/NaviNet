#include "canvas/canvas.h"
#include "doc/document.h"
#include "form/form.h"
#include "layout/layout.h"
#include "ui/bookmarks.h"
#include "ui/browser.h"
#include "ui/start_page.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DATA_DIR "build/host/bookmark-data"
#define BOOKMARK_FILE DATA_DIR "/bookmarks.txt"

static void send_key(struct browser *b, enum navinet_key key, bool pressed, double now)
{
    struct key_event ev;
    ev.key = key;
    ev.code = 0;
    ev.pressed = pressed;
    browser_handle_key(b, &ev, now);
}

static struct form_control *find_control_by_name(struct form *form, const char *name)
{
    for (int i = 0; i < form->ncontrols; i++) {
        struct form_control *control = form->controls[i];
        if (control->name != NULL && strcmp(control->name, name) == 0) {
            return control;
        }
    }
    return NULL;
}

static struct form_control *find_control_kind(struct form *form,
                                              enum form_control_kind kind)
{
    for (int i = 0; i < form->ncontrols; i++) {
        if (form->controls[i]->kind == kind) {
            return form->controls[i];
        }
    }
    return NULL;
}

static bool doc_has_text(const struct document *doc, const char *needle)
{
    for (int i = 0; i < doc->body.nblocks; i++) {
        const struct block *b = &doc->body.blocks[i];
        for (int r = 0; r < b->nruns; r++) {
            const char *text = b->runs[r].text;
            if (text != NULL && strstr(text, needle) != NULL) {
                return true;
            }
        }
    }
    return false;
}

static bool doc_has_link(const struct document *doc, const char *href)
{
    for (int i = 0; i < doc->body.nblocks; i++) {
        const struct block *b = &doc->body.blocks[i];
        for (int r = 0; r < b->nruns; r++) {
            const char *h = b->runs[r].href;
            if (h != NULL && strcmp(h, href) == 0) {
                return true;
            }
        }
    }
    return false;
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

static void click_control(struct browser *b, const struct form_control *control, double now)
{
    int idx = find_control_op(b, control);
    assert(idx >= 0);
    const struct draw_op *op = &b->layout.ops[idx];
    b->pointer_x = op->x + op->w / 2 - b->viewport_x;
    b->pointer_y = op->y + op->h / 2 - b->scroll_y;
    browser_tick(b, now);
    assert(b->hover_control_op == idx);
    send_key(b, NK_A, true, now + 0.01);
    send_key(b, NK_A, false, now + 0.02);
}

static void test_bookmark_storage(void)
{
    remove(BOOKMARK_FILE);
    struct bookmark_list list;
    bookmarks_init(&list);
    bookmarks_load(&list);
    assert(list.count == 0);
    assert(!bookmarks_contains(&list, "https://example.com/page"));
    bookmarks_free(&list);

    bookmarks_init(&list);
    int r = bookmarks_toggle(&list, "https://example.com/page", "Example\tPage\nTitle");
    assert(r == 1);
    assert(list.count == 1);
    assert(strcmp(list.items[0].url, "https://example.com/page") == 0);
    assert(strcmp(list.items[0].title, "Example Page Title") == 0);
    assert(bookmarks_contains(&list, "https://example.com/page"));
    assert(bookmarks_save(&list) == 0);
    bookmarks_free(&list);

    bookmarks_init(&list);
    bookmarks_load(&list);
    assert(list.count == 1);
    assert(strcmp(list.items[0].url, "https://example.com/page") == 0);
    assert(strcmp(list.items[0].title, "Example Page Title") == 0);
    r = bookmarks_toggle(&list, "https://example.net/", "");
    assert(r == 1);
    assert(list.count == 2);
    assert(strcmp(list.items[1].title, "https://example.net/") == 0);
    assert(bookmarks_save(&list) == 0);
    bookmarks_free(&list);

    bookmarks_init(&list);
    bookmarks_load(&list);
    r = bookmarks_toggle(&list, "https://example.com/page", "ignored");
    assert(r == 0);
    assert(list.count == 1);
    assert(!bookmarks_contains(&list, "https://example.com/page"));
    assert(bookmarks_save(&list) == 0);
    bookmarks_free(&list);

    bookmarks_init(&list);
    bookmarks_load(&list);
    assert(list.count == 1);
    assert(strcmp(list.items[0].url, "https://example.net/") == 0);
    bookmarks_free(&list);

    /* Malformed lines, duplicates, and entries beyond the cap are ignored. */
    FILE *f = fopen(BOOKMARK_FILE, "w");
    assert(f != NULL);
    fprintf(f, "\nhttps://a.example/\tAlpha\r\nhttps://b.example/\n"
               "bad url\tIgnored\nhttps://a.example/\tDuplicate\n");
    for (int i = 0; i < BOOKMARKS_MAX + 5; i++) {
        fprintf(f, "https://many.example/%d\tTitle %d\n", i, i);
    }
    fclose(f);

    bookmarks_init(&list);
    bookmarks_load(&list);
    assert(list.count == BOOKMARKS_MAX);
    assert(bookmarks_contains(&list, "https://a.example/"));
    assert(bookmarks_contains(&list, "https://b.example/"));
    assert(bookmarks_toggle(&list, "https://new.example/", "New") == -1);
    assert(list.count == BOOKMARKS_MAX);
    bookmarks_free(&list);
    remove(BOOKMARK_FILE);
}

static void test_start_page(void)
{
    remove(BOOKMARK_FILE);
    struct document *doc = start_page_document();
    assert(doc != NULL);
    assert(doc->url != NULL && strcmp(doc->url, "navinet://start") == 0);
    assert(doc->title != NULL && strcmp(doc->title, "NaviNet - Start") == 0);
    assert(doc->nforms == 2);
    struct form *form = NULL;
    for (int i = 0; i < doc->nforms; i++) {
        if (doc->forms[i]->action != NULL &&
            strcmp(doc->forms[i]->action, "http://frogfind.com/") == 0) {
            form = doc->forms[i];
        }
    }
    assert(form != NULL);
    assert(strcmp(form->method, "get") == 0);
    struct form_control *q = find_control_by_name(form, "q");
    assert(q != NULL && q->kind == FC_TEXT);
    struct form_control *submit = find_control_kind(form, FC_SUBMIT);
    assert(submit != NULL);
    assert(strcmp(form_control_label(submit), "Search") == 0);
    assert(doc_has_text(doc, "No bookmarks yet"));
    assert(doc_has_link(doc, "http://frogfind.com/"));

    struct layout l;
    layout_init(&l);
    layout_document(doc, 0, 0, 640 - 16, &l);
    int controls = 0;
    bool saw_q = false;
    bool saw_submit = false;
    for (int i = 0; i < l.nops; i++) {
        if (l.ops[i].type == OP_CONTROL) {
            controls++;
            if (l.ops[i].control == q) saw_q = true;
            if (l.ops[i].control == submit) saw_submit = true;
        }
    }
    assert(controls == 6 && saw_q && saw_submit);
    layout_free(&l);

    /* Submitting the generated start-page form goes to FrogFind. */
    form_control_set_value(q, "retro web");
    struct browser b;
    browser_init(&b, doc, 640, 480);
    click_control(&b, submit, 1.0);
    char pending[BROWSER_URL_MAX];
    assert(browser_take_pending(&b, pending, sizeof(pending)));
    assert(strcmp(pending, "http://frogfind.com/?q=retro+web") == 0);
    browser_free(&b);

    /* Saved bookmarks appear as links on the start page. */
    struct bookmark_list list;
    bookmarks_init(&list);
    assert(bookmarks_toggle(&list, "https://example.com/article",
                            "Example Article") == 1);
    assert(bookmarks_toggle(&list, "http://cern.example/", "CERN") == 1);
    assert(bookmarks_save(&list) == 0);
    bookmarks_free(&list);

    doc = start_page_document();
    assert(doc != NULL);
    assert(doc_has_text(doc, "Example Article"));
    assert(doc_has_text(doc, "CERN"));
    assert(doc_has_link(doc, "https://example.com/article"));
    assert(doc_has_link(doc, "http://cern.example/"));
    assert(!doc_has_text(doc, "No bookmarks yet"));
    doc_free(doc);
    remove(BOOKMARK_FILE);
}

static void test_browser_bookmark_toggle(void)
{
    remove(BOOKMARK_FILE);
    struct document *doc = doc_create("Bookmark Test", "https://example.org/page");
    assert(doc != NULL);
    struct block *link = doc_add_block(doc, BLOCK_P);
    block_add_styled_run(link, "Example link", STYLE_LINK, 0, true,
                         "https://example.org/other");

    struct browser b;
    browser_init(&b, doc, 640, 480);
    int link_op = -1;
    for (int i = 0; i < b.layout.nops; i++) {
        if (b.layout.ops[i].type == OP_TEXT && b.layout.ops[i].href != NULL) {
            link_op = i;
            break;
        }
    }
    assert(link_op >= 0);
    const struct draw_op *op = &b.layout.ops[link_op];
    b.pointer_x = op->x + op->w / 2 - b.viewport_x;
    b.pointer_y = op->y - op->font->ascent + 2 - b.scroll_y;
    browser_tick(&b, 1.0);
    assert(b.hover_href != NULL);

    send_key(&b, NK_SELECT, true, 2.0);
    send_key(&b, NK_A, true, 2.01);
    send_key(&b, NK_A, false, 2.02);
    send_key(&b, NK_SELECT, false, 2.03);
    assert(strstr(b.status, "Bookmark added") != NULL);
    char pending[BROWSER_URL_MAX];
    assert(!browser_take_pending(&b, pending, sizeof(pending)));

    struct bookmark_list list;
    bookmarks_init(&list);
    bookmarks_load(&list);
    assert(list.count == 1);
    assert(strcmp(list.items[0].url, "https://example.org/page") == 0);
    assert(strcmp(list.items[0].title, "Bookmark Test") == 0);
    bookmarks_free(&list);

    send_key(&b, NK_SELECT, true, 3.0);
    send_key(&b, NK_A, true, 3.01);
    send_key(&b, NK_A, false, 3.02);
    send_key(&b, NK_SELECT, false, 3.03);
    assert(strstr(b.status, "Bookmark removed") != NULL);
    bookmarks_init(&list);
    bookmarks_load(&list);
    assert(list.count == 0);
    bookmarks_free(&list);
    browser_free(&b);

    /* Internal pages cannot be bookmarked. */
    doc = doc_create("Start", "navinet://start");
    doc_add_text(doc, BLOCK_P, STYLE_BODY, "Start page");
    browser_init(&b, doc, 640, 480);
    send_key(&b, NK_SELECT, true, 4.0);
    send_key(&b, NK_A, true, 4.01);
    send_key(&b, NK_A, false, 4.02);
    send_key(&b, NK_SELECT, false, 4.03);
    assert(strstr(b.status, "Cannot bookmark") != NULL);
    bookmarks_init(&list);
    bookmarks_load(&list);
    assert(list.count == 0);
    bookmarks_free(&list);
    browser_free(&b);
}

int main(void)
{
    setenv("NAVINET_DATA_DIR", DATA_DIR, 1);
    test_bookmark_storage();
    test_start_page();
    test_browser_bookmark_toggle();
    printf("test_bookmarks: ok\n");
    return 0;
}
