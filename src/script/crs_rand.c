#include "script/crs_rand.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static uint64_t g_seed_counter = 0;

static uint64_t mix64(uint64_t z)
{
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

static uint64_t seed_new(void)
{
    struct timespec ts;
    ts.tv_sec = 0;
    ts.tv_nsec = 0;
    (void)clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t counter = ++g_seed_counter;
    uint64_t seed = (uint64_t)ts.tv_sec * 0x9e3779b97f4a7c15ULL;
    seed ^= (uint64_t)ts.tv_nsec * 0xbf58476d1ce4e5b9ULL;
    seed ^= (uint64_t)(unsigned long)getpid() << 32;
    seed ^= counter * 0x94d049bb133111ebULL;
    return mix64(seed ^ 0x243f6a8885a308d3ULL);
}

struct crs_rng *crs_rng_create(struct dmfm_arena *arena)
{
    if (arena == NULL) {
        return NULL;
    }
    struct crs_rng *rng = dmfm_arena_calloc(arena, 1, sizeof(*rng));
    if (rng == NULL) {
        return NULL;
    }
    rng->state = seed_new();
    rng->persistent = false;
    return rng;
}

uint64_t crs_rng_next_u64(struct crs_rng *rng)
{
    if (rng == NULL) {
        return 0;
    }
    uint64_t z = (rng->state += 0x9e3779b97f4a7c15ULL);
    return mix64(z);
}

double crs_rng_f64(struct crs_rng *rng)
{
    return (double)(crs_rng_next_u64(rng) >> 11) * (1.0 / 9007199254740992.0);
}

static uint64_t uniform_below(struct crs_rng *rng, uint64_t bound)
{
    if (bound <= 1) {
        return 0;
    }
    uint64_t threshold = (uint64_t)(0 - bound) % bound;
    for (;;) {
        uint64_t r = crs_rng_next_u64(rng);
        if (r >= threshold) {
            return r % bound;
        }
    }
}

static bool rand_error(char *err, size_t errlen, const char *msg)
{
    if (err != NULL && errlen > 0) {
        snprintf(err, errlen, "%s", msg);
    }
    return false;
}

bool crs_rng_bool(struct crs_rng *rng, double probability, bool *out,
                  char *err, size_t errlen)
{
    if (err != NULL && errlen > 0) {
        err[0] = '\0';
    }
    if (rng == NULL || out == NULL) {
        return rand_error(err, errlen, "random generator is not available");
    }
    if (!(probability >= 0.0 && probability <= 1.0)) {
        return rand_error(err, errlen,
                          "random_bool probability must be between 0.0 and 1.0");
    }
    if (probability <= 0.0) {
        *out = false;
        return true;
    }
    if (probability >= 1.0) {
        *out = true;
        return true;
    }
    *out = crs_rng_f64(rng) < probability;
    return true;
}

bool crs_rng_i32_range(struct crs_rng *rng, int32_t start, int32_t end,
                       bool inclusive, int32_t *out, char *err, size_t errlen)
{
    if (err != NULL && errlen > 0) {
        err[0] = '\0';
    }
    if (rng == NULL || out == NULL) {
        return rand_error(err, errlen, "random generator is not available");
    }
    if ((inclusive && start > end) || (!inclusive && start >= end)) {
        return rand_error(err, errlen, "random_range requires a non-empty range");
    }
    int64_t span = (int64_t)end - (int64_t)start + (inclusive ? 1 : 0);
    uint64_t offset = uniform_below(rng, (uint64_t)span);
    *out = (int32_t)((int64_t)start + (int64_t)offset);
    return true;
}

bool crs_rng_f64_range(struct crs_rng *rng, double start, double end,
                       bool inclusive, double *out, char *err, size_t errlen)
{
    if (err != NULL && errlen > 0) {
        err[0] = '\0';
    }
    if (rng == NULL || out == NULL) {
        return rand_error(err, errlen, "random generator is not available");
    }
    if (!isfinite(start) || !isfinite(end)) {
        return rand_error(err, errlen, "random_range requires finite float bounds");
    }
    if ((inclusive && start > end) || (!inclusive && start >= end)) {
        return rand_error(err, errlen, "random_range requires a non-empty range");
    }
    if (inclusive && start == end) {
        *out = start;
        return true;
    }
    double v = start + crs_rng_f64(rng) * (end - start);
    if (!isfinite(v)) {
        return rand_error(err, errlen, "random_range produced a non-finite value");
    }
    if (inclusive && v > end) {
        v = end;
    }
    *out = v;
    return true;
}
