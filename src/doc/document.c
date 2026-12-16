#include "platform/dmfm.h"
#include "doc/document.h"

#include "form/form.h"
#include "image/image.h"

#include <stdlib.h>
#include <string.h>

static int grow(void **items, int *capacity, int count, size_t item_size)
{
    if (count < *capacity) {
        return 0;
    }
    int new_capacity = *capacity == 0 ? 8 : *capacity * 2;
    void *p = dmfm_realloc(*items, (size_t)new_capacity * item_size);
    if (p == NULL) {
        return -1;
    }
    *items = p;
    *capacity = new_capacity;
    return 0;
}

struct document *doc_create(const char *title, const char *url)
{
    struct document *doc = dmfm_calloc(1, sizeof(*doc));
    if (doc == NULL) {
        return NULL;
    }
    doc->title = title;
    doc->url = url;
    return doc;
}

static void block_list_free(struct block_list *list);
static void table_free(struct table *table);

static void block_list_free(struct block_list *list)
{
    if (list == NULL) {
        return;
    }
    for (int i = 0; i < list->nblocks; i++) {
        DMFM_FREE(list->blocks[i].runs);
        block_list_free(&list->blocks[i].children);
        table_free(list->blocks[i].table);
    }
    DMFM_FREE(list->blocks);
    list->blocks = NULL;
    list->nblocks = 0;
    list->capacity = 0;
}

static void table_free(struct table *table)
{
    if (table == NULL) {
        return;
    }
    for (int r = 0; r < table->nrows; r++) {
        struct table_row *row = &table->rows[r];
        for (int c = 0; c < row->ncells; c++) {
            block_list_free(&row->cells[c].blocks);
        }
        DMFM_FREE(row->cells);
    }
    DMFM_FREE(table->rows);
    block_list_free(&table->caption);
    DMFM_FREE(table);
}

struct table *table_create(void)
{
    struct table *table = dmfm_calloc(1, sizeof(*table));
    if (table == NULL) {
        return NULL;
    }
    table->cellpadding = 1;
    table->cellspacing = 2;
    table->align = HALIGN_LEFT;
    return table;
}

struct table_row *table_add_row(struct table *table)
{
    if (table == NULL) {
        return NULL;
    }
    if (table->nrows >= table->capacity) {
        int cap = table->capacity == 0 ? 4 : table->capacity * 2;
        struct table_row *p = dmfm_realloc(table->rows, (size_t)cap * sizeof(*p));
        if (p == NULL) {
            return NULL;
        }
        table->rows = p;
        table->capacity = cap;
    }
    struct table_row *row = &table->rows[table->nrows++];
    dmfm_memset(row, 0, sizeof(*row));
    return row;
}

struct table_cell *table_row_add_cell(struct table_row *row)
{
    if (row == NULL) {
        return NULL;
    }
    if (row->ncells >= row->capacity) {
        int cap = row->capacity == 0 ? 4 : row->capacity * 2;
        struct table_cell *p = dmfm_realloc(row->cells, (size_t)cap * sizeof(*p));
        if (p == NULL) {
            return NULL;
        }
        row->cells = p;
        row->capacity = cap;
    }
    struct table_cell *cell = &row->cells[row->ncells++];
    dmfm_memset(cell, 0, sizeof(*cell));
    cell->colspan = 1;
    cell->rowspan = 1;
    cell->align = HALIGN_LEFT;
    cell->valign = VALIGN_TOP;
    return cell;
}

void doc_free(struct document *doc)
{
    if (doc == NULL) {
        return;
    }
    block_list_free(&doc->body);
    for (int i = 0; i < doc->nowned; i++) {
        DMFM_FREE(doc->owned[i]);
    }
    DMFM_FREE(doc->owned);
    for (int i = 0; i < doc->nimages; i++) {
        image_free(doc->images[i]);
    }
    DMFM_FREE(doc->images);
    for (int i = 0; i < doc->nforms; i++) {
        form_free(doc->forms[i]);
    }
    DMFM_FREE(doc->forms);
    DMFM_FREE(doc);
}

const char *doc_strdup_len(struct document *doc, const char *text, size_t len)
{
    if (doc == NULL || text == NULL) {
        return NULL;
    }
    if (grow((void **)&doc->owned, &doc->owned_capacity, doc->nowned,
             sizeof(char *)) != 0) {
        return NULL;
    }
    char *copy = dmfm_malloc(len + 1);
    if (copy == NULL) {
        return NULL;
    }
    dmfm_memcpy(copy, text, len);
    copy[len] = '\0';
    doc->owned[doc->nowned++] = copy;
    return copy;
}

struct block *block_list_add(struct block_list *list, enum block_kind kind)
{
    if (list == NULL) {
        return NULL;
    }
    if (grow((void **)&list->blocks, &list->capacity, list->nblocks,
             sizeof(*list->blocks)) != 0) {
        return NULL;
    }
    struct block *b = &list->blocks[list->nblocks++];
    dmfm_memset(b, 0, sizeof(*b));
    b->kind = kind;
    return b;
}

struct block *doc_add_block(struct document *doc, enum block_kind kind)
{
    if (doc == NULL) {
        return NULL;
    }
    return block_list_add(&doc->body, kind);
}

static struct text_run *add_run_slot(struct block *block)
{
    if (block == NULL) {
        return NULL;
    }
    if (grow((void **)&block->runs, &block->capacity, block->nruns,
             sizeof(*block->runs)) != 0) {
        return NULL;
    }
    struct text_run *run = &block->runs[block->nruns++];
    dmfm_memset(run, 0, sizeof(*run));
    return run;
}

void block_add_run(struct block *block, const char *text, enum text_style style)
{
    block_add_styled_run(block, text, style, 0, false, NULL);
}

void block_add_styled_run(struct block *block, const char *text, enum text_style style,
                          uint32_t color, bool underline, const char *href)
{
    if (text == NULL) {
        return;
    }
    struct text_run *run = add_run_slot(block);
    if (run == NULL) {
        return;
    }
    run->text = text;
    run->style = style;
    run->href = href;
    run->color = color;
    run->underline = underline;
}

void block_add_image_run(struct block *block, const struct image *image, const char *href)
{
    if (image == NULL) {
        return;
    }
    struct text_run *run = add_run_slot(block);
    if (run == NULL) {
        return;
    }
    run->image = image;
    run->href = href;
    run->style = href != NULL ? STYLE_LINK : STYLE_BODY;
}

void block_add_control_run(struct block *block, const struct form_control *control)
{
    if (control == NULL) {
        return;
    }
    struct text_run *run = add_run_slot(block);
    if (run == NULL) {
        return;
    }
    run->control = control;
    run->style = STYLE_BODY;
}

struct block *doc_add_text(struct document *doc, enum block_kind kind,
                           enum text_style style, const char *text)
{
    struct block *b = doc_add_block(doc, kind);
    if (b != NULL) {
        block_add_run(b, text, style);
    }
    return b;
}

struct image *doc_add_image(struct document *doc)
{
    if (doc == NULL) {
        return NULL;
    }
    if (grow((void **)&doc->images, &doc->images_capacity, doc->nimages,
             sizeof(*doc->images)) != 0) {
        return NULL;
    }
    struct image *img = image_create();
    if (img == NULL) {
        return NULL;
    }
    doc->images[doc->nimages++] = img;
    return img;
}

struct form *doc_add_form(struct document *doc)
{
    if (doc == NULL) {
        return NULL;
    }
    if (grow((void **)&doc->forms, &doc->forms_capacity, doc->nforms,
             sizeof(*doc->forms)) != 0) {
        return NULL;
    }
    struct form *form = form_create();
    if (form == NULL) {
        return NULL;
    }
    doc->forms[doc->nforms++] = form;
    return form;
}
