#ifndef NAVINET_DOC_DOCUMENT_H
#define NAVINET_DOC_DOCUMENT_H

#include "doc/arena.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Color fields use 0 for "unset" and DOC_COLOR_SET|0xRRGGBB for an explicit
 * color, so black (#000000) remains distinguishable from the default. */
#define DOC_COLOR_SET 0x01000000u
#define DOC_COLOR_RGB(c) ((c) & 0x00FFFFFFu)

/*
 * NaviNet's document model: a tree of block lists. Top-level content lives in
 * document->body; container blocks (and, from M4c, table cells) hold child
 * block lists. Blocks contain inline runs of text, images or form controls.
 * Strings are borrowed unless created via doc_strdup_len().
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
    BLOCK_CONTAINER,
    BLOCK_TABLE,
    BLOCK_TERMINAL,
};

enum h_align {
    HALIGN_LEFT = 0,
    HALIGN_CENTER,
    HALIGN_RIGHT,
};

enum v_align {
    VALIGN_TOP = 0,
    VALIGN_MIDDLE,
    VALIGN_BOTTOM,
};

struct image;
struct form;
struct form_control;
struct table;
struct dom_element;

struct text_run {
    const char *text;
    enum text_style style;
    const char *href; /* resolved absolute URL, or NULL */
    uint32_t color;   /* 0 = style default, else DOC_COLOR_SET|0xRRGGBB */
    bool underline;
    const struct image *image;          /* non-NULL for image runs */
    const struct form_control *control; /* non-NULL for form control runs */
};

struct block;

struct block_list {
    struct block *blocks;
    int nblocks;
    int capacity;
    struct doc_arena *arena;
};

struct block {
    enum block_kind kind;
    struct text_run *runs;
    int nruns;
    int capacity;
    int list_number; /* 0 = bullet */
    struct block_list children;
    struct table *table; /* non-NULL for BLOCK_TABLE */
    const char *terminal_title; /* non-NULL for BLOCK_TERMINAL title bar */
    uint32_t element_id;
    bool hidden;
    struct doc_arena *arena;
};

struct dom_attr {
    char *name;
    char *value;
};

struct dom_element {
    uint32_t element_id;
    char *tag;
    char *dom_id;
    struct dom_attr *attrs;
    int nattrs;
    int attr_capacity;
    uint32_t parent;
    bool attached;
    bool visible;
    struct block detached; /* owned detached block when not attached */
    const struct form_control *control;
    const struct form *form;
    struct doc_arena *arena;
};

struct table_cell {
    int colspan;
    int rowspan;
    enum h_align align;
    enum v_align valign;
    int width;     /* px attribute, 0 when absent */
    int width_pct; /* percent attribute, 0 when absent */
    uint32_t bg_color;
    struct block_list blocks;
};

struct table_row {
    struct table_cell *cells;
    int ncells;
    int capacity;
    struct doc_arena *arena;
};

struct table {
    struct table_row *rows;
    int nrows;
    int capacity;
    int border;
    int cellpadding;
    int cellspacing;
    int width;
    int width_pct;
    enum h_align align;
    uint32_t bg_color;
    struct block_list caption;
    struct doc_arena *arena;
};

struct doc_script {
    const char *source;
    const char *src_url;
    bool external;
    const char *error;
};

struct document {
    struct block_list body;
    const char *title;
    const char *url;
    const char *body_onload; /* raw <body onload="..."> expression, if any */
    struct image *viewer_image; /* non-NULL for a direct image-viewer document */
    char **owned;
    int nowned;
    int owned_capacity;
    uint32_t bg_color;   /* 0 = default theme */
    uint32_t text_color; /* 0 = default theme */
    uint32_t link_color; /* 0 = default theme */
    struct image **images;
    int nimages;
    int images_capacity;
    struct form **forms;
    int nforms;
    int forms_capacity;
    struct dom_element **elements;
    int nelements;
    int elements_capacity;
    uint32_t next_element_id;
    struct doc_script *scripts;
    int nscripts;
    int scripts_capacity;
    struct doc_arena arena;
};

struct document *doc_create(const char *title, const char *url);
void doc_free(struct document *doc);

/* Copies text into memory owned by the document. Returns NULL on OOM. */
const char *doc_strdup_len(struct document *doc, const char *text, size_t len);

/* Appends an inline or external CRustScript source unit to the document. */
void doc_add_script(struct document *doc, const char *source);
void doc_add_external_script(struct document *doc, const char *src_url);

/* Block list construction (top-level body or nested container/cell content). */
struct block *block_list_add(struct block_list *list, enum block_kind kind);
struct block *doc_add_block(struct document *doc, enum block_kind kind);

void block_add_run(struct block *block, const char *text, enum text_style style);
void block_add_styled_run(struct block *block, const char *text, enum text_style style,
                          uint32_t color, bool underline, const char *href);
void block_add_image_run(struct block *block, const struct image *image, const char *href);
void block_add_control_run(struct block *block, const struct form_control *control);
struct block *doc_add_text(struct document *doc, enum block_kind kind,
                           enum text_style style, const char *text);

/* Images and forms referenced by runs are owned by the document. */
struct image *doc_add_image(struct document *doc);
struct form *doc_add_form(struct document *doc);

/* Table construction helpers. The table is owned by the BLOCK_TABLE block. */
struct table *table_create(void);
struct table *doc_table_create(struct document *doc);
struct table_row *table_add_row(struct table *table);
struct table_cell *table_row_add_cell(struct table_row *row);

/* Lightweight DOM element metadata shared by the parser and CRustScript. */
struct dom_element *doc_add_element(struct document *doc, const char *tag,
                                    const char *dom_id, uint32_t parent_id);
struct dom_element *doc_get_element(struct document *doc, uint32_t element_id);
struct dom_element *doc_get_element_by_dom_id(const struct document *doc,
                                              const char *dom_id);
void doc_block_assign_element(struct block *block, struct dom_element *element);
void doc_control_assign_element(struct form_control *control,
                                struct dom_element *element);
void doc_form_assign_element(struct form *form, struct dom_element *element);
struct block *doc_element_block(struct document *doc, struct dom_element *element);
void doc_element_set_attribute(struct dom_element *element, const char *name,
                               const char *value);
void doc_element_sync_terminal(struct document *doc, struct dom_element *element);
bool doc_element_remove_attribute(struct dom_element *element, const char *name);
const char *doc_element_get_attribute(const struct dom_element *element,
                                      const char *name);
bool doc_element_set_text(struct document *doc, struct dom_element *element,
                          const char *text);
bool doc_element_attach_child(struct document *doc, struct dom_element *parent,
                              struct dom_element *child);
bool doc_element_remove_child(struct document *doc, struct dom_element *parent,
                              struct dom_element *child);

/* Arena diagnostics for parser/memory tests. */
size_t doc_arena_allocated_bytes(const struct document *doc);
size_t doc_arena_peak_bytes(const struct document *doc);

#endif
