#include "doc/arena.h"

#include "platform/dmfm.h"

#include <stdalign.h>
#include <string.h>

struct doc_arena_chunk {
    struct doc_arena_chunk *next;
    unsigned char *data;
    size_t cap;
    size_t used;
};

static size_t arena_align_up(size_t value, size_t align)
{
    if (align <= 1u) {
        return value;
    }
    size_t rem = value % align;
    return rem == 0 ? value : value + (align - rem);
}

static unsigned char *arena_ptr_align(unsigned char *ptr, size_t align)
{
    uintptr_t addr = (uintptr_t)ptr;
    uintptr_t rem = addr % align;
    if (rem != 0) {
        addr += (uintptr_t)(align - rem);
    }
    return (unsigned char *)addr;
}

void doc_arena_init(struct doc_arena *arena, size_t max_bytes)
{
    if (arena == NULL) {
        return;
    }
    dmfm_memset(arena, 0, sizeof(*arena));
    arena->max_bytes = max_bytes;
    arena->next_chunk = DOC_ARENA_CHUNK_MIN;
}

void doc_arena_free(struct doc_arena *arena)
{
    if (arena == NULL) {
        return;
    }
    struct doc_arena_chunk *chunk = arena->chunks;
    while (chunk != NULL) {
        struct doc_arena_chunk *next = chunk->next;
        DMFM_FREE(chunk);
        chunk = next;
    }
    dmfm_memset(arena, 0, sizeof(*arena));
}

void *doc_arena_alloc(struct doc_arena *arena, size_t size)
{
    if (arena == NULL) {
        return NULL;
    }
    if (size == 0) {
        size = 1;
    }
    const size_t align = alignof(max_align_t);
    if (size > SIZE_MAX - align) {
        return NULL;
    }
    struct doc_arena_chunk *chunk = arena->chunks;
    if (chunk != NULL) {
        size_t offset = arena_align_up(chunk->used, align);
        if (offset <= chunk->cap && size <= chunk->cap - offset) {
            void *ptr = chunk->data + offset;
            chunk->used = offset + size;
            arena->allocations++;
            return ptr;
        }
    }
    size_t cap = arena->next_chunk;
    if (cap < DOC_ARENA_CHUNK_MIN) {
        cap = DOC_ARENA_CHUNK_MIN;
    }
    if (cap < size) {
        cap = size;
    }
    size_t header = sizeof(struct doc_arena_chunk) + align;
    if (cap > SIZE_MAX - header) {
        return NULL;
    }
    size_t total = header + cap;
    if (arena->max_bytes != 0 &&
        (total > arena->max_bytes || arena->bytes > arena->max_bytes - total)) {
        return NULL;
    }
    struct doc_arena_chunk *fresh = dmfm_malloc(total);
    if (fresh == NULL) {
        return NULL;
    }
    fresh->next = arena->chunks;
    fresh->data = arena_ptr_align((unsigned char *)(fresh + 1), align);
    fresh->cap = (size_t)((unsigned char *)fresh + total - fresh->data);
    if (fresh->cap < size) {
        DMFM_FREE(fresh);
        return NULL;
    }
    fresh->used = size;
    arena->chunks = fresh;
    arena->bytes += total;
    if (arena->bytes > arena->peak_bytes) {
        arena->peak_bytes = arena->bytes;
    }
    if (arena->next_chunk < DOC_ARENA_CHUNK_MAX) {
        size_t next = arena->next_chunk * 2u;
        arena->next_chunk = next > DOC_ARENA_CHUNK_MAX ? DOC_ARENA_CHUNK_MAX : next;
    }
    arena->allocations++;
    return fresh->data;
}

void *doc_arena_calloc(struct doc_arena *arena, size_t count, size_t size)
{
    if (count != 0 && size > SIZE_MAX / count) {
        return NULL;
    }
    size_t total = count * size;
    void *ptr = doc_arena_alloc(arena, total);
    if (ptr != NULL && total > 0) {
        dmfm_memset(ptr, 0, total);
    }
    return ptr;
}

char *doc_arena_strdup_len(struct doc_arena *arena, const char *text, size_t len)
{
    if (arena == NULL || text == NULL || len == SIZE_MAX) {
        return NULL;
    }
    char *copy = doc_arena_alloc(arena, len + 1);
    if (copy == NULL) {
        return NULL;
    }
    if (len > 0) {
        dmfm_memcpy(copy, text, len);
    }
    copy[len] = '\0';
    return copy;
}
