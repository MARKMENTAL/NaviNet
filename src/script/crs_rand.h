#ifndef NAVINET_SCRIPT_CRS_RAND_H
#define NAVINET_SCRIPT_CRS_RAND_H

#include "platform/dmfm.h"
#include "script/crs_value.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct crs_rng *crs_rng_create(struct dmfm_arena *arena);
uint64_t crs_rng_next_u64(struct crs_rng *rng);
double crs_rng_f64(struct crs_rng *rng);
bool crs_rng_bool(struct crs_rng *rng, double probability, bool *out,
                  char *err, size_t errlen);
bool crs_rng_i32_range(struct crs_rng *rng, int32_t start, int32_t end,
                       bool inclusive, int32_t *out, char *err, size_t errlen);
bool crs_rng_f64_range(struct crs_rng *rng, double start, double end,
                       bool inclusive, double *out, char *err, size_t errlen);

#endif
