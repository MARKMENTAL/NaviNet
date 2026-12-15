#include "doc/document.h"

#include <stdlib.h>
#include <string.h>

static int grow(void **items, int *capacity, int count, size_t item_size)
{
    if (count < *capacity) {
        return 0;
    }
    int new_capacity = *capacity == 0 ? 8 : *capacity * 2;
    void *p = realloc(*items, (size_t)new_capacity * item_size);
    if (p == NULL) {
        return -1;
    }
    *items = p;
    *capacity = new_capacity;
    return 0;
}

struct document *doc_create(const char *title, const char *url)
{
    struct document *doc = calloc(1, sizeof(*doc));
    if (doc == NULL) {
        return NULL;
    }
    doc->title = title;
    doc->url = url;
    return doc;
}

void doc_free(struct document *doc)
{
    if (doc == NULL) {
        return;
    }
    for (int i = 0; i < doc->nblocks; i++) {
        free(doc->blocks[i].runs);
    }
    for (int i = 0; i < doc->nowned; i++) {
        free(doc->owned[i]);
    }
    free(doc->owned);
    free(doc->blocks);
    free(doc);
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
    char *copy = malloc(len + 1);
    if (copy == NULL) {
        return NULL;
    }
    memcpy(copy, text, len);
    copy[len] = '\0';
    doc->owned[doc->nowned++] = copy;
    return copy;
}

struct block *doc_add_block(struct document *doc, enum block_kind kind)
{
    if (doc == NULL) {
        return NULL;
    }
    if (grow((void **)&doc->blocks, &doc->capacity, doc->nblocks, sizeof(*doc->blocks)) != 0) {
        return NULL;
    }
    struct block *b = &doc->blocks[doc->nblocks++];
    memset(b, 0, sizeof(*b));
    b->kind = kind;
    return b;
}

void block_add_run(struct block *block, const char *text, enum text_style style)
{
    block_add_styled_run(block, text, style, 0, false, NULL);
}

void block_add_styled_run(struct block *block, const char *text, enum text_style style,
                          uint32_t color, bool underline, const char *href)
{
    if (block == NULL || text == NULL) {
        return;
    }
    if (grow((void **)&block->runs, &block->capacity, block->nruns, sizeof(*block->runs)) != 0) {
        return;
    }
    struct text_run *run = &block->runs[block->nruns++];
    run->text = text;
    run->style = style;
    run->href = href;
    run->color = color;
    run->underline = underline;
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
