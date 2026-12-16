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
    crs_host_init(&runtime->host, doc);
    runtime->max_steps = 200000;
}

void crs_runtime_free(struct crs_runtime *runtime)
{
    if (runtime == NULL) {
        return;
    }
    crs_program_free(runtime->program);
    runtime->program = NULL;
    crs_host_free(&runtime->host);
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

int crs_runtime_compile(struct crs_runtime *runtime, const char *source,
                        struct crs_diag *diag)
{
    if (runtime == NULL) {
        return -1;
    }
    if (diag != NULL) {
        dmfm_memset(diag, 0, sizeof(*diag));
    }
    crs_program_free(runtime->program);
    runtime->program = NULL;
    dmfm_arena_reset(&runtime->compile_arena);

    struct crs_ast *ast = NULL;
    if (crs_parse(source, &runtime->compile_arena, &ast, diag) != 0) {
        update_peaks(runtime);
        dmfm_arena_reset(&runtime->compile_arena);
        return -1;
    }
    if (crs_check(ast, diag) != 0) {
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
    runtime->program = program;
    return 0;
}

void crs_runtime_reset_scratch(struct crs_runtime *runtime)
{
    if (runtime != NULL) {
        update_peaks(runtime);
        dmfm_arena_reset(&runtime->scratch_arena);
    }
}

int crs_runtime_run(struct crs_runtime *runtime, struct crs_vm_result *result)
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
    if (runtime->program == NULL) {
        snprintf(result->error, sizeof(result->error), "no compiled script");
        return -1;
    }
    update_peaks(runtime);
    dmfm_arena_reset(&runtime->scratch_arena);
    runtime->host.mutated = false;
    int rc = crs_vm_execute(runtime->program, &runtime->host, &runtime->scratch_arena,
                            runtime->max_steps, result);
    update_peaks(runtime);
    dmfm_arena_reset(&runtime->scratch_arena);
    runtime->last_steps = result->steps;
    return rc;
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
