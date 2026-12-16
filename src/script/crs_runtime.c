#include "script/crs_runtime.h"

#include "script/crs_check.h"
#include "script/crs_parser.h"

#include <stdio.h>
#include <string.h>

void crs_runtime_init(struct crs_runtime *runtime, struct document *doc)
{
    if (runtime == NULL) {
        return;
    }
    dmfm_memset(runtime, 0, sizeof(*runtime));
    dmfm_arena_init(&runtime->compile_arena);
    dmfm_arena_init(&runtime->scratch_arena);
    dmfm_arena_init(&runtime->page_arena);
    runtime->current_program = -1;
    crs_host_init(&runtime->host, doc);
    runtime->host.page_arena = &runtime->page_arena;
    runtime->max_steps = 200000;
}

void crs_runtime_free(struct crs_runtime *runtime)
{
    if (runtime == NULL) {
        return;
    }
    crs_host_free(&runtime->host);
    if (runtime->programs != NULL) {
        for (int i = 0; i < runtime->nprograms; i++) {
            crs_program_free(runtime->programs[i]);
        }
        DMFM_FREE(runtime->programs);
    }
    dmfm_arena_free(&runtime->compile_arena);
    dmfm_arena_free(&runtime->scratch_arena);
    dmfm_arena_free(&runtime->page_arena);
    dmfm_memset(runtime, 0, sizeof(*runtime));
}

static void update_peaks(struct crs_runtime *runtime)
{
    if (runtime->compile_arena.peak_bytes > runtime->stats.compile_peak_bytes) {
        runtime->stats.compile_peak_bytes = runtime->compile_arena.peak_bytes;
    }
    if (runtime->scratch_arena.peak_bytes > runtime->stats.scratch_peak_bytes) {
        runtime->stats.scratch_peak_bytes = runtime->scratch_arena.peak_bytes;
    }
    if (runtime->page_arena.peak_bytes > runtime->stats.page_peak_bytes) {
        runtime->stats.page_peak_bytes = runtime->page_arena.peak_bytes;
    }
}

int crs_runtime_compile_program(struct crs_runtime *runtime, const char *source,
                                struct crs_diag *diag, int *out_index)
{
    if (runtime == NULL) {
        return -1;
    }
    if (diag != NULL) {
        dmfm_memset(diag, 0, sizeof(*diag));
    }
    dmfm_arena_reset(&runtime->compile_arena);
    struct crs_ast *ast = NULL;
    if (crs_parse(source, &runtime->compile_arena, &ast, diag) != 0) {
        update_peaks(runtime);
        dmfm_arena_reset(&runtime->compile_arena);
        return -1;
    }
    if (crs_check(ast, &runtime->compile_arena, diag) != 0) {
        update_peaks(runtime);
        dmfm_arena_reset(&runtime->compile_arena);
        return -1;
    }
    struct crs_program *program = NULL;
    if (crs_compile(ast, &program, diag) != 0) {
        update_peaks(runtime);
        dmfm_arena_reset(&runtime->compile_arena);
        return -1;
    }
    update_peaks(runtime);
    dmfm_arena_reset(&runtime->compile_arena);
    update_peaks(runtime);
    if (runtime->nprograms >= runtime->programs_cap) {
        int cap = runtime->programs_cap == 0 ? 4 : runtime->programs_cap * 2;
        struct crs_program **programs =
            dmfm_realloc(runtime->programs, (size_t)cap * sizeof(*programs));
        if (programs == NULL) {
            crs_program_free(program);
            crs_diag_set(diag, 0, 0, "out of script program memory");
            return -1;
        }
        runtime->programs = programs;
        runtime->programs_cap = cap;
    }
    int idx = runtime->nprograms++;
    runtime->programs[idx] = program;
    runtime->current_program = idx;
    if (out_index != NULL) {
        *out_index = idx;
    }
    return 0;
}

int crs_runtime_compile(struct crs_runtime *runtime, const char *source,
                        struct crs_diag *diag)
{
    return crs_runtime_compile_program(runtime, source, diag, NULL);
}

void crs_runtime_reset_scratch(struct crs_runtime *runtime)
{
    if (runtime != NULL) {
        crs_host_clear_promotions(&runtime->host);
        update_peaks(runtime);
        dmfm_arena_reset(&runtime->scratch_arena);
    }
}

int crs_runtime_run_program(struct crs_runtime *runtime, int program_index,
                            struct crs_vm_result *result)
{
    struct crs_vm_result local_result;
    if (result == NULL) {
        result = &local_result;
    }
    dmfm_memset(result, 0, sizeof(*result));
    if (runtime == NULL) {
        snprintf(result->error, sizeof(result->error), "script runtime missing");
        return -1;
    }
    if (program_index < 0 || program_index >= runtime->nprograms ||
        runtime->programs[program_index] == NULL) {
        snprintf(result->error, sizeof(result->error), "no compiled script");
        return -1;
    }
    crs_host_clear_promotions(&runtime->host);
    update_peaks(runtime);
    dmfm_arena_reset(&runtime->scratch_arena);
    runtime->host.mutated = false;
    int rc = crs_vm_execute(runtime->programs[program_index], &runtime->host,
                            &runtime->scratch_arena, &runtime->page_arena,
                            runtime->max_steps, result);
    crs_host_clear_promotions(&runtime->host);
    update_peaks(runtime);
    dmfm_arena_reset(&runtime->scratch_arena);
    runtime->last_steps = result->steps;
    return rc;
}

int crs_runtime_run(struct crs_runtime *runtime, struct crs_vm_result *result)
{
    if (runtime == NULL) {
        return crs_runtime_run_program(runtime, -1, result);
    }
    return crs_runtime_run_program(runtime, runtime->current_program, result);
}

bool crs_runtime_has_event(const struct crs_runtime *runtime, const char *event_name,
                           uint32_t element_id)
{
    if (runtime == NULL || event_name == NULL) {
        return false;
    }
    for (const struct crs_event_handler *ev = runtime->host.events; ev != NULL;
         ev = ev->next) {
        if (ev->element_id == element_id && ev->event_name != NULL &&
            strcmp(ev->event_name, event_name) == 0) {
            return true;
        }
    }
    return false;
}

bool crs_runtime_has_any_event(const struct crs_runtime *runtime,
                               const char *event_name)
{
    if (runtime == NULL || event_name == NULL) {
        return false;
    }
    for (const struct crs_event_handler *ev = runtime->host.events; ev != NULL;
         ev = ev->next) {
        if (ev->event_name != NULL && strcmp(ev->event_name, event_name) == 0) {
            return true;
        }
    }
    return false;
}

static int dispatch_handler(struct crs_runtime *runtime,
                            const struct crs_event_handler *handler,
                            struct crs_vm_result *result)
{
    crs_host_clear_promotions(&runtime->host);
    update_peaks(runtime);
    dmfm_arena_reset(&runtime->scratch_arena);
    struct crs_vm_result res;
    dmfm_memset(&res, 0, sizeof(res));
    if (handler->callback.type != CRS_VAL_FUNCTION ||
        handler->callback.as.closure == NULL) {
        snprintf(result->error, sizeof(result->error), "invalid event callback");
        result->ok = false;
        return -1;
    }
    int rc = crs_vm_call_closure(handler->callback.as.closure, &runtime->host,
                                 &runtime->scratch_arena, &runtime->page_arena,
                                 runtime->max_steps, &res);
    crs_host_clear_promotions(&runtime->host);
    update_peaks(runtime);
    dmfm_arena_reset(&runtime->scratch_arena);
    runtime->last_steps = res.steps;
    result->steps += res.steps;
    result->line = res.line;
    result->col = res.col;
    if (rc != 0) {
        result->ok = false;
        snprintf(result->error, sizeof(result->error), "%s", res.error);
        return -1;
    }
    return 0;
}

int crs_runtime_dispatch_event(struct crs_runtime *runtime, const char *event_name,
                               uint32_t element_id, struct crs_vm_result *result)
{
    struct crs_vm_result local;
    if (result == NULL) {
        result = &local;
    }
    dmfm_memset(result, 0, sizeof(*result));
    result->ok = true;
    if (runtime == NULL || event_name == NULL) {
        return -1;
    }
    runtime->host.mutated = false;
    for (const struct crs_event_handler *ev = runtime->host.events; ev != NULL;
         ev = ev->next) {
        if (ev->element_id != element_id || ev->event_name == NULL ||
            strcmp(ev->event_name, event_name) != 0) {
            continue;
        }
        if (dispatch_handler(runtime, ev, result) != 0) {
            return -1;
        }
    }
    return 0;
}

int crs_runtime_dispatch_load(struct crs_runtime *runtime,
                              struct crs_vm_result *result)
{
    struct crs_vm_result local;
    if (result == NULL) {
        result = &local;
    }
    dmfm_memset(result, 0, sizeof(*result));
    result->ok = true;
    if (runtime == NULL) {
        return -1;
    }
    runtime->host.mutated = false;
    for (const struct crs_event_handler *ev = runtime->host.events; ev != NULL;
         ev = ev->next) {
        if (ev->event_name == NULL || strcmp(ev->event_name, "load") != 0) {
            continue;
        }
        if (dispatch_handler(runtime, ev, result) != 0) {
            return -1;
        }
    }
    return 0;
}

void crs_runtime_set_capture(struct crs_runtime *runtime, bool capture)
{
    if (runtime != NULL) {
        crs_host_set_capture(&runtime->host, capture);
    }
}

void crs_runtime_clear_capture(struct crs_runtime *runtime)
{
    if (runtime != NULL) {
        crs_host_clear_capture(&runtime->host);
    }
}

const char *crs_runtime_output(const struct crs_runtime *runtime)
{
    if (runtime == NULL) {
        return "";
    }
    return crs_host_output(&runtime->host);
}

void crs_runtime_get_stats(const struct crs_runtime *runtime,
                           struct crs_runtime_stats *out)
{
    if (out == NULL) {
        return;
    }
    if (runtime == NULL) {
        dmfm_memset(out, 0, sizeof(*out));
        return;
    }
    *out = runtime->stats;
    if (runtime->compile_arena.peak_bytes > out->compile_peak_bytes) {
        out->compile_peak_bytes = runtime->compile_arena.peak_bytes;
    }
    if (runtime->scratch_arena.peak_bytes > out->scratch_peak_bytes) {
        out->scratch_peak_bytes = runtime->scratch_arena.peak_bytes;
    }
    if (runtime->page_arena.peak_bytes > out->page_peak_bytes) {
        out->page_peak_bytes = runtime->page_arena.peak_bytes;
    }
}
