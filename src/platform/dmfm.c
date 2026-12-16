#include "platform/dmfm.h"

#include "platform/log.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define DMFM_MAGIC 0x4e41564d454d4f52ULL
#define DMFM_CANARY_SIZE 16u
#define DMFM_CANARY_BYTE 0xC5u
#define DMFM_POISON_BYTE 0xDDu
#define DMFM_ALIGNMENT ((size_t)_Alignof(max_align_t))

struct dmfm_header {
    uint64_t magic;
    size_t size;
    uint32_t state;
    uint32_t flags;
    const char *file;
    int line;
};

struct dmfm_block {
    void *payload;
    void *raw;
    size_t size;
    size_t raw_size;      /* full backing allocation / mapping size */
    size_t guard_rw_size; /* guard mode: RW bytes before the guard page */
    uint32_t state;
    bool guarded;
    const char *file;
    int line;
};

static struct dmfm_block *g_blocks;
static size_t g_block_count;
static size_t g_block_cap;

static void **g_q_items;
static size_t g_q_cap;
static size_t g_q_len;
static size_t g_q_head;
static size_t g_q_max_blocks = 32;
static size_t g_q_max_bytes = 128u * 1024u;

static bool g_guard_enabled;
static bool g_initialized;
static size_t g_page_size;
static struct dmfm_stats g_stats;

static void quarantine_trim(void);

static size_t round_up_unchecked(size_t value, size_t align)
{
    size_t rem = value % align;
    return rem == 0 ? value : value + (align - rem);
}

static bool round_up_checked(size_t value, size_t align, size_t *out)
{
    size_t rem = value % align;
    if (rem == 0) {
        *out = value;
        return true;
    }
    size_t add = align - rem;
    if (value > SIZE_MAX - add) {
        return false;
    }
    *out = value + add;
    return true;
}

static size_t parse_env_size(const char *name, size_t fallback)
{
    const char *s = getenv(name);
    if (s == NULL || s[0] == '\0') {
        return fallback;
    }
    char *end = NULL;
    unsigned long v = strtoul(s, &end, 10);
    if (end == s) {
        return fallback;
    }
    return (size_t)v;
}

static bool parse_env_bool(const char *name)
{
    const char *s = getenv(name);
    if (s == NULL || s[0] == '\0') {
        return false;
    }
    return strcmp(s, "1") == 0 || strcmp(s, "true") == 0 ||
           strcmp(s, "yes") == 0 || strcmp(s, "on") == 0;
}

static void ensure_init(void)
{
    if (g_initialized) {
        return;
    }
    g_initialized = true;
    long ps = sysconf(_SC_PAGESIZE);
    g_page_size = ps > 0 ? (size_t)ps : 4096u;
    g_guard_enabled = parse_env_bool("NAVINET_DMFM_GUARD");
    g_q_max_blocks = parse_env_size("NAVINET_DMFM_QBLOCKS", 32u);
    g_q_max_bytes = parse_env_size("NAVINET_DMFM_QBYTES", 128u * 1024u);
}

static void dmfm_fail(const char *op, const char *reason, const void *ptr,
                      const struct dmfm_block *block, const char *file, int line)
{
    const char *caller_file = file != NULL ? file : "?";
    if (block != NULL) {
        log_error("dmfm %s: %s at %s:%d ptr=%p (size=%zu alloc=%s:%d state=%u)",
                  op, reason, caller_file, line, ptr, block->size,
                  block->file != NULL ? block->file : "?", block->line, block->state);
    } else {
        log_error("dmfm %s: %s at %s:%d ptr=%p", op, reason, caller_file, line, ptr);
    }
    abort();
}

static struct dmfm_header *block_header(const struct dmfm_block *b)
{
    return (struct dmfm_header *)b->raw;
}

static size_t header_offset(void)
{
    return round_up_unchecked(sizeof(struct dmfm_header), DMFM_ALIGNMENT);
}

static void block_write_canaries(const struct dmfm_block *b)
{
    if (b->guarded) {
        uintptr_t start = (uintptr_t)b->raw + header_offset();
        uintptr_t payload = (uintptr_t)b->payload;
        uintptr_t end = (uintptr_t)b->raw + b->guard_rw_size;
        if (payload > start) {
            memset((void *)start, DMFM_CANARY_BYTE, payload - start);
        }
        uintptr_t trail_start = payload + b->size;
        if (end > trail_start) {
            memset((void *)trail_start, DMFM_CANARY_BYTE, end - trail_start);
        }
        return;
    }
    unsigned char *lead = (unsigned char *)b->payload - DMFM_CANARY_SIZE;
    unsigned char *trail = (unsigned char *)b->payload + b->size;
    memset(lead, DMFM_CANARY_BYTE, DMFM_CANARY_SIZE);
    memset(trail, DMFM_CANARY_BYTE, DMFM_CANARY_SIZE);
}

static bool block_canaries_ok(const struct dmfm_block *b)
{
    if (b->guarded) {
        uintptr_t start = (uintptr_t)b->raw + header_offset();
        uintptr_t payload = (uintptr_t)b->payload;
        uintptr_t end = (uintptr_t)b->raw + b->guard_rw_size;
        for (uintptr_t p = start; p < payload; p++) {
            if (*(const unsigned char *)p != DMFM_CANARY_BYTE) {
                return false;
            }
        }
        uintptr_t trail = payload + b->size;
        for (uintptr_t p = trail; p < end; p++) {
            if (*(const unsigned char *)p != DMFM_CANARY_BYTE) {
                return false;
            }
        }
        return true;
    }
    const unsigned char *lead = (const unsigned char *)b->payload - DMFM_CANARY_SIZE;
    const unsigned char *trail = (const unsigned char *)b->payload + b->size;
    for (size_t i = 0; i < DMFM_CANARY_SIZE; i++) {
        if (lead[i] != DMFM_CANARY_BYTE || trail[i] != DMFM_CANARY_BYTE) {
            return false;
        }
    }
    return true;
}

static void block_write_header(const struct dmfm_block *b)
{
    struct dmfm_header *h = block_header(b);
    h->magic = DMFM_MAGIC;
    h->size = b->size;
    h->state = b->state;
    h->flags = b->guarded ? 1u : 0u;
    h->file = b->file;
    h->line = b->line;
}

static bool block_header_ok(const struct dmfm_block *b)
{
    const struct dmfm_header *h = block_header(b);
    return h->magic == DMFM_MAGIC && h->size == b->size &&
           h->state == b->state && h->flags == (b->guarded ? 1u : 0u);
}

static int registry_insert(const struct dmfm_block *b)
{
    if (g_block_count >= g_block_cap) {
        size_t cap = g_block_cap == 0 ? 16u : g_block_cap * 2u;
        if (cap < g_block_cap || cap > SIZE_MAX / sizeof(*g_blocks)) {
            return -1;
        }
        struct dmfm_block *blocks =
            (struct dmfm_block *)realloc(g_blocks, cap * sizeof(*blocks));
        if (blocks == NULL) {
            return -1;
        }
        g_blocks = blocks;
        g_block_cap = cap;
    }
    uintptr_t key = (uintptr_t)b->raw;
    size_t lo = 0;
    size_t hi = g_block_count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2u;
        if ((uintptr_t)g_blocks[mid].raw < key) {
            lo = mid + 1u;
        } else {
            hi = mid;
        }
    }
    if (g_block_count > lo) {
        memmove(&g_blocks[lo + 1u], &g_blocks[lo],
                (g_block_count - lo) * sizeof(*g_blocks));
    }
    g_blocks[lo] = *b;
    g_block_count++;
    return 0;
}

static void registry_remove(size_t idx)
{
    if (idx >= g_block_count) {
        return;
    }
    if (idx + 1u < g_block_count) {
        memmove(&g_blocks[idx], &g_blocks[idx + 1u],
                (g_block_count - idx - 1u) * sizeof(*g_blocks));
    }
    g_block_count--;
}

static long find_exact_index(const void *ptr)
{
    uintptr_t key = (uintptr_t)ptr;
    size_t lo = 0;
    size_t hi = g_block_count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2u;
        uintptr_t base = (uintptr_t)g_blocks[mid].payload;
        if (base < key) {
            lo = mid + 1u;
        } else {
            hi = mid;
        }
    }
    if (lo < g_block_count && (uintptr_t)g_blocks[lo].payload == key) {
        return (long)lo;
    }
    return -1;
}

/* Returns the index of a block whose full backing range intersects
 * [ptr, ptr+len), or -1 when the range is unmanaged. */
static long find_touching_index(const void *ptr, size_t len)
{
    if (ptr == NULL || len == 0) {
        return -1;
    }
    uintptr_t start = (uintptr_t)ptr;
    uintptr_t end = start + len;
    size_t lo = 0;
    size_t hi = g_block_count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2u;
        if ((uintptr_t)g_blocks[mid].raw <= start) {
            lo = mid + 1u;
        } else {
            hi = mid;
        }
    }
    if (lo > 0) {
        size_t cand = lo - 1u;
        uintptr_t raw_end = (uintptr_t)g_blocks[cand].raw + g_blocks[cand].raw_size;
        if (start < raw_end) {
            return (long)cand;
        }
        if (lo < g_block_count && (uintptr_t)g_blocks[lo].raw < end) {
            return (long)lo;
        }
        return -1;
    }
    if (lo < g_block_count && (uintptr_t)g_blocks[lo].raw < end) {
        return (long)lo;
    }
    return -1;
}

static bool access_valid(const void *ptr, size_t len, bool write,
                         const char **reason, const struct dmfm_block **out_block)
{
    (void)write;
    if (len == 0) {
        return true;
    }
    if (ptr == NULL) {
        if (reason != NULL) {
            *reason = "null pointer";
        }
        return false;
    }
    uintptr_t start = (uintptr_t)ptr;
    if (len > UINTPTR_MAX - start) {
        if (reason != NULL) {
            *reason = "pointer range overflow";
        }
        return false;
    }
    long idx = find_touching_index(ptr, len);
    if (idx < 0) {
        return true;
    }
    const struct dmfm_block *b = &g_blocks[idx];
    if (out_block != NULL) {
        *out_block = b;
    }
    if (b->state != DMFM_STATE_ALLOCATED) {
        if (reason != NULL) {
            *reason = "use after free";
        }
        return false;
    }
    uintptr_t p0 = (uintptr_t)b->payload;
    uintptr_t p1 = p0 + b->size;
    uintptr_t end = start + len;
    if (start < p0) {
        if (reason != NULL) {
            *reason = "buffer underflow";
        }
        return false;
    }
    if (end > p1) {
        if (reason != NULL) {
            *reason = "buffer overflow";
        }
        return false;
    }
    return true;
}

static void validate_or_fail(const void *ptr, size_t len, bool write,
                             const char *op, const char *file, int line)
{
    if (len == 0) {
        return;
    }
    const char *reason = "invalid access";
    const struct dmfm_block *b = NULL;
    if (!access_valid(ptr, len, write, &reason, &b)) {
        dmfm_fail(op, reason, ptr, b, file, line);
    }
}

static void release_block_memory(const struct dmfm_block *b)
{
    if (b->guarded) {
        if (b->raw != NULL && b->raw_size > 0) {
            munmap(b->raw, b->raw_size);
        }
        if (g_stats.guarded_blocks > 0) {
            g_stats.guarded_blocks--;
        }
        if (g_stats.guarded_bytes >= b->size) {
            g_stats.guarded_bytes -= b->size;
        } else {
            g_stats.guarded_bytes = 0;
        }
    } else {
        free(b->raw);
    }
}

static int quarantine_reserve(void)
{
    if (g_q_head + g_q_len < g_q_cap) {
        return 0;
    }
    if (g_q_head > 0) {
        if (g_q_len > 0) {
            memmove(g_q_items, g_q_items + g_q_head, g_q_len * sizeof(*g_q_items));
        }
        g_q_head = 0;
        if (g_q_len < g_q_cap) {
            return 0;
        }
    }
    size_t cap = g_q_cap == 0 ? 16u : g_q_cap * 2u;
    if (cap < g_q_cap || cap > SIZE_MAX / sizeof(*g_q_items)) {
        return -1;
    }
    void **items = (void **)realloc(g_q_items, cap * sizeof(*items));
    if (items == NULL) {
        return -1;
    }
    g_q_items = items;
    g_q_cap = cap;
    return 0;
}

static void quarantine_push(void *payload)
{
    g_q_items[g_q_head + g_q_len] = payload;
    g_q_len++;
}

static void *quarantine_pop(void)
{
    if (g_q_len == 0) {
        return NULL;
    }
    void *payload = g_q_items[g_q_head];
    g_q_head++;
    g_q_len--;
    if (g_q_len == 0) {
        g_q_head = 0;
    }
    return payload;
}

static void quarantine_trim(void)
{
    while (g_q_len > 0 &&
           (g_q_len > g_q_max_blocks || g_stats.quarantined_bytes > g_q_max_bytes)) {
        void *payload = quarantine_pop();
        if (payload == NULL) {
            break;
        }
        long idx = find_exact_index(payload);
        if (idx < 0) {
            continue;
        }
        struct dmfm_block b = g_blocks[idx];
        if (g_stats.quarantined_blocks > 0) {
            g_stats.quarantined_blocks--;
        }
        if (g_stats.quarantined_bytes >= b.size) {
            g_stats.quarantined_bytes -= b.size;
        } else {
            g_stats.quarantined_bytes = 0;
        }
        release_block_memory(&b);
        registry_remove((size_t)idx);
    }
}

static void *alloc_block(size_t size, const char *file, int line)
{
    ensure_init();
    struct dmfm_block b;
    memset(&b, 0, sizeof(b));
    if (g_guard_enabled) {
        size_t aligned_size = 0;
        size_t base_size = size == 0 ? DMFM_ALIGNMENT : size;
        if (!round_up_checked(base_size, DMFM_ALIGNMENT, &aligned_size)) {
            return NULL;
        }
        size_t header_off = header_offset();
        if (aligned_size > SIZE_MAX - header_off - DMFM_CANARY_SIZE) {
            return NULL;
        }
        size_t need = header_off + DMFM_CANARY_SIZE + aligned_size;
        size_t rw_size = 0;
        if (!round_up_checked(need, g_page_size, &rw_size) ||
            rw_size > SIZE_MAX - g_page_size) {
            return NULL;
        }
        size_t total_map = rw_size + g_page_size;
        void *base = mmap(NULL, total_map, PROT_READ | PROT_WRITE,
                          MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (base == MAP_FAILED) {
            return NULL;
        }
        if (mprotect((unsigned char *)base + rw_size, g_page_size, PROT_NONE) != 0) {
            munmap(base, total_map);
            return NULL;
        }
        b.raw = base;
        b.raw_size = total_map;
        b.guard_rw_size = rw_size;
        b.payload = (unsigned char *)base + rw_size - aligned_size;
        b.size = size;
        b.guarded = true;
    } else {
        size_t payload_off = header_offset() + DMFM_CANARY_SIZE;
        if (size > SIZE_MAX - payload_off - DMFM_CANARY_SIZE) {
            return NULL;
        }
        size_t total = payload_off + size + DMFM_CANARY_SIZE;
        void *raw = malloc(total);
        if (raw == NULL) {
            return NULL;
        }
        b.raw = raw;
        b.raw_size = total;
        b.payload = (unsigned char *)raw + payload_off;
        b.size = size;
        b.guarded = false;
    }
    b.state = DMFM_STATE_ALLOCATED;
    b.file = file;
    b.line = line;
    block_write_header(&b);
    block_write_canaries(&b);
    if (registry_insert(&b) != 0) {
        release_block_memory(&b);
        return NULL;
    }
    g_stats.live_blocks++;
    g_stats.live_bytes += size;
    if (g_stats.live_blocks > g_stats.peak_blocks) {
        g_stats.peak_blocks = g_stats.live_blocks;
    }
    if (g_stats.live_bytes > g_stats.peak_bytes) {
        g_stats.peak_bytes = g_stats.live_bytes;
    }
    g_stats.total_allocations++;
    if (b.guarded) {
        g_stats.guarded_blocks++;
        g_stats.guarded_bytes += size;
    }
    return b.payload;
}

void *dmfm_malloc_impl(size_t size, const char *file, int line)
{
    return alloc_block(size, file, line);
}

void *dmfm_calloc_impl(size_t count, size_t size, const char *file, int line)
{
    if (count == 0 || size == 0) {
        return alloc_block(0, file, line);
    }
    if (count > SIZE_MAX / size) {
        return NULL;
    }
    size_t total = count * size;
    void *ptr = alloc_block(total, file, line);
    if (ptr == NULL) {
        return NULL;
    }
    if (total > 0) {
        memset(ptr, 0, total);
    }
    return ptr;
}

void *dmfm_realloc_impl(void *ptr, size_t size, const char *file, int line)
{
    ensure_init();
    if (ptr == NULL) {
        return alloc_block(size, file, line);
    }
    if (size == 0) {
        dmfm_free_impl(ptr, file, line);
        return NULL;
    }
    long idx = find_exact_index(ptr);
    if (idx < 0) {
        const char *reason = "pointer was not allocated by DMFM";
        const struct dmfm_block *b = NULL;
        long touch = find_touching_index(ptr, 1);
        if (touch >= 0) {
            b = &g_blocks[touch];
            reason = "interior pointer passed to realloc";
        }
        dmfm_fail("realloc", reason, ptr, b, file, line);
    }
    struct dmfm_block *b = &g_blocks[idx];
    if (b->state != DMFM_STATE_ALLOCATED) {
        dmfm_fail("realloc", "use after free", ptr, b, file, line);
    }
    if (!block_header_ok(b)) {
        dmfm_fail("realloc", "block header corrupted", ptr, b, file, line);
    }
    if (!block_canaries_ok(b)) {
        dmfm_fail("realloc", "canary corrupted", ptr, b, file, line);
    }
    if (size == b->size) {
        return ptr;
    }
    size_t old_size = b->size;
    void *old_payload = b->payload;
    void *replacement = alloc_block(size, file, line);
    if (replacement == NULL) {
        return NULL;
    }
    size_t copy_size = old_size < size ? old_size : size;
    if (copy_size > 0) {
        memcpy(replacement, old_payload, copy_size);
    }
    dmfm_free_impl(ptr, file, line);
    return replacement;
}

void dmfm_free_impl(void *ptr, const char *file, int line)
{
    ensure_init();
    if (ptr == NULL) {
        return;
    }
    long idx = find_exact_index(ptr);
    if (idx < 0) {
        const char *reason = "pointer was not allocated by DMFM";
        const struct dmfm_block *b = NULL;
        long touch = find_touching_index(ptr, 1);
        if (touch >= 0) {
            b = &g_blocks[touch];
            reason = "interior pointer passed to free";
        }
        dmfm_fail("free", reason, ptr, b, file, line);
    }
    struct dmfm_block *b = &g_blocks[idx];
    if (b->state != DMFM_STATE_ALLOCATED) {
        dmfm_fail("free", "double free / use after free", ptr, b, file, line);
    }
    if (!block_header_ok(b)) {
        dmfm_fail("free", "block header corrupted", ptr, b, file, line);
    }
    if (!block_canaries_ok(b)) {
        dmfm_fail("free", "canary corrupted", ptr, b, file, line);
    }

    void *payload = b->payload;
    size_t block_size = b->size;
    bool guarded = b->guarded;
    b->state = DMFM_STATE_QUARANTINED;
    struct dmfm_header *h = block_header(b);
    h->state = DMFM_STATE_QUARANTINED;
    if (block_size > 0) {
        memset(payload, DMFM_POISON_BYTE, block_size);
    }
    if (guarded) {
        if (mprotect(b->raw, b->guard_rw_size, PROT_NONE) != 0) {
            dmfm_fail("free", "mprotect quarantine failed", ptr, b, file, line);
        }
    }

    if (g_stats.live_blocks > 0) {
        g_stats.live_blocks--;
    }
    if (g_stats.live_bytes >= block_size) {
        g_stats.live_bytes -= block_size;
    } else {
        g_stats.live_bytes = 0;
    }
    g_stats.total_frees++;

    bool keep = g_q_max_blocks > 0 && g_q_max_bytes > 0 &&
                block_size <= g_q_max_bytes;
    if (keep && quarantine_reserve() == 0) {
        quarantine_push(payload);
        g_stats.quarantined_blocks++;
        g_stats.quarantined_bytes += block_size;
        quarantine_trim();
    } else {
        struct dmfm_block copy = g_blocks[idx];
        release_block_memory(&copy);
        registry_remove((size_t)idx);
    }
}

char *dmfm_strdup_impl(const char *s, const char *file, int line)
{
    if (s == NULL) {
        return NULL;
    }
    size_t len = strlen(s) + 1u;
    char *copy = alloc_block(len, file, line);
    if (copy != NULL) {
        memcpy(copy, s, len);
    }
    return copy;
}

void *dmfm_memcpy_impl(void *dst, const void *src, size_t n,
                       const char *file, int line)
{
    ensure_init();
    if (n == 0) {
        return dst;
    }
    validate_or_fail(dst, n, true, "memcpy", file, line);
    validate_or_fail(src, n, false, "memcpy", file, line);
    uintptr_t d = (uintptr_t)dst;
    uintptr_t s = (uintptr_t)src;
    if (d < s + n && s < d + n) {
        dmfm_fail("memcpy", "overlapping source and destination", dst, NULL, file, line);
    }
    return memcpy(dst, src, n);
}

void *dmfm_memmove_impl(void *dst, const void *src, size_t n,
                        const char *file, int line)
{
    ensure_init();
    if (n == 0) {
        return dst;
    }
    validate_or_fail(dst, n, true, "memmove", file, line);
    validate_or_fail(src, n, false, "memmove", file, line);
    return memmove(dst, src, n);
}

void *dmfm_memset_impl(void *dst, int value, size_t n,
                       const char *file, int line)
{
    ensure_init();
    if (n == 0) {
        return dst;
    }
    validate_or_fail(dst, n, true, "memset", file, line);
    return memset(dst, value, n);
}

bool dmfm_check_access(const void *ptr, size_t len, bool write)
{
    ensure_init();
    if (len == 0) {
        return true;
    }
    const char *reason = NULL;
    const struct dmfm_block *b = NULL;
    return access_valid(ptr, len, write, &reason, &b);
}

bool dmfm_block_info(const void *ptr, struct dmfm_block_info *out)
{
    ensure_init();
    if (out == NULL || ptr == NULL) {
        return false;
    }
    long idx = find_touching_index(ptr, 1);
    if (idx < 0) {
        return false;
    }
    const struct dmfm_block *b = &g_blocks[idx];
    out->base = b->payload;
    out->size = b->size;
    out->file = b->file;
    out->line = b->line;
    out->state = b->state;
    out->guarded = b->guarded;
    return true;
}

void dmfm_set_guard_mode(bool enabled)
{
    ensure_init();
    g_guard_enabled = enabled;
}

void dmfm_set_quarantine_limits(size_t max_blocks, size_t max_bytes)
{
    ensure_init();
    g_q_max_blocks = max_blocks;
    g_q_max_bytes = max_bytes;
    quarantine_trim();
}

void dmfm_get_stats(struct dmfm_stats *out)
{
    if (out == NULL) {
        return;
    }
    ensure_init();
    *out = g_stats;
}

void dmfm_shutdown(void)
{
    if (g_initialized) {
        for (size_t i = 0; i < g_block_count; i++) {
            release_block_memory(&g_blocks[i]);
        }
        free(g_blocks);
        free(g_q_items);
    }
    g_blocks = NULL;
    g_block_count = 0;
    g_block_cap = 0;
    g_q_items = NULL;
    g_q_cap = 0;
    g_q_len = 0;
    g_q_head = 0;
    g_q_max_blocks = 32u;
    g_q_max_bytes = 128u * 1024u;
    g_guard_enabled = false;
    g_initialized = false;
    g_page_size = 0;
    memset(&g_stats, 0, sizeof(g_stats));
}

void dmfm_arena_init(struct dmfm_arena *arena)
{
    if (arena != NULL) {
        memset(arena, 0, sizeof(*arena));
    }
}

void *dmfm_arena_alloc_impl(struct dmfm_arena *arena, size_t size,
                            const char *file, int line)
{
    if (arena == NULL) {
        return NULL;
    }
    if (arena->count >= arena->capacity) {
        size_t cap = arena->capacity == 0 ? 8u : arena->capacity * 2u;
        if (cap < arena->capacity || cap > SIZE_MAX / sizeof(*arena->items)) {
            return NULL;
        }
        struct dmfm_arena_item *items = (struct dmfm_arena_item *)realloc(
            arena->items, cap * sizeof(*items));
        if (items == NULL) {
            return NULL;
        }
        arena->items = items;
        arena->capacity = cap;
    }
    void *ptr = dmfm_malloc_impl(size, file, line);
    if (ptr == NULL) {
        return NULL;
    }
    arena->items[arena->count].ptr = ptr;
    arena->items[arena->count].size = size;
    arena->count++;
    arena->live_bytes += size;
    if (arena->live_bytes > arena->peak_bytes) {
        arena->peak_bytes = arena->live_bytes;
    }
    arena->total_allocations++;
    return ptr;
}

void *dmfm_arena_calloc_impl(struct dmfm_arena *arena, size_t count, size_t size,
                             const char *file, int line)
{
    if (count != 0 && size > SIZE_MAX / count) {
        return NULL;
    }
    size_t total = count * size;
    void *ptr = dmfm_arena_alloc_impl(arena, total, file, line);
    if (ptr != NULL && total > 0) {
        memset(ptr, 0, total);
    }
    return ptr;
}

void dmfm_arena_reset(struct dmfm_arena *arena)
{
    if (arena == NULL) {
        return;
    }
    for (size_t i = 0; i < arena->count; i++) {
        dmfm_free_impl(arena->items[i].ptr, __FILE__, __LINE__);
        arena->items[i].ptr = NULL;
        arena->items[i].size = 0;
    }
    arena->count = 0;
    arena->live_bytes = 0;
    arena->resets++;
}

void dmfm_arena_free(struct dmfm_arena *arena)
{
    if (arena == NULL) {
        return;
    }
    dmfm_arena_reset(arena);
    free(arena->items);
    memset(arena, 0, sizeof(*arena));
}
