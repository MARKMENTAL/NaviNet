#ifndef NAVINET_DOC_DOCUMENT_H
#define NAVINET_DOC_DOCUMENT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Color fields use 0 for "unset" and DOC_COLOR_SET|0xRRGGBB for an explicit
 * color, so black (#000000) remains distinguishable from the default. */
#define DOC_COLOR_SET 0x01000000u
#define DOC_COLOR_RGB(c) ((c) & 0x00FFFFFFu)

/*
 * Minimal block/run document model.
 *
 * This is the bridge between the future HTML tree and the layout engine. For
 * M1 the demo page is built directly with these helpers. Text is borrowed
 * (string literals now, document-owned strings later).
 */
enum text_style {
    STYLE_BODY = 0,
    STYLE_BOLD,
    STYLE_SMALL,
    STYLE_MUTED,
    STYLE_LINK,
    STYLE_CODE,
};

enum block_kind {
    BLOCK_P = 0,
    BLOCK_H1,
    BLOCK_H2,
    BLOCK_H3,
    BLOCK_PRE,
    BLOCK_HR,
    BLOCK_LIST,
    BLOCK_CENTER,
};

struct text_run {
    const char *text;
    enum text_style style;
    const char *href; /* resolved absolute URL, or NULL */
    uint32_t color;   /* 0 = style default, else 0xRRGGBB */
    bool underline;
};

struct block {
    enum block_kind kind;
    struct text_run *runs;
    int nruns;
    int capacity;
    int list_number; /* 0 = bullet */
};

struct document {
    struct block *blocks;
    int nblocks;
    int capacity;
    const char *title;
    const char *url;
    char **owned;
    int nowned;
    int owned_capacity;
    uint32_t bg_color;   /* 0 = default theme */
    uint32_t text_color; /* 0 = default theme */
    uint32_t link_color; /* 0 = default theme */
};

struct document *doc_create(const char *title, const char *url);
void doc_free(struct document *doc);

/* Copies text into memory owned by the document. Returns NULL on OOM. */
const char *doc_strdup_len(struct document *doc, const char *text, size_t len);

struct block *doc_add_block(struct document *doc, enum block_kind kind);
void block_add_run(struct block *block, const char *text, enum text_style style);
void block_add_styled_run(struct block *block, const char *text, enum text_style style,
                          uint32_t color, bool underline, const char *href);
struct block *doc_add_text(struct document *doc, enum block_kind kind,
                           enum text_style style, const char *text);

#endif
