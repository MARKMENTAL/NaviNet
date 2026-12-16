#ifndef NAVINET_SCRIPT_CRS_TYPES_H
#define NAVINET_SCRIPT_CRS_TYPES_H

#include "platform/dmfm.h"

#include <stdbool.h>
#include <stddef.h>

#define CRS_MAX_FN_PARAMS 16

enum crs_type_kind {
    CRS_TYPE_UNIT = 0,
    CRS_TYPE_BOOL,
    CRS_TYPE_I32,
    CRS_TYPE_F64,
    CRS_TYPE_STRING,
    CRS_TYPE_CHAR,
    CRS_TYPE_ELEMENT,
    CRS_TYPE_DOCUMENT,
    CRS_TYPE_FUNCTION,
    CRS_TYPE_ERROR,
};

struct crs_type {
    enum crs_type_kind kind;
    int nparams;
    const struct crs_type *params[CRS_MAX_FN_PARAMS];
    const struct crs_type *return_type;
};

struct crs_diag {
    int line;
    int col;
    char message[200];
};

const struct crs_type *crs_type_of(enum crs_type_kind kind);
const struct crs_type *crs_type_fn(struct dmfm_arena *arena,
                                   const struct crs_type *const *params, int nparams,
                                   const struct crs_type *return_type);
bool crs_type_equal(const struct crs_type *a, const struct crs_type *b);
bool crs_type_is(const struct crs_type *type, enum crs_type_kind kind);
const char *crs_type_describe(const struct crs_type *type, char *out, size_t cap);
const char *crs_type_name(enum crs_type_kind type);
void crs_diag_set(struct crs_diag *diag, int line, int col, const char *fmt, ...)
    __attribute__((format(printf, 4, 5)));

#endif
