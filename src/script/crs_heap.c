#include "script/crs_heap.h"

#include "platform/log.h"

#include <string.h>

struct promote_entry {
    const void *old_ptr;
    void *new_ptr;
};

struct crs_promote_state {
    struct promote_entry *entries;
    int count;
    int capacity;
};

struct promote_ctx {
    struct dmfm_arena *page;
    struct crs_promote_state *state;
    bool failed;
};

struct crs_promote_state *crs_promote_state_new(void)
{
    return dmfm_calloc(1, sizeof(struct crs_promote_state));
}

void crs_promote_state_clear(struct crs_promote_state *state)
{
    if (state == NULL) {
        return;
    }
    DMFM_FREE(state->entries);
    state->entries = NULL;
    state->count = 0;
    state->capacity = 0;
}

void crs_promote_state_free(struct crs_promote_state *state)
{
    if (state == NULL) {
        return;
    }
    crs_promote_state_clear(state);
    DMFM_FREE(state);
}

static void promote_fail(struct promote_ctx *ctx)
{
    ctx->failed = true;
}

static void *mapped_ptr(struct promote_ctx *ctx, const void *old_ptr)
{
    struct crs_promote_state *state = ctx->state;
    for (int i = 0; i < state->count; i++) {
        if (state->entries[i].old_ptr == old_ptr) {
            return state->entries[i].new_ptr;
        }
    }
    return NULL;
}

static bool map_add(struct promote_ctx *ctx, const void *old_ptr, void *new_ptr)
{
    struct crs_promote_state *state = ctx->state;
    if (state->count >= state->capacity) {
        int cap = state->capacity == 0 ? 16 : state->capacity * 2;
        struct promote_entry *entries =
            dmfm_realloc(state->entries, (size_t)cap * sizeof(*entries));
        if (entries == NULL) {
            promote_fail(ctx);
            return false;
        }
        state->entries = entries;
        state->capacity = cap;
    }
    struct promote_entry *e = &state->entries[state->count++];
    e->old_ptr = old_ptr;
    e->new_ptr = new_ptr;
    return true;
}

static bool promote_rng(struct promote_ctx *ctx, struct crs_rng *old,
                        struct crs_rng **out)
{
    if (old->persistent) {
        *out = old;
        return true;
    }
    struct crs_rng *mapped = (struct crs_rng *)mapped_ptr(ctx, old);
    if (mapped != NULL) {
        *out = mapped;
        return true;
    }
    struct crs_rng *nr = dmfm_arena_calloc(ctx->page, 1, sizeof(*nr));
    if (nr == NULL) {
        promote_fail(ctx);
        return false;
    }
    nr->state = old->state;
    nr->persistent = true;
    if (!map_add(ctx, old, nr)) {
        return false;
    }
    *out = nr;
    return true;
}

static bool promote_range(struct promote_ctx *ctx, struct crs_range *old,
                          struct crs_range **out)
{
    if (old->persistent) {
        *out = old;
        return true;
    }
    struct crs_range *mapped = (struct crs_range *)mapped_ptr(ctx, old);
    if (mapped != NULL) {
        *out = mapped;
        return true;
    }
    struct crs_range *nr = dmfm_arena_calloc(ctx->page, 1, sizeof(*nr));
    if (nr == NULL) {
        promote_fail(ctx);
        return false;
    }
    *nr = *old;
    nr->persistent = true;
    if (!map_add(ctx, old, nr)) {
        return false;
    }
    *out = nr;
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
    struct crs_closure *mapped = (struct crs_closure *)mapped_ptr(ctx, old);
    if (mapped != NULL) {
        *out = mapped;
        return true;
    }
    struct crs_closure *nc = dmfm_arena_calloc(ctx->page, 1, sizeof(*nc));
    if (nc == NULL) {
        promote_fail(ctx);
        return false;
    }
    nc->program = old->program;
    nc->function_index = old->function_index;
    nc->nupvalues = old->nupvalues;
    nc->persistent = true;
    if (!map_add(ctx, old, nc)) {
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
            struct crs_cell *cell = (struct crs_cell *)mapped_ptr(ctx, old_cell);
            if (cell == NULL) {
                cell = dmfm_arena_calloc(ctx->page, 1, sizeof(*cell));
                if (cell == NULL) {
                    promote_fail(ctx);
                    return false;
                }
                cell->persistent = true;
                if (!map_add(ctx, old_cell, cell)) {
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

static bool promote_seq(struct promote_ctx *ctx, struct crs_seq *old,
                        struct crs_seq **out)
{
    if (old->persistent) {
        *out = old;
        return true;
    }
    struct crs_seq *mapped = (struct crs_seq *)mapped_ptr(ctx, old);
    if (mapped != NULL) {
        *out = mapped;
        return true;
    }
    struct crs_seq *ns = dmfm_arena_calloc(ctx->page, 1, sizeof(*ns));
    if (ns == NULL) {
        promote_fail(ctx);
        return false;
    }
    ns->len = old->len;
    ns->cap = old->cap > old->len ? old->cap : old->len;
    ns->elem_kind = old->elem_kind;
    ns->fixed = old->fixed;
    ns->persistent = true;
    if (!map_add(ctx, old, ns)) {
        return false;
    }
    if (ns->cap > 0) {
        ns->items = dmfm_arena_calloc(ctx->page, (size_t)ns->cap, sizeof(*ns->items));
        if (ns->items == NULL) {
            promote_fail(ctx);
            return false;
        }
        for (int i = 0; i < ns->len; i++) {
            if (old->items == NULL ||
                !promote_value(ctx, &old->items[i], &ns->items[i])) {
                return false;
            }
        }
    }
    *out = ns;
    return true;
}

static bool promote_tuple(struct promote_ctx *ctx, struct crs_tuple *old,
                          struct crs_tuple **out)
{
    if (old->persistent) {
        *out = old;
        return true;
    }
    struct crs_tuple *mapped = (struct crs_tuple *)mapped_ptr(ctx, old);
    if (mapped != NULL) {
        *out = mapped;
        return true;
    }
    struct crs_tuple *nt = dmfm_arena_calloc(ctx->page, 1, sizeof(*nt));
    if (nt == NULL) {
        promote_fail(ctx);
        return false;
    }
    nt->len = old->len;
    nt->persistent = true;
    if (!map_add(ctx, old, nt)) {
        return false;
    }
    if (nt->len > 0) {
        nt->items = dmfm_arena_calloc(ctx->page, (size_t)nt->len, sizeof(*nt->items));
        if (nt->items == NULL) {
            promote_fail(ctx);
            return false;
        }
        for (int i = 0; i < nt->len; i++) {
            if (old->items == NULL ||
                !promote_value(ctx, &old->items[i], &nt->items[i])) {
                return false;
            }
        }
    }
    *out = nt;
    return true;
}

static bool promote_map(struct promote_ctx *ctx, struct crs_map *old,
                        struct crs_map **out)
{
    if (old->persistent) {
        *out = old;
        return true;
    }
    struct crs_map *mapped = (struct crs_map *)mapped_ptr(ctx, old);
    if (mapped != NULL) {
        *out = mapped;
        return true;
    }
    struct crs_map *nm = dmfm_arena_calloc(ctx->page, 1, sizeof(*nm));
    if (nm == NULL) {
        promote_fail(ctx);
        return false;
    }
    nm->len = old->len;
    nm->cap = old->cap > old->len ? old->cap : old->len;
    nm->persistent = true;
    if (!map_add(ctx, old, nm)) {
        return false;
    }
    if (nm->cap > 0) {
        nm->entries = dmfm_arena_calloc(ctx->page, (size_t)nm->cap,
                                        sizeof(*nm->entries));
        if (nm->entries == NULL) {
            promote_fail(ctx);
            return false;
        }
        for (int i = 0; i < nm->len; i++) {
            if (old->entries == NULL ||
                !promote_value(ctx, &old->entries[i].key, &nm->entries[i].key) ||
                !promote_value(ctx, &old->entries[i].value, &nm->entries[i].value)) {
                return false;
            }
        }
    }
    *out = nm;
    return true;
}

static bool promote_enum(struct promote_ctx *ctx, struct crs_enum *old,
                         struct crs_enum **out)
{
    if (old->persistent) {
        *out = old;
        return true;
    }
    struct crs_enum *mapped = (struct crs_enum *)mapped_ptr(ctx, old);
    if (mapped != NULL) {
        *out = mapped;
        return true;
    }
    struct crs_enum *ne = dmfm_arena_calloc(ctx->page, 1, sizeof(*ne));
    if (ne == NULL) {
        promote_fail(ctx);
        return false;
    }
    ne->tag = old->tag;
    ne->has_payload = old->has_payload;
    ne->persistent = true;
    if (!map_add(ctx, old, ne)) {
        return false;
    }
    if (ne->has_payload) {
        if (!promote_value(ctx, &old->payload, &ne->payload)) {
            return false;
        }
    } else {
        ne->payload = crs_value_unit();
    }
    *out = ne;
    return true;
}

static bool promote_iterator(struct promote_ctx *ctx, struct crs_iterator *old,
                             struct crs_iterator **out)
{
    if (old->persistent) {
        *out = old;
        return true;
    }
    struct crs_iterator *mapped = (struct crs_iterator *)mapped_ptr(ctx, old);
    if (mapped != NULL) {
        *out = mapped;
        return true;
    }
    struct crs_iterator *ni = dmfm_arena_calloc(ctx->page, 1, sizeof(*ni));
    if (ni == NULL) {
        promote_fail(ctx);
        return false;
    }
    ni->kind = old->kind;
    ni->index = old->index;
    ni->remaining = old->remaining;
    ni->elem_kind = old->elem_kind;
    ni->has_closure = old->has_closure;
    ni->persistent = true;
    if (!map_add(ctx, old, ni)) {
        return false;
    }
    if (old->seq != NULL) {
        if (!promote_seq(ctx, old->seq, &ni->seq)) {
            return false;
        }
    }
    if (old->map != NULL) {
        if (!promote_map(ctx, old->map, &ni->map)) {
            return false;
        }
    }
    if (old->upstream != NULL) {
        if (!promote_iterator(ctx, old->upstream, &ni->upstream)) {
            return false;
        }
    }
    if (ni->has_closure &&
        !promote_value(ctx, &old->closure, &ni->closure)) {
        return false;
    }
    *out = ni;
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
    case CRS_VAL_VEC:
    case CRS_VAL_ARRAY: {
        if (in->as.seq == NULL) {
            *out = *in;
            return true;
        }
        struct crs_seq *ns = NULL;
        if (!promote_seq(ctx, in->as.seq, &ns)) {
            return false;
        }
        *out = in->type == CRS_VAL_VEC ? crs_value_vec(ns) : crs_value_array(ns);
        return true;
    }
    case CRS_VAL_TUPLE: {
        if (in->as.tuple == NULL) {
            *out = *in;
            return true;
        }
        struct crs_tuple *nt = NULL;
        if (!promote_tuple(ctx, in->as.tuple, &nt)) {
            return false;
        }
        *out = crs_value_tuple(nt);
        return true;
    }
    case CRS_VAL_MAP: {
        if (in->as.map == NULL) {
            *out = *in;
            return true;
        }
        struct crs_map *nm = NULL;
        if (!promote_map(ctx, in->as.map, &nm)) {
            return false;
        }
        *out = crs_value_map(nm);
        return true;
    }
    case CRS_VAL_ENUM: {
        if (in->as.enum_val == NULL) {
            *out = *in;
            return true;
        }
        struct crs_enum *ne = NULL;
        if (!promote_enum(ctx, in->as.enum_val, &ne)) {
            return false;
        }
        *out = crs_value_enum(ne);
        return true;
    }
    case CRS_VAL_ITERATOR: {
        if (in->as.iter == NULL) {
            *out = *in;
            return true;
        }
        struct crs_iterator *ni = NULL;
        if (!promote_iterator(ctx, in->as.iter, &ni)) {
            return false;
        }
        *out = crs_value_iterator(ni);
        return true;
    }
    case CRS_VAL_RNG: {
        if (in->as.rng == NULL) {
            *out = *in;
            return true;
        }
        struct crs_rng *nr = NULL;
        if (!promote_rng(ctx, in->as.rng, &nr)) {
            return false;
        }
        *out = crs_value_rng(nr);
        return true;
    }
    case CRS_VAL_RANGE: {
        if (in->as.range == NULL) {
            *out = *in;
            return true;
        }
        struct crs_range *nr = NULL;
        if (!promote_range(ctx, in->as.range, &nr)) {
            return false;
        }
        *out = crs_value_range(nr);
        return true;
    }
    default:
        *out = *in;
        return true;
    }
}

bool crs_value_promote_state(struct crs_promote_state *state,
                             struct dmfm_arena *page, const struct crs_value *in,
                             struct crs_value *out)
{
    if (state == NULL || page == NULL || in == NULL || out == NULL) {
        return false;
    }
    struct promote_ctx ctx;
    dmfm_memset(&ctx, 0, sizeof(ctx));
    ctx.page = page;
    ctx.state = state;
    bool ok = promote_value(&ctx, in, out);
    if (!ok || ctx.failed) {
        log_error("crustscript: failed to promote persistent value");
        return false;
    }
    return true;
}

bool crs_value_promote(struct dmfm_arena *page, const struct crs_value *in,
                       struct crs_value *out)
{
    if (page == NULL || in == NULL || out == NULL) {
        return false;
    }
    struct crs_promote_state state;
    dmfm_memset(&state, 0, sizeof(state));
    bool ok = crs_value_promote_state(&state, page, in, out);
    crs_promote_state_clear(&state);
    return ok;
}
