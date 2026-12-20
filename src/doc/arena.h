#ifndef NAVINET_DOC_ARENA_H
#define NAVINET_DOC_ARENA_H

#include <stddef.h>
#include <stdint.h>

#define DOC_ARENA_DEFAULT_MAX (8u * 1024u * 1024u)
#define DOC_ARENA_CHUNK_MIN 4096u
#define DOC_ARENA_CHUNK_MAX 65536u

struct doc_arena_chunk;

struct doc_arena {
    struct doc_arena_chunk *chunks;
    size_t bytes;      /* committed chunk bytes, including chunk headers */
    size_t peak_bytes;
    size_t allocations;
    size_t max_bytes;  /* 0 = unlimited */
    size_t next_chunk;
};

void doc_arena_init(struct doc_arena *arena, size_t max_bytes);
void doc_arena_free(struct doc_arena *arena);
void *doc_arena_alloc(struct doc_arena *arena, size_t size);
void *doc_arena_calloc(struct doc_arena *arena, size_t count, size_t size);
char *doc_arena_strdup_len(struct doc_arena *arena, const char *text, size_t len);

static inline char *doc_arena_strdup(struct doc_arena *arena, const char *text)
{
    if (arena == NULL || text == NULL) {
        return NULL;
    }
    size_t len = 0;
    while (text[len] != '\0') {
        len++;
    }
    return doc_arena_strdup_len(arena, text, len);
}

#endif
