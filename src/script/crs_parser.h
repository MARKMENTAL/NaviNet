#ifndef NAVINET_SCRIPT_CRS_PARSER_H
#define NAVINET_SCRIPT_CRS_PARSER_H

#include "platform/dmfm.h"
#include "script/crs_ast.h"

int crs_parse(const char *source, struct dmfm_arena *arena, struct crs_ast **out,
              struct crs_diag *diag);

#endif
