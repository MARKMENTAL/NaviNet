#ifndef NAVINET_SCRIPT_CRS_VM_H
#define NAVINET_SCRIPT_CRS_VM_H

#include "platform/dmfm.h"
#include "script/crs_compile.h"
#include "script/crs_host.h"

#include <stdbool.h>

struct crs_vm_result {
    bool ok;
    int steps;
    int line;
    int col;
    char error[200];
};

int crs_vm_execute(const struct crs_program *program, struct crs_host *host,
                   struct dmfm_arena *scratch, struct dmfm_arena *page, int max_steps,
                   struct crs_vm_result *result);
int crs_vm_call_closure(const struct crs_closure *closure, struct crs_host *host,
                        struct dmfm_arena *scratch, struct dmfm_arena *page,
                        int max_steps, struct crs_vm_result *result);

#endif
