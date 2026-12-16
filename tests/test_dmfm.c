#include "platform/dmfm.h"

#include <assert.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static void quiet_child(void)
{
    int fd = open("/dev/null", O_WRONLY);
    if (fd >= 0) {
        dup2(fd, STDERR_FILENO);
        close(fd);
    }
}

static void expect_signal(void (*fn)(void), int signo)
{
    pid_t pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
        quiet_child();
        fn();
        _exit(0);
    }
    int status = 0;
    assert(waitpid(pid, &status, 0) == pid);
    assert(WIFSIGNALED(status));
    assert(WTERMSIG(status) == signo);
}

static void child_setup(void)
{
    dmfm_shutdown();
    dmfm_set_quarantine_limits(32, 128u * 1024u);
}

static void fatal_double_free(void)
{
    child_setup();
    void *p = dmfm_malloc(16);
    assert(p != NULL);
    dmfm_free(p);
    dmfm_free(p);
}

static void fatal_foreign_free(void)
{
    child_setup();
    int x = 0;
    dmfm_free(&x);
}

static void fatal_interior_free(void)
{
    child_setup();
    char *p = dmfm_malloc(16);
    assert(p != NULL);
    dmfm_free(p + 4);
}

static void fatal_foreign_realloc(void)
{
    child_setup();
    int x = 0;
    dmfm_realloc(&x, 32);
}

static void fatal_overflow_dst(void)
{
    child_setup();
    char *p = dmfm_malloc(8);
    assert(p != NULL);
    char src[16] = { 0 };
    dmfm_memcpy(p, src, 9);
}

static void fatal_overflow_src(void)
{
    child_setup();
    char *p = dmfm_malloc(8);
    assert(p != NULL);
    char dst[16] = { 0 };
    dmfm_memcpy(dst, p, 9);
}

static void fatal_underflow(void)
{
    child_setup();
    char *p = dmfm_malloc(8);
    assert(p != NULL);
    char src[16] = { 0 };
    dmfm_memcpy(p - 1, src, 2);
}

static void fatal_memset_overflow(void)
{
    child_setup();
    char *p = dmfm_malloc(8);
    assert(p != NULL);
    dmfm_memset(p, 0, 9);
}

static void fatal_memcpy_overlap(void)
{
    child_setup();
    char *p = dmfm_malloc(16);
    assert(p != NULL);
    dmfm_memcpy(p + 2, p, 10);
}

static void fatal_unmanaged_overlap(void)
{
    child_setup();
    char buf[16] = { 0 };
    dmfm_memcpy(buf + 1, buf, 8);
}

static void fatal_freed_access(void)
{
    child_setup();
    char *p = dmfm_malloc(16);
    assert(p != NULL);
    dmfm_free(p);
    dmfm_memset(p, 1, 1);
}

static void fatal_canary_trail(void)
{
    child_setup();
    char *p = dmfm_malloc(16);
    assert(p != NULL);
    p[16] = 0;
    dmfm_free(p);
}

static void fatal_canary_lead(void)
{
    child_setup();
    char *p = dmfm_malloc(16);
    assert(p != NULL);
    p[-1] = 0;
    dmfm_free(p);
}

static void fatal_null_memcpy(void)
{
    child_setup();
    char src[8] = { 0 };
    dmfm_memcpy(NULL, src, 4);
}

static void guard_overflow_child(void)
{
    dmfm_shutdown();
    dmfm_set_guard_mode(true);
    void *p = dmfm_malloc(64);
    assert(p != NULL);
    volatile unsigned char *q = (volatile unsigned char *)p;
    q[64] = 1;
}

static void guard_underflow_free_child(void)
{
    dmfm_shutdown();
    dmfm_set_guard_mode(true);
    char *p = dmfm_malloc(64);
    assert(p != NULL);
    p[-1] = 0;
    dmfm_free(p);
}

static void test_basic(void)
{
    dmfm_shutdown();
    struct dmfm_stats s;
    dmfm_get_stats(&s);
    assert(s.live_blocks == 0 && s.live_bytes == 0);
    assert(s.total_allocations == 0 && s.total_frees == 0);

    char *p = dmfm_malloc(32);
    assert(p != NULL);
    assert(((uintptr_t)p % _Alignof(max_align_t)) == 0);
    dmfm_get_stats(&s);
    assert(s.live_blocks == 1 && s.live_bytes == 32);
    assert(s.peak_blocks == 1 && s.peak_bytes == 32);
    assert(s.total_allocations == 1);

    struct dmfm_block_info info;
    assert(dmfm_block_info(p, &info));
    assert(info.base == p && info.size == 32);
    assert(info.state == DMFM_STATE_ALLOCATED);
    assert(!info.guarded);
    assert(info.file != NULL && strstr(info.file, "test_dmfm.c") != NULL);
    assert(info.line > 0);

    assert(dmfm_check_access(p, 32, true));
    assert(dmfm_check_access(p + 4, 28, true));
    assert(!dmfm_check_access(p + 4, 29, true));
    assert(!dmfm_check_access(p + 32, 1, true));
    assert(!dmfm_check_access(p - 1, 1, true));

    dmfm_memset(p, 'A', 32);
    for (int i = 0; i < 32; i++) {
        assert(p[i] == 'A');
    }

    char *q = dmfm_malloc(32);
    assert(q != NULL);
    dmfm_memcpy(q, p, 32);
    assert(memcmp(p, q, 32) == 0);
    dmfm_memmove(q + 1, q, 31);
    assert(q[0] == 'A' && q[1] == 'A' && q[31] == 'A');

    char *copy = dmfm_strdup("hello dmfm");
    assert(copy != NULL && strcmp(copy, "hello dmfm") == 0);
    assert(dmfm_block_info(copy, &info));
    assert(info.size == strlen("hello dmfm") + 1);
    DMFM_FREE(copy);
    assert(copy == NULL);

    char stack[16];
    dmfm_memset(stack, 's', sizeof(stack));
    assert(dmfm_check_access(stack, sizeof(stack), true));
    dmfm_memcpy(p, stack, sizeof(stack));
    for (int i = 0; i < 16; i++) {
        assert(p[i] == 's');
    }
    dmfm_memcpy(stack, p, sizeof(stack));
    for (int i = 0; i < 16; i++) {
        assert(stack[i] == 's');
    }
    dmfm_memmove(stack + 1, stack, 15);
    assert(stack[0] == 's' && stack[1] == 's' && stack[15] == 's');

    char *c = dmfm_calloc(4, 8);
    assert(c != NULL);
    for (int i = 0; i < 32; i++) {
        assert(c[i] == 0);
    }
    assert(dmfm_calloc(SIZE_MAX / 2u + 1u, 2) == NULL);
    assert(dmfm_malloc(SIZE_MAX - 100u) == NULL);

    char *r = dmfm_realloc(p, 64);
    assert(r != NULL);
    for (int i = 0; i < 16; i++) {
        assert(r[i] == 's');
    }
    assert(dmfm_check_access(r, 64, true));
    assert(!dmfm_check_access(r + 64, 1, true));
    assert(r == dmfm_realloc(r, 64));

    assert(dmfm_realloc(q, 0) == NULL);
    dmfm_block_info(q, &info);
    assert(info.state == DMFM_STATE_QUARANTINED);
    dmfm_free(NULL);

    dmfm_free(r);
    dmfm_free(c);
    dmfm_get_stats(&s);
    assert(s.live_blocks == 0 && s.live_bytes == 0);
    assert(s.total_frees >= 3);
    dmfm_shutdown();
}

static void test_fatal_violations(void)
{
    expect_signal(fatal_double_free, SIGABRT);
    expect_signal(fatal_foreign_free, SIGABRT);
    expect_signal(fatal_interior_free, SIGABRT);
    expect_signal(fatal_foreign_realloc, SIGABRT);
    expect_signal(fatal_overflow_dst, SIGABRT);
    expect_signal(fatal_overflow_src, SIGABRT);
    expect_signal(fatal_underflow, SIGABRT);
    expect_signal(fatal_memset_overflow, SIGABRT);
    expect_signal(fatal_memcpy_overlap, SIGABRT);
    expect_signal(fatal_unmanaged_overlap, SIGABRT);
    expect_signal(fatal_freed_access, SIGABRT);
    expect_signal(fatal_canary_trail, SIGABRT);
    expect_signal(fatal_canary_lead, SIGABRT);
    expect_signal(fatal_null_memcpy, SIGABRT);
}

static void test_quarantine(void)
{
    dmfm_shutdown();
    dmfm_set_quarantine_limits(2, 1024);
    unsigned char *a = dmfm_malloc(16);
    unsigned char *b = dmfm_malloc(16);
    unsigned char *c = dmfm_malloc(16);
    assert(a != NULL && b != NULL && c != NULL);
    dmfm_free(a);
    dmfm_free(b);
    struct dmfm_stats s;
    dmfm_get_stats(&s);
    assert(s.live_blocks == 1 && s.quarantined_blocks == 2);
    assert(s.quarantined_bytes == 32);
    struct dmfm_block_info info;
    assert(dmfm_block_info(a, &info));
    assert(info.state == DMFM_STATE_QUARANTINED);
    assert(!dmfm_check_access(a, 1, true));
    assert(dmfm_check_access(c, 16, true));
    for (int i = 0; i < 16; i++) {
        assert(b[i] == 0xDD);
    }

    dmfm_free(c);
    dmfm_get_stats(&s);
    assert(s.quarantined_blocks == 2 && s.quarantined_bytes == 32);
    assert(!dmfm_block_info(a, &info));
    assert(dmfm_block_info(b, &info));
    assert(dmfm_block_info(c, &info));

    dmfm_set_quarantine_limits(8, 64);
    unsigned char *big = dmfm_malloc(128);
    assert(big != NULL);
    dmfm_free(big);
    assert(!dmfm_block_info(big, &info));

    dmfm_shutdown();
    dmfm_set_quarantine_limits(10, 16);
    unsigned char *x = dmfm_malloc(16);
    unsigned char *y = dmfm_malloc(16);
    assert(x != NULL && y != NULL);
    dmfm_free(x);
    dmfm_free(y);
    dmfm_get_stats(&s);
    assert(s.quarantined_blocks == 1 && s.quarantined_bytes == 16);
    assert(!dmfm_block_info(x, &info));
    assert(dmfm_block_info(y, &info));
    dmfm_shutdown();
}

static void test_arena(void)
{
    dmfm_shutdown();
    struct dmfm_arena arena;
    dmfm_arena_init(&arena);
    assert(arena.items == NULL && arena.count == 0);

    char *a = dmfm_arena_alloc(&arena, 100);
    unsigned char *b = dmfm_arena_calloc(&arena, 4, 8);
    assert(a != NULL && b != NULL);
    for (int i = 0; i < 32; i++) {
        assert(b[i] == 0);
    }
    assert(arena.count == 2);
    assert(arena.live_bytes == 132 && arena.peak_bytes == 132);
    assert(arena.total_allocations == 2);
    dmfm_memset(a, 0x5A, 100);
    struct dmfm_stats s;
    dmfm_get_stats(&s);
    assert(s.live_blocks == 2 && s.live_bytes == 132);
    assert(dmfm_arena_calloc(&arena, SIZE_MAX / 2u + 1u, 2) == NULL);

    dmfm_arena_reset(&arena);
    assert(arena.count == 0 && arena.live_bytes == 0);
    assert(arena.peak_bytes == 132 && arena.total_allocations == 2);
    assert(arena.resets == 1);
    dmfm_get_stats(&s);
    assert(s.live_blocks == 0);
    assert(!dmfm_check_access(a, 1, true));

    char *c = dmfm_arena_alloc(&arena, 32);
    assert(c != NULL);
    assert(arena.count == 1 && arena.live_bytes == 32);
    dmfm_arena_free(&arena);
    assert(arena.items == NULL && arena.count == 0);
    dmfm_get_stats(&s);
    assert(s.live_blocks == 0);
    dmfm_shutdown();
}

static void test_guard_mode(void)
{
    dmfm_shutdown();
    dmfm_set_guard_mode(true);
    dmfm_set_quarantine_limits(8, 1024u * 1024u);

    char *p = dmfm_malloc(64);
    char *q = dmfm_malloc(33);
    assert(p != NULL && q != NULL);
    assert(((uintptr_t)p % _Alignof(max_align_t)) == 0);
    struct dmfm_block_info info;
    assert(dmfm_block_info(p, &info));
    assert(info.guarded && info.size == 64);
    assert(dmfm_check_access(p, 64, true));
    assert(!dmfm_check_access(p, 65, true));
    dmfm_memset(p, 0x42, 64);
    for (int i = 0; i < 64; i++) {
        assert(p[i] == 0x42);
    }
    dmfm_memset(q, 0x11, 33);
    struct dmfm_stats s;
    dmfm_get_stats(&s);
    assert(s.guarded_blocks == 2);
    assert(s.guarded_bytes == 64 + 33);

    dmfm_free(q);
    dmfm_free(p);
    assert(dmfm_block_info(p, &info));
    assert(info.state == DMFM_STATE_QUARANTINED && info.guarded);
    assert(!dmfm_check_access(p, 1, true));

    /* The quarantined guard payload is PROT_NONE: a raw stale read faults. */
    pid_t pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
        quiet_child();
        volatile unsigned char c = ((volatile unsigned char *)p)[0];
        (void)c;
        _exit(0);
    }
    int status = 0;
    assert(waitpid(pid, &status, 0) == pid);
    assert(WIFSIGNALED(status) && WTERMSIG(status) == SIGSEGV);

    expect_signal(guard_overflow_child, SIGSEGV);
    expect_signal(guard_underflow_free_child, SIGABRT);
    dmfm_shutdown();
    dmfm_get_stats(&s);
    assert(s.live_blocks == 0 && s.quarantined_blocks == 0);
    assert(s.guarded_blocks == 0);
}

int main(void)
{
    test_basic();
    test_fatal_violations();
    test_quarantine();
    test_arena();
    test_guard_mode();
    printf("test_dmfm: ok\n");
    return 0;
}
