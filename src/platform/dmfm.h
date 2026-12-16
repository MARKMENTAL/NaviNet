#ifndef NAVINET_PLATFORM_DMFM_H
#define NAVINET_PLATFORM_DMFM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * DMFM (Dynamic Memory Function Manager): checked allocation and bulk-memory
 * layer for NaviNet's first-party code. Single-threaded by design; vendored
 * libraries and the mmap'd framebuffer stay on raw memory operations.
 *
 * Normal mode keeps block metadata/canaries around each heap allocation and a
 * sorted registry for exact/interior pointer validation, with a bounded FIFO
 * quarantine that poisons freed payloads. Guard mode (NAVINET_DMFM_GUARD=1 or
 * dmfm_set_guard_mode) maps each allocation with a trailing PROT_NONE page and
 * mprotects quarantined payloads so stale raw accesses fault immediately.
 */

#define DMFM_STATE_ALLOCATED 1u
#define DMFM_STATE_QUARANTINED 2u

struct dmfm_stats {
    size_t live_blocks;
    size_t live_bytes;
    size_t peak_blocks;
    size_t peak_bytes;
    size_t total_allocations;
    size_t total_frees;
    size_t quarantined_blocks;
    size_t quarantined_bytes;
    size_t guarded_blocks;
    size_t guarded_bytes;
};

struct dmfm_block_info {
    const void *base; /* payload base */
    size_t size;
    const char *file;
    int line;
    unsigned state;
    bool guarded;
};

struct dmfm_arena_item {
    void *ptr;
    size_t size;
};

struct dmfm_arena {
    struct dmfm_arena_item *items;
    size_t count;
    size_t capacity;
    size_t live_bytes;
    size_t peak_bytes;
    size_t total_allocations;
    size_t resets;
};

void dmfm_shutdown(void);
void dmfm_set_guard_mode(bool enabled);
void dmfm_set_quarantine_limits(size_t max_blocks, size_t max_bytes);
void dmfm_get_stats(struct dmfm_stats *out);
bool dmfm_check_access(const void *ptr, size_t len, bool write);
bool dmfm_block_info(const void *ptr, struct dmfm_block_info *out);

void dmfm_arena_init(struct dmfm_arena *arena);
void dmfm_arena_reset(struct dmfm_arena *arena);
void dmfm_arena_free(struct dmfm_arena *arena);

void *dmfm_arena_alloc_impl(struct dmfm_arena *arena, size_t size,
                            const char *file, int line);
void *dmfm_arena_calloc_impl(struct dmfm_arena *arena, size_t count, size_t size,
                             const char *file, int line);
#define dmfm_arena_alloc(arena, size) \
    dmfm_arena_alloc_impl((arena), (size), __FILE__, __LINE__)
#define dmfm_arena_calloc(arena, count, size) \
    dmfm_arena_calloc_impl((arena), (count), (size), __FILE__, __LINE__)

void *dmfm_malloc_impl(size_t size, const char *file, int line);
void *dmfm_calloc_impl(size_t count, size_t size, const char *file, int line);
void *dmfm_realloc_impl(void *ptr, size_t size, const char *file, int line);
void dmfm_free_impl(void *ptr, const char *file, int line);
char *dmfm_strdup_impl(const char *s, const char *file, int line);
void *dmfm_memcpy_impl(void *dst, const void *src, size_t n,
                       const char *file, int line);
void *dmfm_memmove_impl(void *dst, const void *src, size_t n,
                        const char *file, int line);
void *dmfm_memset_impl(void *dst, int value, size_t n,
                       const char *file, int line);

#ifndef DMFM_DISABLED

#define dmfm_malloc(size) dmfm_malloc_impl((size), __FILE__, __LINE__)
#define dmfm_calloc(count, size) \
    dmfm_calloc_impl((count), (size), __FILE__, __LINE__)
#define dmfm_realloc(ptr, size) dmfm_realloc_impl((ptr), (size), __FILE__, __LINE__)
#define dmfm_free(ptr) dmfm_free_impl((ptr), __FILE__, __LINE__)
#define dmfm_strdup(s) dmfm_strdup_impl((s), __FILE__, __LINE__)
#define dmfm_memcpy(dst, src, n) \
    dmfm_memcpy_impl((dst), (src), (n), __FILE__, __LINE__)
#define dmfm_memmove(dst, src, n) \
    dmfm_memmove_impl((dst), (src), (n), __FILE__, __LINE__)
#define dmfm_memset(dst, value, n) \
    dmfm_memset_impl((dst), (value), (n), __FILE__, __LINE__)

#else

#include <stdlib.h>
#include <string.h>

#define dmfm_malloc(size) malloc(size)
#define dmfm_calloc(count, size) calloc((count), (size))
#define dmfm_realloc(ptr, size) realloc((ptr), (size))
#define dmfm_free(ptr) free(ptr)
#define dmfm_strdup(s) strdup(s)
#define dmfm_memcpy(dst, src, n) memcpy((dst), (src), (n))
#define dmfm_memmove(dst, src, n) memmove((dst), (src), (n))
#define dmfm_memset(dst, value, n) memset((dst), (value), (n))

#endif

#define DMFM_FREE(ptr) \
    do { \
        dmfm_free(ptr); \
        (ptr) = NULL; \
    } while (0)

#endif
