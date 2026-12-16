#ifndef NAVINET_SCRIPT_CRS_RUNTIME_H
#define NAVINET_SCRIPT_CRS_RUNTIME_H

#include "platform/dmfm.h"
#include "script/crs_compile.h"
#include "script/crs_host.h"
#include "script/crs_vm.h"

#include <stdbool.h>
#include <stddef.h>

#define CRS_TIMER_TICK_MAX 16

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
    struct crs_program **programs;
    int nprograms;
    int programs_cap;
    int current_program;
    struct crs_host host;
    int max_steps;
    int last_steps;
    struct crs_runtime_stats stats;
};

void crs_runtime_init(struct crs_runtime *runtime, struct document *doc);
void crs_runtime_free(struct crs_runtime *runtime);
int crs_runtime_compile_program(struct crs_runtime *runtime, const char *source,
                                struct crs_diag *diag, int *out_index);
int crs_runtime_compile(struct crs_runtime *runtime, const char *source,
                        struct crs_diag *diag);
int crs_runtime_run_program(struct crs_runtime *runtime, int program_index,
                            struct crs_vm_result *result);
int crs_runtime_run(struct crs_runtime *runtime, struct crs_vm_result *result);
int crs_runtime_dispatch_event(struct crs_runtime *runtime, const char *event_name,
                               uint32_t element_id, struct crs_vm_result *result);
int crs_runtime_dispatch_load(struct crs_runtime *runtime,
                              struct crs_vm_result *result);
bool crs_runtime_has_event(const struct crs_runtime *runtime, const char *event_name,
                           uint32_t element_id);
bool crs_runtime_has_any_event(const struct crs_runtime *runtime,
                               const char *event_name);
void crs_runtime_set_now(struct crs_runtime *runtime, double now);
int crs_runtime_tick(struct crs_runtime *runtime, double now,
                     struct crs_vm_result *result, int *fired);
void crs_runtime_reset_scratch(struct crs_runtime *runtime);
void crs_runtime_set_capture(struct crs_runtime *runtime, bool capture);
void crs_runtime_clear_capture(struct crs_runtime *runtime);
const char *crs_runtime_output(const struct crs_runtime *runtime);
void crs_runtime_get_stats(const struct crs_runtime *runtime,
                           struct crs_runtime_stats *out);

#endif
