#ifndef NAVINET_SCRIPT_CRS_RUNTIME_H
#define NAVINET_SCRIPT_CRS_RUNTIME_H

#include "platform/dmfm.h"
#include "script/crs_compile.h"
#include "script/crs_host.h"
#include "script/crs_vm.h"

#include <stdbool.h>
#include <stddef.h>

struct document;

struct crs_runtime_stats {
    size_t compile_peak_bytes;
    size_t scratch_peak_bytes;
    size_t page_peak_bytes;
};

struct crs_runtime {
    struct dmfm_arena compile_arena;
    struct dmfm_arena scratch_arena;
    struct dmfm_arena page_arena;
    struct crs_program *program;
    struct crs_host host;
    int max_steps;
    int last_steps;
    struct crs_runtime_stats stats;
};

void crs_runtime_init(struct crs_runtime *runtime, struct document *doc);
void crs_runtime_free(struct crs_runtime *runtime);
int crs_runtime_compile(struct crs_runtime *runtime, const char *source,
                        struct crs_diag *diag);
int crs_runtime_run(struct crs_runtime *runtime, struct crs_vm_result *result);
void crs_runtime_reset_scratch(struct crs_runtime *runtime);
void crs_runtime_set_capture(struct crs_runtime *runtime, bool capture);
void crs_runtime_clear_capture(struct crs_runtime *runtime);
const char *crs_runtime_output(const struct crs_runtime *runtime);
void crs_runtime_get_stats(const struct crs_runtime *runtime,
                           struct crs_runtime_stats *out);

#endif
