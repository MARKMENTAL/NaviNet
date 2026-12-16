#include "script/crs_heap.h"

#include "platform/log.h"

#include <string.h>

struct promote_entry {
    const void *old_ptr;
    void *new_ptr;
    bool is_closure;
};

struct promote_ctx {
    struct dmfm_arena *page;
    struct promote_entry *entries;
    int count;
    int capacity;
    bool failed;
};

static void promote_fail(struct promote_ctx *ctx)
{
    ctx->failed = true;
}

static void *mapped_ptr(struct promote_ctx *ctx, const void *old_ptr, bool is_closure)
{
    for (int i = 0; i < ctx->count; i++) {
        if (ctx->entries[i].old_ptr == old_ptr &&
            ctx->entries[i].is_closure == is_closure) {
            return ctx->entries[i].new_ptr;
        }
    }
    return NULL;
}

static bool map_add(struct promote_ctx *ctx, const void *old_ptr, void *new_ptr,
                    bool is_closure)
{
    if (ctx->count >= ctx->capacity) {
        int cap = ctx->capacity == 0 ? 16 : ctx->capacity * 2;
        struct promote_entry *entries =
            dmfm_realloc(ctx->entries, (size_t)cap * sizeof(*entries));
        if (entries == NULL) {
            promote_fail(ctx);
            return false;
        }
        ctx->entries = entries;
        ctx->capacity = cap;
    }
    struct promote_entry *e = &ctx->entries[ctx->count++];
    e->old_ptr = old_ptr;
    e->new_ptr = new_ptr;
    e->is_closure = is_closure;
    return true;
}

static bool promote_value(struct promote_ctx *ctx, const struct crs_value *in,
                          struct crs_value *out);

static bool promote_closure(struct promote_ctx *ctx, struct crs_closure *old,
                            struct crs_closure **out)
{
    if (old->persistent) {
        *out = old;
        return true;
    }
    struct crs_closure *mapped = (struct crs_closure *)mapped_ptr(ctx, old, true);
    if (mapped != NULL) {
        *out = mapped;
        return true;
    }
    struct crs_closure *nc =
        dmfm_arena_calloc(ctx->page, 1, sizeof(*nc));
    if (nc == NULL) {
        promote_fail(ctx);
        return false;
    }
    nc->program = old->program;
    nc->function_index = old->function_index;
    nc->nupvalues = old->nupvalues;
    nc->persistent = true;
    if (!map_add(ctx, old, nc, true)) {
        return false;
    }
    if (nc->nupvalues > 0) {
        nc->upvalues = dmfm_arena_calloc(ctx->page, (size_t)nc->nupvalues,
                                         sizeof(*nc->upvalues));
        if (nc->upvalues == NULL) {
            promote_fail(ctx);
            return false;
        }
        for (int i = 0; i < nc->nupvalues; i++) {
            struct crs_cell *old_cell = old->upvalues != NULL ? old->upvalues[i] : NULL;
            if (old_cell == NULL) {
                continue;
            }
            if (old_cell->persistent) {
                nc->upvalues[i] = old_cell;
                continue;
            }
            struct crs_cell *cell =
                (struct crs_cell *)mapped_ptr(ctx, old_cell, false);
            if (cell == NULL) {
                cell = dmfm_arena_calloc(ctx->page, 1, sizeof(*cell));
                if (cell == NULL) {
                    promote_fail(ctx);
                    return false;
                }
                cell->persistent = true;
                if (!map_add(ctx, old_cell, cell, false)) {
                    return false;
                }
                struct crs_value promoted;
                dmfm_memset(&promoted, 0, sizeof(promoted));
                if (!promote_value(ctx, &old_cell->value, &promoted)) {
                    return false;
                }
                cell->value = promoted;
            }
            nc->upvalues[i] = cell;
        }
    }
    *out = nc;
    return true;
}

static bool promote_value(struct promote_ctx *ctx, const struct crs_value *in,
                          struct crs_value *out)
{
    if (in == NULL || out == NULL) {
        return false;
    }
    switch (in->type) {
    case CRS_VAL_STRING: {
        const char *s = in->as.string != NULL ? in->as.string : "";
        char *copy = crs_arena_strdup_len(ctx->page, s, strlen(s));
        if (copy == NULL) {
            promote_fail(ctx);
            return false;
        }
        *out = crs_value_string(copy);
        return true;
    }
    case CRS_VAL_FUNCTION: {
        if (in->as.closure == NULL) {
            *out = *in;
            return true;
        }
        struct crs_closure *nc = NULL;
        if (!promote_closure(ctx, in->as.closure, &nc)) {
            return false;
        }
        *out = crs_value_function(nc);
        return true;
    }
    default:
        *out = *in;
        return true;
    }
}

bool crs_value_promote(struct dmfm_arena *page, const struct crs_value *in,
                       struct crs_value *out)
{
    if (page == NULL || in == NULL || out == NULL) {
        return false;
    }
    struct promote_ctx ctx;
    dmfm_memset(&ctx, 0, sizeof(ctx));
    ctx.page = page;
    bool ok = promote_value(&ctx, in, out);
    DMFM_FREE(ctx.entries);
    if (!ok || ctx.failed) {
        log_error("crustscript: failed to promote persistent value");
        return false;
    }
    return true;
}
