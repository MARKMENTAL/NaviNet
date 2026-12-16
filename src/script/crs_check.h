#ifndef NAVINET_SCRIPT_CRS_CHECK_H
#define NAVINET_SCRIPT_CRS_CHECK_H

#include "script/crs_ast.h"

int crs_check(struct crs_ast *ast, struct dmfm_arena *arena, struct crs_diag *diag);

#endif
