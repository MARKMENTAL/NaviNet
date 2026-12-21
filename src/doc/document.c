#include "platform/dmfm.h"
#include "doc/document.h"

#include "form/form.h"
#include "image/image.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static int grow_items(struct doc_arena *arena, void **items, int *capacity,
                      int count, size_t item_size)
{
    if (count < *capacity) {
        return 0;
    }
    int new_capacity = *capacity == 0 ? 8 : *capacity * 2;
    if (new_capacity <= *capacity) {
        return -1;
    }
    size_t bytes = (size_t)new_capacity * item_size;
    void *p;
    if (arena != NULL) {
        p = doc_arena_alloc(arena, bytes);
        if (p != NULL && count > 0 && *items != NULL) {
            dmfm_memcpy(p, *items, (size_t)count * item_size);
        }
    } else {
        p = dmfm_realloc(*items, bytes);
    }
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
    doc_arena_init(&doc->arena, DOC_ARENA_DEFAULT_MAX);
    doc->body.arena = &doc->arena;
    doc->title = title;
    doc->url = url;
    return doc;
}

size_t doc_arena_allocated_bytes(const struct document *doc)
{
    return doc != NULL ? doc->arena.bytes : 0;
}

size_t doc_arena_peak_bytes(const struct document *doc)
{
    return doc != NULL ? doc->arena.peak_bytes : 0;
}

static void block_list_free(struct block_list *list);
static void table_free(struct table *table);
static void block_clear(struct block *block);
static struct block *find_block_in_list(struct block_list *list, uint32_t id);
static bool find_block_location(struct block_list *list, uint32_t id,
                                struct block_list **out_list, int *out_index);

static void block_clear(struct block *block)
{
    if (block == NULL) {
        return;
    }
    struct doc_arena *arena = block->arena;
    if (arena == NULL) {
        DMFM_FREE(block->runs);
    }
    block_list_free(&block->children);
    table_free(block->table);
    block->runs = NULL;
    block->nruns = 0;
    block->capacity = 0;
    block->children.blocks = NULL;
    block->children.nblocks = 0;
    block->children.capacity = 0;
    block->table = NULL;
    block->terminal_title = NULL;
    if (arena == NULL) {
        dmfm_memset(block, 0, sizeof(*block));
    } else {
        block->arena = arena;
    }
}

static void block_list_free(struct block_list *list)
{
    if (list == NULL) {
        return;
    }
    struct doc_arena *arena = list->arena;
    for (int i = 0; i < list->nblocks; i++) {
        block_clear(&list->blocks[i]);
    }
    if (arena == NULL) {
        DMFM_FREE(list->blocks);
    }
    list->blocks = NULL;
    list->nblocks = 0;
    list->capacity = 0;
    list->arena = arena;
}

static void table_free(struct table *table)
{
    if (table == NULL) {
        return;
    }
    struct doc_arena *arena = table->arena;
    for (int r = 0; r < table->nrows; r++) {
        struct table_row *row = &table->rows[r];
        for (int c = 0; c < row->ncells; c++) {
            block_list_free(&row->cells[c].blocks);
        }
        if (row->arena == NULL) {
            DMFM_FREE(row->cells);
        }
        row->cells = NULL;
        row->ncells = 0;
        row->capacity = 0;
    }
    if (arena == NULL) {
        DMFM_FREE(table->rows);
    }
    table->rows = NULL;
    table->nrows = 0;
    table->capacity = 0;
    block_list_free(&table->caption);
    if (arena == NULL) {
        DMFM_FREE(table);
    } else {
        table->arena = arena;
    }
}

static struct table *table_create_with_arena(struct doc_arena *arena)
{
    struct table *table;
    if (arena != NULL) {
        table = doc_arena_calloc(arena, 1, sizeof(*table));
    } else {
        table = dmfm_calloc(1, sizeof(*table));
    }
    if (table == NULL) {
        return NULL;
    }
    table->arena = arena;
    table->caption.arena = arena;
    table->cellpadding = 1;
    table->cellspacing = 2;
    table->align = HALIGN_LEFT;
    return table;
}

struct table *table_create(void)
{
    return table_create_with_arena(NULL);
}

struct table *doc_table_create(struct document *doc)
{
    return doc != NULL ? table_create_with_arena(&doc->arena) : NULL;
}

struct table_row *table_add_row(struct table *table)
{
    if (table == NULL) {
        return NULL;
    }
    if (table->nrows >= table->capacity) {
        int cap = table->capacity == 0 ? 4 : table->capacity * 2;
        size_t bytes = (size_t)cap * sizeof(*table->rows);
        struct table_row *p;
        if (table->arena != NULL) {
            p = doc_arena_alloc(table->arena, bytes);
            if (p != NULL && table->nrows > 0) {
                dmfm_memcpy(p, table->rows, (size_t)table->nrows * sizeof(*p));
            }
        } else {
            p = dmfm_realloc(table->rows, bytes);
        }
        if (p == NULL) {
            return NULL;
        }
        table->rows = p;
        table->capacity = cap;
    }
    struct table_row *row = &table->rows[table->nrows++];
    dmfm_memset(row, 0, sizeof(*row));
    row->arena = table->arena;
    return row;
}

struct table_cell *table_row_add_cell(struct table_row *row)
{
    if (row == NULL) {
        return NULL;
    }
    if (row->ncells >= row->capacity) {
        int cap = row->capacity == 0 ? 4 : row->capacity * 2;
        size_t bytes = (size_t)cap * sizeof(*row->cells);
        struct table_cell *p;
        if (row->arena != NULL) {
            p = doc_arena_alloc(row->arena, bytes);
            if (p != NULL && row->ncells > 0) {
                dmfm_memcpy(p, row->cells, (size_t)row->ncells * sizeof(*p));
            }
        } else {
            p = dmfm_realloc(row->cells, bytes);
        }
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
    cell->blocks.arena = row->arena;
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
    for (int i = 0; i < doc->nforms; i++) {
        form_free(doc->forms[i]);
    }
    for (int i = 0; i < doc->nelements; i++) {
        struct dom_element *el = doc->elements[i];
        if (el == NULL) {
            continue;
        }
        if (el->arena == NULL) {
            DMFM_FREE(el->tag);
            DMFM_FREE(el->dom_id);
            for (int j = 0; j < el->nattrs; j++) {
                DMFM_FREE(el->attrs[j].name);
                DMFM_FREE(el->attrs[j].value);
            }
            DMFM_FREE(el->attrs);
        }
        block_clear(&el->detached);
        if (el->arena == NULL) {
            DMFM_FREE(el);
        }
    }
    doc_arena_free(&doc->arena);
    DMFM_FREE(doc);
}

const char *doc_strdup_len(struct document *doc, const char *text, size_t len)
{
    if (doc == NULL || text == NULL) {
        return NULL;
    }
    return doc_arena_strdup_len(&doc->arena, text, len);
}

void doc_add_script(struct document *doc, const char *source)
{
    if (doc == NULL || source == NULL) {
        return;
    }
    if (grow_items(&doc->arena, (void **)&doc->scripts, &doc->scripts_capacity,
                   doc->nscripts, sizeof(*doc->scripts)) != 0) {
        return;
    }
    const char *copy = doc_strdup_len(doc, source, strlen(source));
    if (copy == NULL) {
        return;
    }
    struct doc_script *script = &doc->scripts[doc->nscripts++];
    dmfm_memset(script, 0, sizeof(*script));
    script->source = copy;
    script->external = false;
}

void doc_add_external_script(struct document *doc, const char *src_url)
{
    if (doc == NULL || src_url == NULL) {
        return;
    }
    if (grow_items(&doc->arena, (void **)&doc->scripts, &doc->scripts_capacity,
                   doc->nscripts, sizeof(*doc->scripts)) != 0) {
        return;
    }
    const char *copy = doc_strdup_len(doc, src_url, strlen(src_url));
    if (copy == NULL) {
        return;
    }
    struct doc_script *script = &doc->scripts[doc->nscripts++];
    dmfm_memset(script, 0, sizeof(*script));
    script->src_url = copy;
    script->external = true;
}

struct block *block_list_add(struct block_list *list, enum block_kind kind)
{
    if (list == NULL) {
        return NULL;
    }
    if (grow_items(list->arena, (void **)&list->blocks, &list->capacity,
                   list->nblocks, sizeof(*list->blocks)) != 0) {
        return NULL;
    }
    struct block *b = &list->blocks[list->nblocks++];
    dmfm_memset(b, 0, sizeof(*b));
    b->kind = kind;
    b->arena = list->arena;
    b->children.arena = list->arena;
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
    if (grow_items(block->arena, (void **)&block->runs, &block->capacity,
                   block->nruns, sizeof(*block->runs)) != 0) {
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
    if (grow_items(&doc->arena, (void **)&doc->images, &doc->images_capacity,
                   doc->nimages, sizeof(*doc->images)) != 0) {
        return NULL;
    }
    struct image *img = image_create_in_arena(&doc->arena);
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
    if (grow_items(&doc->arena, (void **)&doc->forms, &doc->forms_capacity,
                   doc->nforms, sizeof(*doc->forms)) != 0) {
        return NULL;
    }
    struct form *form = form_create_in_arena(&doc->arena);
    if (form == NULL) {
        return NULL;
    }
    doc->forms[doc->nforms++] = form;
    return form;
}

static enum block_kind kind_for_tag(const char *tag)
{
    if (tag == NULL) {
        return BLOCK_P;
    }
    if (strcasecmp(tag, "H1") == 0) {
        return BLOCK_H1;
    }
    if (strcasecmp(tag, "H2") == 0) {
        return BLOCK_H2;
    }
    if (strcasecmp(tag, "H3") == 0 || strcasecmp(tag, "H4") == 0 ||
        strcasecmp(tag, "H5") == 0 || strcasecmp(tag, "H6") == 0) {
        return BLOCK_H3;
    }
    if (strcasecmp(tag, "CENTER") == 0) {
        return BLOCK_CENTER;
    }
    if (strcasecmp(tag, "PRE") == 0) {
        return BLOCK_PRE;
    }
    if (strcasecmp(tag, "LI") == 0) {
        return BLOCK_LIST;
    }
    if (strcasecmp(tag, "HR") == 0) {
        return BLOCK_HR;
    }
    if (strcasecmp(tag, "DIV") == 0) {
        return BLOCK_CONTAINER;
    }
    return BLOCK_P;
}

struct dom_element *doc_add_element(struct document *doc, const char *tag,
                                    const char *dom_id, uint32_t parent_id)
{
    if (doc == NULL) {
        return NULL;
    }
    if (grow_items(&doc->arena, (void **)&doc->elements, &doc->elements_capacity,
                   doc->nelements, sizeof(*doc->elements)) != 0) {
        return NULL;
    }
    struct dom_element *el = doc_arena_calloc(&doc->arena, 1, sizeof(*el));
    if (el == NULL) {
        return NULL;
    }
    el->arena = &doc->arena;
    el->tag = doc_arena_strdup(&doc->arena, tag != NULL && tag[0] != '\0' ? tag : "P");
    if (el->tag == NULL) {
        return NULL;
    }
    if (dom_id != NULL && dom_id[0] != '\0') {
        el->dom_id = doc_arena_strdup(&doc->arena, dom_id);
        if (el->dom_id == NULL) {
            return NULL;
        }
    }
    el->element_id = doc->next_element_id + 1u;
    doc->next_element_id = el->element_id;
    el->parent = parent_id;
    el->attached = false;
    el->visible = true;
    el->detached.kind = kind_for_tag(el->tag);
    el->detached.element_id = el->element_id;
    el->detached.arena = &doc->arena;
    el->detached.children.arena = &doc->arena;
    doc->elements[doc->nelements++] = el;
    return el;
}

struct dom_element *doc_get_element(struct document *doc, uint32_t element_id)
{
    if (doc == NULL || element_id == 0 || element_id > (uint32_t)doc->nelements) {
        return NULL;
    }
    struct dom_element *el = doc->elements[element_id - 1u];
    if (el == NULL || el->element_id != element_id) {
        return NULL;
    }
    return el;
}

struct dom_element *doc_get_element_by_dom_id(const struct document *doc,
                                              const char *dom_id)
{
    if (doc == NULL || dom_id == NULL) {
        return NULL;
    }
    for (int i = 0; i < doc->nelements; i++) {
        struct dom_element *el = doc->elements[i];
        if (el != NULL && el->dom_id != NULL && strcmp(el->dom_id, dom_id) == 0) {
            return el;
        }
    }
    return NULL;
}

void doc_block_assign_element(struct block *block, struct dom_element *element)
{
    if (block == NULL || element == NULL) {
        return;
    }
    block->element_id = element->element_id;
    block->hidden = !element->visible;
    element->attached = true;
    dmfm_memset(&element->detached, 0, sizeof(element->detached));
}

void doc_control_assign_element(struct form_control *control,
                                struct dom_element *element)
{
    if (control == NULL || element == NULL) {
        return;
    }
    control->element_id = element->element_id;
    element->control = control;
    element->attached = true;
    dmfm_memset(&element->detached, 0, sizeof(element->detached));
}

void doc_form_assign_element(struct form *form, struct dom_element *element)
{
    if (form == NULL || element == NULL) {
        return;
    }
    form->element_id = element->element_id;
    element->form = form;
    element->attached = true;
    dmfm_memset(&element->detached, 0, sizeof(element->detached));
}

static struct block *find_block_in_table(struct table *table, uint32_t id)
{
    if (table == NULL) {
        return NULL;
    }
    struct block *found = find_block_in_list(&table->caption, id);
    if (found != NULL) {
        return found;
    }
    for (int r = 0; r < table->nrows; r++) {
        struct table_row *row = &table->rows[r];
        for (int c = 0; c < row->ncells; c++) {
            found = find_block_in_list(&row->cells[c].blocks, id);
            if (found != NULL) {
                return found;
            }
        }
    }
    return NULL;
}

static struct block *find_block_in_list(struct block_list *list, uint32_t id)
{
    if (list == NULL) {
        return NULL;
    }
    for (int i = 0; i < list->nblocks; i++) {
        struct block *b = &list->blocks[i];
        if (b->element_id == id) {
            return b;
        }
        struct block *found = find_block_in_list(&b->children, id);
        if (found != NULL) {
            return found;
        }
        if (b->kind == BLOCK_TABLE && b->table != NULL) {
            found = find_block_in_table(b->table, id);
            if (found != NULL) {
                return found;
            }
        }
    }
    return NULL;
}

static struct block *find_block_with_control_in_list(struct block_list *list,
                                                      const struct form_control *control);

static struct block *find_block_with_control_in_table(struct table *table,
                                                       const struct form_control *control)
{
    if (table == NULL) {
        return NULL;
    }
    for (int r = 0; r < table->nrows; r++) {
        struct table_row *row = &table->rows[r];
        for (int c = 0; c < row->ncells; c++) {
            struct block *found = find_block_with_control_in_list(
                &row->cells[c].blocks, control);
            if (found != NULL) {
                return found;
            }
        }
    }
    return find_block_with_control_in_list(&table->caption, control);
}

static struct block *find_block_with_control_in_list(struct block_list *list,
                                                      const struct form_control *control)
{
    if (list == NULL) {
        return NULL;
    }
    for (int i = 0; i < list->nblocks; i++) {
        struct block *b = &list->blocks[i];
        for (int r = 0; r < b->nruns; r++) {
            if (b->runs[r].control == control) {
                return b;
            }
        }
        struct block *found = find_block_with_control_in_list(&b->children, control);
        if (found != NULL) {
            return found;
        }
        if (b->kind == BLOCK_TABLE && b->table != NULL) {
            found = find_block_with_control_in_table(b->table, control);
            if (found != NULL) {
                return found;
            }
        }
    }
    return NULL;
}

struct block *doc_element_block(struct document *doc, struct dom_element *element)
{
    if (element == NULL) {
        return NULL;
    }
    if (element->control != NULL) {
        if (doc == NULL) {
            return NULL;
        }
        return find_block_with_control_in_list(&doc->body, element->control);
    }
    if (element->form != NULL) {
        return NULL;
    }
    if (!element->attached) {
        return &element->detached;
    }
    if (doc == NULL) {
        return NULL;
    }
    return find_block_in_list(&doc->body, element->element_id);
}

static bool find_block_location_in_table(struct table *table, uint32_t id,
                                         struct block_list **out_list,
                                         int *out_index)
{
    if (table == NULL) {
        return false;
    }
    if (find_block_location(&table->caption, id, out_list, out_index)) {
        return true;
    }
    for (int r = 0; r < table->nrows; r++) {
        struct table_row *row = &table->rows[r];
        for (int c = 0; c < row->ncells; c++) {
            if (find_block_location(&row->cells[c].blocks, id, out_list, out_index)) {
                return true;
            }
        }
    }
    return false;
}

static bool find_block_location(struct block_list *list, uint32_t id,
                                struct block_list **out_list, int *out_index)
{
    if (list == NULL) {
        return false;
    }
    for (int i = 0; i < list->nblocks; i++) {
        struct block *b = &list->blocks[i];
        if (b->element_id == id) {
            *out_list = list;
            *out_index = i;
            return true;
        }
        if (find_block_location(&b->children, id, out_list, out_index)) {
            return true;
        }
        if (b->kind == BLOCK_TABLE && b->table != NULL &&
            find_block_location_in_table(b->table, id, out_list, out_index)) {
            return true;
        }
    }
    return false;
}

static bool block_list_insert_block(struct block_list *list, int index,
                                    const struct block *src)
{
    if (list == NULL || src == NULL) {
        return false;
    }
    if (index < 0) {
        index = 0;
    }
    if (index > list->nblocks) {
        index = list->nblocks;
    }
    if (grow_items(list->arena, (void **)&list->blocks, &list->capacity,
                   list->nblocks, sizeof(*list->blocks)) != 0) {
        return false;
    }
    if (list->nblocks > index) {
        dmfm_memmove(&list->blocks[index + 1], &list->blocks[index],
                     (size_t)(list->nblocks - index) * sizeof(*list->blocks));
    }
    list->blocks[index] = *src;
    list->nblocks++;
    return true;
}

const char *doc_element_get_attribute(const struct dom_element *element,
                                      const char *name)
{
    if (element == NULL || name == NULL) {
        return NULL;
    }
    for (int i = 0; i < element->nattrs; i++) {
        if (strcasecmp(element->attrs[i].name, name) == 0) {
            return element->attrs[i].value != NULL ? element->attrs[i].value : "";
        }
    }
    return NULL;
}

static char *element_strdup(struct dom_element *element, const char *text)
{
    if (element->arena != NULL) {
        return doc_arena_strdup(element->arena, text != NULL ? text : "");
    }
    return dmfm_strdup(text != NULL ? text : "");
}

void doc_element_set_attribute(struct dom_element *element, const char *name,
                               const char *value)
{
    if (element == NULL || name == NULL) {
        return;
    }
    if (value == NULL) {
        value = "";
    }
    if (strcasecmp(name, "id") == 0) {
        char *new_id = element_strdup(element, value);
        if (new_id == NULL) {
            return;
        }
        if (element->arena == NULL) {
            DMFM_FREE(element->dom_id);
        }
        element->dom_id = value[0] != '\0' ? new_id : NULL;
    }
    for (int i = 0; i < element->nattrs; i++) {
        if (strcasecmp(element->attrs[i].name, name) == 0) {
            char *copy = element_strdup(element, value);
            if (copy == NULL) {
                return;
            }
            if (element->arena == NULL) {
                DMFM_FREE(element->attrs[i].value);
            }
            element->attrs[i].value = copy;
            return;
        }
    }
    if (element->nattrs >= element->attr_capacity) {
        int cap = element->attr_capacity == 0 ? 4 : element->attr_capacity * 2;
        struct dom_attr *attrs;
        if (element->arena != NULL) {
            attrs = doc_arena_alloc(element->arena, (size_t)cap * sizeof(*attrs));
            if (attrs != NULL && element->nattrs > 0) {
                dmfm_memcpy(attrs, element->attrs,
                            (size_t)element->nattrs * sizeof(*attrs));
            }
        } else {
            attrs = dmfm_realloc(element->attrs, (size_t)cap * sizeof(*attrs));
        }
        if (attrs == NULL) {
            return;
        }
        element->attrs = attrs;
        element->attr_capacity = cap;
    }
    char *name_copy = element_strdup(element, name);
    char *value_copy = element_strdup(element, value);
    if (name_copy == NULL || value_copy == NULL) {
        if (element->arena == NULL) {
            DMFM_FREE(name_copy);
            DMFM_FREE(value_copy);
        }
        return;
    }
    struct dom_attr *attr = &element->attrs[element->nattrs++];
    attr->name = name_copy;
    attr->value = value_copy;
}

static bool element_class_contains(const struct dom_element *element,
                                   const char *token)
{
    if (element == NULL || token == NULL || token[0] == '\0') {
        return false;
    }
    size_t tlen = strlen(token);
    for (int i = 0; i < element->nattrs; i++) {
        if (strcasecmp(element->attrs[i].name, "class") != 0) {
            continue;
        }
        const char *p = element->attrs[i].value;
        if (p == NULL) {
            return false;
        }
        while (*p != '\0') {
            while (*p != '\0' && isspace((unsigned char)*p)) {
                p++;
            }
            const char *start = p;
            while (*p != '\0' && !isspace((unsigned char)*p)) {
                p++;
            }
            size_t len = (size_t)(p - start);
            if (len == tlen && strncasecmp(start, token, tlen) == 0) {
                return true;
            }
        }
        return false;
    }
    return false;
}

void doc_element_sync_terminal(struct document *doc, struct dom_element *element)
{
    if (doc == NULL || element == NULL || element->tag == NULL ||
        strcasecmp(element->tag, "DIV") != 0) {
        return;
    }
    if (!element_class_contains(element, "terminal")) {
        return;
    }
    struct block *block = doc_element_block(doc, element);
    if (block == NULL) {
        return;
    }
    if (block->kind != BLOCK_CONTAINER && block->kind != BLOCK_TERMINAL) {
        return;
    }
    if (block->kind == BLOCK_CONTAINER) {
        block->kind = BLOCK_TERMINAL;
        block->terminal_title = NULL;
    }
    if (block->children.arena == NULL) {
        block->children.arena = &doc->arena;
    }
}

bool doc_element_remove_attribute(struct dom_element *element, const char *name)
{
    if (element == NULL || name == NULL) {
        return false;
    }
    for (int i = 0; i < element->nattrs; i++) {
        if (strcasecmp(element->attrs[i].name, name) == 0) {
            if (strcasecmp(name, "id") == 0) {
                if (element->arena == NULL) {
                    DMFM_FREE(element->dom_id);
                }
                element->dom_id = NULL;
            }
            if (element->arena == NULL) {
                DMFM_FREE(element->attrs[i].name);
                DMFM_FREE(element->attrs[i].value);
            }
            if (i + 1 < element->nattrs) {
                dmfm_memmove(&element->attrs[i], &element->attrs[i + 1],
                             (size_t)(element->nattrs - i - 1) * sizeof(*element->attrs));
            }
            element->nattrs--;
            return true;
        }
    }
    return false;
}

bool doc_element_set_text(struct document *doc, struct dom_element *element,
                          const char *text)
{
    if (doc == NULL || element == NULL) {
        return false;
    }
    struct block *block = doc_element_block(doc, element);
    if (block == NULL) {
        return false;
    }
    if (block->kind == BLOCK_TERMINAL) {
        const char *src = text != NULL ? text : "";
        const char *copy = doc_strdup_len(doc, src, strlen(src));
        if (copy == NULL) {
            return false;
        }
        block->terminal_title = copy;
        return true;
    }
    if (block->arena == NULL) {
        DMFM_FREE(block->runs);
    }
    block->runs = NULL;
    block->nruns = 0;
    block->capacity = 0;
    block_list_free(&block->children);
    table_free(block->table);
    block->table = NULL;
    if (block->kind == BLOCK_CONTAINER) {
        block->kind = BLOCK_P;
    }
    const char *src = text != NULL ? text : "";
    const char *copy = doc_strdup_len(doc, src, strlen(src));
    if (copy != NULL) {
        block_add_run(block, copy, STYLE_BODY);
    }
    return true;
}

bool doc_element_attach_child(struct document *doc, struct dom_element *parent,
                              struct dom_element *child)
{
    if (doc == NULL || parent == NULL || child == NULL || parent == child ||
        child->attached) {
        return false;
    }
    struct block *pblock = doc_element_block(doc, parent);
    if (pblock == NULL) {
        return false;
    }
    struct block *cblock = &child->detached;
    cblock->element_id = child->element_id;
    bool ok = false;
    if (pblock->kind == BLOCK_CONTAINER || pblock->kind == BLOCK_TERMINAL) {
        if (pblock->children.arena == NULL) {
            pblock->children.arena = &doc->arena;
        }
        ok = block_list_insert_block(&pblock->children, pblock->children.nblocks, cblock);
    } else if (parent->attached) {
        struct block_list *loc = NULL;
        int index = -1;
        if (find_block_location(&doc->body, parent->element_id, &loc, &index)) {
            ok = block_list_insert_block(loc, index + 1, cblock);
        }
    }
    if (!ok) {
        return false;
    }
    child->attached = true;
    child->parent = parent->element_id;
    dmfm_memset(&child->detached, 0, sizeof(child->detached));
    return true;
}

bool doc_element_remove_child(struct document *doc, struct dom_element *parent,
                              struct dom_element *child)
{
    if (doc == NULL || parent == NULL || child == NULL || !child->attached ||
        child->parent != parent->element_id) {
        return false;
    }
    struct block_list *loc = NULL;
    int index = -1;
    if (!find_block_location(&doc->body, child->element_id, &loc, &index) ||
        loc == NULL || index < 0 || index >= loc->nblocks) {
        return false;
    }
    struct block removed = loc->blocks[index];
    if (index + 1 < loc->nblocks) {
        dmfm_memmove(&loc->blocks[index], &loc->blocks[index + 1],
                     (size_t)(loc->nblocks - index - 1) * sizeof(*loc->blocks));
    }
    loc->nblocks--;
    child->detached = removed;
    child->attached = false;
    child->parent = 0;
    return true;
}
