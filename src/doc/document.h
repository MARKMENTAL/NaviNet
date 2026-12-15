#ifndef NAVINET_DOC_DOCUMENT_H
#define NAVINET_DOC_DOCUMENT_H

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
};

struct document *doc_create(const char *title, const char *url);
void doc_free(struct document *doc);

struct block *doc_add_block(struct document *doc, enum block_kind kind);
void block_add_run(struct block *block, const char *text, enum text_style style);
struct block *doc_add_text(struct document *doc, enum block_kind kind,
                           enum text_style style, const char *text);

#endif
